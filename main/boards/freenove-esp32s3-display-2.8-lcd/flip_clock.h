#ifndef FLIP_CLOCK_H
#define FLIP_CLOCK_H

#include <lvgl.h>
#include <string>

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

    // 一块被裁剪成半个卡片的显示块。
    struct FlapHalf {
        lv_obj_t* box = nullptr;
        lv_obj_t* label = nullptr;
        int base_y = 0;   // 折叠前的位置
        int base_h = 0;   // 折叠前的高度
    };

    // 一张翻牌卡：静态新上半、静态旧下半、翻转的上半、展开的下半。
    struct Card {
        lv_obj_t* root = nullptr;
        FlapHalf top_new;
        FlapHalf bottom_old;
        FlapHalf fold;
        FlapHalf unfold;
        lv_obj_t* seam = nullptr;
        std::string shown;   // 当前数字
        bool animating = false;
    };

    // 一块布的动画状态，lv_anim 的 var 就是这个对象。
    struct FlapAnim {
        lv_obj_t* box = nullptr;
        Card* owner = nullptr;
        int y0 = 0, y1 = 0, h0 = 0, h1 = 0;
    };

    lv_obj_t* screen_ = nullptr;
    Card hour_;
    Card minute_;
    lv_obj_t* date_label_ = nullptr;
    lv_obj_t* weekday_label_ = nullptr;
    lv_obj_t* sec_tens_label_ = nullptr;
    lv_obj_t* sec_ones_label_ = nullptr;
    lv_obj_t* sec_tens_tile_ = nullptr;
    lv_obj_t* sec_ones_tile_ = nullptr;
    lv_timer_t* timer_ = nullptr;

    int card_w_ = 138;
    int card_h_ = 176;
    int line_h_ = 58;

    bool light_theme_ = false;
    bool theme_initialized_ = false;

    FlapAnim fold_anim_hour_{};
    FlapAnim fold_anim_minute_{};
    FlapAnim unfold_anim_hour_{};
    FlapAnim unfold_anim_minute_{};

    static void TimerCallback(lv_timer_t* timer);
    static void FlapExec(void* var, int32_t v);
    static void UnfoldDone(lv_anim_t* a);

    void UpdateTime();
    void ApplyTheme();
    void Flip(Card& card, const std::string& value);
    void BuildCard(Card& card, int x, int y, int w, int h, FlapAnim& fold_anim,
                   FlapAnim& unfold_anim);
    lv_obj_t* MakeClip(lv_obj_t* parent, int x, int y, int w, int h);
    lv_obj_t* MakeDigit(lv_obj_t* parent, int w, int y, const lv_font_t* font);
    lv_obj_t* CreateSecondsTile(lv_obj_t* parent, int x, int y);
};

#endif // FLIP_CLOCK_H
