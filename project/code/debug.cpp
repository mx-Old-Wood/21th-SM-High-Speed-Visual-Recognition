#include "debug.h"

//-------------------------------------------------------------------------------------------------------------------
// 函数简介  图像差速调试记录
// 参数说明  error 当前差速偏差
// 参数说明  time  输出周期(帧数)
// 返回参数  void
// 备注信息  自动追踪最大/最小值，每time帧通过串口输出
//-------------------------------------------------------------------------------------------------------------------
void debug_information::far_differ_debug(float error, uint16_t time)
{
    static uint16_t count = 0;
    static float max_error = -1e6f;
    static float min_error =  1e6f;
    if (error > max_error) max_error = error;
    if (error < min_error) min_error = error;
    count++;
    if (count >= time)
    {
        printf("\033[35m[far differ debug] err:%.2f max:%.2f min:%.2f period:%d\033[0m\r\n", error, max_error, min_error, time);
        count = 0;
    }
}

//-------------------------------------------------------------------------------------------------------------------
// 函数简介  BLDC差速调试记录
// 参数说明  error 当前差速偏差
// 参数说明  time  输出周期(帧数)
// 返回参数  void
// 备注信息  自动追踪最大/最小值，每time帧通过串口输出
//-------------------------------------------------------------------------------------------------------------------
void debug_information::BLDC_differ_debug(float error, uint16_t time)
{
    static uint16_t count = 0;
    static float max_error = -1e6f;
    static float min_error =  1e6f;
    if (error > max_error) max_error = error;
    if (error < min_error) min_error = error;
    count++;
    if (count >= time)
    {
        printf("\033[35m[BLDC differ debug] err:%.2f max:%.2f min:%.2f period:%d\033[0m\r\n", error, max_error, min_error, time);
        count = 0;
    }
}

//-------------------------------------------------------------------------------------------------------------------
// 函数简介  模糊PID目标速度调试记录
// 参数说明  set_speed  模糊PID输出的目标速度
// 参数说明  time       输出周期(帧数)
// 参数说明  period     速度变化率计算时间窗口(ms)
// 返回参数  void
// 备注信息  自动追踪目标速度极值和变化率极值，每time帧通过串口输出
//-------------------------------------------------------------------------------------------------------------------
void debug_information::speed_debug(int16_t set_speed, uint16_t time, uint16_t period)
{
    // 假设调用周期固定为 5ms，环形缓冲最多存 period/5 + 1 个历史值
    #define SPEED_BUF_SIZE  ((2000 / 5) + 1) // 最多支持 2000ms 窗口
    static uint16_t count = 0;
    static int16_t history[SPEED_BUF_SIZE] = {0};
    static uint16_t buf_idx = 0;
    static float max_speed = 0.0f;
    static float min_speed = 1e6f;
    static float max_accel = -1e6f;
    static float min_accel =  1e6f;
    float speed = (float)set_speed;
    // 速度极值
    if (speed > max_speed) max_speed = speed;
    if (speed < min_speed) min_speed = speed;
    // 速度变化率：与 period ms 前的值比较
    uint16_t lookback = period / 5; // 调用周期固定 5ms（速度线程）
    if (lookback > SPEED_BUF_SIZE - 1) lookback = SPEED_BUF_SIZE - 1;
    if (count >= lookback)
    {
        uint16_t old_idx = (buf_idx - lookback + SPEED_BUF_SIZE) % SPEED_BUF_SIZE;
        float old_speed = (float)history[old_idx];
        float dt = period / 1000.0f; // ms → s
        float accel = (speed - old_speed) / dt;
        if (accel > max_accel) max_accel = accel;
        if (accel < min_accel) min_accel = accel;
    }
    // 存入环形缓冲
    history[buf_idx] = set_speed;
    buf_idx = (buf_idx + 1) % SPEED_BUF_SIZE;
    count++;
    // 每time帧输出一次
    if (count >= time)
    {
        printf("\033[36m[speed debug] set_speed max:%.0f min:%.0f  accel max:%.0f min:%.0f  period:%dms\033[0m\r\n", max_speed, min_speed, max_accel, min_accel, period);
        count = 0;
    }
}

//-------------------------------------------------------------------------------------------------------------------
// 函数简介  绕行调试记录
// 参数说明  time  输出周期(帧数)
// 返回参数  void
// 备注信息  每time帧输出绕行状态、图像偏差、双环PID和左右轮速度，供转向调参
//-------------------------------------------------------------------------------------------------------------------
void debug_information::detour_debug(uint16_t time)
{
    static uint16_t count = 0;
    count++;
    if (count >= time)
    {
        if (detour.active())
        {
            const int16_t middle_column = middle_line.middle[DETOUR_ANGLE_LINE].column;
            static const char* kTypeName[] = {"无", "左绕行", "右绕行", "直行"};
            static const char* kPhaseName[] = {"退出", "转向", "保持", "回正"};
            printf("\033[33m[绕行] 方向:%s 阶段:%s mid_col:%d 偏差:%.1f yaw_rate:%.1f ret_img:%.1f entry:%.1f 命中:%d/5 冷却:%d\033[0m\r\n",
                   kTypeName[detour.type], kPhaseName[detour.phase], middle_column,
                   differ.differ_far, detour.avg_yaw_rate,
                   detour.return_image_differ, detour.entry_differ_far,
                   detour.return_match_count, detour.exit_cool_count);
            printf("\033[33m[绕行PID] 偏差环{误差:%.1f P:%.1f I:%.1f D:%.1f 目标角速度:%.1f} "
                   "角速度环{角速度:%.1f 误差:%.1f P:%.1f I:%.1f D:%.1f 转向量:%.1f} "
                   "轮速{目标:%.1f/%.1f 实际:%.1f/%.1f}\033[0m\r\n",
                   differ_dir_outer.err, differ_dir_outer.proportion, differ_dir_outer.integral,
                   differ_dir_outer.differential, differ_dir_outer.actual_out,
                   gyro_dir_inner.actual, gyro_dir_inner.err, gyro_dir_inner.proportion,
                   gyro_dir_inner.integral, gyro_dir_inner.differential, gyro_dir_inner.actual_out,
                   left_speed.set, right_speed.set, left_speed.actual, right_speed.actual);
        }
        count = 0;
    }
}
