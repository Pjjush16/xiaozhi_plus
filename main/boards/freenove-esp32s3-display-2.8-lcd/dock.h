#ifndef DOCK_H
#define DOCK_H

#include <lvgl.h>

// 底部 Dock：仿 iOS 的胶囊应用栏，目前只有「小智」「时钟」两个入口。
class Dock {
public:
    static Dock& GetInstance() {
        static Dock instance;
        return instance;
    }

    // 把 Dock 挂到指定屏幕上（内部会改父对象并抬到最前）
    void AttachTo(lv_obj_t* screen);

    // 刷新高亮和配色（切页或切主题后调用）
    void Refresh();

private:
    Dock() = default;

    lv_obj_t* root_ = nullptr;
    lv_obj_t* btn_ai_ = nullptr;
    lv_obj_t* btn_clock_ = nullptr;
    lv_obj_t* label_ai_ = nullptr;
    lv_obj_t* label_clock_ = nullptr;
    lv_timer_t* timer_ = nullptr;

    bool light_ = true;
    bool theme_ready_ = false;

    void Create(lv_obj_t* parent);
    lv_obj_t* MakeButton(lv_obj_t* parent, int x, lv_obj_t*& label_out, const char* text);
    void ApplyTheme();
    static void TimerCallback(lv_timer_t* timer);
    static void ButtonClicked(lv_event_t* e);
};

#endif // DOCK_H
