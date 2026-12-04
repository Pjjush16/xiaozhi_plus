#include "flip_clock.h"
#include "board.h"
#include "display.h"
#include "lvgl_theme.h"

#include <esp_log.h>
#include <esp_sntp.h>
#include <time.h>

#define TAG "FlipClock"

LV_FONT_DECLARE(lv_font_montserrat_48);

namespace {
constexpr int kSideMargin = 16;
constexpr int kCardGap = 10;
constexpr int kTopMargin = 24;
constexpr int kDockReserve = 50;   // 底部留给 Dock 的高度
constexpr int kSecW = 22;
constexpr int kSecH = 26;
constexpr int kSecGap = 6;
constexpr int kFoldMs = 240;
constexpr int kUnfoldDelayMs = 110;

struct Palette {
    lv_color_t bg;
    lv_color_t card_top;
    lv_color_t card_bottom;
    lv_color_t seam;
    lv_color_t primary;
    lv_color_t muted;
    lv_color_t tile_bg;
    lv_color_t tile_text;
};

Palette BuildPalette(bool light) {
    if (light) {
        return {lv_color_hex(0xF2F2F2), lv_color_hex(0xEFEFEF), lv_color_hex(0xDDDDDD),
                lv_color_hex(0xFBFBFB), lv_color_hex(0x111111), lv_color_hex(0x8A8A8A),
                lv_color_hex(0xFFFFFF), lv_color_hex(0x111111)};
    }
    return {lv_color_hex(0x000000), lv_color_hex(0x333333), lv_color_hex(0x1F1F1F),
            lv_color_hex(0x080808), lv_color_hex(0xFAFAFA), lv_color_hex(0x8C8C8C),
            lv_color_hex(0x3A3A3A), lv_color_hex(0xF0F0F0)};
}
}  // namespace

lv_obj_t* FlipClock::MakeClip(lv_obj_t* parent, int x, int y, int w, int h) {
    lv_obj_t* box = lv_obj_create(parent);
    lv_obj_remove_style_all(box);
    lv_obj_set_pos(box, x, y);
    lv_obj_set_size(box, w, h);
    lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(box, 0, 0);
    lv_obj_set_style_pad_all(box, 0, 0);
    lv_obj_set_style_radius(box, 0, 0);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
    return box;
}

lv_obj_t* FlipClock::MakeDigit(lv_obj_t* parent, int w, int y, const lv_font_t* font) {
    lv_obj_t* label = lv_label_create(parent);
    lv_obj_set_style_bg_opa(label, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(label, 0, 0);
    lv_obj_set_style_pad_all(label, 0, 0);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_width(label, w);
    lv_obj_set_pos(label, 0, y);
    lv_label_set_text(label, "00");
    return label;
}

void FlipClock::BuildCard(Card& card, int x, int y, int w, int h, FlapAnim& fold_anim,
                          FlapAnim& unfold_anim) {
    card.root = lv_obj_create(screen_);
    lv_obj_set_pos(card.root, x, y);
    lv_obj_set_size(card.root, w, h);
    lv_obj_set_style_radius(card.root, 14, 0);
    lv_obj_set_style_border_width(card.root, 0, 0);
    lv_obj_set_style_pad_all(card.root, 0, 0);
    lv_obj_clear_flag(card.root, LV_OBJ_FLAG_SCROLLABLE);

    const int half = h / 2;
    const int glyph_y = (h - line_h_) / 2;

    // 底层：新的上半 + 旧的下半，折叠和展开的布盖在它们上面。
    card.top_new.box = MakeClip(card.root, 0, 0, w, half);
    card.top_new.label = MakeDigit(card.top_new.box, w, glyph_y, &lv_font_montserrat_48);
    card.bottom_old.box = MakeClip(card.root, 0, half, w, half);
    card.bottom_old.label = MakeDigit(card.bottom_old.box, w, glyph_y - half,
                                      &lv_font_montserrat_48);

    // 展开块：新下半，从缝里往下长出来。
    card.unfold.box = MakeClip(card.root, 0, half, w, 0);
    card.unfold.label = MakeDigit(card.unfold.box, w, glyph_y - half, &lv_font_montserrat_48);
    card.unfold.base_y = half;
    card.unfold.base_h = half;

    // 折叠块：旧上半，压在最上面往下掉。
    card.fold.box = MakeClip(card.root, 0, 0, w, half);
    card.fold.label = MakeDigit(card.fold.box, w, glyph_y, &lv_font_montserrat_48);
    card.fold.base_y = 0;
    card.fold.base_h = half;

    // 中间的翻页缝，压在数字上面。
    card.seam = lv_obj_create(card.root);
    lv_obj_remove_style_all(card.seam);
    lv_obj_set_pos(card.seam, 0, half - 1);
    lv_obj_set_size(card.seam, w, 2);
    lv_obj_set_style_bg_opa(card.seam, LV_OPA_COVER, 0);
    lv_obj_clear_flag(card.seam, LV_OBJ_FLAG_SCROLLABLE);

    fold_anim.box = card.fold.box;
    fold_anim.owner = &card;
    unfold_anim.box = card.unfold.box;
    unfold_anim.owner = &card;
}

lv_obj_t* FlipClock::CreateSecondsTile(lv_obj_t* parent, int x, int y) {
    lv_obj_t* tile = lv_obj_create(parent);
    lv_obj_remove_style_all(tile);
    lv_obj_set_pos(tile, x, y);
    lv_obj_set_size(tile, kSecW, kSecH);
    lv_obj_set_style_radius(tile, 5, 0);
    lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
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

    const int sw = lv_display_get_horizontal_resolution(nullptr);
    const int sh = lv_display_get_vertical_resolution(nullptr);
    card_w_ = (sw - 2 * kSideMargin - kCardGap) / 2;
    card_h_ = sh - kTopMargin - kDockReserve;
    line_h_ = lv_font_get_line_height(&lv_font_montserrat_48) + 8;

    screen_ = lv_obj_create(nullptr);
    lv_obj_set_style_pad_all(screen_, 0, 0);
    lv_obj_clear_flag(screen_, LV_OBJ_FLAG_SCROLLABLE);

    date_label_ = lv_label_create(screen_);
    lv_obj_set_style_text_font(date_label_, &lv_font_montserrat_14, 0);
    lv_obj_set_pos(date_label_, 12, 6);
    lv_label_set_text(date_label_, "---- -- --");

    const int total_w = card_w_ * 2 + kCardGap;
    const int x0 = (sw - total_w) / 2;   // 按真实分辨率算，保证左右留白一样

    BuildCard(hour_, x0, kTopMargin, card_w_, card_h_, fold_anim_hour_, unfold_anim_hour_);
    BuildCard(minute_, x0 + card_w_ + kCardGap, kTopMargin, card_w_, card_h_,
              fold_anim_minute_, unfold_anim_minute_);

    // 星期贴在右卡片右上角。
    weekday_label_ = lv_label_create(minute_.root);
    lv_obj_set_style_text_font(weekday_label_, &lv_font_montserrat_14, 0);
    lv_obj_align(weekday_label_, LV_ALIGN_TOP_RIGHT, -10, 8);
    lv_label_set_text(weekday_label_, "");

    // 右下角两个小翻牌秒数。
    sec_ones_label_ = CreateSecondsTile(minute_.root, card_w_ - kSecW - 10, card_h_ - kSecH - 10);
    sec_ones_tile_ = lv_obj_get_parent(sec_ones_label_);
    sec_tens_label_ = CreateSecondsTile(minute_.root, card_w_ - kSecW * 2 - kSecGap - 10,
                                        card_h_ - kSecH - 10);
    sec_tens_tile_ = lv_obj_get_parent(sec_tens_label_);

    // SNTP
    esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "pool.ntp.org");
    esp_sntp_setservername(1, "ntp.aliyun.com");
    sntp_init();

    setenv("TZ", "CST-8", 1);
    tzset();

    ApplyTheme();
    UpdateTime();
    ESP_LOGI(TAG, "Flip clock page created: screen=%dx%d card=%dx%d x0=%d", sw, sh, card_w_,
             card_h_, x0);
    return screen_;
}

void FlipClock::ApplyTheme() {
    auto* display = Board::GetInstance().GetDisplay();
    Theme* theme = display ? display->GetTheme() : nullptr;

    const bool light = theme != nullptr && theme->name() == "light";
    if (theme_initialized_ && light == light_theme_) {
        return;
    }
    light_theme_ = light;
    theme_initialized_ = true;

    const Palette p = BuildPalette(light);

    lv_obj_set_style_bg_color(screen_, p.bg, 0);
    lv_obj_set_style_bg_opa(screen_, LV_OPA_COVER, 0);

    for (Card* card : {&hour_, &minute_}) {
        lv_obj_set_style_bg_color(card->root, p.card_top, 0);
        lv_obj_set_style_bg_grad_color(card->root, p.card_bottom, 0);
        lv_obj_set_style_bg_grad_dir(card->root, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(card->root, LV_OPA_COVER, 0);

        lv_obj_set_style_bg_color(card->seam, p.seam, 0);
        lv_obj_set_style_bg_opa(card->seam, LV_OPA_COVER, 0);

        for (lv_obj_t* label : {card->top_new.label, card->bottom_old.label, card->fold.label,
                                card->unfold.label}) {
            lv_obj_set_style_text_color(label, p.primary, 0);
        }
    }

    lv_obj_set_style_text_color(date_label_, p.muted, 0);
    lv_obj_set_style_text_color(weekday_label_, p.primary, 0);

    const lv_font_t* cjk_font = nullptr;
    if (theme != nullptr) {
        auto font = theme->GetTextFont();
        if (font != nullptr) cjk_font = font->font();
    }
    lv_obj_set_style_text_font(weekday_label_, cjk_font ? cjk_font : &lv_font_montserrat_14, 0);

    for (lv_obj_t* tile : {sec_tens_tile_, sec_ones_tile_}) {
        lv_obj_set_style_bg_color(tile, p.tile_bg, 0);
        lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
    }
    for (lv_obj_t* label : {sec_tens_label_, sec_ones_label_}) {
        lv_obj_set_style_text_color(label, p.tile_text, 0);
    }

    ESP_LOGI(TAG, "Flip clock theme applied: %s", light ? "light" : "dark");
}

void FlipClock::FlapExec(void* var, int32_t v) {
    auto* a = static_cast<FlapAnim*>(var);
    const int y = a->y0 + (a->y1 - a->y0) * v / 100;
    const int h = a->h0 + (a->h1 - a->h0) * v / 100;
    lv_obj_set_pos(a->box, 0, y);
    lv_obj_set_size(a->box, lv_obj_get_width(a->box), h);
}

void FlipClock::UnfoldDone(lv_anim_t* a) {
    auto* anim = static_cast<FlapAnim*>(a->user_data);
    if (anim == nullptr || anim->owner == nullptr) return;
    Card* card = anim->owner;
    FlipClock& self = GetInstance();

    // 收尾：下半定格成新数字，折叠块归零。
    lv_label_set_text(card->bottom_old.label, card->shown.c_str());
    lv_label_set_text(card->fold.label, card->shown.c_str());
    lv_obj_set_pos(card->fold.box, 0, self.card_h_ / 2);
    lv_obj_set_size(card->fold.box, self.card_w_, 0);
    lv_obj_set_pos(card->unfold.box, 0, self.card_h_ / 2);
    lv_obj_set_size(card->unfold.box, self.card_w_, 0);
    card->animating = false;
}

void FlipClock::Flip(Card& card, const std::string& value) {
    if (card.shown == value) return;

    if (card.shown.empty() || card.animating) {
        lv_label_set_text(card.top_new.label, value.c_str());
        lv_label_set_text(card.bottom_old.label, value.c_str());
        lv_label_set_text(card.unfold.label, value.c_str());
        lv_label_set_text(card.fold.label, value.c_str());
        lv_obj_set_pos(card.fold.box, 0, card_h_ / 2);
        lv_obj_set_size(card.fold.box, card_w_, 0);
        lv_obj_set_pos(card.unfold.box, 0, card_h_ / 2);
        lv_obj_set_size(card.unfold.box, card_w_, 0);
        card.shown = value;
        return;
    }

    card.animating = true;
    card.shown = value;

    // 折叠块保持旧数字，底下先换成新数字的上半；下半等展开块长出来再盖。
    lv_label_set_text(card.top_new.label, value.c_str());
    lv_label_set_text(card.unfold.label, value.c_str());
    lv_obj_set_pos(card.fold.box, 0, 0);
    lv_obj_set_size(card.fold.box, card_w_, card_h_ / 2);
    lv_obj_set_pos(card.unfold.box, 0, card_h_ / 2);
    lv_obj_set_size(card.unfold.box, card_w_, 0);

    FlapAnim* fold_anim = (&card == &hour_) ? &fold_anim_hour_ : &fold_anim_minute_;
    FlapAnim* unfold_anim = (&card == &hour_) ? &unfold_anim_hour_ : &unfold_anim_minute_;

    fold_anim->y0 = 0;
    fold_anim->y1 = card_h_ / 2;
    fold_anim->h0 = card_h_ / 2;
    fold_anim->h1 = 0;
    fold_anim->owner = &card;

    unfold_anim->y0 = card_h_ / 2;
    unfold_anim->y1 = card_h_ / 2;
    unfold_anim->h0 = 0;
    unfold_anim->h1 = card_h_ / 2;
    unfold_anim->owner = &card;

    lv_anim_t fold;
    lv_anim_init(&fold);
    lv_anim_set_var(&fold, fold_anim);
    lv_anim_set_values(&fold, 0, 100);
    lv_anim_set_duration(&fold, kFoldMs);
    lv_anim_set_path_cb(&fold, lv_anim_path_ease_in);
    lv_anim_set_exec_cb(&fold, FlapExec);
    lv_anim_start(&fold);

    lv_anim_t unfold;
    lv_anim_init(&unfold);
    lv_anim_set_var(&unfold, unfold_anim);
    lv_anim_set_values(&unfold, 0, 100);
    lv_anim_set_duration(&unfold, kFoldMs);
    lv_anim_set_delay(&unfold, kUnfoldDelayMs);
    lv_anim_set_path_cb(&unfold, lv_anim_path_ease_out);
    lv_anim_set_exec_cb(&unfold, FlapExec);
    lv_anim_set_completed_cb(&unfold, UnfoldDone);
    lv_anim_set_user_data(&unfold, unfold_anim);
    lv_anim_start(&unfold);
}

void FlipClock::Start() {
    if (!timer_) {
        timer_ = lv_timer_create(TimerCallback, 1000, this);
        ESP_LOGI(TAG, "Flip clock timer started");
    }
}

void FlipClock::Stop() {
    if (timer_) {
        lv_timer_del(timer_);
        timer_ = nullptr;
    }
}

void FlipClock::TimerCallback(lv_timer_t* timer) {
    auto* self = static_cast<FlipClock*>(lv_timer_get_user_data(timer));
    self->UpdateTime();
}

void FlipClock::UpdateTime() {
    // 每一拍都对一下主题：MCP 那边切黑/白主题后这里能马上跟上。
    ApplyTheme();

    time_t now;
    struct tm timeinfo;
    time(&now);
    localtime_r(&now, &timeinfo);

    if (timeinfo.tm_year < 100) {
        Flip(hour_, "--");
        Flip(minute_, "--");
        lv_label_set_text(date_label_, "---- -- --");
        lv_label_set_text(weekday_label_, "");
        lv_label_set_text(sec_tens_label_, "0");
        lv_label_set_text(sec_ones_label_, "0");
        return;
    }

    char hour_buf[16];
    char minute_buf[16];
    snprintf(hour_buf, sizeof(hour_buf), "%02d", timeinfo.tm_hour);
    snprintf(minute_buf, sizeof(minute_buf), "%02d", timeinfo.tm_min);
    Flip(hour_, hour_buf);
    Flip(minute_, minute_buf);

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
