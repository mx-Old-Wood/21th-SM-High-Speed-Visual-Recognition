#include "detour.h"

detour_t detour;

void detour_t::clear_data(void)
{
    distance_count.store(0, std::memory_order_release);
    return_distance_done.store(false, std::memory_order_release);
    red_visible.store(false, std::memory_order_release);
    keep_count = 0;
    red_lost_count = 0;
    return_line_stable_count = 0;
}

void detour_t::reset_state(void)
{
    const bool last_active = active();
    if (last_active)
        exit_stop_guard_count = DETOUR_EXIT_MISJUDGE;
    phase.store(DETOUR_PHASE_NONE, std::memory_order_release);
    type.store(DETOUR_NONE, std::memory_order_release);
    exit_cool_count = DETOUR_EXIT_COOLDOWN;
    clear_data();
    stop.detect_RGB_red = false;
}

void detour_t::detour_turn_state(detour_type_t detail_type)
{
    exit_cool_count = 0;
    exit_stop_guard_count = 0;
    clear_data();
    red_visible.store(true, std::memory_order_release);
    phase.store(DETOUR_PHASE_TURN, std::memory_order_release);
    type.store(detail_type, std::memory_order_release);
    printf("[DETOUR] NONE -> TURN dir=%u\n", (unsigned int)detail_type);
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

void detour_t::accumulate_return_distance(int16_t left, int16_t right)
{
    if (phase.load(std::memory_order_acquire) != DETOUR_PHASE_RETURN)
        return;
    const int32_t left_step = (left > 0) ? left : 0;
    const int32_t right_step = (right > 0) ? right : 0;
    const int32_t step = left_step + right_step;
    if (step <= 0)
        return;
    const int32_t total = distance_count.fetch_add(step, std::memory_order_acq_rel) + step;
    if (total >= DETOUR_RETURN_DISTANCE)
        return_distance_done.store(true, std::memory_order_release);
}

void detour_t::tick_return(void)
{
    if (phase.load(std::memory_order_acquire) != DETOUR_PHASE_RETURN)
        return;
    if (return_distance_done.exchange(false, std::memory_order_acq_rel))
    {
        printf("[DETOUR] RETURN -> NONE reason=DISTANCE dist=%d\n",
               distance_count.load(std::memory_order_acquire));
        reset_state();
    }
}

void detour_t::tick_return_line(bool line_sample_valid)
{
    if (phase.load(std::memory_order_acquire) != DETOUR_PHASE_RETURN)
    {
        return_line_stable_count = 0;
        return;
    }

    const int32_t distance = distance_count.load(std::memory_order_acquire);
    if (distance < DETOUR_RETURN_LINE_MIN_DISTANCE || !line_sample_valid)
    {
        return_line_stable_count = 0;
        return;
    }

    if (return_line_stable_count < DETOUR_RETURN_LINE_STABLE_FRAME)
        return_line_stable_count++;
    if (return_line_stable_count < DETOUR_RETURN_LINE_STABLE_FRAME)
        return;

    printf("[DETOUR] RETURN -> NONE reason=LINE dist=%d stable=%u\n",
           distance, (unsigned int)return_line_stable_count);
    reset_state();
}

void detour_t::tick_phase(void)
{
    // TURN→KEEP: 色块连续丢失≥DETOUR_RED_LOST_FRAME帧才切，防止单帧误触
    if (phase.load(std::memory_order_acquire) == DETOUR_PHASE_TURN)
    {
        if (!red_visible.load(std::memory_order_acquire))
        {
            red_lost_count++;
            if (red_lost_count >= DETOUR_RED_LOST_FRAME)
            {
                phase.store(DETOUR_PHASE_KEEP, std::memory_order_release);
                keep_count = DETOUR_KEEP_FRAME;
                printf("[DETOUR] TURN -> KEEP dir=%u lost=%u\n",
                       (unsigned int)type.load(std::memory_order_acquire),
                       (unsigned int)red_lost_count);
            }
        }
        else
        {
            red_lost_count = 0;
        }
    }
    // KEEP→RETURN: 维持偏移20帧后进入回正
    if (phase.load(std::memory_order_acquire) == DETOUR_PHASE_KEEP)
    {
        keep_count--;
        if (keep_count == 0)
        {
            distance_count.store(0, std::memory_order_release);
            return_distance_done.store(false, std::memory_order_release);
            return_line_stable_count = 0;
            phase.store(DETOUR_PHASE_RETURN, std::memory_order_release);
            printf("[DETOUR] KEEP -> RETURN dir=%u\n",
                   (unsigned int)type.load(std::memory_order_acquire));
        }
    }
}
