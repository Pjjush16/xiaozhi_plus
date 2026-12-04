#include "dock.h"
#include "page_manager.h"
#include "board.h"
#include "display.h"
#include "lvgl_theme.h"

#include <esp_log.h>

#define TAG "Dock"

namespace {
constexpr int kPillW = 140;
constexpr int kPillH = 40;
constexpr int kPillBottom = 6;
constexpr int kBtnW = 62;
constexpr int kBtnH = 30;
constexpr int kBtnY = 5;
constexpr int kBtnX1 = 5;
constexpr int kBtnX2 = kPillW - kBtnW - 5;
}  // namespace

void Dock::Create(lv_obj_t* parent) {
    const int sw = lv_display_get_horizontal_resolution(nullptr);
    const int sh = lv_display_get_vertical_resolution(nullptr);

    root_ = lv_obj_create(parent);
    lv_obj_remove_style_all(root_);
    lv_obj_set_pos(root_, (sw - kPillW) / 2, sh - kPillH - kPillBottom);
    lv_obj_set_size(root_, kPillW, kPillH);
    lv_obj_set_style_radius(root_, kPillH / 2, 0);
    lv_obj_set_style_bg_opa(root_, LV_OPA_90, 0);
    lv_obj_set_style_border_width(root_, 1, 0);
    lv_obj_set_style_pad_all(root_, 0, 0);
    lv_obj_clear_flag(root_, LV_OBJ_FLAG_SCROLLABLE);

    btn_ai_ = MakeButton(root_, kBtnX1, label_ai_, "小智");
    btn_clock_ = MakeButton(root_, kBtnX2, label_clock_, "时钟");

    lv_obj_add_event_cb(btn_ai_, ButtonClicked, LV_EVENT_CLICKED,
                        reinterpret_cast<void*>(static_cast<intptr_t>(PageId::XIAOZHI)));
    lv_obj_add_event_cb(btn_clock_, ButtonClicked, LV_EVENT_CLICKED,
                        reinterpret_cast<void*>(static_cast<intptr_t>(PageId::FLIP_CLOCK)));

    if (!timer_) {
        timer_ = lv_timer_create(TimerCallback, 800, this);
    }

    ESP_LOGI(TAG, "Dock created: %dx%d at bottom", kPillW, kPillH);
}

lv_obj_t* Dock::MakeButton(lv_obj_t* parent, int x, lv_obj_t*& label_out, const char* text) {
    lv_obj_t* btn = lv_obj_create(parent);
    lv_obj_remove_style_all(btn);
    lv_obj_set_pos(btn, x, kBtnY);
    lv_obj_set_size(btn, kBtnW, kBtnH);
    lv_obj_set_style_radius(btn, kBtnH / 2, 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(btn, 0, 0);
    lv_obj_clear_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);

    label_out = lv_label_create(btn);
    lv_obj_set_style_text_align(label_out, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_pad_all(label_out, 0, 0);
    lv_obj_center(label_out);
    lv_label_set_text(label_out, text);
    return btn;
}

void Dock::AttachTo(lv_obj_t* screen) {
    if (screen == nullptr) return;
    if (root_ == nullptr) {
        Create(screen);
    } else if (lv_obj_get_parent(root_) != screen) {
        lv_obj_set_parent(root_, screen);
    }
    lv_obj_move_foreground(root_);
    Refresh();
}

void Dock::ApplyTheme() {
    auto* display = Board::GetInstance().GetDisplay();
    Theme* theme = display ? display->GetTheme() : nullptr;
    const bool light = theme == nullptr || theme->name() == "light";
    light_ = light;

    const lv_color_t pill_bg = light ? lv_color_hex(0xF2F2F2) : lv_color_hex(0x1C1C1C);
    const lv_color_t pill_border = light ? lv_color_hex(0xD8D8D8) : lv_color_hex(0x2E2E2E);
    lv_obj_set_style_bg_color(root_, pill_bg, 0);
    lv_obj_set_style_border_color(root_, pill_border, 0);

    const lv_font_t* font = nullptr;
    if (theme != nullptr) {
        auto f = theme->GetTextFont();
        if (f != nullptr) font = f->font();
    }
    for (lv_obj_t* label : {label_ai_, label_clock_}) {
        if (font != nullptr) lv_obj_set_style_text_font(label, font, 0);
    }
    theme_ready_ = true;
}

void Dock::Refresh() {
    if (root_ == nullptr) return;
    ApplyTheme();

    const PageId current = PageManager::GetInstance().GetCurrentPage();
    const lv_color_t active_bg = light_ ? lv_color_hex(0x111111) : lv_color_hex(0xFFFFFF);
    const lv_color_t active_text = light_ ? lv_color_hex(0xFFFFFF) : lv_color_hex(0x111111);
    const lv_color_t idle_text = light_ ? lv_color_hex(0x6B6B6B) : lv_color_hex(0xA0A0A0);

    const bool ai_active = current == PageId::XIAOZHI;
    lv_obj_set_style_bg_color(btn_ai_, active_bg, 0);
    lv_obj_set_style_bg_opa(btn_ai_, ai_active ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_text_color(label_ai_, ai_active ? active_text : idle_text, 0);

    const bool clock_active = current == PageId::FLIP_CLOCK;
    lv_obj_set_style_bg_color(btn_clock_, active_bg, 0);
    lv_obj_set_style_bg_opa(btn_clock_, clock_active ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_text_color(label_clock_, clock_active ? active_text : idle_text, 0);
}

void Dock::TimerCallback(lv_timer_t* timer) {
    auto* self = static_cast<Dock*>(lv_timer_get_user_data(timer));
    // 主题可能被 MCP 改掉，这里顺带对一下配色和高亮。
    self->Refresh();
}

void Dock::ButtonClicked(lv_event_t* e) {
    auto page = static_cast<PageId>(
        reinterpret_cast<intptr_t>(lv_event_get_user_data(e)));
    ESP_LOGI(TAG, "Dock tap -> %s", PageManager::GetPageName(page));
    PageManager::GetInstance().SwitchTo(page);
}
