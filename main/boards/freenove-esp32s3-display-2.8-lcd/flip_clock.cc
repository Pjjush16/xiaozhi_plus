#include "flip_clock.h"
#include "page_manager.h"
#include "board.h"
#include "display.h"
#include "lvgl_font.h"
#include "lvgl_theme.h"

#include <esp_log.h>
#include <esp_sntp.h>
#include <esp_timer.h>
#include <time.h>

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
constexpr uint32_t kFoldTopTime = 460;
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

    lv_obj_add_flag(view.panel_top, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(view.panel_bottom, LV_OBJ_FLAG_HIDDEN);
}

void FlipClock::FoldTopExec(void* obj, int32_t value) {
    // value: 256=0°，0=90°（贴到折线），-256=180°（盖住下半张）。
    // 0°→90° 时旧数字跟着压扁；90°→180° 看到的是翻板背面，
    // 旧数字淡出，只留下卡面颜色和阴影。
    lv_obj_t* panel = static_cast<lv_obj_t*>(obj);
    lv_obj_set_style_transform_scale_y(panel, value, 0);

    int32_t angle = 256 - value;  // 0..512
    if (angle < 0) angle = 0;

    lv_obj_t* shade = static_cast<lv_obj_t*>(lv_obj_get_user_data(panel));
    if (shade != nullptr) {
        lv_opa_t opa = static_cast<lv_opa_t>((angle * 120) / 512);
        lv_obj_set_style_bg_opa(shade, opa, 0);
    }

    lv_obj_t* label = lv_obj_get_child(panel, 0);
    if (label != nullptr) {
        lv_obj_set_style_text_opa(label, value < 0 ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
    }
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
    CardView* view = static_cast<CardView*>(lv_anim_get_user_data(anim));
    if (view == nullptr || anim != &view->anim_top) {
        return;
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
    if (view.busy) {
        lv_anim_del(view.panel_top, FoldTopExec);
        lv_anim_del(view.panel_bottom, FoldBottomExec);
        view.busy = false;
    }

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

    // 两半都从完整高度开始，分别绕下边、上边压向折线。
    lv_obj_set_style_transform_scale_y(view.panel_top, 256, 0);
    lv_obj_set_style_transform_scale_y(view.panel_bottom, 256, 0);
    lv_obj_set_style_text_opa(view.old_top, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(view.shade_top, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(view.shade_bottom, LV_OPA_TRANSP, 0);
    lv_obj_align(view.old_top, LV_ALIGN_CENTER, 0, kSeamY / 2);
    lv_obj_align(view.old_bottom, LV_ALIGN_CENTER, 0, -kSeamY / 2);
    lv_obj_clear_flag(view.panel_top, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(view.panel_bottom, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(view.shade_top, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(view.shade_bottom, LV_OBJ_FLAG_HIDDEN);
    view.busy = true;

    lv_anim_init(&view.anim_top);
    lv_anim_set_var(&view.anim_top, view.panel_top);
    lv_anim_set_exec_cb(&view.anim_top, FoldTopExec);
    lv_anim_set_values(&view.anim_top, 256, -256);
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

lv_obj_t* FlipClock::CreateSecondsTile(lv_obj_t* parent, int x, int y) {
    lv_obj_t* tile = lv_obj_create(parent);
    lv_obj_set_pos(tile, x, y);
    lv_obj_set_size(tile, kSecondsW, kSecondsH);
    lv_obj_set_style_radius(tile, 5, 0);
    lv_obj_set_style_border_width(tile, 0, 0);
    lv_obj_set_style_pad_all(tile, 0, 0);
    lv_obj_clear_flag(tile, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* label = lv_label_create(tile);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(label);
    lv_label_set_text(label, "0");
    return label;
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

    // 秒数放在右侧卡片右下角，和参考图一样做两个小翻牌。
    sec_tens_label_ = CreateSecondsTile(minute_card, kCardW - kSecondsW * 2 - 10,
                                       kCardH - kSecondsH - 10);
    sec_ones_label_ = CreateSecondsTile(minute_card, kCardW - kSecondsW - 10,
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
    const lv_color_t card_top = light ? lv_color_hex(0xEEEEEE) : lv_color_hex(0x2E2E2E);
    const lv_color_t card_bottom = light ? lv_color_hex(0xE5E5E5) : lv_color_hex(0x262626);
    const lv_color_t seam = light ? lv_color_hex(0xFAFAFA) : lv_color_hex(0x080808);
    const lv_color_t primary = light ? lv_color_hex(0x111111) : lv_color_hex(0xF7F7F7);
    const lv_color_t muted = light ? lv_color_hex(0x777777) : lv_color_hex(0x8C8C8C);
    const lv_color_t tile_bg = light ? lv_color_hex(0xFFFFFF) : lv_color_hex(0x343434);
    const lv_color_t tile_text = light ? lv_color_hex(0x111111) : lv_color_hex(0xF0F0F0);

    lv_obj_set_style_bg_color(screen_, screen_bg, 0);
    lv_obj_set_style_bg_opa(screen_, LV_OPA_COVER, 0);

    for (auto* card : {hour_view_.card, minute_view_.card}) {
        lv_obj_set_style_bg_color(card, card_top, 0);
        lv_obj_set_style_bg_grad_color(card, card_bottom, 0);
        lv_obj_set_style_bg_grad_dir(card, LV_GRAD_DIR_VER, 0);
    }

    for (auto* seam_obj : {hour_seam_, minute_seam_}) {
        lv_obj_set_style_bg_color(seam_obj, seam, 0);
        lv_obj_set_style_bg_opa(seam_obj, LV_OPA_COVER, 0);
    }

    for (auto* view : {&hour_view_, &minute_view_}) {
        for (auto* label : {view->base_top, view->base_bottom, view->old_top, view->old_bottom}) {
            lv_obj_set_style_text_color(label, primary, 0);
        }
        // 盖板底色和卡片上下两段渐变对齐，折起来才看不出色块。
        lv_obj_set_style_bg_color(view->panel_top, card_top, 0);
        lv_obj_set_style_bg_opa(view->panel_top, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(view->panel_bottom, card_bottom, 0);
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

    for (auto* label : {sec_tens_label_, sec_ones_label_}) {
        lv_obj_t* tile = lv_obj_get_parent(label);
        lv_obj_set_style_bg_color(tile, tile_bg, 0);
        lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
        lv_obj_set_style_text_color(label, tile_text, 0);
    }
}

void FlipClock::Start() {
    if (!timer_) {
        timer_ = lv_timer_create(TimerCallback, 1000, this);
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
        lv_label_set_text(sec_tens_label_, "0");
        lv_label_set_text(sec_ones_label_, "0");
        return;
    }

    ApplyTheme();

    char hour_buf[4];
    char minute_buf[4];
    snprintf(hour_buf, sizeof(hour_buf), "%02d", timeinfo.tm_hour);
    snprintf(minute_buf, sizeof(minute_buf), "%02d", timeinfo.tm_min);

    // 第一帧直接写值，之后分钟（或小时）变化才翻页。
    UpdateCard(hour_view_, hour_buf, clock_started_);
    UpdateCard(minute_view_, minute_buf, clock_started_);
    clock_started_ = true;

    const char* wdays[] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
    char date_buf[32];
    snprintf(date_buf, sizeof(date_buf), "%04d-%02d-%02d",
             timeinfo.tm_year + 1900, timeinfo.tm_mon + 1, timeinfo.tm_mday);
    lv_label_set_text(date_label_, date_buf);
    lv_label_set_text(weekday_label_, wdays[timeinfo.tm_wday]);

    char sec_tens_buf[16];
    char sec_ones_buf[16];
    snprintf(sec_tens_buf, sizeof(sec_tens_buf), "%d", timeinfo.tm_sec / 10);
    snprintf(sec_ones_buf, sizeof(sec_ones_buf), "%d", timeinfo.tm_sec % 10);
    lv_label_set_text(sec_tens_label_, sec_tens_buf);
    lv_label_set_text(sec_ones_label_, sec_ones_buf);
}
