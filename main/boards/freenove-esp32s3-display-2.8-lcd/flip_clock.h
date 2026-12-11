#ifndef FLIP_CLOCK_H
#define FLIP_CLOCK_H

#include <lvgl.h>
#include <esp_timer.h>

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

    // 一张卡片拆成上下两半：旧数字的盖板各自收向中间折线，露出下面的新数字。
    struct CardView {
        lv_obj_t* card = nullptr;
        lv_obj_t* base_top = nullptr;      // 新数字（上半）
        lv_obj_t* base_bottom = nullptr;   // 新数字（下半）
        lv_obj_t* panel_top = nullptr;     // 旧数字的盖板（上半）
        lv_obj_t* panel_bottom = nullptr;  // 旧数字的盖板（下半）
        lv_obj_t* old_top = nullptr;
        lv_obj_t* old_bottom = nullptr;
        lv_obj_t* shade_top = nullptr;     // 翻页过程中的动态阴影
        lv_obj_t* shade_bottom = nullptr;
        // 真正带透视的上半翻板：先把旧上半张拍成快照，再逐行做投影采样。
        // LVGL 的软件后端不支持 3x3 矩阵，所以不能用 rotateX 的 CSS 做法。
        lv_obj_t* flap_canvas = nullptr;
        lv_obj_t* bottom_stage = nullptr;
        uint8_t* flap_buf = nullptr;
        lv_draw_buf_t* old_snapshot = nullptr;
        lv_draw_buf_t* new_bottom_snapshot = nullptr;
        lv_anim_t anim_top{};
        lv_anim_t anim_bottom{};
        char prev[4] = "00";
        bool busy = false;
    };

    // 秒牌小翻页：24x28，数字太小不适合拆成四张卡，所以做一块迷你翻板。
    struct SecondView {
        lv_obj_t* tile = nullptr;
        lv_obj_t* base = nullptr;
        lv_obj_t* old = nullptr;
        lv_obj_t* flap_canvas = nullptr;
        uint8_t* flap_buf = nullptr;
        lv_draw_buf_t* old_snapshot = nullptr;
        lv_draw_buf_t* back_snapshot = nullptr;
        lv_anim_t anim{};
        char prev[2] = "0";
        bool busy = false;
    };

    lv_obj_t* screen_ = nullptr;
    CardView hour_view_;
    CardView minute_view_;
    lv_obj_t* date_label_ = nullptr;
    lv_obj_t* weekday_label_ = nullptr;
    lv_obj_t* hour_seam_ = nullptr;
    lv_obj_t* minute_seam_ = nullptr;
    SecondView sec_tens_view_;
    SecondView sec_ones_view_;
    lv_timer_t* timer_ = nullptr;
    esp_timer_handle_t theme_timer_ = nullptr;

    bool light_theme_ = false;
    bool theme_initialized_ = false;
    bool clock_started_ = false;

    static void TimerCallback(lv_timer_t* timer);
    static void ThemeTimerCallback(void* arg);
    void UpdateAutoTheme();
    void UpdateTime();
    void ApplyTheme();

    lv_obj_t* CreateCard(lv_obj_t* parent, int x, int y, int w, int h);
    lv_obj_t* CreateStage(lv_obj_t* card, int y, int h);
    void BuildCard(CardView& view, lv_obj_t* card);
    void UpdateCard(CardView& view, const char* text, bool animate);
    void ResetCardAnimation(CardView& view);
    static void DrawFlap(CardView& view, int32_t angle);

    static void FoldTopExec(void* obj, int32_t value);
    static void FoldBottomExec(void* obj, int32_t value);
    static void FoldDone(lv_anim_t* anim);

    lv_obj_t* CreateSeam(lv_obj_t* card, int y);
    void BuildSecond(SecondView& view, lv_obj_t* parent, int x, int y);
    void UpdateSecond(SecondView& view, int digit, bool animate);
    void ResetSecond(SecondView& view);
    static void DrawSecondFlap(SecondView& view, int32_t angle);
    static void FoldSecondExec(void* obj, int32_t value);
    static void FoldSecondDone(lv_anim_t* anim);
};

#endif // FLIP_CLOCK_H
