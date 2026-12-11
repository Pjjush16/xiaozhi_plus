#include "flip_clock.h"
#include "page_manager.h"
#include "board.h"
#include "display.h"
#include "lvgl_font.h"
#include "lvgl_theme.h"

#include <esp_log.h>
#include <esp_sntp.h>
#include <esp_timer.h>
#include <esp_heap_caps.h>
#include <time.h>
#include <cmath>
#include <cstring>

#define TAG "FlipClock"

namespace {
constexpr int kScreenW = 320;
constexpr int kScreenH = 240;
constexpr int kCardW = 140;
constexpr int kCardH = 180;
constexpr int kCardY = 24;
constexpr int kCardGap = 8;
constexpr int kCardX = (kScreenW - (kCardW * 2 + kCardGap)) / 2;
constexpr int kSeamY = kCardH / 2;
constexpr int kSecondsW = 24;
constexpr int kSecondsH = 28;
// 上半翻板从 0° 翻到 180°，前半段离开上半张，后半段盖住下半张。
constexpr uint32_t kFoldTopTime = 480;
// 透视强度：翻到 90° 时，最靠外的一行比折线处宽 10%。
constexpr float kFlapPerspective = 0.10f;
}

lv_obj_t* FlipClock::CreateCard(lv_obj_t* parent, int x, int y, int w, int h) {
    lv_obj_t* card = lv_obj_create(parent);
    lv_obj_set_pos(card, x, y);
    lv_obj_set_size(card, w, h);
    lv_obj_set_style_radius(card, 14, 0);
    // 盖板是直角矩形，必须按卡片的圆角裁一次，否则顶部两个角会露成方角。
    lv_obj_set_style_clip_corner(card, true, 0);
    lv_obj_set_style_border_width(card, 0, 0);
    lv_obj_set_style_pad_all(card, 0, 0);
    lv_obj_set_style_shadow_width(card, 8, 0);
    lv_obj_set_style_shadow_color(card, lv_color_black(), 0);
    lv_obj_set_style_shadow_opa(card, LV_OPA_20, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    return card;
}

lv_obj_t* FlipClock::CreateStage(lv_obj_t* card, int y, int h) {
    lv_obj_t* stage = lv_obj_create(card);
    lv_obj_set_pos(stage, 0, y);
    lv_obj_set_size(stage, kCardW, h);
    lv_obj_set_style_bg_opa(stage, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(stage, 0, 0);
    lv_obj_set_style_radius(stage, 0, 0);
    lv_obj_set_style_pad_all(stage, 0, 0);
    lv_obj_clear_flag(stage, LV_OBJ_FLAG_SCROLLABLE);
    return stage;
}

void FlipClock::BuildCard(CardView& view, lv_obj_t* card) {
    view.card = card;
    const int half = kCardH / 2;

    lv_obj_t* top_stage = CreateStage(card, 0, half);
    lv_obj_t* bottom_stage = CreateStage(card, half, half);
    view.bottom_stage = bottom_stage;

    // 底下那层：新数字。整块数字的视觉中心在卡片中线（y=90），
    // 所以上半用 +45 偏移、下半用 -45 偏移，两半拼起来才是一个完整的数字。
    view.base_top = lv_label_create(top_stage);
    lv_obj_set_style_text_font(view.base_top, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_align(view.base_top, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(view.base_top, LV_ALIGN_CENTER, 0, half / 2);
    lv_label_set_text(view.base_top, "00");

    view.base_bottom = lv_label_create(bottom_stage);
    lv_obj_set_style_text_font(view.base_bottom, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_align(view.base_bottom, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(view.base_bottom, LV_ALIGN_CENTER, 0, -half / 2);
    lv_label_set_text(view.base_bottom, "00");

    // 上面那层：旧数字盖板，从中间折线往两端收起。
    view.panel_top = lv_obj_create(top_stage);
    lv_obj_set_pos(view.panel_top, 0, 0);
    lv_obj_set_size(view.panel_top, kCardW, half);
    lv_obj_set_style_radius(view.panel_top, 0, 0);
    lv_obj_set_style_border_width(view.panel_top, 0, 0);
    lv_obj_set_style_pad_all(view.panel_top, 0, 0);
    lv_obj_clear_flag(view.panel_top, LV_OBJ_FLAG_SCROLLABLE);
    view.old_top = lv_label_create(view.panel_top);
    lv_obj_set_style_text_font(view.old_top, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_align(view.old_top, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(view.old_top, LV_ALIGN_CENTER, 0, half / 2);

    // 上半张绕底边（中线）做纵向压缩，文字会跟着被压扁，而不是被裁掉。
    lv_obj_set_style_transform_pivot_x(view.panel_top, kCardW / 2, 0);
    lv_obj_set_style_transform_pivot_y(view.panel_top, half, 0);
    lv_obj_set_style_transform_scale_y(view.panel_top, 256, 0);

    view.shade_top = lv_obj_create(view.panel_top);
    lv_obj_remove_style_all(view.shade_top);
    lv_obj_set_pos(view.shade_top, 0, 0);
    lv_obj_set_size(view.shade_top, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(view.shade_top, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(view.shade_top, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(view.shade_top, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_user_data(view.panel_top, view.shade_top);

    view.panel_bottom = lv_obj_create(bottom_stage);
    lv_obj_set_pos(view.panel_bottom, 0, 0);
    lv_obj_set_size(view.panel_bottom, kCardW, half);
    lv_obj_set_style_radius(view.panel_bottom, 0, 0);
    lv_obj_set_style_border_width(view.panel_bottom, 0, 0);
    lv_obj_set_style_pad_all(view.panel_bottom, 0, 0);
    lv_obj_clear_flag(view.panel_bottom, LV_OBJ_FLAG_SCROLLABLE);
    view.old_bottom = lv_label_create(view.panel_bottom);
    lv_obj_set_style_text_font(view.old_bottom, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_align(view.old_bottom, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(view.old_bottom, LV_ALIGN_CENTER, 0, -half / 2);

    // 下半张绕上边（中线）做纵向压缩。
    lv_obj_set_style_transform_pivot_x(view.panel_bottom, kCardW / 2, 0);
    lv_obj_set_style_transform_pivot_y(view.panel_bottom, 0, 0);
    lv_obj_set_style_transform_scale_y(view.panel_bottom, 256, 0);

    view.shade_bottom = lv_obj_create(view.panel_bottom);
    lv_obj_remove_style_all(view.shade_bottom);
    lv_obj_set_pos(view.shade_bottom, 0, 0);
    lv_obj_set_size(view.shade_bottom, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(view.shade_bottom, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(view.shade_bottom, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(view.shade_bottom, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_user_data(view.panel_bottom, view.shade_bottom);

    // 把上半翻板提到卡片层，让它越过折线后能盖住下半张。
    lv_obj_set_parent(view.panel_top, card);
    lv_obj_set_pos(view.panel_top, 0, 0);
    lv_obj_move_foreground(view.panel_top);

    // 真正带透视的翻板画布。它不是把 panel 压扁，而是把旧上半张拍成
    // RGB565 快照后逐行重采样：每一行都有自己的宽度和纵向位置，所以
    // 翻过去时会出现近大远小的梯形，而不是卷帘门。
    // 用 ARGB8888 是为了让画布空白区域透明，只盖住翻板本身。
    view.flap_buf = static_cast<uint8_t*>(heap_caps_malloc(
        kCardW * kCardH * 4, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (view.flap_buf != nullptr) {
        view.flap_canvas = lv_canvas_create(card);
        lv_canvas_set_buffer(view.flap_canvas, view.flap_buf, kCardW, kCardH,
                             LV_COLOR_FORMAT_ARGB8888);
        lv_obj_set_pos(view.flap_canvas, 0, 0);
        lv_obj_set_size(view.flap_canvas, kCardW, kCardH);
        lv_obj_set_style_bg_opa(view.flap_canvas, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(view.flap_canvas, 0, 0);
        lv_obj_set_style_radius(view.flap_canvas, 0, 0);
        lv_obj_set_style_pad_all(view.flap_canvas, 0, 0);
        lv_obj_clear_flag(view.flap_canvas, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_user_data(view.flap_canvas, &view);
        lv_obj_move_foreground(view.flap_canvas);
        memset(view.flap_buf, 0, kCardW * kCardH * 4);
        lv_obj_add_flag(view.flap_canvas, LV_OBJ_FLAG_HIDDEN);
    } else {
        ESP_LOGE(TAG, "No PSRAM for perspective flap canvas");
    }

    lv_obj_add_flag(view.panel_top, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(view.panel_bottom, LV_OBJ_FLAG_HIDDEN);
}

void FlipClock::DrawFlap(CardView& view, int32_t angle) {
    if (view.flap_canvas == nullptr || view.flap_buf == nullptr ||
        view.old_snapshot == nullptr) {
        return;
    }

    const int half = kSeamY;
    const int w = kCardW;
    const int h = kCardH;
    const int src_w = view.old_snapshot->header.w;
    const int src_h = view.old_snapshot->header.h;
    const uint32_t src_stride = view.old_snapshot->header.stride;
    const uint16_t* src = reinterpret_cast<const uint16_t*>(view.old_snapshot->data);
    const int back_w = view.new_bottom_snapshot ? view.new_bottom_snapshot->header.w : 0;
    const int back_h = view.new_bottom_snapshot ? view.new_bottom_snapshot->header.h : 0;
    const uint32_t back_stride = view.new_bottom_snapshot ? view.new_bottom_snapshot->header.stride : 0;
    const uint16_t* back_src = view.new_bottom_snapshot
        ? reinterpret_cast<const uint16_t*>(view.new_bottom_snapshot->data) : nullptr;
    uint32_t dst_stride = lv_draw_buf_width_to_stride(w, LV_COLOR_FORMAT_ARGB8888);
    lv_color32_t* dst = reinterpret_cast<lv_color32_t*>(view.flap_buf);

    // 画布每帧都要清空；空白处 alpha=0，才不会把下半张和星期挡住。
    memset(dst, 0, dst_stride * h);

    const float theta = static_cast<float>(angle) * 3.1415926f / 180.0f;
    const float sin_t = sinf(theta);
    const float cos_t = cosf(theta);
    const lv_color32_t back =
        lv_color_to_32(lv_obj_get_style_bg_color(view.card, LV_PART_MAIN), LV_OPA_COVER);
    // 90° 时最暗，翻到 180° 背面时恢复卡面亮度。
    const float shade = 1.0f - 0.42f * sin_t;

    for (int sy = 0; sy < src_h; sy++) {
        // 以折线为轴做真正的纵向投影：-90..0..+90 映射到 0..90..180。
        int dy = static_cast<int>(half + (sy - half) * cos_t + 0.5f);
        if (dy < 0) dy = 0;
        if (dy >= h) dy = h - 1;

        // 透视宽度：翻到 90° 时，离折线越远的一行越宽。
        // 这样 0°→180° 的过程中，翻板是梯形而不是等宽矩形。
        const float t = static_cast<float>(half - sy) / static_cast<float>(half);
        const float width_scale = 1.0f + kFlapPerspective * sin_t * t;

        lv_color32_t* row = dst + dy * static_cast<int>(dst_stride / 4);
        for (int dx = 0; dx < w; dx++) {
            lv_color32_t c;
            const uint16_t* sample_src = src;
            int sample_w = src_w;
            int sample_h = src_h;
            uint32_t sample_stride = src_stride;
            int sample_y = sy;
            if (angle > 90) {
                // 90° 之后看到的是翻板背面。真实翻牌背面印的是新下半张，
                // 不是空白色块；因为整块翻板已经上下颠倒，采样行也要翻转。
                if (back_src != nullptr) {
                    sample_src = back_src;
                    sample_w = back_w;
                    sample_h = back_h;
                    sample_stride = back_stride;
                    sample_y = back_h - 1 - sy;
                } else {
                    sample_src = nullptr;
                }
            }

            if (sample_src != nullptr) {
                int sx = static_cast<int>(half + (dx - half) / width_scale + 0.5f);
                if (sx < 0 || sx >= sample_w || sample_y < 0 || sample_y >= sample_h) {
                    continue;
                }
                uint16_t p = sample_src[sample_y * static_cast<int>(sample_stride / 2) + sx];
                uint8_t r = static_cast<uint8_t>(((p >> 11) & 0x1f) * 255 / 31);
                uint8_t g = static_cast<uint8_t>(((p >> 5) & 0x3f) * 255 / 63);
                uint8_t b = static_cast<uint8_t>((p & 0x1f) * 255 / 31);
                c.blue = b;
                c.green = g;
                c.red = r;
            } else {
                c = back;
            }
            c.alpha = LV_OPA_COVER;
            row[dx] = c;
        }
    }

    lv_obj_invalidate(view.flap_canvas);
}

void FlipClock::FoldTopExec(void* obj, int32_t value) {
    lv_obj_t* canvas = static_cast<lv_obj_t*>(obj);
    CardView* view = static_cast<CardView*>(lv_obj_get_user_data(canvas));
    if (view == nullptr) {
        return;
    }
    DrawFlap(*view, value);
}

void FlipClock::FoldBottomExec(void* obj, int32_t value) {
    lv_obj_t* panel = static_cast<lv_obj_t*>(obj);
    lv_obj_set_style_transform_scale_y(panel, value, 0);

    lv_obj_t* shade = static_cast<lv_obj_t*>(lv_obj_get_user_data(panel));
    if (shade != nullptr) {
        lv_opa_t opa = static_cast<lv_opa_t>(((256 - value) * 80) / 256);
        lv_obj_set_style_bg_opa(shade, opa, 0);
    }
}

void FlipClock::FoldDone(lv_anim_t* anim) {
    // LVGL 会把 lv_anim_t 复制到内部链表，ready_cb 拿到的是副本指针，
    // 不能用 anim != &view->anim_top 判断，否则回调会永远提前返回：
    // 第一轮翻完画布不隐藏，底部一直是空白；第二轮又因为 busy 被跳过。
    CardView* view = static_cast<CardView*>(lv_anim_get_user_data(anim));
    if (view == nullptr) {
        return;
    }

    if (view->old_snapshot != nullptr) {
        lv_draw_buf_destroy(view->old_snapshot);
        view->old_snapshot = nullptr;
    }
    if (view->new_bottom_snapshot != nullptr) {
        lv_draw_buf_destroy(view->new_bottom_snapshot);
        view->new_bottom_snapshot = nullptr;
    }
    if (view->flap_canvas != nullptr) {
        lv_obj_add_flag(view->flap_canvas, LV_OBJ_FLAG_HIDDEN);
    }

    lv_obj_set_style_transform_scale_y(view->panel_top, 256, 0);
    lv_obj_set_style_transform_scale_y(view->panel_bottom, 256, 0);
    lv_obj_set_style_text_opa(view->old_top, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(view->shade_top, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(view->shade_bottom, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(view->panel_top, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(view->panel_bottom, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(view->shade_top, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(view->shade_bottom, LV_OBJ_FLAG_HIDDEN);
    view->busy = false;
}

void FlipClock::ResetCardAnimation(CardView& view) {
    if (view.flap_canvas != nullptr) {
        lv_anim_del(view.flap_canvas, FoldTopExec);
    }
    lv_anim_del(view.panel_bottom, FoldBottomExec);

    if (view.old_snapshot != nullptr) {
        lv_draw_buf_destroy(view.old_snapshot);
        view.old_snapshot = nullptr;
    }
    if (view.new_bottom_snapshot != nullptr) {
        lv_draw_buf_destroy(view.new_bottom_snapshot);
        view.new_bottom_snapshot = nullptr;
    }
    if (view.flap_canvas != nullptr) {
        lv_obj_add_flag(view.flap_canvas, LV_OBJ_FLAG_HIDDEN);
    }
    view.busy = false;

    lv_obj_set_style_transform_scale_y(view.panel_top, 256, 0);
    lv_obj_set_style_transform_scale_y(view.panel_bottom, 256, 0);
    lv_obj_set_style_text_opa(view.old_top, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(view.shade_top, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(view.shade_bottom, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(view.panel_top, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(view.panel_bottom, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(view.shade_top, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(view.shade_bottom, LV_OBJ_FLAG_HIDDEN);
}

void FlipClock::UpdateCard(CardView& view, const char* text, bool animate) {
    if (strncmp(view.prev, text, 3) == 0) {
        return;
    }

    // 动画没走完又来了新值：直接取消动画、跳到新数字，别让两套动画打架。
    if (view.busy) {
        ResetCardAnimation(view);
        animate = false;
    }

    if (!animate) {
        lv_label_set_text(view.base_top, text);
        lv_label_set_text(view.base_bottom, text);
        snprintf(view.prev, sizeof(view.prev), "%s", text);
        return;
    }

    lv_label_set_text(view.base_top, text);
    lv_label_set_text(view.base_bottom, text);
    lv_label_set_text(view.old_top, view.prev);
    lv_label_set_text(view.old_bottom, view.prev);

    // 先拍“新下半张”的快照，作为翻板背面的图案。
    // 不拍整张卡，只拍下半 stage，避免把旧盖板、星期和秒数带进去。
    if (view.new_bottom_snapshot != nullptr) {
        lv_draw_buf_destroy(view.new_bottom_snapshot);
        view.new_bottom_snapshot = nullptr;
    }
    lv_obj_add_flag(view.panel_bottom, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(view.shade_bottom, LV_OBJ_FLAG_HIDDEN);
    if (view.bottom_stage != nullptr) {
        lv_obj_set_style_bg_color(view.bottom_stage,
            lv_obj_get_style_bg_color(view.panel_bottom, LV_PART_MAIN), 0);
        lv_obj_set_style_bg_opa(view.bottom_stage, LV_OPA_COVER, 0);
        view.new_bottom_snapshot = lv_snapshot_take(view.bottom_stage, LV_COLOR_FORMAT_RGB565);
        lv_obj_set_style_bg_opa(view.bottom_stage, LV_OPA_TRANSP, 0);
    }

    // 先让旧上半张完整显示，才能把它拍成快照。
    lv_obj_set_style_transform_scale_y(view.panel_top, 256, 0);
    lv_obj_set_style_transform_scale_y(view.panel_bottom, 256, 0);
    lv_obj_set_style_text_opa(view.old_top, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(view.shade_top, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(view.shade_bottom, LV_OPA_TRANSP, 0);
    lv_obj_align(view.old_top, LV_ALIGN_CENTER, 0, kSeamY / 2);
    lv_obj_align(view.old_bottom, LV_ALIGN_CENTER, 0, -kSeamY / 2);
    lv_obj_clear_flag(view.panel_top, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(view.panel_bottom, LV_OBJ_FLAG_HIDDEN);

    if (view.flap_canvas == nullptr || view.flap_buf == nullptr) {
        lv_obj_add_flag(view.panel_top, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(view.panel_bottom, LV_OBJ_FLAG_HIDDEN);
        snprintf(view.prev, sizeof(view.prev), "%s", text);
        return;
    }

    if (view.old_snapshot != nullptr) {
        lv_draw_buf_destroy(view.old_snapshot);
        view.old_snapshot = nullptr;
    }
    // 快照只取旧上半张，140x90，足够做逐行投影，也不占太多 PSRAM。
    view.old_snapshot = lv_snapshot_take(view.panel_top, LV_COLOR_FORMAT_RGB565);
    if (view.old_snapshot == nullptr) {
        ESP_LOGW(TAG, "Snapshot failed, skip perspective flap");
        lv_obj_add_flag(view.panel_top, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(view.panel_bottom, LV_OBJ_FLAG_HIDDEN);
        snprintf(view.prev, sizeof(view.prev), "%s", text);
        return;
    }

    // 实际的上半张藏起来，换成画布上的透视翻板；下半张先留在原位，
    // 等翻板越过 90° 盖下来时自然被遮住。
    lv_obj_add_flag(view.panel_top, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(view.flap_canvas, LV_OBJ_FLAG_HIDDEN);
    DrawFlap(view, 0);
    view.busy = true;

    lv_anim_init(&view.anim_top);
    lv_anim_set_var(&view.anim_top, view.flap_canvas);
    lv_anim_set_exec_cb(&view.anim_top, FoldTopExec);
    lv_anim_set_values(&view.anim_top, 0, 180);
    lv_anim_set_time(&view.anim_top, kFoldTopTime);
    lv_anim_set_path_cb(&view.anim_top, lv_anim_path_ease_in_out);
    lv_anim_set_user_data(&view.anim_top, &view);
    lv_anim_set_ready_cb(&view.anim_top, FoldDone);
    lv_anim_start(&view.anim_top);

    snprintf(view.prev, sizeof(view.prev), "%s", text);
}

lv_obj_t* FlipClock::CreateSeam(lv_obj_t* card, int y) {
    lv_obj_t* seam = lv_obj_create(card);
    lv_obj_set_pos(seam, 0, y - 1);
    lv_obj_set_size(seam, kCardW, 2);
    lv_obj_set_style_radius(seam, 0, 0);
    lv_obj_set_style_border_width(seam, 0, 0);
    lv_obj_set_style_pad_all(seam, 0, 0);
    lv_obj_clear_flag(seam, LV_OBJ_FLAG_SCROLLABLE);
    return seam;
}

void FlipClock::BuildSecond(SecondView& view, lv_obj_t* parent, int x, int y) {
    lv_obj_t* tile = lv_obj_create(parent);
    view.tile = tile;
    lv_obj_set_pos(tile, x, y);
    lv_obj_set_size(tile, kSecondsW, kSecondsH);
    lv_obj_set_style_radius(tile, 5, 0);
    lv_obj_set_style_clip_corner(tile, true, 0);
    lv_obj_set_style_border_width(tile, 0, 0);
    lv_obj_set_style_pad_all(tile, 0, 0);
    lv_obj_clear_flag(tile, LV_OBJ_FLAG_SCROLLABLE);

    // 底层显示新数字，旧数字只在拍快照时露出来。
    view.base = lv_label_create(tile);
    lv_obj_set_style_text_font(view.base, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_align(view.base, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(view.base);
    lv_label_set_text(view.base, "0");

    view.old = lv_label_create(tile);
    lv_obj_set_style_text_font(view.old, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_align(view.old, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(view.old);
    lv_label_set_text(view.old, "0");
    lv_obj_add_flag(view.old, LV_OBJ_FLAG_HIDDEN);

    // 迷你翻板：24x28 的 ARGB 画布，透明区域不会挡住秒牌背景。
    view.flap_buf = static_cast<uint8_t*>(heap_caps_malloc(
        kSecondsW * kSecondsH * 4 + 1024, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (view.flap_buf != nullptr) {
        view.flap_canvas = lv_canvas_create(tile);
        lv_canvas_set_buffer(view.flap_canvas, view.flap_buf, kSecondsW, kSecondsH,
                             LV_COLOR_FORMAT_ARGB8888);
        lv_obj_set_pos(view.flap_canvas, 0, 0);
        lv_obj_set_size(view.flap_canvas, kSecondsW, kSecondsH);
        lv_obj_set_style_bg_opa(view.flap_canvas, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(view.flap_canvas, 0, 0);
        lv_obj_set_style_radius(view.flap_canvas, 0, 0);
        lv_obj_set_style_pad_all(view.flap_canvas, 0, 0);
        lv_obj_clear_flag(view.flap_canvas, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_user_data(view.flap_canvas, &view);
        lv_obj_move_foreground(view.flap_canvas);
        memset(view.flap_buf, 0, kSecondsW * kSecondsH * 4);
        lv_obj_add_flag(view.flap_canvas, LV_OBJ_FLAG_HIDDEN);
    } else {
        ESP_LOGE(TAG, "No PSRAM for second flap canvas");
    }
}

void FlipClock::DrawSecondFlap(SecondView& view, int32_t angle) {
    if (view.flap_canvas == nullptr || view.flap_buf == nullptr ||
        view.old_snapshot == nullptr) {
        return;
    }

    const int w = kSecondsW;
    const int h = kSecondsH;
    const int half = h / 2;
    const int src_w = view.old_snapshot->header.w;
    const int src_h = view.old_snapshot->header.h;
    const uint32_t src_stride = view.old_snapshot->header.stride;
    const uint16_t* src = reinterpret_cast<const uint16_t*>(view.old_snapshot->data);
    const int back_w = view.back_snapshot ? view.back_snapshot->header.w : 0;
    const int back_h = view.back_snapshot ? view.back_snapshot->header.h : 0;
    const uint32_t back_stride = view.back_snapshot ? view.back_snapshot->header.stride : 0;
    const uint16_t* back_src = view.back_snapshot
        ? reinterpret_cast<const uint16_t*>(view.back_snapshot->data) : nullptr;
    const uint32_t dst_stride = lv_draw_buf_width_to_stride(w, LV_COLOR_FORMAT_ARGB8888);
    lv_color32_t* dst = reinterpret_cast<lv_color32_t*>(view.flap_buf);

    memset(dst, 0, dst_stride * h);

    const float theta = static_cast<float>(angle) * 3.1415926f / 180.0f;
    const float sin_t = sinf(theta);
    const float cos_t = cosf(theta);
    const lv_color32_t back =
        lv_color_to_32(lv_obj_get_style_bg_color(view.tile, LV_PART_MAIN), LV_OPA_COVER);
    // 秒牌阴影恢复到主时钟的 1/4。迷你翻板是方形画布，tile 的圆角
    // 之外在 RGB565 快照里会带黑像素；这里不裁成透明，而是直接用
    // 当前帧的阴影色填满四个角，翻起来不会出现方形黑角。
    const float shade = 1.0f - (0.42f / 4.0f) * sin_t;
    // 圆角外不是用 tile 的白色，而是用秒牌所在卡片的底色（灰色背板），
    // 再跟着翻板阴影一起压暗；这样方角会融进背板，看起来仍是圆角。
    lv_obj_t* backdrop_obj = lv_obj_get_parent(view.tile);
    lv_color_t backdrop_color = backdrop_obj != nullptr
        ? lv_obj_get_style_bg_color(backdrop_obj, LV_PART_MAIN)
        : lv_obj_get_style_bg_color(view.tile, LV_PART_MAIN);
    lv_color32_t corner = lv_color_to_32(backdrop_color, LV_OPA_COVER);
    corner.blue = static_cast<uint8_t>(corner.blue * shade);
    corner.green = static_cast<uint8_t>(corner.green * shade);
    corner.red = static_cast<uint8_t>(corner.red * shade);
    corner.alpha = LV_OPA_COVER;

    for (int sy = 0; sy < src_h; sy++) {
        int dy = static_cast<int>(half + (sy - half) * cos_t + 0.5f);
        if (dy < 0) dy = 0;
        if (dy >= h) dy = h - 1;

        const float t = static_cast<float>(half - sy) / static_cast<float>(half);
        const float width_scale = 1.0f + 0.12f * sin_t * t;

        lv_color32_t* row = dst + dy * static_cast<int>(dst_stride / 4);
        for (int dx = 0; dx < w; dx++) {
            // 与 tile 的 radius=5 对齐：圆角之外的像素用阴影色填满，
            // 而不是让快照里的黑色透出来。
            const float px = static_cast<float>(dx) + 0.5f;
            const float py = static_cast<float>(dy) + 0.5f;
            // 比 tile 的 radius=5 多留 1px，盖住快照边缘的抗锯齿黑边。
            const float rad = 6.0f;
            const float cx = px < rad ? rad : (px > static_cast<float>(w) - rad ? static_cast<float>(w) - rad : px);
            const float cy = py < rad ? rad : (py > static_cast<float>(h) - rad ? static_cast<float>(h) - rad : py);
            if ((px - cx) * (px - cx) + (py - cy) * (py - cy) > rad * rad) {
                row[dx] = corner;
                continue;
            }

            const uint16_t* sample_src = src;
            int sample_w = src_w;
            int sample_h = src_h;
            uint32_t sample_stride = src_stride;
            int sample_y = sy;
            if (angle > 90) {
                if (back_src != nullptr) {
                    sample_src = back_src;
                    sample_w = back_w;
                    sample_h = back_h;
                    sample_stride = back_stride;
                    sample_y = back_h - 1 - sy;
                } else {
                    sample_src = nullptr;
                }
            }

            lv_color32_t c;
            if (sample_src != nullptr) {
                int sx = static_cast<int>(half + (dx - half) / width_scale + 0.5f);
                if (sx < 0 || sx >= sample_w || sample_y < 0 || sample_y >= sample_h) {
                    continue;
                }
                uint16_t pixel = sample_src[sample_y * static_cast<int>(sample_stride / 2) + sx];
                uint8_t r = static_cast<uint8_t>(((pixel >> 11) & 0x1f) * 255 / 31);
                uint8_t g = static_cast<uint8_t>(((pixel >> 5) & 0x3f) * 255 / 63);
                uint8_t b = static_cast<uint8_t>((pixel & 0x1f) * 255 / 31);
                c.blue = static_cast<uint8_t>(b * shade);
                c.green = static_cast<uint8_t>(g * shade);
                c.red = static_cast<uint8_t>(r * shade);
            } else {
                c = back;
                c.blue = static_cast<uint8_t>(c.blue * shade);
                c.green = static_cast<uint8_t>(c.green * shade);
                c.red = static_cast<uint8_t>(c.red * shade);
            }
            c.alpha = LV_OPA_COVER;
            row[dx] = c;
        }
    }

    lv_obj_invalidate(view.flap_canvas);
}

void FlipClock::FoldSecondExec(void* obj, int32_t value) {
    lv_obj_t* canvas = static_cast<lv_obj_t*>(obj);
    SecondView* view = static_cast<SecondView*>(lv_obj_get_user_data(canvas));
    if (view == nullptr) {
        return;
    }
    DrawSecondFlap(*view, value);
}

void FlipClock::FoldSecondDone(lv_anim_t* anim) {
    SecondView* view = static_cast<SecondView*>(lv_anim_get_user_data(anim));
    if (view == nullptr) {
        return;
    }

    if (view->old_snapshot != nullptr) {
        lv_draw_buf_destroy(view->old_snapshot);
        view->old_snapshot = nullptr;
    }
    if (view->back_snapshot != nullptr) {
        lv_draw_buf_destroy(view->back_snapshot);
        view->back_snapshot = nullptr;
    }
    if (view->flap_canvas != nullptr) {
        lv_obj_add_flag(view->flap_canvas, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_clear_flag(view->base, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(view->old, LV_OBJ_FLAG_HIDDEN);
    view->busy = false;
}

void FlipClock::ResetSecond(SecondView& view) {
    if (view.flap_canvas != nullptr) {
        lv_anim_del(view.flap_canvas, FoldSecondExec);
        lv_obj_add_flag(view.flap_canvas, LV_OBJ_FLAG_HIDDEN);
    }
    if (view.old_snapshot != nullptr) {
        lv_draw_buf_destroy(view.old_snapshot);
        view.old_snapshot = nullptr;
    }
    if (view.back_snapshot != nullptr) {
        lv_draw_buf_destroy(view.back_snapshot);
        view.back_snapshot = nullptr;
    }
    lv_obj_clear_flag(view.base, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(view.old, LV_OBJ_FLAG_HIDDEN);
    view.busy = false;
}

void FlipClock::UpdateSecond(SecondView& view, int digit, bool animate) {
    if (view.tile == nullptr || view.base == nullptr) {
        return;
    }

    char text[2];
    snprintf(text, sizeof(text), "%d", digit);
    if (strncmp(view.prev, text, 1) == 0) {
        return;
    }

    if (view.busy) {
        ResetSecond(view);
        animate = false;
    }

    if (!animate || view.flap_canvas == nullptr) {
        lv_label_set_text(view.base, text);
        lv_obj_add_flag(view.old, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(view.base, LV_OBJ_FLAG_HIDDEN);
        snprintf(view.prev, sizeof(view.prev), "%s", text);
        return;
    }

    // 先拍旧数字整块，再拍新数字整块。旧快照作为翻板正面，
    // 新快照在 90° 后作为背面，翻板就不会出现“空白再写字”。
    lv_label_set_text(view.old, view.prev);
    lv_obj_clear_flag(view.old, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(view.base, LV_OBJ_FLAG_HIDDEN);
    view.old_snapshot = lv_snapshot_take(view.tile, LV_COLOR_FORMAT_RGB565);

    lv_obj_add_flag(view.old, LV_OBJ_FLAG_HIDDEN);
    // 关键：背面快照必须拍“新数字”。之前这里忘了先把 base 改成 text，
    // 结果背面一直是 prev，动画结束后露出的还是旧数字（比如一直卡在 29）。
    lv_label_set_text(view.base, text);
    lv_obj_clear_flag(view.base, LV_OBJ_FLAG_HIDDEN);
    view.back_snapshot = lv_snapshot_take(view.tile, LV_COLOR_FORMAT_RGB565);

    if (view.old_snapshot == nullptr || view.back_snapshot == nullptr) {
        if (view.old_snapshot != nullptr) {
            lv_draw_buf_destroy(view.old_snapshot);
            view.old_snapshot = nullptr;
        }
        if (view.back_snapshot != nullptr) {
            lv_draw_buf_destroy(view.back_snapshot);
            view.back_snapshot = nullptr;
        }
        lv_obj_add_flag(view.old, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(view.base, LV_OBJ_FLAG_HIDDEN);
        snprintf(view.prev, sizeof(view.prev), "%s", text);
        return;
    }

    lv_obj_move_foreground(view.flap_canvas);
    lv_obj_clear_flag(view.flap_canvas, LV_OBJ_FLAG_HIDDEN);
    DrawSecondFlap(view, 0);
    view.busy = true;

    lv_anim_init(&view.anim);
    lv_anim_set_var(&view.anim, view.flap_canvas);
    lv_anim_set_exec_cb(&view.anim, FoldSecondExec);
    lv_anim_set_values(&view.anim, 0, 180);
    lv_anim_set_time(&view.anim, 260);
    lv_anim_set_path_cb(&view.anim, lv_anim_path_ease_in_out);
    lv_anim_set_user_data(&view.anim, &view);
    lv_anim_set_ready_cb(&view.anim, FoldSecondDone);
    lv_anim_start(&view.anim);

    snprintf(view.prev, sizeof(view.prev), "%s", text);
}

lv_obj_t* FlipClock::Create() {
    if (screen_) return screen_;

    screen_ = lv_obj_create(nullptr);
    lv_obj_set_style_pad_all(screen_, 0, 0);
    lv_obj_clear_flag(screen_, LV_OBJ_FLAG_SCROLLABLE);

    // 日期在左上角，星期放在右侧卡片右上角，贴近参考图。
    date_label_ = lv_label_create(screen_);
    lv_obj_set_style_text_font(date_label_, &lv_font_montserrat_14, 0);
    lv_obj_set_pos(date_label_, 12, 5);
    lv_label_set_text(date_label_, "2026-12-04");

    lv_obj_t* hour_card = CreateCard(screen_, kCardX, kCardY, kCardW, kCardH);
    lv_obj_t* minute_card = CreateCard(screen_, kCardX + kCardW + kCardGap, kCardY, kCardW, kCardH);

    BuildCard(hour_view_, hour_card);
    BuildCard(minute_view_, minute_card);

    weekday_label_ = lv_label_create(minute_card);
    lv_obj_set_style_text_font(weekday_label_, &lv_font_montserrat_14, 0);
    lv_obj_align(weekday_label_, LV_ALIGN_TOP_RIGHT, -10, 8);
    lv_label_set_text(weekday_label_, "周五");

    // 秒数放在右侧卡片右下角，两个小翻牌各自带迷你翻页动画。
    BuildSecond(sec_tens_view_, minute_card, kCardW - kSecondsW * 2 - 10,
                kCardH - kSecondsH - 10);
    BuildSecond(sec_ones_view_, minute_card, kCardW - kSecondsW - 10,
                kCardH - kSecondsH - 10);

    // 中间的翻页折线最后创建，压在数字上方。
    hour_seam_ = CreateSeam(hour_card, kSeamY);
    minute_seam_ = CreateSeam(minute_card, kSeamY);

    // 初始化 SNTP 时间同步
    esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
    // 国内网络优先走阿里云，公共池只做兜底，避免国际出口慢导致开机长时间显示占位符。
    esp_sntp_setservername(0, "ntp.aliyun.com");
    esp_sntp_setservername(1, "pool.ntp.org");
    sntp_init();

    // 设置时区为北京时间
    setenv("TZ", "CST-8", 1);
    tzset();

    ApplyTheme();
    UpdateTime();
    ESP_LOGI(TAG, "Flip clock page created (two-card layout with fold animation)");
    return screen_;
}

void FlipClock::ApplyTheme() {
    auto* display = Board::GetInstance().GetDisplay();
    Theme* theme = display ? display->GetTheme() : nullptr;

    bool light = theme != nullptr && theme->name() == "light";
    if (theme_initialized_ && light == light_theme_) {
        return;
    }

    light_theme_ = light;
    theme_initialized_ = true;

    const lv_color_t screen_bg = light ? lv_color_hex(0xF4F4F4) : lv_color_hex(0x0B0B0B);
    // 直接使用原来上下两端的中间色，不再画渐变。
    // 0x2E/0x26 的中间是 0x2A，0xEE/0xE5 的中间约为 0xEA。
    const lv_color_t card_bg = light ? lv_color_hex(0xEAEAEA) : lv_color_hex(0x2A2A2A);
    const lv_color_t seam = light ? lv_color_hex(0xFAFAFA) : lv_color_hex(0x080808);
    const lv_color_t primary = light ? lv_color_hex(0x111111) : lv_color_hex(0xF7F7F7);
    const lv_color_t muted = light ? lv_color_hex(0x777777) : lv_color_hex(0x8C8C8C);
    const lv_color_t tile_bg = light ? lv_color_hex(0xFFFFFF) : lv_color_hex(0x343434);
    const lv_color_t tile_text = light ? lv_color_hex(0x111111) : lv_color_hex(0xF0F0F0);

    lv_obj_set_style_bg_color(screen_, screen_bg, 0);
    lv_obj_set_style_bg_opa(screen_, LV_OPA_COVER, 0);

    for (auto* card : {hour_view_.card, minute_view_.card}) {
        lv_obj_set_style_bg_color(card, card_bg, 0);
        lv_obj_set_style_bg_grad_dir(card, LV_GRAD_DIR_NONE, 0);
    }

    for (auto* seam_obj : {hour_seam_, minute_seam_}) {
        lv_obj_set_style_bg_color(seam_obj, seam, 0);
        lv_obj_set_style_bg_opa(seam_obj, LV_OPA_COVER, 0);
    }

    for (auto* view : {&hour_view_, &minute_view_}) {
        for (auto* label : {view->base_top, view->base_bottom, view->old_top, view->old_bottom}) {
            lv_obj_set_style_text_color(label, primary, 0);
        }
        // 盖板、卡片、翻板背面统一用同一个中间色，避免折起来出现色块。
        lv_obj_set_style_bg_color(view->panel_top, card_bg, 0);
        lv_obj_set_style_bg_opa(view->panel_top, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(view->panel_bottom, card_bg, 0);
        lv_obj_set_style_bg_opa(view->panel_bottom, LV_OPA_COVER, 0);
    }

    lv_obj_set_style_text_color(date_label_, muted, 0);
    lv_obj_set_style_text_color(weekday_label_, primary, 0);

    // 主题里的中文字体用来显示“周五”；没有时退回 Montserrat。
    const lv_font_t* cjk_font = nullptr;
    if (theme != nullptr) {
        auto font = theme->GetTextFont();
        if (font != nullptr) cjk_font = font->font();
    }
    lv_obj_set_style_text_font(weekday_label_, cjk_font ? cjk_font : &lv_font_montserrat_14, 0);

    for (auto* view : {&sec_tens_view_, &sec_ones_view_}) {
        if (view->tile == nullptr) {
            continue;
        }
        lv_obj_set_style_bg_color(view->tile, tile_bg, 0);
        lv_obj_set_style_bg_opa(view->tile, LV_OPA_COVER, 0);
        lv_obj_set_style_text_color(view->base, tile_text, 0);
        lv_obj_set_style_text_color(view->old, tile_text, 0);
    }
}

void FlipClock::Start() {
    if (!timer_) {
        // 250ms 轮询而不是死等 1 秒：秒牌翻页能贴着真实秒边界启动，
        // 不会因为定时器相位差晚半秒才动。数值没变时不会重复渲染。
        timer_ = lv_timer_create(TimerCallback, 250, this);
        ESP_LOGI(TAG, "Flip clock timer started");
    }

    // 白天/黑夜自动换主题：每 30 秒查一次，只在跨过 07:00 / 19:00 时真正切换。
    if (!theme_timer_) {
        esp_timer_create_args_t args = {};
        args.callback = ThemeTimerCallback;
        args.arg = this;
        args.name = "clock_theme";
        if (esp_timer_create(&args, &theme_timer_) == ESP_OK) {
            esp_timer_start_periodic(theme_timer_, 30 * 1000 * 1000ULL);
            ESP_LOGI(TAG, "Auto theme timer started");
        }
    }

    // 从别的页面切回来时，时间可能已经跨过 07:00 / 19:00，
    // 先用当前时间校正一次主题，别等 30 秒后的第一次定时器。
    UpdateAutoTheme();

    // 时钟页期间让背板蓝色小灯做 1 秒亮 / 1 秒灭的慢闪。
    auto* led = Board::GetInstance().GetLed();
    if (led != nullptr) {
        led->SetClockBlink(true);
    }
}

void FlipClock::ThemeTimerCallback(void* arg) {
    auto* self = static_cast<FlipClock*>(arg);
    self->UpdateAutoTheme();
}

void FlipClock::UpdateAutoTheme() {
    time_t now;
    struct tm timeinfo;
    time(&now);
    localtime_r(&now, &timeinfo);
    if (timeinfo.tm_year < 100) {
        return;  // 时间还没同步，先别按 1970 年判白天黑夜
    }

    // 07:00-18:59 用浅色，其余时间用深色。
    bool want_light = timeinfo.tm_hour >= 7 && timeinfo.tm_hour < 19;
    const char* want = want_light ? "light" : "dark";

    auto* display = Board::GetInstance().GetDisplay();
    if (display == nullptr) {
        return;
    }
    Theme* current = display->GetTheme();
    if (current != nullptr && current->name() == want) {
        return;
    }

    Theme* theme = LvglThemeManager::GetInstance().GetTheme(want);
    if (theme == nullptr) {
        ESP_LOGW(TAG, "Theme %s not found", want);
        return;
    }
    display->SetTheme(theme);
    ESP_LOGI(TAG, "Auto theme switched to %s (%02d:%02d)", want, timeinfo.tm_hour, timeinfo.tm_min);
}

void FlipClock::Stop() {
    auto* led = Board::GetInstance().GetLed();
    if (led != nullptr) {
        led->SetClockBlink(false);
    }

    if (timer_) {
        lv_timer_del(timer_);
        timer_ = nullptr;
    }

    if (theme_timer_) {
        esp_timer_stop(theme_timer_);
        esp_timer_delete(theme_timer_);
        theme_timer_ = nullptr;
    }

    ResetCardAnimation(hour_view_);
    ResetCardAnimation(minute_view_);
    ResetSecond(sec_tens_view_);
    ResetSecond(sec_ones_view_);
    clock_started_ = false;
    ESP_LOGI(TAG, "Flip clock timer stopped");
}

void FlipClock::TimerCallback(lv_timer_t* timer) {
    auto* self = static_cast<FlipClock*>(lv_timer_get_user_data(timer));
    self->UpdateTime();
}

void FlipClock::UpdateTime() {
    time_t now;
    struct tm timeinfo;
    time(&now);
    localtime_r(&now, &timeinfo);

    // 时间还没同步时显示占位符，不要显示 1970 年。
    if (timeinfo.tm_year < 100) {
        UpdateCard(hour_view_, "--", false);
        UpdateCard(minute_view_, "--", false);
        lv_label_set_text(date_label_, "---- -- --");
        lv_label_set_text(weekday_label_, "");
        UpdateSecond(sec_tens_view_, 0, false);
        UpdateSecond(sec_ones_view_, 0, false);
        return;
    }

    ApplyTheme();

    char hour_buf[4];
    char minute_buf[4];
    snprintf(hour_buf, sizeof(hour_buf), "%02d", timeinfo.tm_hour);
    snprintf(minute_buf, sizeof(minute_buf), "%02d", timeinfo.tm_min);

    // 第一帧直接写值，之后分钟（或小时）变化才翻页。
    const bool animate_seconds_tick = clock_started_;
    UpdateCard(hour_view_, hour_buf, clock_started_);
    UpdateCard(minute_view_, minute_buf, clock_started_);
    clock_started_ = true;

    const char* wdays[] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
    char date_buf[32];
    snprintf(date_buf, sizeof(date_buf), "%04d-%02d-%02d",
             timeinfo.tm_year + 1900, timeinfo.tm_mon + 1, timeinfo.tm_mday);
    lv_label_set_text(date_label_, date_buf);
    lv_label_set_text(weekday_label_, wdays[timeinfo.tm_wday]);

    UpdateSecond(sec_tens_view_, timeinfo.tm_sec / 10, animate_seconds_tick);
    UpdateSecond(sec_ones_view_, timeinfo.tm_sec % 10, animate_seconds_tick);
}
