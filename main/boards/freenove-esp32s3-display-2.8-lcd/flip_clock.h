#ifndef FLIP_CLOCK_H
#define FLIP_CLOCK_H

#include <lvgl.h>

class FlipClock {
public:
    static FlipClock& GetInstance() {
        static FlipClock instance;
        return instance;
    }

    // 创建翻页时钟页面，返回 screen 对象
    lv_obj_t* Create();

    // 启动时钟更新（注册定时器）
    void Start();

    // 停止时钟更新
    void Stop();

private:
    FlipClock() = default;

    lv_obj_t* screen_ = nullptr;
    lv_obj_t* hour_card_ = nullptr;
    lv_obj_t* minute_card_ = nullptr;
    lv_obj_t* hour_label_ = nullptr;
    lv_obj_t* minute_label_ = nullptr;
    lv_obj_t* date_label_ = nullptr;
    lv_obj_t* weekday_label_ = nullptr;
    lv_obj_t* hour_seam_ = nullptr;
    lv_obj_t* minute_seam_ = nullptr;
    lv_obj_t* sec_tens_label_ = nullptr;
    lv_obj_t* sec_ones_label_ = nullptr;
    lv_timer_t* timer_ = nullptr;

    bool light_theme_ = false;
    bool theme_initialized_ = false;

    static void TimerCallback(lv_timer_t* timer);
    void UpdateTime();
    void ApplyTheme();

    lv_obj_t* CreateCard(lv_obj_t* parent, int x, int y, int w, int h);
    lv_obj_t* CreateSeam(lv_obj_t* card, int y);
    lv_obj_t* CreateSecondsTile(lv_obj_t* parent, int x, int y);
};

#endif // FLIP_CLOCK_H
