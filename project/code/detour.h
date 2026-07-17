#ifndef __DETOUR_H__
#define __DETOUR_H__

#include "zf_common_headfile.hpp"
#include <atomic>

//=================================================== 绕行基础配置 =================================================
#define DETOUR_ANGLE_LINE           (60)            // 绕行前瞻行
#define DETOUR_TURN_SPEED           (0.8f)          // 绕行阶段速度系数
#define DETOUR_EXIT_COOLDOWN        (25)            // 退出冷却(25×20ms=500ms)，兼顾连续障碍
#define DETOUR_EXIT_MISJUDGE        (100)           // 停车保护屏蔽(100×15ms=1.5s)
#define DETOUR_RETURN_DISTANCE      (6000)          // RETURN完整5ms采样的左右轮脉冲和
#define DETOUR_KEEP_FRAME           (20)            // KEEP持续图像帧数(20×15ms=300ms)
#define DETOUR_RED_LOST_FRAME       (5)             // 丢红消抖图像帧数(5×15ms=75ms)

enum detour_type_t : uint8_t
{
    DETOUR_NONE = 0,        // 退出 / 无绕行
    DETOUR_TURN_LEFT = 1,   // 左绕行
    DETOUR_TURN_RIGHT = 2,  // 右绕行
    DETOUR_STRAIGHT = 3,    // 直行
};

enum detour_phase_t : uint8_t
{
    DETOUR_PHASE_NONE = 0,   // 退出
    DETOUR_PHASE_TURN = 1,   // 绕行(色块可见)
    DETOUR_PHASE_KEEP = 2,   // 保持(色块消失，维持TURN偏移20帧)
    DETOUR_PHASE_RETURN = 3, // 回正(减小偏移)
};

struct detour_t
{
    std::atomic<detour_type_t> type;
    std::atomic<detour_phase_t> phase;
    uint16_t exit_cool_count;                // 退出后冷却帧数(防止撞回色块)
    volatile uint8_t exit_stop_guard_count;  // 退出后停车保护屏蔽帧数(图像线程递减)
    std::atomic<int32_t> distance_count;      // 速度线程累计的RETURN编码器计数
    std::atomic<bool> return_distance_done;   // 速度线程置位，图像线程消费
    std::atomic<bool> red_visible;            // 当前帧红色色块是否可见
    uint8_t keep_count;                      // KEEP阶段帧计数器（TURN偏移维持DETOUR_KEEP_FRAME帧后进入RETURN）
    uint8_t red_lost_count;                  // 色块丢失消抖计数（连续丢失≥DETOUR_RED_LOST_FRAME才切KEEP）

    detour_t() : type(DETOUR_NONE), phase(DETOUR_PHASE_NONE), exit_cool_count(0), exit_stop_guard_count(0),
                 distance_count(0), return_distance_done(false), red_visible(false), keep_count(0), red_lost_count(0) {}
    bool cool(void) const { return exit_cool_count > 0; }
    bool stop_guard(void) const { return exit_stop_guard_count > 0; }
    bool active(void) const { return type.load(std::memory_order_acquire) != DETOUR_NONE; }
    float speed_ratio(void) const { return active() ? DETOUR_TURN_SPEED : 1.0f; }
    void reset_state(void);                     // 完全退出，恢复正常循迹
    void detour_turn_state(detour_type_t type); // 进入绕行
    void tick_cool(void);                       // 退出冷却帧数递减, 模型线程每帧调用
    void tick_stop_guard(void);                 // 退出停车保护屏蔽递减, 图像线程每帧调用
    void accumulate_return_distance(int16_t left, int16_t right); // 速度线程每5ms累计RETURN里程
    void tick_return(void);                     // 图像线程消费RETURN里程完成标志
    void tick_phase(void);                      // 相位机推进: TURN→KEEP消抖, KEEP→RETURN倒计时
private:
    void clear_data(void);                      // 统一清零绕行运行时字段
};

extern detour_t detour;

//=================================================== 绕行基础配置 =================================================

#endif
