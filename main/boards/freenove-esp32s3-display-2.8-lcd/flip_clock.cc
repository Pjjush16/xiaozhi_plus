#include "flip_clock.h"
#include "page_manager.h"
#include "board.h"
#include "display.h"
#include "lvgl_font.h"
#include "lvgl_theme.h"

#include <esp_log.h>
#include <esp_sntp.h>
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
}

lv_obj_t* FlipClock::CreateCard(lv_obj_t* parent, int x, int y, int w, int h) {
    lv_obj_t* card = lv_obj_create(parent);
    lv_obj_set_pos(card, x, y);
    lv_obj_set_size(card, w, h);
    lv_obj_set_style_radius(card, 14, 0);
    lv_obj_set_style_border_width(card, 0, 0);
    lv_obj_set_style_pad_all(card, 0, 0);
    lv_obj_set_style_shadow_width(card, 8, 0);
    lv_obj_set_style_shadow_color(card, lv_color_black(), 0);
    lv_obj_set_style_shadow_opa(card, LV_OPA_20, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    return card;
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

    hour_card_ = CreateCard(screen_, kCardX, kCardY, kCardW, kCardH);
    minute_card_ = CreateCard(screen_, kCardX + kCardW + kCardGap, kCardY, kCardW, kCardH);

    hour_label_ = lv_label_create(hour_card_);
    lv_obj_set_style_text_font(hour_label_, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_align(hour_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(hour_label_, LV_ALIGN_CENTER, 0, 1);
    lv_label_set_text(hour_label_, "00");

    minute_label_ = lv_label_create(minute_card_);
    lv_obj_set_style_text_font(minute_label_, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_align(minute_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(minute_label_, LV_ALIGN_CENTER, 0, 1);
    lv_label_set_text(minute_label_, "00");

    weekday_label_ = lv_label_create(minute_card_);
    lv_obj_set_style_text_font(weekday_label_, &lv_font_montserrat_14, 0);
    lv_obj_align(weekday_label_, LV_ALIGN_TOP_RIGHT, -10, 8);
    lv_label_set_text(weekday_label_, "周五");

    // 秒数放在右侧卡片右下角，和参考图一样做两个小翻牌。
    sec_tens_label_ = CreateSecondsTile(minute_card_, kCardW - kSecondsW * 2 - 10,
                                       kCardH - kSecondsH - 10);
    sec_ones_label_ = CreateSecondsTile(minute_card_, kCardW - kSecondsW - 10,
                                       kCardH - kSecondsH - 10);

    // 中间的翻页折线最后创建，压在数字上方。
    hour_seam_ = CreateSeam(hour_card_, kSeamY);
    minute_seam_ = CreateSeam(minute_card_, kSeamY);

    // 初始化 SNTP 时间同步
    esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "pool.ntp.org");
    esp_sntp_setservername(1, "ntp.aliyun.com");
    sntp_init();

    // 设置时区为北京时间
    setenv("TZ", "CST-8", 1);
    tzset();

    ApplyTheme();
    UpdateTime();
    ESP_LOGI(TAG, "Flip clock page created (two-card layout)");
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

    for (auto* card : {hour_card_, minute_card_}) {
        lv_obj_set_style_bg_color(card, card_top, 0);
        lv_obj_set_style_bg_grad_color(card, card_bottom, 0);
        lv_obj_set_style_bg_grad_dir(card, LV_GRAD_DIR_VER, 0);
    }

    for (auto* seam_obj : {hour_seam_, minute_seam_}) {
        lv_obj_set_style_bg_color(seam_obj, seam, 0);
        lv_obj_set_style_bg_opa(seam_obj, LV_OPA_COVER, 0);
    }

    for (auto* label : {hour_label_, minute_label_}) {
        lv_obj_set_style_text_color(label, primary, 0);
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
    time_t now;
    struct tm timeinfo;
    time(&now);
    localtime_r(&now, &timeinfo);

    // 时间还没同步时显示占位符，不要显示 1970 年。
    if (timeinfo.tm_year < 100) {
        lv_label_set_text(hour_label_, "--");
        lv_label_set_text(minute_label_, "--");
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
    lv_label_set_text(hour_label_, hour_buf);
    lv_label_set_text(minute_label_, minute_buf);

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
