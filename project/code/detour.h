#ifndef __DETOUR_H__
#define __DETOUR_H__

#include "zf_common_headfile.hpp"

//=================================================== 绕行基础配置 =================================================
#define DETOUR_ANGLE_LINE           (62)            // 绕行前瞻 45cm
#define LEFT_MIDDLE_COLUMN          (COL/2 + 40)    // 左绕行参照列(右偏移→车左转)
#define RIGHT_MIDDLE_COLUMN         (COL/2 - 40)    // 右绕行参照列(左偏移→车右转)
#define RED_DECREASE_SPEED          (0.1f)          // 识别到红色色块: 设定速度×0.1
#define DETOUR_SPEED                (0.8f)          // 绕行阶段: 设定速度×0.8
#define DETOUR_PHASE_FRAME          (5)             // 二阶段帧数(色块消失后保持偏移) 0.25s
#define DETOUR_RETURN_ANGLE         (10.0f)         // 返回阶段反向目标角度绝对值(度)
#define DETOUR_RETURN_ANGLE_KP      (1.8f)          // 返回角度外环Kp(角度误差→目标yaw角速度)
#define DETOUR_RETURN_YAW_MIN       (40.0f)         // 未到退出角时的最小目标yaw角速度(度/秒)
#define DETOUR_RETURN_YAW_MAX       (80.0f)         // 返回角度外环最大目标yaw角速度(度/秒)
#define DETOUR_EXIT_COOLDOWN        (100)           // 退出绕行后冷却帧数
#define DETOUR_EXIT_MISJUDGE        (20)            // 退出绕行后屏蔽停车保护的图像帧数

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
    DETOUR_PHASE_TURN = 1,   // 绕行(色块可见, 偏移中线)
    DETOUR_PHASE_KEEP = 2,   // 保持(色块消失, 偏移不变+帧数)
    DETOUR_PHASE_RETURN = 3, // 回中(参照列回中, 等待返回角达到目标)
};

struct detour_t
{
    volatile detour_type_t type;
    volatile detour_phase_t phase;
    int16_t target_middle_column;    // 偏差计算的参考列
    uint16_t exit_cool_count;        // 退出后冷却帧数(防止撞回色块)
    volatile uint8_t exit_stop_guard_count; // 退出后停车保护屏蔽帧数(图像线程递减)
    uint16_t keep_count;             // 二阶段剩余帧数
    float gyro_angle;                // 绕行期间陀螺仪yaw积分
    float max_angle;                 // 绕行期间最大角度绝对值
    float start_yaw_angle;           // 开始转向时的陀螺仪yaw角
    float return_yaw_angle;          // Phase1和Phase2结束时的陀螺仪yaw角

    detour_t() : type(DETOUR_NONE), phase(DETOUR_PHASE_NONE), target_middle_column(0),
                 exit_cool_count(0), exit_stop_guard_count(0), keep_count(0), gyro_angle(0.0f),
                 max_angle(0.0f), start_yaw_angle(0.0f),
                 return_yaw_angle(0.0f) {}
    bool cool(void) const { return exit_cool_count > 0; }
    bool stop_guard(void) const { return exit_stop_guard_count > 0; }
    bool active(void) const { return type != DETOUR_NONE; }
    float return_target_angle(void) const
    {
        return (type == DETOUR_TURN_LEFT) ? -DETOUR_RETURN_ANGLE
             : (type == DETOUR_TURN_RIGHT) ? DETOUR_RETURN_ANGLE
             : 0.0f;
    }
    bool return_angle_reached(void) const
    {
        const float target = return_target_angle();
        return (type == DETOUR_TURN_LEFT && gyro_angle <= target)
            || (type == DETOUR_TURN_RIGHT && gyro_angle >= target)
            || (type != DETOUR_TURN_LEFT && type != DETOUR_TURN_RIGHT);
    }

    void reset_state(void);                     // → Phase0: 完全退出
    void detour_turn_state(detour_type_t type); // → Phase1: 模型出结果, 中线偏移绕行
    void detour_keep_state(void);               // → Phase2: 色块消失, 保持偏移+帧数计时
    void detour_return_state(void);             // → Phase3: 达到反向目标角后退出
    void tick_cool(void);                       //  帧数递减(Phase2/冷却共用), 模型线程每帧调用
    void tick_stop_guard(void);                 //  退出停车保护屏蔽递减, 图像线程每帧调用
};

extern detour_t detour;

float detour_speed_ratio(void);

//=================================================== 绕行基础配置 =================================================

#endif
