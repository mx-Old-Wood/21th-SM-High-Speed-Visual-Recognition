#include "detour.h"

detour_t detour;

void detour_t::clear_data(void)
{
    distance_count = 0;
    red_visible = false;
    keep_count = 0;
    red_lost_count = 0;
    return_trans_count = 0;
}

void detour_t::reset_state(void)
{
    const bool last_active = active();
    if (last_active)
        exit_stop_guard_count = DETOUR_EXIT_MISJUDGE;
    type = DETOUR_NONE;
    phase = DETOUR_PHASE_NONE;
    exit_cool_count = DETOUR_EXIT_COOLDOWN;
    detour_differ = 0.0f;
    clear_data();
    stop.detect_RGB_red = false;
}

void detour_t::detour_turn_state(detour_type_t detail_type)
{
    type = detail_type;
    phase = DETOUR_PHASE_TURN;
    exit_cool_count = 0;
    exit_stop_guard_count = 0;
    clear_data();
    red_visible = true;

    // 重置双环PID积分，避免旧正常循迹误差污染绕行阶段
    differ_dir_outer.integral = 0.0f;
    differ_dir_outer.last_err = 0.0f;
    gyro_dir_inner.integral = 0.0f;
    gyro_dir_inner.last_err = 0.0f;

    if (detail_type == DETOUR_STRAIGHT)
        reset_state();
}

void detour_t::tick_cool(void)
{
    if (exit_cool_count == 0) return;
    exit_cool_count--;
    if (exit_cool_count == 0)
        model_type = 0;
}

void detour_t::tick_stop_guard(void)
{
    if (exit_stop_guard_count > 0)
        exit_stop_guard_count--;
}

void detour_t::tick_return(void)
{
    if (phase != DETOUR_PHASE_RETURN) return;
    distance_count += (int32_t)(encoder.left + encoder.right);
    if (distance_count >= DETOUR_RETURN_DISTANCE)
        reset_state();
}

void detour_t::tick_phase(void)
{
    // TURN→KEEP: 色块连续丢失≥DETOUR_RED_LOST_FRAME帧才切，防止单帧误触
    if (phase == DETOUR_PHASE_TURN)
    {
        if (!red_visible)
        {
            red_lost_count++;
            if (red_lost_count >= DETOUR_RED_LOST_FRAME)
            {
                phase = DETOUR_PHASE_KEEP;
                keep_count = DETOUR_KEEP_FRAME;
            }
        }
        else
        {
            red_lost_count = 0;
        }
    }
    // KEEP→RETURN: 维持偏移后进入回正
    if (phase == DETOUR_PHASE_KEEP)
    {
        keep_count--;
        if (keep_count == 0)
        {
            phase = DETOUR_PHASE_RETURN;
            distance_count = 0;
            return_trans_count = 3; // 3帧渐变过渡(3×5ms=15ms)，KEEP偏差→中线偏差
        }
    }
}
