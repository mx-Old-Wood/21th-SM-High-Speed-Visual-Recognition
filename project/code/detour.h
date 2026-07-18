#ifndef __DETOUR_H__
#define __DETOUR_H__

#include "zf_common_headfile.hpp"

//=================================================== 绕行基础配置 =================================================
#define DETOUR_PHASE_PERIOD_MS          (15)            // 相位机由图像线程推进，每次约15ms
#define DETOUR_ANGLE_LINE               (60)            // 绕行前瞻行
#define DETOUR_BOUNDARY_EXPAND          (15)            // 绕行时边界搜索外扩像素
#define DETOUR_TURN_SPEED               (0.9f)          // 绕行阶段速度系数
#define DETOUR_EXIT_COOLDOWN            (5)             // 模型线程递减，5×25ms≈125ms
#define DETOUR_EXIT_MISJUDGE            (100)           // 图像线程递减，100×15ms≈1.5s
#define DETOUR_RETURN_DISTANCE          (2000)          // RETURN阶段退出里程（编码器脉冲）
#define DETOUR_KEEP_DURATION_MS         (100)           // KEEP阶段目标持续时间
#define DETOUR_RED_LOST_DURATION_MS     (45)            // TURN阶段连续丢红3个图像周期后确认
#define DETOUR_MS_PHASE_FRAME(ms)       (((ms) + DETOUR_PHASE_PERIOD_MS - 1) / DETOUR_PHASE_PERIOD_MS)
#define DETOUR_KEEP_FRAME               DETOUR_MS_PHASE_FRAME(DETOUR_KEEP_DURATION_MS)
#define DETOUR_RED_LOST_FRAME           DETOUR_MS_PHASE_FRAME(DETOUR_RED_LOST_DURATION_MS)
#define DETOUR_DIFFER_MAX               (15.0)          // 绕行补偿最大偏差
#define DETOUR_MAX_DIFFER               (40.0)          // 基础绕行最大偏差
#define DETOUR_TURN_COMPENSATION        (0.5)           // 绕行误差补偿系数
#define DETOUR_RETURN_COMPENSATION      (0.4)           // 回来误差补偿系数
#define DETOUR_RETURN_OFFSET            (5.0)           // RETURN阶段方向偏置(左绕-5,右绕+5)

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
    DETOUR_PHASE_KEEP = 2,   // 保持(色块消失，维持TURN偏移约75ms)
    DETOUR_PHASE_RETURN = 3, // 回正(减小偏移)
};

struct detour_t
{
    volatile detour_type_t type;
    volatile detour_phase_t phase;
    uint16_t exit_cool_count;                // 退出后冷却帧数(防止撞回色块)
    volatile uint8_t exit_stop_guard_count;  // 退出后停车保护屏蔽帧数(图像线程递减)
    int32_t distance_count;                  // 绕行累计编码器计数
    volatile bool red_visible;               // 当前帧红色色块是否可见（图像线程更新并推进相位机）
    uint8_t keep_count;                      // KEEP阶段帧计数器（TURN偏移维持DETOUR_KEEP_FRAME帧后进入RETURN）
    uint8_t red_lost_count;                  // 色块丢失消抖计数（连续丢失≥DETOUR_RED_LOST_FRAME才切KEEP）
    float detour_differ;                     // 首次识别到红色色块瞬间的图像偏差值（图像线程写入，绕行参考）

    detour_t() : type(DETOUR_NONE), phase(DETOUR_PHASE_NONE), exit_cool_count(0), exit_stop_guard_count(0),
                 distance_count(0), red_visible(false), keep_count(0), red_lost_count(0),
                 detour_differ(0.0f) {}
    bool cool(void) const { return exit_cool_count > 0; }
    bool stop_guard(void) const { return exit_stop_guard_count > 0; }
    bool active(void) const { return type != DETOUR_NONE; }
    float speed_ratio(void) const { return active() ? DETOUR_TURN_SPEED : 1.0f; }
    void reset_state(void);                     // 完全退出，恢复正常循迹
    void detour_turn_state(detour_type_t type); // 进入绕行
    void tick_cool(void);                       // 退出冷却帧数递减, 模型线程每帧调用
    void tick_stop_guard(void);                 // 退出停车保护屏蔽递减, 图像线程每帧调用
    void tick_return(void);                     // RETURN阶段里程计数, 图像线程每帧调用
    void tick_phase(void);                      // 相位机推进: TURN→KEEP消抖, KEEP→RETURN倒计时
private:
    void clear_data(void);                      // 统一清零绕行运行时字段
};

extern detour_t detour;

//=================================================== 绕行基础配置 =================================================

#endif
