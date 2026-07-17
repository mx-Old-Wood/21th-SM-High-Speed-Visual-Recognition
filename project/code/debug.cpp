#include "debug.h"
#include <atomic>

namespace
{
std::atomic<int32_t> detour_debug_gyro_x10{0};
std::atomic<int32_t> detour_debug_left_set_x10{0};
std::atomic<int32_t> detour_debug_right_set_x10{0};
std::atomic<int16_t> detour_debug_left_encoder{0};
std::atomic<int16_t> detour_debug_right_encoder{0};
}

void ModelChainProfiler::set_roi_result(ModelRoiResult result)
{
    (void)result;
}

void DetourChainProfiler::mark_red(int row, int col, int bottom, float area)
{
    (void)row;
    (void)col;
    (void)bottom;
    (void)area;
}

void DetourChainProfiler::mark_model_decide(uint8_t model, int frames, const char* reason)
{
    (void)model;
    (void)frames;
    (void)reason;
}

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
void debug_information::update_detour_control(float gyro_out, float left_set, float right_set,
                                              int16_t left_encoder, int16_t right_encoder)
{
    detour_debug_gyro_x10.store((int32_t)(gyro_out * 10.0f), std::memory_order_relaxed);
    detour_debug_left_set_x10.store((int32_t)(left_set * 10.0f), std::memory_order_relaxed);
    detour_debug_right_set_x10.store((int32_t)(right_set * 10.0f), std::memory_order_relaxed);
    detour_debug_left_encoder.store(left_encoder, std::memory_order_relaxed);
    detour_debug_right_encoder.store(right_encoder, std::memory_order_relaxed);
}

void debug_information::detour_debug(uint16_t time)
{
    static uint16_t count = 0;
    static bool last_middle_valid = false;
    static int16_t last_middle_column = START_MIDDLE_COLUMN;
    static int16_t max_middle_step = 0;

    if (detour.phase.load(std::memory_order_acquire) != DETOUR_PHASE_RETURN)
    {
        count = 0;
        last_middle_valid = false;
        max_middle_step = 0;
        return;
    }

    const uint8_t check_row = DETOUR_ANGLE_LINE;
    const bool middle_valid = middle_line.middle[check_row].flag == 1;
    const int16_t middle_column = middle_valid
                                ? middle_line.middle[check_row].column
                                : START_MIDDLE_COLUMN;
    if (middle_valid && last_middle_valid)
    {
        int16_t step = (int16_t)abs(middle_column - last_middle_column);
        if (step > max_middle_step)
            max_middle_step = step;
    }
    last_middle_valid = middle_valid;
    last_middle_column = middle_column;

    count++;
    if (time == 0 || count < time)
        return;

    uint8_t both_valid = 0;
    uint8_t width_valid = 0;
    for (uint8_t row = (DETOUR_ANGLE_LINE - 4); row <= DETOUR_ANGLE_LINE; row++)
    {
        if (boundary.left[row].flag != 1 || boundary.right[row].flag != 1)
            continue;
        both_valid++;
        int16_t width = (int16_t)boundary.right[row].column - (int16_t)boundary.left[row].column;
        if (abs(width - (int16_t)road_differ[row]) <= 10)
            width_valid++;
    }

    const int32_t gyro_x10 = detour_debug_gyro_x10.load(std::memory_order_relaxed);
    const int32_t left_set_x10 = detour_debug_left_set_x10.load(std::memory_order_relaxed);
    const int32_t right_set_x10 = detour_debug_right_set_x10.load(std::memory_order_relaxed);
    const int16_t left_encoder = detour_debug_left_encoder.load(std::memory_order_relaxed);
    const int16_t right_encoder = detour_debug_right_encoder.load(std::memory_order_relaxed);

    printf("[DETOUR RETURN] dist=%d line=%u/%u "
           "r60=L%d:%u R%d:%u M%d:%d mstep=%d "
           "diff=%.1f/%.1f gyro=%.1f wheel=%.1f/%.1f enc=%d/%d\n",
           detour.distance_count.load(std::memory_order_acquire),
           both_valid, width_valid,
           boundary.left[check_row].flag, boundary.left[check_row].column,
           boundary.right[check_row].flag, boundary.right[check_row].column,
           middle_valid ? 1 : 0, middle_column, max_middle_step,
           differ.differ_far, differ.raw_delta, gyro_x10 / 10.0f,
           left_set_x10 / 10.0f, right_set_x10 / 10.0f,
           left_encoder, right_encoder);

    count = 0;
    max_middle_step = 0;
}
