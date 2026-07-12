#include "debug.h"

//-------------------------------------------------------------------------------------------------------------------
// 函数简介  图像差速调试记录
// 参数说明  error 当前差速偏差
// 参数说明  time  输出周期(帧数)
// 返回参数  void
// 备注信息  自动追踪最大/最小值，每time帧通过串口输出
//-------------------------------------------------------------------------------------------------------------------
void debug_information::differ_debug(float error, uint16_t time)
{
    static uint16_t count = 0;
    static float max_error = -1e6f;
    static float min_error =  1e6f;
    if (error > max_error) max_error = error;
    if (error < min_error) min_error = error;
    count++;
    if (count >= time)
    {
        printf("\033[35m[differ debug] err:%.2f max:%.2f min:%.2f period:%d\033[0m\r\n", error, max_error, min_error, time);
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
// 函数简介  绕行转向前图像调试记录
// 参数说明  time  输出周期(有效检测次数)
// 返回参数  void
// 备注信息  红色色块检测到、模型尚未开始识别时，每time次输出最长白列、五行左右边界和当前图像误差
//-------------------------------------------------------------------------------------------------------------------
void debug_information::detour_turn_debug(uint16_t time)
{
    static uint16_t count = 0;
    if (!stop.detect_RGB_red || model_type != 0 || detour.active())
    {
        count = 0;
        return;
    }
    count++;
    if (count < time)
        return;
    count = 0;

    printf("\033[32m[detour turn] white row:%3d col:%3d  err:%7.2f\033[0m\r\n",
           longest_white_column.row, longest_white_column.column, differ.differ_far);

    const uint8_t start_row = DETOUR_ANGLE_LINE;
    for (uint8_t offset = 0; offset < 5; offset++)
    {
        const uint8_t row = start_row - offset;
        printf("\033[32m[detour turn] row:%3d  left row:%3d col:%3d  right row:%3d col:%3d\033[0m\r\n",
               row,
               boundary.left[row].row, boundary.left[row].column,
               boundary.right[row].row, boundary.right[row].column);
    }
}

//-------------------------------------------------------------------------------------------------------------------
// 函数简介  绕行角度调试记录
// 参数说明  time  输出周期(帧数)
// 返回参数  void
// 备注信息  每time帧输出绕行状态、图像偏差、双环PID和左右轮速度，供转向调参
//-------------------------------------------------------------------------------------------------------------------
void debug_information::detour_debug(uint16_t time)
{
    static uint16_t count = 0;
    static float period_max_angle = 0.0f;
    if (detour.active())
    {
        float abs_angle = fabsf(detour.gyro_angle);
        if (abs_angle > period_max_angle)
            period_max_angle = abs_angle;
    }
    count++;
    if (count >= time)
    {
        if (detour.active())
        {
            const int16_t middle_column = middle_line.middle[DETOUR_ANGLE_LINE].column;
            printf("\033[33m[turn] type:%d phase:%d ref:%d mid:%d img_err:%.1f raw_d:%.1f "
                   "angle:%.1f max:%.1f p2:%d cool:%d\033[0m\r\n",
                   detour.type, detour.phase, detour.target_middle_column, middle_column,
                   differ.differ_far, differ.raw_delta, detour.gyro_angle,
                   period_max_angle, detour.keep_count, detour.exit_cool_count);
            printf("\033[33m[turn pid] outer{k:%.2f/%.3f/%.2f e:%.1f p:%.1f i:%.1f d:%.1f yaw_set:%.1f} "
                   "inner{k:%.2f/%.3f/%.2f yaw:%.1f e:%.1f p:%.1f i:%.1f d:%.1f steer:%.1f} "
                   "wheel{set:%.1f/%.1f act:%.1f/%.1f}\033[0m\r\n",
                   differ_dir_outer.Kp, differ_dir_outer.Ki, differ_dir_outer.Kd,
                   differ_dir_outer.err, differ_dir_outer.proportion, differ_dir_outer.integral,
                   differ_dir_outer.differential, differ_dir_outer.actual_out,
                   gyro_dir_inner.Kp, gyro_dir_inner.Ki, gyro_dir_inner.Kd,
                   gyro_dir_inner.actual, gyro_dir_inner.err, gyro_dir_inner.proportion,
                   gyro_dir_inner.integral, gyro_dir_inner.differential, gyro_dir_inner.actual_out,
                   left_speed.set, right_speed.set, left_speed.actual, right_speed.actual);
        }
        count = 0;
        period_max_angle = 0.0f;
    }
}
