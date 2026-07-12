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
// 函数简介  绕行转向前远端误差采样
// 参数说明  time  采样周期(有效检测次数)
// 返回参数  void
// 备注信息  从红色色块被检测到开始采样，直到模型给出识别结果
//-------------------------------------------------------------------------------------------------------------------
namespace
{
struct detour_far_error_stats_t
{
    bool active = false;
    uint32_t count = 0;
    double sum = 0.0;
    float min = 0.0f;
    float max = 0.0f;
    double profile_sum[DETOUR_PROFILE_COUNT] = {};
    float profile_min[DETOUR_PROFILE_COUNT] = {};
    float profile_max[DETOUR_PROFILE_COUNT] = {};
};

detour_far_error_stats_t detour_far_error_stats;
}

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

    const float error = differ.differ_far;
    if (!detour_far_error_stats.active)
    {
        detour_far_error_stats.active = true;
        detour_far_error_stats.count = 0;
        detour_far_error_stats.sum = 0.0;
        detour_far_error_stats.min = error;
        detour_far_error_stats.max = error;
        for (uint8_t i = 0; i < DETOUR_PROFILE_COUNT; i++)
        {
            const float column = middle_line.middle[55 + i * 5].column;
            detour_far_error_stats.profile_min[i] = column;
            detour_far_error_stats.profile_max[i] = column;
        }
    }
    detour_far_error_stats.sum += error;
    detour_far_error_stats.count++;
    if (error < detour_far_error_stats.min) detour_far_error_stats.min = error;
    if (error > detour_far_error_stats.max) detour_far_error_stats.max = error;
    for (uint8_t i = 0; i < DETOUR_PROFILE_COUNT; i++)
    {
        const float column = middle_line.middle[55 + i * 5].column;
        detour_far_error_stats.profile_sum[i] += column;
        if (column < detour_far_error_stats.profile_min[i]) detour_far_error_stats.profile_min[i] = column;
        if (column > detour_far_error_stats.profile_max[i]) detour_far_error_stats.profile_max[i] = column;
    }
}

//-------------------------------------------------------------------------------------------------------------------
// 函数简介  输出模型识别期间的远端误差统计
// 参数说明  result  模型识别结果
// 返回参数  void
// 备注信息  样本超过两个时去掉一个最大值和一个最小值后求平均
//-------------------------------------------------------------------------------------------------------------------
float debug_information::detour_turn_result_debug(uint8_t result, float *middle_profile)
{
    if (middle_profile != nullptr)
        memset(middle_profile, 0, sizeof(float) * DETOUR_PROFILE_COUNT);
    if (!detour_far_error_stats.active || result == 0)
        return 0.0f;

    double trimmed_sum = detour_far_error_stats.sum;
    uint32_t trimmed_count = detour_far_error_stats.count;
    if (trimmed_count > 2)
    {
        trimmed_sum -= detour_far_error_stats.min + detour_far_error_stats.max;
        trimmed_count -= 2;
    }
    const double average = trimmed_count > 0 ? trimmed_sum / trimmed_count : 0.0;
    if (middle_profile != nullptr && trimmed_count > 0)
    {
        for (uint8_t i = 0; i < DETOUR_PROFILE_COUNT; i++)
        {
            double profile_sum = detour_far_error_stats.profile_sum[i];
            if (detour_far_error_stats.count > 2)
                profile_sum -= detour_far_error_stats.profile_min[i] + detour_far_error_stats.profile_max[i];
            middle_profile[i] = (float)(profile_sum / trimmed_count);
        }
    }
    printf("\033[32m[red model far error] type:%u avg:%.2f samples:%u min:%.2f max:%.2f\033[0m\r\n",
           result, average, detour_far_error_stats.count,
           detour_far_error_stats.min, detour_far_error_stats.max);

    detour_far_error_stats = detour_far_error_stats_t{};
    return static_cast<float>(average);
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
                   "angle:%.1f max:%.1f prof:%.1f/%u p2:%d cool:%d\033[0m\r\n",
                   detour.type, detour.phase, detour.target_middle_column, middle_column,
                   differ.differ_far, differ.raw_delta, detour.gyro_angle,
                   period_max_angle, detour.return_profile_error, detour.return_profile_confirm_count,
                   detour.keep_count, detour.exit_cool_count);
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
