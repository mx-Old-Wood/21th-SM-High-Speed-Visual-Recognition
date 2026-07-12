#include "detour.h"
#include "debug.h"

DetourCtrl detour;

static bool detour_yaw_return_needed(void);
static float detour_outward_heading(void);
static bool detour_straight_heading_guard_needed(void);
static bool detour_force_return_needed(void);
static float detour_force_return_target(void);
static bool detour_counter_yaw_active(void);
static float detour_counter_yaw_target(void);
static float detour_counter_yaw_step(void);
static bool detour_yaw_return_finished(void);
static void detour_yaw_return_start_if_needed(void);
static float detour_yaw_return_limit_target(float target);
static float detour_apply_yaw_return_progress_limit(float planned);
static bool detour_pre_body_edge_target(float *target_col);
static float detour_finalize_target(float target);
static int16_t detour_current_red_bottom(void);

bool detour_is_active(void)
{
    return detour.state == DETOUR_PRE_AIM || detour.state == DETOUR_DETOURING;
}

static bool detour_red_risk_active(void)
{
    return stop.detect_RGB_red;
}

static uint8_t detour_red_risk_x(void)
{
    return model_control.block_x;
}

static uint8_t detour_red_risk_y(void)
{
    return model_control.block_y;
}

static const char* detour_target_source_name(void)
{
    switch ((DetourTargetSource)detour.target_source)
    {
    case DETOUR_TARGET_PRE_AIM:
        return "PRE";
    case DETOUR_TARGET_EDGE:
        return "EDGE";
    case DETOUR_TARGET_CORRIDOR:
        return "COR";
    case DETOUR_TARGET_CURVE:
        return "CURVE";
    case DETOUR_TARGET_CROSS_RETURN:
        return "CROSS";
    case DETOUR_TARGET_LONG_WHITE:
        return "LONG";
    case DETOUR_TARGET_RECOVER:
        return "REC";
    case DETOUR_TARGET_NONE:
    default:
        return "NONE";
    }
}

static float detour_speed_adapt_level(void)
{
    float speed = (constant_speed > 0) ? (float)constant_speed : (float)set_speed;
    float level = (speed - DETOUR_SPEED_ADAPT_BASE) / DETOUR_SPEED_ADAPT_STEP;
    if (level < 0.0f)
        level = 0.0f;
    if (level > DETOUR_SPEED_ADAPT_MAX_LEVEL)
        level = DETOUR_SPEED_ADAPT_MAX_LEVEL;
    return level;
}

static float detour_straight_heading_trigger(void)
{
    float trigger = DETOUR_STRAIGHT_HEADING_GUARD_TRIGGER -
                    detour_speed_adapt_level() * DETOUR_STRAIGHT_HEADING_SPEED_GAIN;
    if (trigger < DETOUR_STRAIGHT_HEADING_GUARD_MIN)
        trigger = DETOUR_STRAIGHT_HEADING_GUARD_MIN;
    return trigger;
}

static float detour_straight_heading_step(void)
{
    float step = DETOUR_STRAIGHT_HEADING_GUARD_STEP +
                 detour_speed_adapt_level() * DETOUR_STRAIGHT_HEADING_STEP_SPEED_GAIN;
    if (step > DETOUR_STRAIGHT_HEADING_GUARD_STEP_MAX)
        step = DETOUR_STRAIGHT_HEADING_GUARD_STEP_MAX;
    return step;
}

static float detour_pre_body_edge_step(void)
{
    float step = DETOUR_PRE_BODY_EDGE_STEP +
                 detour_speed_adapt_level() * DETOUR_PRE_BODY_EDGE_STEP_SPEED_GAIN;
    if (step > DETOUR_PRE_BODY_EDGE_STEP_MAX)
        step = DETOUR_PRE_BODY_EDGE_STEP_MAX;
    return step;
}

static bool detour_cut_out_fast_active(void)
{
    return detour.state == DETOUR_DETOURING &&
           detour.sub_phase == DETOUR_SUB_CUT_OUT_FAST &&
           !detour.front_clear &&
           !detour.body_clear;
}

static float detour_cut_out_edge_step(void)
{
    float step = DETOUR_CUT_OUT_EDGE_STEP +
                 detour_speed_adapt_level() * DETOUR_CUT_OUT_STEP_SPEED_GAIN;
    if (step > DETOUR_CUT_OUT_EDGE_STEP_MAX)
        step = DETOUR_CUT_OUT_EDGE_STEP_MAX;
    return step;
}

static float detour_pre_body_target_step(void)
{
    if (detour_cut_out_fast_active())
        return detour_cut_out_edge_step();
    return detour_pre_body_edge_step();
}

static float detour_pre_body_heading_return_step(void)
{
    float step = DETOUR_PRE_BODY_HEADING_RETURN_STEP +
                 detour_speed_adapt_level() * DETOUR_HOLD_YAW_ZERO_STEP_SPEED_GAIN;
    if (step > DETOUR_PRE_BODY_HEADING_RETURN_STEP_MAX)
        step = DETOUR_PRE_BODY_HEADING_RETURN_STEP_MAX;
    return step;
}

static float detour_hold_yaw_zero_heading(void)
{
    float heading = DETOUR_HOLD_YAW_ZERO_HEADING -
                    detour_speed_adapt_level() * DETOUR_HOLD_YAW_ZERO_SPEED_GAIN;
    if (heading < DETOUR_HOLD_YAW_ZERO_HEADING_MIN)
        heading = DETOUR_HOLD_YAW_ZERO_HEADING_MIN;
    return heading;
}

static float detour_hold_yaw_zero_step(void)
{
    float step = DETOUR_HOLD_YAW_ZERO_STEP +
                 detour_speed_adapt_level() * DETOUR_HOLD_YAW_ZERO_STEP_SPEED_GAIN;
    if (step > DETOUR_HOLD_YAW_ZERO_STEP_MAX)
        step = DETOUR_HOLD_YAW_ZERO_STEP_MAX;
    return step;
}

static float detour_return_search_drift(void)
{
    float step = DETOUR_RETURN_SEARCH_DRIFT +
                 detour_speed_adapt_level() * DETOUR_RETURN_SEARCH_SPEED_GAIN;
    if (step > DETOUR_RETURN_SEARCH_DRIFT_MAX)
        step = DETOUR_RETURN_SEARCH_DRIFT_MAX;
    return step;
}

static float detour_force_return_heading(void)
{
    float heading = DETOUR_FORCE_RETURN_HEADING -
                    detour_speed_adapt_level() * DETOUR_FORCE_RETURN_HEADING_SPEED_GAIN;
    if (heading < DETOUR_FORCE_RETURN_HEADING_MIN)
        heading = DETOUR_FORCE_RETURN_HEADING_MIN;
    return heading;
}

static float detour_force_return_step(void)
{
    float step = DETOUR_FORCE_RETURN_STEP +
                 detour_speed_adapt_level() * DETOUR_FORCE_RETURN_STEP_SPEED_GAIN;
    if (step > DETOUR_FORCE_RETURN_STEP_MAX)
        step = DETOUR_FORCE_RETURN_STEP_MAX;
    return step;
}

static int32_t detour_d_back_current(void)
{
    if (detour.state == DETOUR_DETOURING &&
        !detour.body_clear &&
        detour.red_guard_valid &&
        detour.red_guard_lost < DETOUR_YAW_GUARD_RELEASE_LOST_FRAMES)
    {
        return DETOUR_D_GUARD_BACK;
    }
    return DETOUR_D_BACK;
}

static int32_t detour_front_clear_dist_current(void)
{
    int32_t dist = DETOUR_D_OUT;
    if (detour.entry_near_red && dist < DETOUR_NEAR_RED_CLEAR_DIST)
        dist = DETOUR_NEAR_RED_CLEAR_DIST;
    return dist;
}

static void detour_clearance_update(void)
{
    if (detour.state != DETOUR_DETOURING)
        return;

    if (detour.body_clear)
    {
        detour.front_clear = true;
        return;
    }

    if (!detour.front_clear)
    {
        int32_t front_clear_dist = detour_front_clear_dist_current();
        int32_t min_clear_dist = DETOUR_FRONT_CLEAR_MIN_DIST;
        if (min_clear_dist < front_clear_dist)
            min_clear_dist = front_clear_dist;
        bool dist_clear = detour.encoder_dist >= front_clear_dist;
        bool lost_clear = detour.encoder_dist >= min_clear_dist &&
                          detour.red_guard_lost >= DETOUR_FRONT_CLEAR_LOST_FRAMES;
        bool heading_clear = detour.encoder_dist >= min_clear_dist &&
                             detour_outward_heading() >= DETOUR_FRONT_CLEAR_HEADING;
        if (dist_clear || lost_clear || heading_clear)
            detour.front_clear = true;
    }

    if (detour.encoder_dist < DETOUR_RED_PASS_MIN_DIST)
        return;

    if (detour.red_guard_valid &&
        detour.red_guard_lost >= DETOUR_RED_PASS_LOST_FRAMES)
    {
        detour.front_clear = true;
        if (detour_outward_heading() <= DETOUR_BODY_CLEAR_HEADING_MAX ||
            detour.encoder_dist >= DETOUR_BODY_CLEAR_FORCE_DIST)
        {
            detour.body_clear = true;
        }
        return;
    }

    if (detour.encoder_dist >= DETOUR_RED_PASS_FORCE_DIST &&
        detour_outward_heading() <= DETOUR_BODY_CLEAR_HEADING_MAX)
    {
        detour.front_clear = true;
        detour.body_clear = true;
    }
}

static bool detour_straight_red_guard_priority(void)
{
    return detour.state == DETOUR_DETOURING &&
           detour.scene == DETOUR_SCENE_STRAIGHT &&
           !detour.body_clear &&
           detour.red_guard_valid &&
           detour.red_guard_lost < DETOUR_YAW_GUARD_RELEASE_LOST_FRAMES &&
           detour.encoder_dist < detour_d_back_current();
}

static int32_t detour_d_exit_current(void)
{
    return DETOUR_D_EXIT;
}

static int32_t detour_d_force_exit_current(void)
{
    if (detour.state == DETOUR_DETOURING &&
        detour.body_clear &&
        detour.sub_phase == DETOUR_SUB_RETURN_HOME &&
        detour_outward_heading() > DETOUR_EXIT_HEADING_MAX)
    {
        return DETOUR_D_RETURN_FORCE_EXIT;
    }

    bool extended_exit = (detour.scene != DETOUR_SCENE_STRAIGHT) ||
                         detour.sub_phase == DETOUR_SUB_FRONT_CLEAR_HOLD ||
                         detour.yaw_return_active ||
                         detour.yaw_return_done ||
                         detour_yaw_return_needed();
    return extended_exit ? DETOUR_D_YAW_FORCE_EXIT : DETOUR_D_FORCE_EXIT;
}

static inline bool detour_in_recover_phase(void)
{
    if (!detour.locked_once)
        return false;
    if (detour.encoder_dist >= detour_d_back_current())
        return true;
    if (detour.lost_count >= DETOUR_RECOVER_LOST_TRIGGER)
        return true;
    if (detour.target_col <= 0.0f)
        return false;

    float center_bias = (detour.dir == 1)
                        ? (detour.target_col - (float)START_MIDDLE_COLUMN)
                        : ((float)START_MIDDLE_COLUMN - detour.target_col);
    return center_bias >= -DETOUR_RECOVER_CENTER_BAND;
}

static bool detour_middle_avg(int row_start, int row_end, float *avg)
{
    if (avg == nullptr)
        return false;

    if (row_start > row_end)
    {
        int temp = row_start;
        row_start = row_end;
        row_end = temp;
    }
    if (row_start < WANT_END_ROW) row_start = WANT_END_ROW;
    if (row_end > WANT_START_ROW) row_end = WANT_START_ROW;

    float sum = 0.0f;
    int count = 0;
    for (int row = row_start; row <= row_end; row++)
    {
        if (middle_line.middle[row].flag == 1)
        {
            sum += (float)middle_line.middle[row].column;
            count++;
        }
    }

    if (count < 3)
        return false;

    *avg = sum / (float)count;
    return true;
}

static float detour_middle_curve_score(void)
{
    float far_avg = detour.entry_mid_col;
    float near_avg = detour.entry_mid_col;
    int far_center = (int)differ.far;

    bool far_ok = detour_middle_avg(far_center - 4, far_center + 4, &far_avg);
    bool near_ok = detour_middle_avg(WANT_START_ROW - 12, WANT_START_ROW, &near_avg);
    if (!far_ok || !near_ok)
        return 0.0f;

    return far_avg - near_avg;
}

static float detour_entry_seed_from_track(uint8_t dir)
{
    float edge_sum = 0.0f;
    float width_sum = 0.0f;
    int edge_count = 0;
    int width_count = 0;
    int row_start = (int)differ.far;
    int row_end = row_start + DETOUR_ENTRY_SEED_ROWS;
    if (row_start < WANT_END_ROW) row_start = WANT_END_ROW;
    if (row_end > WANT_START_ROW + 1) row_end = WANT_START_ROW + 1;

    for (int row = row_start; row < row_end; row++)
    {
        if (dir == 1 && boundary.left[row].flag == 1)
        {
            edge_sum += (float)boundary.left[row].column;
            edge_count++;
        }
        else if (dir == 2 && boundary.right[row].flag == 1)
        {
            edge_sum += (float)boundary.right[row].column;
            edge_count++;
        }

        if (boundary.left[row].flag == 1 && boundary.right[row].flag == 1 && boundary.right[row].column > boundary.left[row].column)
        {
            width_sum += (float)(boundary.right[row].column - boundary.left[row].column);
            width_count++;
        }
    }

    if (edge_count > 0)
        return edge_sum / (float)edge_count;

    float half_width = (width_count > 0) ? (width_sum / (2.0f * (float)width_count)) : DETOUR_ENTRY_HALF_WIDTH;
    float seed = (dir == 1) ? (detour.entry_mid_col - half_width) : (detour.entry_mid_col + half_width);
    return limit_value(seed, (float)(RIGHT_BOUNDARY_COLUMN - 1), (float)(LEFT_BOUNDARY_COLUMN + 1));
}

static bool detour_target_returns_inward(float target)
{
    if (detour.dir == 1)
        return detour.target_col <= 0.0f || target > detour.target_col;
    if (detour.dir == 2)
        return detour.target_col <= 0.0f || target < detour.target_col;
    return false;
}

static float detour_counter_yaw_done_heading(void)
{
    float heading = DETOUR_COUNTER_YAW_DONE_HEADING -
                    detour_speed_adapt_level() * DETOUR_COUNTER_YAW_DONE_SPEED_GAIN;
    if (heading < DETOUR_COUNTER_YAW_DONE_HEADING_MIN)
        heading = DETOUR_COUNTER_YAW_DONE_HEADING_MIN;
    return heading;
}

static float detour_counter_yaw_bias(void)
{
    float outward = detour_outward_heading();
    float heading_excess = outward - detour_counter_yaw_done_heading();
    if (heading_excess < 0.0f)
        heading_excess = 0.0f;

    float bias = DETOUR_COUNTER_YAW_BIAS +
                 detour_speed_adapt_level() * DETOUR_COUNTER_YAW_BIAS_SPEED_GAIN +
                 heading_excess * DETOUR_COUNTER_YAW_BIAS_HEADING_GAIN;
    if (bias > DETOUR_COUNTER_YAW_BIAS_MAX)
        bias = DETOUR_COUNTER_YAW_BIAS_MAX;
    return bias;
}

static float detour_counter_yaw_step(void)
{
    float step = DETOUR_COUNTER_YAW_STEP +
                 detour_speed_adapt_level() * DETOUR_COUNTER_YAW_STEP_SPEED_GAIN;
    if (step > DETOUR_COUNTER_YAW_STEP_MAX)
        step = DETOUR_COUNTER_YAW_STEP_MAX;
    return step;
}

static float detour_clear_counter_step(void)
{
    float step = DETOUR_CLEAR_COUNTER_STEP +
                 detour_speed_adapt_level() * DETOUR_HOLD_YAW_ZERO_STEP_SPEED_GAIN;
    if (step > DETOUR_CLEAR_COUNTER_STEP_MAX)
        step = DETOUR_CLEAR_COUNTER_STEP_MAX;
    return step;
}

static float detour_parallel_hold_bias(void)
{
    float bias = DETOUR_PARALLEL_HOLD_BIAS +
                 detour_speed_adapt_level() * DETOUR_PARALLEL_HOLD_BIAS_SPEED_GAIN;
    if (bias > DETOUR_PARALLEL_HOLD_BIAS_MAX)
        bias = DETOUR_PARALLEL_HOLD_BIAS_MAX;
    return bias;
}

static float detour_inward_ref(void)
{
    return (detour.entry_mid_col > 0.0f) ? detour.entry_mid_col : (float)START_MIDDLE_COLUMN;
}

static float detour_inward_target(float bias)
{
    float ref = detour_inward_ref();
    float sign = (detour.dir == 1) ? 1.0f : -1.0f;
    return ref + sign * bias;
}

static float detour_counter_yaw_target(void)
{
    return detour_inward_target(detour_counter_yaw_bias());
}

static float detour_pre_body_out_limit(void)
{
    float start = DETOUR_PRE_BODY_OUT_START;
    float ramp_gain = DETOUR_PRE_BODY_OUT_RAMP;
    int32_t ramp_dist = DETOUR_PRE_BODY_OUT_RAMP_DIST;
    float max_limit = DETOUR_PRE_BODY_OUT_MAX;
    float heading_out = DETOUR_PRE_BODY_HEADING_OUT;

    if (detour.entry_near_red)
    {
        start = DETOUR_NEAR_PRE_BODY_OUT_START;
        ramp_gain = DETOUR_NEAR_PRE_BODY_OUT_RAMP;
        ramp_dist = DETOUR_NEAR_PRE_BODY_OUT_RAMP_DIST;
        max_limit = DETOUR_NEAR_PRE_BODY_OUT_MAX;
        heading_out = DETOUR_NEAR_PRE_BODY_HEADING_OUT;
    }

    float ramp = 0.0f;
    if (ramp_dist > 0)
    {
        ramp = (float)detour.encoder_dist / (float)ramp_dist;
        if (ramp > 1.0f)
            ramp = 1.0f;
        if (ramp < 0.0f)
            ramp = 0.0f;
    }

    float limit = start + ramp_gain * ramp;
    if (limit > max_limit)
        limit = max_limit;

    if (detour_outward_heading() >= DETOUR_PRE_BODY_HEADING_LIMIT &&
        limit > heading_out)
    {
        limit = heading_out;
    }

    return limit;
}

static float detour_parallel_hold_target(void)
{
    return detour_inward_target(detour_parallel_hold_bias());
}

static bool detour_counter_yaw_active(void)
{
    return detour.state == DETOUR_DETOURING &&
           detour.sub_phase == DETOUR_SUB_FRONT_CLEAR_HOLD &&
           detour.dir >= 1 && detour.dir <= 2;
}

static void detour_set_sub_phase(DetourSubPhase phase)
{
    if (detour.sub_phase == phase)
        return;

    detour.sub_phase = phase;
    detour.sub_phase_start_dist = detour.encoder_dist;
    if (phase == DETOUR_SUB_SIDE_PARALLEL)
        detour.parallel_target_col = detour_parallel_hold_target();
    else if (phase == DETOUR_SUB_FRONT_CLEAR_HOLD)
        detour.parallel_target_col = 0.0f;
}

static void detour_sub_phase_update(void)
{
    if (detour.state != DETOUR_DETOURING || detour.dir < 1 || detour.dir > 2)
        return;

    detour_clearance_update();
    float outward = detour_outward_heading();
    int32_t sub_dist = detour.encoder_dist - detour.sub_phase_start_dist;

    if (!detour.front_clear && detour.sub_phase > DETOUR_SUB_CUT_OUT_FAST)
    {
        detour_set_sub_phase(DETOUR_SUB_CUT_OUT_FAST);
        return;
    }

    if (!detour.body_clear && detour.sub_phase > DETOUR_SUB_FRONT_CLEAR_HOLD)
    {
        detour_set_sub_phase(DETOUR_SUB_FRONT_CLEAR_HOLD);
        return;
    }

    switch (detour.sub_phase)
    {
    case DETOUR_SUB_CUT_OUT_FAST:
        if (detour.front_clear)
        {
            detour_set_sub_phase(DETOUR_SUB_FRONT_CLEAR_HOLD);
        }
        break;

    case DETOUR_SUB_FRONT_CLEAR_HOLD:
        if (!detour.body_clear)
            break;

        sub_dist = detour.encoder_dist - detour.sub_phase_start_dist;
        if ((sub_dist >= DETOUR_COUNTER_YAW_MIN_DIST &&
             outward <= detour_counter_yaw_done_heading()) ||
            sub_dist >= DETOUR_COUNTER_YAW_MAX_DIST)
        {
            detour_set_sub_phase(DETOUR_SUB_SIDE_PARALLEL);
        }
        break;

    case DETOUR_SUB_SIDE_PARALLEL:
        if (!detour.body_clear)
        {
            detour_set_sub_phase(DETOUR_SUB_FRONT_CLEAR_HOLD);
            break;
        }

        if (sub_dist >= DETOUR_PARALLEL_HOLD_DIST ||
            detour.encoder_dist >= detour_d_back_current())
        {
            detour_set_sub_phase(DETOUR_SUB_YAW_RETURN);
        }
        break;

    case DETOUR_SUB_YAW_RETURN:
        if (!detour.body_clear)
        {
            detour_set_sub_phase(DETOUR_SUB_FRONT_CLEAR_HOLD);
            break;
        }
        if (!detour.yaw_return_active)
        {
            detour_yaw_return_start_if_needed();
        }
        if (!detour.yaw_return_active || detour_yaw_return_finished())
        {
            detour.yaw_return_active = false;
            detour.yaw_return_done = true;
            detour_set_sub_phase(DETOUR_SUB_RETURN_HOME);
        }
        break;

    case DETOUR_SUB_RETURN_HOME:
        if (!detour.body_clear)
            detour_set_sub_phase(DETOUR_SUB_FRONT_CLEAR_HOLD);
        break;

    default:
        break;
    }
}

static float detour_apply_inward_floor(float target, float inward_target)
{
    if (detour.dir == 1)
    {
        if (target < inward_target)
            target = inward_target;
    }
    else if (detour.dir == 2)
    {
        if (target > inward_target)
            target = inward_target;
    }
    return target;
}

static float detour_apply_pre_body_heading_cap(float target)
{
    if (detour.state != DETOUR_DETOURING ||
        detour.body_clear ||
        detour.dir < 1 || detour.dir > 2 ||
        detour.target_col <= 0.0f)
    {
        return target;
    }

    float outward = detour_outward_heading();
    bool guard_inward = detour.front_clear || outward >= DETOUR_PRE_BODY_HEADING_FREEZE;
    if (outward < DETOUR_PRE_BODY_HEADING_FREEZE)
    {
        if (!guard_inward)
            return target;
    }

    float current = detour.target_col;
    float ref = detour_inward_ref();

    if (outward >= DETOUR_PRE_BODY_HEADING_CRITICAL)
    {
        float critical_target = 0.0f;
        if (!detour.front_clear)
        {
            critical_target = (detour.dir == 1)
                              ? ((float)START_MIDDLE_COLUMN - DETOUR_FRONT_CUT_CRITICAL_DIFF)
                              : ((float)START_MIDDLE_COLUMN + DETOUR_FRONT_CUT_CRITICAL_DIFF);
        }
        else
        {
            critical_target = (detour.dir == 1)
                              ? (ref - DETOUR_PRE_BODY_CRITICAL_MARGIN)
                              : (ref + DETOUR_PRE_BODY_CRITICAL_MARGIN);
        }

        if (detour.dir == 1)
        {
            if (target < critical_target)
                target = critical_target;
        }
        else if (target > critical_target)
        {
            target = critical_target;
        }
    }
    else if (outward >= DETOUR_PRE_BODY_HEADING_FREEZE &&
        outward < DETOUR_PRE_BODY_HEADING_RETURN)
    {
        if (detour.dir == 1)
        {
            if (target < current)
                target = current;
        }
        else if (target > current)
        {
            target = current;
        }
    }
    else if (outward >= DETOUR_PRE_BODY_HEADING_RETURN)
    {
        float step = detour_pre_body_heading_return_step();
        if (detour.dir == 1)
        {
            float inward_target = current + step;
            if (inward_target > ref)
                inward_target = ref;
            if (target < inward_target)
                target = inward_target;
        }
        else
        {
            float inward_target = current - step;
            if (inward_target < ref)
                inward_target = ref;
            if (target > inward_target)
                target = inward_target;
        }
    }

    if (guard_inward)
    {
        float margin = detour.entry_near_red
                       ? DETOUR_NEAR_PRE_BODY_RETURN_MARGIN
                       : DETOUR_PRE_BODY_RETURN_MARGIN;
        if (detour.front_clear)
        {
            margin = detour.entry_near_red
                     ? DETOUR_FRONT_CLEAR_NEAR_BODY_MARGIN
                     : DETOUR_FRONT_CLEAR_BODY_MARGIN;
        }
        if (outward >= DETOUR_PRE_BODY_HEADING_CRITICAL)
            margin = detour.front_clear ? DETOUR_PRE_BODY_CRITICAL_MARGIN : 0.0f;
        float out_limit = detour_pre_body_out_limit();
        if (margin > out_limit)
            margin = out_limit;

        if (detour.front_clear && outward >= DETOUR_PRE_BODY_HEADING_FREEZE)
        {
            float hold_target = (detour.dir == 1) ? (ref - margin) : (ref + margin);
            if (detour.dir == 1)
            {
                if (target < hold_target)
                    target = hold_target;
            }
            else
            {
                if (target > hold_target)
                    target = hold_target;
            }
        }

        if (detour.dir == 1)
        {
            float inner_max = ref - margin;
            if (target > inner_max)
                target = inner_max;
        }
        else
        {
            float inner_min = ref + margin;
            if (target < inner_min)
                target = inner_min;
        }
    }

    if (outward >= DETOUR_PRE_BODY_YAW_GUARD_HEADING)
    {
        float yaw_margin = detour.entry_near_red
                           ? DETOUR_NEAR_PRE_BODY_YAW_GUARD_MARGIN
                           : DETOUR_PRE_BODY_YAW_GUARD_MARGIN;
        if (outward >= DETOUR_PRE_BODY_YAW_GUARD_STRONG_HEADING)
        {
            yaw_margin = detour.entry_near_red
                         ? DETOUR_NEAR_PRE_BODY_YAW_GUARD_STRONG_MARGIN
                         : DETOUR_PRE_BODY_YAW_GUARD_STRONG_MARGIN;
        }
        if (detour.front_clear)
        {
            float body_margin = detour.entry_near_red
                                ? DETOUR_FRONT_CLEAR_NEAR_BODY_MARGIN
                                : DETOUR_FRONT_CLEAR_BODY_MARGIN;
            if (yaw_margin < body_margin)
                yaw_margin = body_margin;
        }

        float out_limit = detour_pre_body_out_limit();
        if (yaw_margin > out_limit)
            yaw_margin = out_limit;

        float yaw_guard_target = (detour.dir == 1) ? (ref - yaw_margin) : (ref + yaw_margin);
        if (detour.red_guard_valid &&
            detour.red_guard_lost <= DETOUR_FRONT_CUT_RED_LOST_FRAMES)
        {
            int16_t clearance = DETOUR_CORRIDOR_CLEARANCE;
            if (detour.entry_near_red)
                clearance += DETOUR_NEAR_RED_EXTRA_CLEARANCE;
            if (detour.dir == 1)
            {
                float safe_max = (float)(detour.red_guard_left - clearance);
                if (yaw_guard_target > safe_max)
                    yaw_guard_target = safe_max;
            }
            else
            {
                float safe_min = (float)(detour.red_guard_right + clearance);
                if (yaw_guard_target < safe_min)
                    yaw_guard_target = safe_min;
            }
        }
        if (detour.dir == 1)
        {
            if (target < yaw_guard_target)
                target = yaw_guard_target;
        }
        else
        {
            if (target > yaw_guard_target)
                target = yaw_guard_target;
        }
        detour.pre_body_yaw_guard_active = true;
    }

    return target;
}

static float detour_front_cut_min_diff(void)
{
    if (detour.state != DETOUR_DETOURING ||
        detour.front_clear ||
        detour.body_clear ||
        detour.dir < 1 || detour.dir > 2 ||
        !detour.red_guard_valid ||
        detour.red_guard_lost > DETOUR_FRONT_CUT_RED_LOST_FRAMES ||
        detour_outward_heading() >= DETOUR_PRE_BODY_HEADING_CRITICAL)
    {
        return 0.0f;
    }

    float min_diff = detour.entry_cut_urgent ? DETOUR_FRONT_CUT_NEAR_MIN_DIFF
                                             : DETOUR_FRONT_CUT_MIN_DIFF;
    min_diff += detour_speed_adapt_level() * DETOUR_FRONT_CUT_SPEED_GAIN;
    if (min_diff > DETOUR_FRONT_CUT_MAX_DIFF)
        min_diff = DETOUR_FRONT_CUT_MAX_DIFF;
    if (min_diff < 0.0f)
        min_diff = 0.0f;
    return min_diff;
}

static float detour_front_cut_min_target(void)
{
    float min_diff = detour_front_cut_min_diff();
    if (min_diff <= 0.0f)
        return 0.0f;

    float target = (detour.dir == 1)
                   ? ((float)START_MIDDLE_COLUMN - min_diff)
                   : ((float)START_MIDDLE_COLUMN + min_diff);
    return limit_value(target, (float)(RIGHT_BOUNDARY_COLUMN - 1), (float)(LEFT_BOUNDARY_COLUMN + 1));
}

static float detour_apply_front_cut_min_target(float target)
{
    detour.front_cut_min_active = false;
    detour.front_cut_min_target = 0.0f;
    detour.front_cut_min_diff = 0.0f;

    float min_diff = detour_front_cut_min_diff();
    if (min_diff <= 0.0f)
        return target;

    float min_target = detour_front_cut_min_target();
    if (min_target <= 0.0f)
        return target;

    detour.front_cut_min_active = true;
    detour.front_cut_min_target = min_target;
    detour.front_cut_min_diff = min_diff;

    if (detour.dir == 1)
    {
        if (target > min_target)
            target = min_target;
    }
    else if (target < min_target)
    {
        target = min_target;
    }
    return target;
}

static float detour_apply_return_heading_cap(float target)
{
    if (detour.state != DETOUR_DETOURING ||
        !detour.body_clear ||
        detour.dir < 1 || detour.dir > 2 ||
        detour_outward_heading() < DETOUR_RETURN_HEADING_LIMIT)
    {
        return target;
    }

    float ref = detour_inward_ref();
    int32_t progress_dist = 0;
    if (detour.yaw_return_start_dist > 0)
        progress_dist = detour.encoder_dist - detour.yaw_return_start_dist;
    else
        progress_dist = detour.encoder_dist - detour.sub_phase_start_dist;
    if (progress_dist < 0)
        progress_dist = 0;

    float release = 0.0f;
    if (DETOUR_RETURN_HEADING_BAND_DIST > 0)
        release = (float)progress_dist / (float)DETOUR_RETURN_HEADING_BAND_DIST;
    float band = DETOUR_RETURN_HEADING_BAND +
                 release * DETOUR_RETURN_HEADING_BAND_GAIN;
    if (band > DETOUR_RETURN_HEADING_BAND_MAX)
        band = DETOUR_RETURN_HEADING_BAND_MAX;

    if (detour.dir == 1)
    {
        float max_target = ref + band;
        if (target > max_target)
            target = max_target;
    }
    else
    {
        float min_target = ref - band;
        if (target < min_target)
            target = min_target;
    }

    return target;
}

static float detour_apply_sub_phase_target(float planned)
{
    if (detour.state != DETOUR_DETOURING || detour.dir < 1 || detour.dir > 2)
        return planned;

    if (detour.sub_phase == DETOUR_SUB_FRONT_CLEAR_HOLD)
    {
        if (detour.body_clear)
        {
            planned = detour_apply_inward_floor(planned, detour_counter_yaw_target());
            planned = detour_apply_return_heading_cap(planned);
        }
        else if (detour.front_clear)
        {
            planned = detour_apply_pre_body_heading_cap(planned);
        }
    }
    else if (detour.sub_phase == DETOUR_SUB_SIDE_PARALLEL)
    {
        if (!detour.body_clear)
            return planned;

        float target = detour.parallel_target_col;
        if (target <= 0.0f)
            target = detour_parallel_hold_target();
        planned = detour_apply_inward_floor(planned, target);
        planned = detour_apply_return_heading_cap(planned);
    }
    else if (detour.sub_phase == DETOUR_SUB_YAW_RETURN)
    {
        planned = detour_apply_yaw_return_progress_limit(planned);
        planned = detour_apply_return_heading_cap(planned);
    }
    else if (detour.sub_phase == DETOUR_SUB_RETURN_HOME &&
             (detour.force_return_active || detour_force_return_needed()))
    {
        planned = detour_apply_inward_floor(planned, detour_force_return_target());
        planned = detour_apply_return_heading_cap(planned);
    }

    return planned;
}

static float detour_apply_sub_phase_hard_limit(float target)
{
    if (detour.state != DETOUR_DETOURING ||
        detour.dir < 1 || detour.dir > 2)
    {
        return target;
    }

    if (!detour.body_clear)
    {
        return detour_apply_pre_body_heading_cap(target);
    }

    if (detour.sub_phase == DETOUR_SUB_FRONT_CLEAR_HOLD)
        return detour_apply_return_heading_cap(
            detour_apply_inward_floor(target, detour_counter_yaw_target()));
    if (detour.sub_phase == DETOUR_SUB_SIDE_PARALLEL)
        return detour_apply_return_heading_cap(
            detour_apply_inward_floor(target, detour_parallel_hold_target()));
    if (detour.sub_phase == DETOUR_SUB_YAW_RETURN)
        return detour_apply_return_heading_cap(
            detour_yaw_return_limit_target(target));
    if (detour.force_return_active || detour_force_return_needed())
        return detour_apply_return_heading_cap(
            detour_apply_inward_floor(target, detour_force_return_target()));
    return detour_apply_return_heading_cap(target);
}

static const char* detour_phase_name(void)
{
    if (detour.state == DETOUR_PRE_AIM)
        return "PRE_AIM";
    if (!detour.locked_once)
        return "PRELOCK";
    switch (detour.sub_phase)
    {
    case DETOUR_SUB_CUT_OUT_FAST:
        return "CUT_OUT";
    case DETOUR_SUB_FRONT_CLEAR_HOLD:
        if (!detour.body_clear)
            return detour.front_clear ? "FRONT_CLEAR" : "CUT_OUT";
        return "COUNTER";
    case DETOUR_SUB_SIDE_PARALLEL:
        return "PARALLEL";
    case DETOUR_SUB_YAW_RETURN:
        return "YAW_RETURN";
    case DETOUR_SUB_RETURN_HOME:
        return "RETURN";
    default:
        break;
    }
    return "OVERRUN";
}

struct DetourWhiteRun
{
    uint8_t left_col;
    uint8_t right_col;
};

struct DetourRedBox
{
    bool valid;
    int16_t left;
    int16_t right;
    int16_t top;
    int16_t bottom;
    int16_t mid;
};

static float detour_step_to_ref(float current, float ref, float max_step);
static float detour_curve_track_ref(void);
static DetourRedBox detour_red_box_half(void);

static uint8_t detour_scan_row_runs(uint8_t row, DetourWhiteRun *segments, uint8_t max_segments)
{
    uint8_t count = 0;
    int col = LEFT_BOUNDARY_COLUMN + 1;
    const int col_end = RIGHT_BOUNDARY_COLUMN - 1;

    while (col <= col_end)
    {
        while (col <= col_end && image_buffer[row][col] != WHITE)
            col++;
        if (col > col_end)
            break;

        const int run_left = col;
        int last_white = col;
        int gap = 0;
        col++;

        while (col <= col_end)
        {
            if (image_buffer[row][col] == WHITE)
            {
                last_white = col;
                gap = 0;
                col++;
                continue;
            }

            gap++;
            if (gap <= DETOUR_RUN_BRIDGE)
            {
                col++;
                continue;
            }
            break;
        }

        const int run_right = last_white;
        const int run_width = run_right - run_left + 1;
        if (run_width >= DETOUR_RUN_MIN_LEN && count < max_segments)
        {
            segments[count].left_col = (uint8_t)run_left;
            segments[count].right_col = (uint8_t)run_right;
            count++;
        }

        col = run_right + 1;
    }

    return count;
}

static bool detour_runs_overlap(const DetourWhiteRun &a, const DetourWhiteRun &b, int16_t margin)
{
    return ((int16_t)a.left_col <= (int16_t)b.right_col + margin) &&
           ((int16_t)b.left_col <= (int16_t)a.right_col + margin);
}

static bool detour_pick_anchor_run(DetourWhiteRun *anchor)
{
    if (anchor == nullptr)
        return false;

    int row_start = WANT_START_ROW;
    int row_end = WANT_START_ROW - DETOUR_TRACK_ANCHOR_ROWS + 1;
    if (row_end < WANT_END_ROW)
        row_end = WANT_END_ROW;

    float best_score = -1.0e9f;
    bool found = false;

    for (int row = row_start; row >= row_end; row--)
    {
        DetourWhiteRun runs[12];
        uint8_t count = detour_scan_row_runs((uint8_t)row, runs, 12);
        for (uint8_t i = 0; i < count; i++)
        {
            int16_t width = (int16_t)runs[i].right_col - (int16_t)runs[i].left_col + 1;
            if (width < DETOUR_CORRIDOR_MIN_WIDTH)
                continue;

            float center_col = ((float)runs[i].left_col + (float)runs[i].right_col) * 0.5f;
            bool contains_center = runs[i].left_col <= START_MIDDLE_COLUMN &&
                                   runs[i].right_col >= START_MIDDLE_COLUMN;
            float score = (contains_center ? 80.0f : 0.0f)
                          - fabsf(center_col - (float)START_MIDDLE_COLUMN)
                          + (float)width * DETOUR_RUN_WIDTH_GAIN;

            if (!found || score > best_score)
            {
                found = true;
                best_score = score;
                *anchor = runs[i];
            }
        }
    }

    return found;
}

static uint8_t detour_filter_connected_runs(uint8_t row_start, uint8_t row_end,
                                            DetourWhiteRun rows[][12],
                                            uint8_t row_run_count[],
                                            bool connected[][12],
                                            uint8_t max_rows)
{
    if (row_start < row_end)
    {
        uint8_t temp = row_start;
        row_start = row_end;
        row_end = temp;
    }

    DetourWhiteRun anchor;
    if (!detour_pick_anchor_run(&anchor))
        return 0;

    uint8_t row_count = 0;
    DetourWhiteRun prev_runs[12];
    uint8_t prev_count = 1;
    prev_runs[0] = anchor;

    for (int row = row_start; row >= row_end && row_count < max_rows; row--)
    {
        uint8_t count = detour_scan_row_runs((uint8_t)row, rows[row_count], 12);
        row_run_count[row_count] = count;

        for (uint8_t i = 0; i < 12; i++)
            connected[row_count][i] = false;

        DetourWhiteRun next_runs[12];
        uint8_t next_count = 0;

        for (uint8_t i = 0; i < count; i++)
        {
            bool ok = false;
            for (uint8_t j = 0; j < prev_count; j++)
            {
                if (detour_runs_overlap(rows[row_count][i], prev_runs[j], DETOUR_TRACK_OVERLAP_MARGIN))
                {
                    ok = true;
                    break;
                }
            }

            connected[row_count][i] = ok;
            if (ok && next_count < 12)
                next_runs[next_count++] = rows[row_count][i];
        }

        if (next_count > 0)
        {
            for (uint8_t i = 0; i < next_count; i++)
                prev_runs[i] = next_runs[i];
            prev_count = next_count;
        }

        row_count++;
    }

    return row_count;
}

static bool detour_white_center_col(float *white_center)
{
    DetourWhiteRun connected_rows[ROW][12];
    uint8_t run_counts[ROW];
    bool connected[ROW][12];
    uint8_t row_count = detour_filter_connected_runs((uint8_t)WANT_START_ROW, (uint8_t)WANT_END_ROW,
                                                     connected_rows, run_counts, connected, ROW);

    float weighted_sum = 0.0f;
    float weight_sum = 0.0f;
    float last_center = (float)START_MIDDLE_COLUMN;
    uint8_t valid_rows = 0;

    for (uint8_t row_idx = 0; row_idx < row_count; row_idx++)
    {
        uint8_t run_count = run_counts[row_idx];
        bool found = false;
        float best_score = -1.0e9f;
        int16_t best_width = 0;
        float best_center = last_center;

        for (uint8_t i = 0; i < run_count; i++)
        {
            if (!connected[row_idx][i])
                continue;

            int16_t width = (int16_t)connected_rows[row_idx][i].right_col -
                            (int16_t)connected_rows[row_idx][i].left_col + 1;
            if (width < DETOUR_CORRIDOR_MIN_WIDTH)
                continue;

            float middle_line = ((float)connected_rows[row_idx][i].left_col +
                            (float)connected_rows[row_idx][i].right_col) * 0.5f;
            float score = -fabsf(middle_line - last_center) + (float)width * DETOUR_RUN_WIDTH_GAIN;
            if (!found || score > best_score)
            {
                found = true;
                best_score = score;
                best_width = width;
                best_center = middle_line;
            }
        }

        if (found)
        {
            weighted_sum += best_center * (float)best_width;
            weight_sum += (float)best_width;
            last_center = best_center;
            valid_rows++;
        }
    }

    if (valid_rows < DETOUR_TRACK_CENTER_MIN_ROWS || weight_sum <= 0.0f)
    {
        if (white_center != nullptr)
            *white_center = (float)START_MIDDLE_COLUMN;
        return false;
    }

    float center_col = weighted_sum / weight_sum;
    if (white_center != nullptr)
        *white_center = center_col;
    return true;
}

static float detour_white_center_score(float *white_center)
{
    float center_col = (float)START_MIDDLE_COLUMN;
    if (!detour_white_center_col(&center_col))
    {
        if (white_center != nullptr)
            *white_center = center_col;
        return 0.0f;
    }

    if (white_center != nullptr)
        *white_center = center_col;
    return (center_col - (float)START_MIDDLE_COLUMN) * DETOUR_WHITE_SCORE_GAIN;
}

static float detour_curve_score_at_entry(float *white_center)
{
    return detour_middle_curve_score() + detour_white_center_score(white_center);
}

static uint8_t detour_branch_score_at_entry(uint8_t *branch_rows)
{
    uint8_t rows = 0;
    uint8_t score = 0;
    int row_start = WANT_START_ROW;
    int row_end = WANT_END_ROW;

    DetourWhiteRun connected_rows[ROW][12];
    uint8_t run_counts[ROW];
    bool connected[ROW][12];
    uint8_t connected_count = detour_filter_connected_runs((uint8_t)row_start, (uint8_t)row_end,
                                                           connected_rows, run_counts, connected, ROW);

    for (uint8_t row_idx = 0; row_idx < connected_count; row_idx++)
    {
        uint8_t count = run_counts[row_idx];
        uint8_t wide_count = 0;

        for (uint8_t i = 0; i < count; i++)
        {
            if (!connected[row_idx][i])
                continue;

            int16_t width = (int16_t)connected_rows[row_idx][i].right_col -
                            (int16_t)connected_rows[row_idx][i].left_col + 1;
            if (width >= DETOUR_CORRIDOR_MIN_WIDTH)
                wide_count++;
        }

        if (wide_count >= 2)
        {
            rows++;
            score += (uint8_t)(wide_count - 1);
        }
    }

    if (branch_rows != nullptr)
        *branch_rows = rows;
    return score;
}

static DetourScene detour_classify_scene(uint8_t dir, float curve_score,
                                         uint8_t branch_rows, uint8_t branch_score)
{
    bool outer = ((dir == 1 && curve_score > 0.0f) ||
                  (dir == 2 && curve_score < 0.0f));
    bool weak_outer = outer && fabsf(curve_score) >= DETOUR_OUTER_WEAK_THRESHOLD;
    bool branch_curve = branch_rows >= DETOUR_BRANCH_ROWS_CURVE ||
                        branch_score >= DETOUR_BRANCH_SCORE_CURVE;

    if (weak_outer)
    {
        bool cross_like = branch_rows >= DETOUR_BRANCH_ROWS_CROSS &&
                          branch_score >= DETOUR_BRANCH_SCORE_CROSS;
        if (!cross_like && branch_curve &&
            fabsf(curve_score) >= DETOUR_CROSS_STRONG_SCORE)
        {
            cross_like = true;
        }
        if (cross_like)
            return DETOUR_SCENE_CROSS_OUTER;
        if (branch_curve)
#if DETOUR_DISABLE_HAIRPIN == 1
            return DETOUR_SCENE_STRAIGHT;
#else
            return DETOUR_SCENE_HAIRPIN_OUTER;
#endif
        if (fabsf(curve_score) >= DETOUR_HAIRPIN_FREE_SCORE)
#if DETOUR_DISABLE_HAIRPIN == 1
            return DETOUR_SCENE_STRAIGHT;
#else
            return DETOUR_SCENE_HAIRPIN_OUTER;
#endif
        return DETOUR_SCENE_STRAIGHT;
    }

#if DETOUR_DISABLE_HAIRPIN == 0
    if (outer && branch_curve && fabsf(curve_score) >= DETOUR_OUTER_WEAK_THRESHOLD &&
        (Red.area >= DETOUR_HAIRPIN_BRANCH_AREA_MIN || branch_rows >= DETOUR_BRANCH_ROWS_CURVE + 2))
        return DETOUR_SCENE_HAIRPIN_OUTER;
#endif

    if (fabsf(curve_score) < DETOUR_CURVE_THRESHOLD)
        return DETOUR_SCENE_STRAIGHT;

    return outer ? DETOUR_SCENE_OUTER_CURVE : DETOUR_SCENE_INNER_CURVE;
}

static int16_t detour_element_cross_blank_height(void)
{
    int16_t blank = crossroad.left_blank_height;
    if (crossroad.right_blank_height > blank)
        blank = crossroad.right_blank_height;
    return blank;
}

static bool detour_element_cross_confirmed(uint8_t branch_rows, uint8_t branch_score)
{
    bool cross_event = crossroad.cross_type() ||
                       crossroad.left_type() ||
                       crossroad.right_type();
    if (!cross_event)
        return false;

    int16_t blank = detour_element_cross_blank_height();
    bool branch_confirm = branch_rows >= DETOUR_ELEMENT_CROSS_BRANCH_ROWS ||
                          branch_score >= DETOUR_ELEMENT_CROSS_BRANCH_SCORE;
    bool blank_confirm = blank >= DETOUR_ELEMENT_CROSS_BLANK_HEIGHT;
    bool both_edge_valid = (boundary.left[differ.far].flag == 1 &&
                            boundary.right[differ.far].flag == 1);
    bool stable_straight = both_edge_valid &&
                           branch_rows <= DETOUR_ELEMENT_CROSS_STABLE_BRANCH_MAX &&
                           branch_score <= DETOUR_ELEMENT_CROSS_STABLE_BRANCH_MAX &&
                           !blank_confirm;

    return (branch_confirm || blank_confirm) && !stable_straight;
}

static const char* detour_scene_name(void)
{
    switch (detour.scene)
    {
    case DETOUR_SCENE_INNER_CURVE:
        return "INNER";
    case DETOUR_SCENE_OUTER_CURVE:
        return "OUTER";
    case DETOUR_SCENE_HAIRPIN_OUTER:
        return "HAIRPIN";
    case DETOUR_SCENE_CROSS_OUTER:
        return "CROSS";
    default:
        return "STRAIGHT";
    }
}

static const char* detour_pre_aim_exit_name(void)
{
    switch (detour.pre_aim_exit_reason)
    {
    case 1:
        return "YAW";
    case 2:
        return "DIST";
    case 3:
        return "SKIP";
    default:
        return "NONE";
    }
}

static bool detour_strong_outer_scene(void)
{
    return (detour.scene == DETOUR_SCENE_OUTER_CURVE ||
            detour.scene == DETOUR_SCENE_HAIRPIN_OUTER ||
            detour.scene == DETOUR_SCENE_CROSS_OUTER) &&
           fabsf(detour.entry_curve_score) >= DETOUR_STRONG_OUTER_SCORE;
}

static float detour_pre_aim_diff_abs(void)
{
    return detour_strong_outer_scene() ? DETOUR_STRONG_OUTER_PRE_DIFF : DETOUR_PRE_AIM_DIFF;
}

static float detour_pre_aim_yaw_abs(void)
{
    return detour_strong_outer_scene() ? DETOUR_STRONG_OUTER_PRE_YAW : DETOUR_PRE_AIM_YAW;
}

static bool detour_red_too_near_for_pre_aim(void)
{
    DetourRedBox red = detour_red_box_half();
    return red.valid && red.bottom >= DETOUR_NEAR_RED_BOTTOM_ROW;
}

static int16_t detour_current_red_bottom(void)
{
    DetourRedBox red = detour_red_box_half();
    if (red.valid)
        return red.bottom;
    return 0;
}

static bool detour_near_red_cutout_active(void)
{
    return detour.state == DETOUR_DETOURING &&
           detour.entry_near_red &&
           !detour.body_clear &&
           detour.encoder_dist < DETOUR_NEAR_RED_CLEAR_DIST;
}

bool detour_cut_out_early_active(void)
{
    return detour.state == DETOUR_DETOURING &&
           detour.sub_phase == DETOUR_SUB_CUT_OUT_FAST &&
           !detour.front_clear &&
           !detour.body_clear &&
           detour.encoder_dist < DETOUR_CUT_OUT_EARLY_DIST &&
           detour_outward_heading() < DETOUR_CUT_OUT_EARLY_YAW;
}

float detour_apply_yaw_safety_differ(float differ_out, float set_speed)
{
    if (detour.state != DETOUR_DETOURING ||
        detour.body_clear ||
        detour.dir < 1 || detour.dir > 2)
    {
        return differ_out;
    }

    float outward = detour_outward_heading();
    if (outward < DETOUR_PRE_BODY_YAW_RATE_LIMIT_HEADING)
        return differ_out;

    float outward_sign = (detour.dir == 1) ? 1.0f : -1.0f;
    bool still_turning_outward = (differ_out * outward_sign) > 0.0f;
    if (still_turning_outward)
        differ_out = 0.0f;

    if (outward >= DETOUR_PRE_BODY_YAW_REVERSE_HEADING)
    {
        float reverse = set_speed * DETOUR_PRE_BODY_YAW_REVERSE_DIFF_RATIO;
        if (reverse < DETOUR_PRE_BODY_YAW_REVERSE_DIFF_MIN)
            reverse = DETOUR_PRE_BODY_YAW_REVERSE_DIFF_MIN;
        float reverse_differ = -outward_sign * reverse;
        if ((differ_out * outward_sign) >= 0.0f ||
            fabsf(reverse_differ) > fabsf(differ_out))
        {
            differ_out = reverse_differ;
        }
    }

    return differ_out;
}

static bool detour_is_outer_scene(void)
{
    return detour.scene == DETOUR_SCENE_OUTER_CURVE ||
           detour.scene == DETOUR_SCENE_HAIRPIN_OUTER ||
           detour.scene == DETOUR_SCENE_CROSS_OUTER;
}

static float detour_outer_guard_limit(void)
{
    if (detour.scene == DETOUR_SCENE_CROSS_OUTER)
        return DETOUR_CROSS_OUTER_LIMIT;
    if (detour.scene == DETOUR_SCENE_HAIRPIN_OUTER)
        return DETOUR_HAIRPIN_OUTER_LIMIT;
    return DETOUR_OUTER_GUARD_LIMIT;
}

static float detour_guard_white_blend(void)
{
    if (detour.scene == DETOUR_SCENE_CROSS_OUTER)
        return DETOUR_CROSS_WHITE_BLEND;
    if (detour.scene == DETOUR_SCENE_HAIRPIN_OUTER)
        return DETOUR_HAIRPIN_WHITE_BLEND;
    return DETOUR_GUARD_WHITE_BLEND;
}

static float detour_curve_target_limit(void)
{
    if (detour.scene == DETOUR_SCENE_HAIRPIN_OUTER)
        return DETOUR_HAIRPIN_OUTER_LIMIT;
    if (detour.scene == DETOUR_SCENE_CROSS_OUTER)
    {
        if (detour.encoder_dist >= detour_d_back_current())
            return DETOUR_CROSS_RETURN_OUT_LIMIT;
        return DETOUR_CROSS_OUTER_LIMIT;
    }
    return DETOUR_CURVE_TARGET_LIMIT;
}

static bool detour_pick_lane_segment(const DetourWhiteRun *segments, uint8_t count,
                                     uint8_t dir, float guide_col, uint8_t *hit_col)
{
    if (count == 0)
        return false;

    float best_score = -1.0e9f;
    bool found = false;

    for (uint8_t i = 0; i < count; i++)
    {
        uint8_t edge_col = (dir == 1) ? segments[i].left_col : segments[i].right_col;
        float width = (float)(segments[i].right_col - segments[i].left_col + 1);
        float score = -fabsf((float)edge_col - guide_col) + width * DETOUR_RUN_WIDTH_GAIN;

        if ((dir == 1 && edge_col >= START_MIDDLE_COLUMN) ||
            (dir == 2 && edge_col <= START_MIDDLE_COLUMN))
        {
            score -= DETOUR_RUN_SIDE_PENALTY;
        }

        if (!found || score > best_score)
        {
            best_score = score;
            *hit_col = edge_col;
            found = true;
        }
    }

    return found;
}

static DetourRedBox detour_red_box_half(void)
{
    DetourRedBox box = {false, 0, 0, 0, 0, 0};
    if (!stop.detect_RGB_red)
        return box;

    if (!Red.found || Red.bounding_box.width <= 0 || Red.bounding_box.height <= 0)
    {
        if (model_control.block_x <= LEFT_BOUNDARY_COLUMN || model_control.block_x >= RIGHT_BOUNDARY_COLUMN)
            return box;

        box.left = (int16_t)model_control.block_x - DETOUR_RED_FALLBACK_HALF_WIDTH;
        box.right = (int16_t)model_control.block_x + DETOUR_RED_FALLBACK_HALF_WIDTH;
        box.top = (int16_t)model_control.block_y - DETOUR_RED_FALLBACK_HALF_WIDTH;
        box.bottom = (int16_t)model_control.block_y + DETOUR_RED_FALLBACK_HALF_WIDTH;
    }
    else
    {
        box.left = Red.bounding_box.x / 2;
        box.right = (Red.bounding_box.x + Red.bounding_box.width) / 2;
        box.top = Red.bounding_box.y / 2;
        box.bottom = (Red.bounding_box.y + Red.bounding_box.height) / 2;
    }

    if (box.left < LEFT_BOUNDARY_COLUMN) box.left = LEFT_BOUNDARY_COLUMN;
    if (box.right > RIGHT_BOUNDARY_COLUMN) box.right = RIGHT_BOUNDARY_COLUMN;
    if (box.top < WANT_END_ROW) box.top = WANT_END_ROW;
    if (box.bottom > WANT_START_ROW) box.bottom = WANT_START_ROW;
    if (box.right <= box.left || box.bottom < box.top)
        return box;

    box.mid = (box.left + box.right) / 2;
    box.valid = true;
    return box;
}

static int16_t detour_corridor_clearance(void)
{
    int16_t clearance = DETOUR_CORRIDOR_CLEARANCE;
    if (detour_near_red_cutout_active())
        clearance += DETOUR_NEAR_RED_EXTRA_CLEARANCE;
    return clearance;
}

static int16_t detour_red_guard_clearance(void)
{
    if (detour.scene == DETOUR_SCENE_HAIRPIN_OUTER)
        return DETOUR_HAIRPIN_RED_CLEARANCE;
    if (detour.scene == DETOUR_SCENE_CROSS_OUTER)
        return DETOUR_CROSS_RED_CLEARANCE;

    int16_t clearance = DETOUR_RED_GUARD_CLEARANCE;
    if (detour_is_outer_scene())
    {
        float curve_over = fabsf(detour.entry_curve_score) - DETOUR_CURVE_THRESHOLD;
        if (curve_over > 0.0f)
        {
            int16_t extra = (int16_t)(curve_over * DETOUR_RED_GUARD_CURVE_GAIN + 0.5f);
            if (extra > DETOUR_RED_GUARD_CURVE_MAX)
                extra = DETOUR_RED_GUARD_CURVE_MAX;
            clearance += extra;
        }
    }
    if (detour_near_red_cutout_active())
        clearance += DETOUR_NEAR_RED_EXTRA_CLEARANCE;
    return clearance;
}

static void detour_red_guard_reset(void)
{
    detour.red_guard_valid = false;
    detour.front_clear = false;
    detour.body_clear = false;
    detour.red_guard_left = 0;
    detour.red_guard_right = 0;
    detour.red_guard_lost = 0;
    detour.red_guard_clamped = false;
    detour.red_guard_before = 0.0f;
    detour.red_guard_white_ok = false;
    detour.red_guard_white_rows = 0;
    detour.red_guard_white_target = 0.0f;
    detour.red_guard_outer_limited = false;
    detour.red_guard_outer_before = 0.0f;
    detour.red_guard_conflict = false;
    detour.red_guard_released = false;
}

static void detour_red_guard_update(void)
{
    DetourRedBox red = detour_red_box_half();
    detour.red_guard_clamped = false;
    detour.red_guard_before = detour.target_col;
    detour.red_guard_white_ok = false;
    detour.red_guard_white_rows = 0;
    detour.red_guard_white_target = 0.0f;
    detour.red_guard_outer_limited = false;
    detour.red_guard_outer_before = detour.target_col;
    detour.red_guard_released = false;

    if (red.valid)
    {
        detour.red_guard_valid = true;
        detour.red_guard_left = red.left;
        detour.red_guard_right = red.right;
        detour.red_guard_lost = 0;
        detour_clearance_update();
        return;
    }

    if (!detour.red_guard_valid)
    {
        detour_clearance_update();
        return;
    }

    if (detour.red_guard_lost < DETOUR_RED_GUARD_LOST_FRAMES)
    {
        detour.red_guard_lost++;
        detour_clearance_update();
        return;
    }

    detour_clearance_update();
    detour.red_guard_valid = false;
}

static float detour_apply_outer_guard_limit(float target)
{
    detour.red_guard_outer_limited = false;
    detour.red_guard_outer_before = target;

    if (detour.dir < 1 || detour.dir > 2)
        return target;

    bool outer_risk = detour_is_outer_scene();
    if (!outer_risk)
    {
        if (detour.dir == 1)
            outer_risk = target < ((float)START_MIDDLE_COLUMN - DETOUR_TARGET_OUT_RETURN_LIMIT);
        else
            outer_risk = target > ((float)START_MIDDLE_COLUMN + DETOUR_TARGET_OUT_RETURN_LIMIT);
    }
    if (!outer_risk)
        return target;

    float entry_ref = (detour.entry_mid_col > 0.0f) ? detour.entry_mid_col : (float)START_MIDDLE_COLUMN;
    float limit = detour_outer_guard_limit();
    if (detour.dir == 1)
    {
        float outer_min = entry_ref - limit;
        if (target < outer_min)
        {
            target = outer_min;
            detour.red_guard_outer_limited = true;
        }
    }
    else
    {
        float outer_max = entry_ref + limit;
        if (target > outer_max)
        {
            target = outer_max;
            detour.red_guard_outer_limited = true;
        }
    }

    return target;
}

static bool detour_guard_white_project(float target, float *projected, uint8_t *support_rows)
{
    if (!detour.red_guard_valid || projected == nullptr || support_rows == nullptr)
        return false;

    int row_start = WANT_START_ROW;
    int row_end = WANT_START_ROW - DETOUR_GUARD_WHITE_SCAN_ROWS + 1;
    if (row_end < WANT_END_ROW)
        row_end = WANT_END_ROW;

    int16_t clearance = (detour.body_clear &&
                         detour.encoder_dist >= detour_d_back_current() &&
                         detour_target_returns_inward(target))
                        ? DETOUR_GUARD_RETURN_MIN_CLEARANCE
                        : detour_red_guard_clearance();
    int16_t safe_left = detour.red_guard_left - clearance;
    int16_t safe_right = detour.red_guard_right + clearance;
    float sum = 0.0f;
    float weight_sum = 0.0f;
    uint8_t rows = 0;
    DetourWhiteRun connected_rows[DETOUR_GUARD_WHITE_SCAN_ROWS][12];
    uint8_t run_counts[DETOUR_GUARD_WHITE_SCAN_ROWS];
    bool connected[DETOUR_GUARD_WHITE_SCAN_ROWS][12];
    uint8_t connected_count = detour_filter_connected_runs((uint8_t)row_start, (uint8_t)row_end,
                                                           connected_rows, run_counts, connected,
                                                           DETOUR_GUARD_WHITE_SCAN_ROWS);

    for (uint8_t row_idx = 0; row_idx < connected_count; row_idx++)
    {
        uint8_t count = run_counts[row_idx];
        bool found = false;
        float best_score = -1.0e9f;
        float best_col = target;
        float best_weight = 1.0f;

        for (uint8_t i = 0; i < count; i++)
        {
            if (!connected[row_idx][i])
                continue;

            int16_t left = connected_rows[row_idx][i].left_col;
            int16_t right = connected_rows[row_idx][i].right_col;

            if (detour.dir == 1)
            {
                if (right > safe_left)
                    right = safe_left;
            }
            else if (detour.dir == 2)
            {
                if (left < safe_right)
                    left = safe_right;
            }
            else
            {
                continue;
            }

            left += DETOUR_GUARD_WHITE_MARGIN;
            right -= DETOUR_GUARD_WHITE_MARGIN;
            int16_t width = right - left + 1;
            if (width < DETOUR_CORRIDOR_MIN_WIDTH)
                continue;

            float candidate = limit_value(target, (float)right, (float)left);
            float center_col = ((float)left + (float)right) * 0.5f;
            float ref = detour_curve_track_ref();
            float score = -fabsf(candidate - target)
                          -0.25f * fabsf(candidate - ref)
                          + (float)width * DETOUR_RUN_WIDTH_GAIN;

            if (target < (float)left || target > (float)right)
            {
                candidate = center_col;
                score -= fabsf(center_col - target);
            }

            if (!found || score > best_score)
            {
                found = true;
                best_score = score;
                best_col = candidate;
                best_weight = (float)width;
            }
        }

        if (found)
        {
            sum += best_col * best_weight;
            weight_sum += best_weight;
            rows++;
        }
    }

    *support_rows = rows;
    if (rows < DETOUR_GUARD_WHITE_MIN_ROWS || weight_sum <= 0.0f)
        return false;

    *projected = sum / weight_sum;
    return true;
}

static float detour_apply_red_guard(float target)
{
    detour.red_guard_clamped = false;
    detour.red_guard_before = target;
    detour.red_guard_white_ok = false;
    detour.red_guard_white_rows = 0;
    detour.red_guard_white_target = target;
    detour.red_guard_outer_limited = false;
    detour.red_guard_outer_before = target;
    detour.red_guard_conflict = false;
    detour.red_guard_released = false;

    if (!detour.red_guard_valid || detour.dir < 1 || detour.dir > 2)
        return detour_apply_outer_guard_limit(target);

    bool release_guard = (detour.body_clear &&
                          detour.scene == DETOUR_SCENE_CROSS_OUTER &&
                          detour.encoder_dist >= DETOUR_CROSS_GUARD_RELEASE_DIST &&
                          detour.red_guard_lost >= DETOUR_CROSS_GUARD_RELEASE_LOST_FRAMES);
    bool yaw_release_guard = detour.body_clear &&
                             detour.yaw_return_done &&
                             detour.encoder_dist >= DETOUR_D_EXIT &&
                             detour.red_guard_lost >= DETOUR_YAW_GUARD_RELEASE_LOST_FRAMES &&
                             fabsf(detour.out_yaw_peak) >= DETOUR_YAW_RETURN_HEADING_TRIGGER;
    if (yaw_release_guard)
        release_guard = true;
    if (release_guard)
    {
        detour.red_guard_released = true;
        return detour_apply_outer_guard_limit(target);
    }
    if (detour.body_clear && detour.sub_phase == DETOUR_SUB_YAW_RETURN)
    {
        detour.red_guard_released = true;
        return detour_apply_outer_guard_limit(target);
    }

    int16_t clearance = detour_red_guard_clearance();
    float safe_left = (float)(detour.red_guard_left - clearance);
    float safe_right = (float)(detour.red_guard_right + clearance);
    bool return_phase = detour.encoder_dist >= detour_d_back_current();
    bool return_target = return_phase &&
                         (detour_target_returns_inward(target) ||
                          detour.yaw_return_active ||
                          detour.yaw_return_done ||
                          detour.cross_return_used ||
                          detour.cross_long_white_used);
    if (detour.body_clear &&
        return_target &&
        detour.red_guard_lost < DETOUR_YAW_GUARD_RELEASE_LOST_FRAMES)
    {
        float middle_line = (float)START_MIDDLE_COLUMN;
        if (detour.dir == 1)
        {
            float center_guard = middle_line - DETOUR_GUARD_RETURN_CENTER_LIMIT;
            float relaxed_left = (float)(detour.red_guard_left - DETOUR_GUARD_RETURN_MIN_CLEARANCE);
            safe_left = relaxed_left;
            if (safe_left < center_guard)
                safe_left = center_guard;
        }
        else
        {
            float center_guard = middle_line + DETOUR_GUARD_RETURN_CENTER_LIMIT;
            float relaxed_right = (float)(detour.red_guard_right + DETOUR_GUARD_RETURN_MIN_CLEARANCE);
            safe_right = relaxed_right;
            if (safe_right > center_guard)
                safe_right = center_guard;
        }
    }
    bool conflict = false;
    bool straight_guard = detour_straight_heading_guard_needed();
    bool straight_guard_targets = detour.body_clear && straight_guard && !detour_straight_red_guard_priority();
    float straight_guard_ref = (detour.entry_mid_col > 0.0f) ? detour.entry_mid_col : (float)START_MIDDLE_COLUMN;
    float straight_guard_min = straight_guard_ref - DETOUR_TARGET_OUT_RETURN_LIMIT;
    float straight_guard_max = straight_guard_ref + DETOUR_TARGET_OUT_RETURN_LIMIT;

    bool outer_risk = detour_is_outer_scene();
    if (!outer_risk)
    {
        if (detour.dir == 1)
            outer_risk = target < ((float)START_MIDDLE_COLUMN - DETOUR_TARGET_OUT_RETURN_LIMIT);
        else
            outer_risk = target > ((float)START_MIDDLE_COLUMN + DETOUR_TARGET_OUT_RETURN_LIMIT);
    }

    if (outer_risk)
    {
        float entry_ref = (detour.entry_mid_col > 0.0f) ? detour.entry_mid_col : (float)START_MIDDLE_COLUMN;
        float limit = detour_outer_guard_limit();
        if (detour.dir == 1)
        {
            float outer_min = entry_ref - limit;
            conflict = safe_left < outer_min;
        }
        else
        {
            float outer_max = entry_ref + limit;
            conflict = safe_right > outer_max;
        }
    }
    if (straight_guard_targets)
    {
        if (detour.dir == 1)
            conflict = conflict || safe_left < straight_guard_min;
        else
            conflict = conflict || safe_right > straight_guard_max;
    }
    detour.red_guard_conflict = conflict;

    if (detour.dir == 1)
    {
        if (target > safe_left && !straight_guard_targets)
        {
            target = safe_left;
            detour.red_guard_clamped = true;
        }
    }
    else
    {
        if (target < safe_right && !straight_guard_targets)
        {
            target = safe_right;
            detour.red_guard_clamped = true;
        }
    }

    if (conflict)
    {
        detour.red_guard_outer_limited = true;
        detour.red_guard_outer_before = target;
    }
    else if (detour.red_guard_clamped)
    {
        float white_target = target;
        uint8_t support_rows = 0;
        bool white_ok = detour_guard_white_project(target, &white_target, &support_rows);
        detour.red_guard_white_ok = white_ok;
        detour.red_guard_white_rows = support_rows;
        detour.red_guard_white_target = white_target;

        if (white_ok)
        {
            float blend = detour_guard_white_blend();
            bool projects_outward = (detour.dir == 1 && white_target < target) ||
                                    (detour.dir == 2 && white_target > target);
            if (projects_outward && detour_is_outer_scene())
                blend = 0.0f;
            target = target * (1.0f - blend) + white_target * blend;
        }
    }
    else
    {
        float white_target = target;
        uint8_t support_rows = 0;
        bool white_ok = detour_guard_white_project(target, &white_target, &support_rows);
        detour.red_guard_white_ok = white_ok;
        detour.red_guard_white_rows = support_rows;
        detour.red_guard_white_target = white_target;
    }

    if (!conflict)
        target = detour_apply_outer_guard_limit(target);
    if (straight_guard)
        detour.straight_heading_guard_active = true;
    if (straight_guard_targets)
    {
        target = limit_value(target, straight_guard_max, straight_guard_min);
    }
    return limit_value(target, (float)(RIGHT_BOUNDARY_COLUMN - 1), (float)(LEFT_BOUNDARY_COLUMN + 1));
}

static bool detour_corridor_target(uint8_t dir, float guide_col, float *target_col)
{
    DetourRedBox red = detour_red_box_half();
    if (!red.valid || target_col == nullptr)
        return false;

    int16_t row_start = red.bottom + DETOUR_CORRIDOR_BACK_ROWS;
    int16_t row_end = red.top - DETOUR_CORRIDOR_FRONT_ROWS;
    if (row_start > WANT_START_ROW) row_start = WANT_START_ROW;
    if (row_end < WANT_END_ROW) row_end = WANT_END_ROW;

    float sum = 0.0f;
    uint8_t valid_rows = 0;
    uint8_t max_rows = (uint8_t)(row_start - row_end + 1);
    if (max_rows > ROW)
        max_rows = ROW;
    DetourWhiteRun connected_rows[ROW][12];
    uint8_t run_counts[ROW];
    bool connected[ROW][12];
    uint8_t connected_count = detour_filter_connected_runs((uint8_t)row_start, (uint8_t)row_end,
                                                           connected_rows, run_counts, connected,
                                                           max_rows);

    for (uint8_t row_idx = 0; row_idx < connected_count; row_idx++)
    {
        uint8_t run_count = run_counts[row_idx];
        bool found = false;
        float best_score = -1.0e9f;
        float best_col = guide_col;

        int16_t clearance = detour_corridor_clearance();
        int16_t forbidden_left = red.left - clearance;
        int16_t forbidden_right = red.right + clearance;
        if (forbidden_left < LEFT_BOUNDARY_COLUMN) forbidden_left = LEFT_BOUNDARY_COLUMN;
        if (forbidden_right > RIGHT_BOUNDARY_COLUMN) forbidden_right = RIGHT_BOUNDARY_COLUMN;

        for (uint8_t i = 0; i < run_count; i++)
        {
            if (!connected[row_idx][i])
                continue;

            int16_t left = connected_rows[row_idx][i].left_col;
            int16_t right = connected_rows[row_idx][i].right_col;

            if (dir == 1)
            {
                if (right >= forbidden_left)
                    right = forbidden_left - 1;
            }
            else
            {
                if (left <= forbidden_right)
                    left = forbidden_right + 1;
            }

            int16_t width = right - left + 1;
            if (width < DETOUR_CORRIDOR_MIN_WIDTH)
                continue;

            float center_col = ((float)left + (float)right) * 0.5f;
            float score = -fabsf(center_col - guide_col) + (float)width * DETOUR_RUN_WIDTH_GAIN;
            if (!found || score > best_score)
            {
                found = true;
                best_score = score;
                best_col = center_col;
            }
        }

        if (found)
        {
            sum += best_col;
            valid_rows++;
        }
    }

    if (valid_rows < DETOUR_CORRIDOR_MIN_ROWS)
        return false;

    *target_col = sum / (float)valid_rows;
    return true;
}

static bool detour_cross_return_target(float *target_col)
{
    if (target_col == nullptr || detour.scene != DETOUR_SCENE_CROSS_OUTER)
        return false;
    if (detour.encoder_dist < detour_d_back_current())
        return false;

    int row_start = WANT_START_ROW;
    int row_end = WANT_START_ROW - DETOUR_CROSS_RETURN_ROWS + 1;
    if (row_end < WANT_END_ROW)
        row_end = WANT_END_ROW;

    float sum = 0.0f;
    float weight_sum = 0.0f;
    uint8_t valid_rows = 0;
    float ref = (detour.ref_mid_col > 0.0f) ? detour.ref_mid_col : (float)START_MIDDLE_COLUMN;

    for (int row = row_start; row >= row_end; row--)
    {
        DetourWhiteRun runs[12];
        uint8_t count = detour_scan_row_runs((uint8_t)row, runs, 12);
        bool found = false;
        float best_score = -1.0e9f;
        float best_col = ref;
        float best_width = 1.0f;

        for (uint8_t i = 0; i < count; i++)
        {
            int16_t left = runs[i].left_col;
            int16_t right = runs[i].right_col;
            int16_t width = right - left + 1;
            if (width < DETOUR_CORRIDOR_MIN_WIDTH)
                continue;

            float center_col = ((float)left + (float)right) * 0.5f;
            float center_dev = center_col - (float)START_MIDDLE_COLUMN;
            if (fabsf(center_dev) > DETOUR_CROSS_RETURN_TARGET_LIMIT)
                continue;

            bool return_side = (detour.dir == 1) ? (center_col >= (float)START_MIDDLE_COLUMN - 4.0f)
                                                 : (center_col <= (float)START_MIDDLE_COLUMN + 4.0f);
            if (!return_side)
                continue;

            float score = -fabsf(center_col - ref) + (float)width * DETOUR_RUN_WIDTH_GAIN;
            score += 20.0f;

            if (!found || score > best_score)
            {
                found = true;
                best_score = score;
                best_col = center_col;
                best_width = (float)width;
            }
        }

        if (found)
        {
            sum += best_col * best_width;
            weight_sum += best_width;
            valid_rows++;
        }
    }

    if (valid_rows < DETOUR_CROSS_RETURN_MIN_ROWS || weight_sum <= 0.0f)
        return false;

    *target_col = sum / weight_sum;
    return true;
}

static bool detour_cross_long_white_target(float *target_col, uint8_t *best_col_out, uint8_t *best_len_out)
{
    if (target_col == nullptr || detour.dir < 1 || detour.dir > 2)
        return false;
    if (!detour_is_outer_scene() || detour.encoder_dist < detour_d_back_current())
        return false;
    if (detour.scene != DETOUR_SCENE_CROSS_OUTER)
        return false;
    if (detour.entry_branch_rows < DETOUR_CROSS_LONG_WHITE_BRANCH_ROWS &&
        detour.entry_branch_score < DETOUR_CROSS_LONG_WHITE_BRANCH_ROWS)
        return false;

    int col_start;
    int col_end;
    if (detour.dir == 1)
    {
        col_start = START_MIDDLE_COLUMN + DETOUR_CROSS_LONG_WHITE_MARGIN;
        col_end = RIGHT_BOUNDARY_COLUMN - DETOUR_CROSS_LONG_WHITE_MARGIN;
    }
    else
    {
        col_start = LEFT_BOUNDARY_COLUMN + DETOUR_CROSS_LONG_WHITE_MARGIN;
        col_end = START_MIDDLE_COLUMN - DETOUR_CROSS_LONG_WHITE_MARGIN;
    }

    if (col_start > col_end)
        return false;

    int row_start = WANT_START_ROW;
    int row_end = WANT_START_ROW - DETOUR_CROSS_LONG_WHITE_ROWS + 1;
    if (row_end < WANT_END_ROW)
        row_end = WANT_END_ROW;

    int bottom_end = WANT_START_ROW - DETOUR_CROSS_LONG_WHITE_BOTTOM_ROWS + 1;
    if (bottom_end < row_end)
        bottom_end = row_end;

    int guard_left = LEFT_BOUNDARY_COLUMN - 1;
    int guard_right = RIGHT_BOUNDARY_COLUMN + 1;
    if (detour.red_guard_valid)
    {
        int16_t clearance = detour_red_guard_clearance();
        guard_left = detour.red_guard_left - clearance;
        guard_right = detour.red_guard_right + clearance;
    }

    float ref = detour_curve_track_ref();
    bool found = false;
    float best_score = -1.0e9f;
    int best_col = START_MIDDLE_COLUMN;
    int best_len = 0;

    for (int col = col_start; col <= col_end; col++)
    {
        if (detour.red_guard_valid)
        {
            if (detour.dir == 1 && col <= guard_right)
                continue;
            if (detour.dir == 2 && col >= guard_left)
                continue;
        }

        int run = 0;
        int gap = 0;
        int max_run = 0;
        int bottom_hits = 0;

        for (int row = row_start; row >= row_end; row--)
        {
            if (image_buffer[row][col] == WHITE)
            {
                run++;
                gap = 0;
                if (row >= bottom_end)
                    bottom_hits++;
            }
            else if (run > 0 && gap < DETOUR_RUN_BRIDGE)
            {
                run++;
                gap++;
            }
            else
            {
                if (run > max_run)
                    max_run = run;
                run = 0;
                gap = 0;
            }
        }

        if (run > max_run)
            max_run = run;

        if (max_run < DETOUR_CROSS_LONG_WHITE_MIN_LEN ||
            bottom_hits < DETOUR_CROSS_LONG_WHITE_BOTTOM_MIN)
            continue;

        float score = (float)max_run * 4.0f - fabsf((float)col - ref) * 0.35f;
        if (!found || score > best_score)
        {
            found = true;
            best_score = score;
            best_col = col;
            best_len = max_run;
        }
    }

    if (!found)
        return false;

    *target_col = (float)best_col;
    if (best_col_out != nullptr)
        *best_col_out = (uint8_t)best_col;
    if (best_len_out != nullptr)
        *best_len_out = (uint8_t)best_len;
    return true;
}

static float detour_step_to_ref(float current, float ref, float max_step)
{
    float diff = ref - current;
    if (diff > max_step) return current + max_step;
    if (diff < -max_step) return current - max_step;
    return ref;
}

static float detour_ref_base_col(void)
{
    if (detour.scene == DETOUR_SCENE_HAIRPIN_OUTER ||
        detour.scene == DETOUR_SCENE_CROSS_OUTER)
    {
        float entry_ref = (detour.entry_mid_col > 0.0f)
                          ? detour.entry_mid_col
                          : (float)START_MIDDLE_COLUMN;
        return limit_value(entry_ref,
                           (float)START_MIDDLE_COLUMN + DETOUR_CURVE_REF_LIMIT,
                           (float)START_MIDDLE_COLUMN - DETOUR_CURVE_REF_LIMIT);
    }

    return (detour.entry_mid_col > 0.0f) ? detour.entry_mid_col : (float)START_MIDDLE_COLUMN;
}

static float detour_limit_ref_mid(float ref)
{
    float base_ref = detour_ref_base_col();
    float limit = (detour.scene == DETOUR_SCENE_HAIRPIN_OUTER ||
                   detour.scene == DETOUR_SCENE_CROSS_OUTER)
                  ? DETOUR_CURVE_REF_LIMIT
                  : DETOUR_REF_LIMIT;
    return limit_value(ref, base_ref + limit, base_ref - limit);
}

static float detour_limit_cross_return_target(float target)
{
    if (detour.scene != DETOUR_SCENE_CROSS_OUTER)
        return target;

    float base_ref = (float)START_MIDDLE_COLUMN;
    return limit_value(target,
                       base_ref + DETOUR_CROSS_RETURN_TARGET_LIMIT,
                       base_ref - DETOUR_CROSS_RETURN_TARGET_LIMIT);
}

static float detour_target_out_limit(void)
{
    int32_t d = detour.encoder_dist;
    if (d < 0) d = 0;

    float adapt = detour_speed_adapt_level();
    float cut_limit = DETOUR_TARGET_OUT_CUT_LIMIT;
    float hold_limit = DETOUR_TARGET_OUT_HOLD_LIMIT;
    float return_limit = DETOUR_TARGET_OUT_RETURN_LIMIT;
    if (detour.scene == DETOUR_SCENE_STRAIGHT)
    {
        cut_limit = DETOUR_STRAIGHT_TARGET_OUT_CUT_LIMIT -
                    adapt * DETOUR_STRAIGHT_CUT_LIMIT_SPEED_GAIN;
        hold_limit = DETOUR_TARGET_OUT_HOLD_LIMIT -
                     adapt * DETOUR_STRAIGHT_HOLD_LIMIT_SPEED_GAIN;
        return_limit = DETOUR_TARGET_OUT_RETURN_LIMIT -
                       adapt * DETOUR_STRAIGHT_RETURN_LIMIT_SPEED_GAIN;
        if (cut_limit < DETOUR_STRAIGHT_TARGET_OUT_CUT_MIN)
            cut_limit = DETOUR_STRAIGHT_TARGET_OUT_CUT_MIN;
        if (hold_limit < DETOUR_STRAIGHT_TARGET_OUT_HOLD_MIN)
            hold_limit = DETOUR_STRAIGHT_TARGET_OUT_HOLD_MIN;
        if (return_limit < DETOUR_STRAIGHT_TARGET_OUT_RETURN_MIN)
            return_limit = DETOUR_STRAIGHT_TARGET_OUT_RETURN_MIN;
    }
    int32_t d_back = detour_d_back_current();
    int32_t d_exit = detour_d_exit_current();

    if (detour.state == DETOUR_DETOURING && !detour.body_clear)
    {
        return (d < DETOUR_D_OUT) ? cut_limit : hold_limit;
    }

    if (detour.scene == DETOUR_SCENE_STRAIGHT &&
        !detour_straight_red_guard_priority() &&
        detour.encoder_dist < d_back &&
        detour_outward_heading() >= detour_straight_heading_trigger())
    {
        return return_limit;
    }

    if (d < DETOUR_D_OUT)
        return cut_limit;
    if (d < d_back)
        return hold_limit;
    if (d < d_exit)
    {
        float t = (float)(d - d_back) / (float)(d_exit - d_back);
        if (t > 1.0f) t = 1.0f;
        return hold_limit + (return_limit - hold_limit) * t;
    }

    return return_limit;
}

static bool detour_is_curve_scene(void)
{
    return detour.scene == DETOUR_SCENE_INNER_CURVE ||
           detour_is_outer_scene();
}

static float detour_curve_offset_scale(void)
{
    int32_t d = detour.encoder_dist;
    if (d < 0) d = 0;

    int32_t d_back = detour_d_back_current();
    int32_t d_exit = detour_d_exit_current();
    if (d < d_back)
        return 1.0f;
    if (d >= d_exit)
        return 0.0f;

    float t = (float)(d - d_back) / (float)(d_exit - d_back);
    if (t > 1.0f) t = 1.0f;
    return 1.0f - t;
}

static float detour_curve_track_ref(void)
{
    float ref = (detour.ref_mid_col > 0.0f) ? detour.ref_mid_col : detour.entry_mid_col;
    if (ref <= 0.0f)
        ref = (float)START_MIDDLE_COLUMN;
    return detour_limit_ref_mid(ref);
}

static bool detour_visible_ref_col(float *ref_col)
{
    if (ref_col == nullptr)
        return false;

    float base_ref = detour_ref_base_col();
    float weighted_sum = 0.0f;
    float weight_sum = 0.0f;
    int far_row = (int)differ.far;

    if (far_row >= WANT_END_ROW && far_row <= WANT_START_ROW && middle_line.middle[far_row].flag == 1)
    {
        float visible_mid = (float)middle_line.middle[far_row].column;
        if (fabsf(visible_mid - base_ref) <= DETOUR_REF_ACCEPT_BAND)
        {
            weighted_sum += visible_mid;
            weight_sum += 1.0f;
        }
    }

    float white_center = (float)START_MIDDLE_COLUMN;
    if (detour_white_center_col(&white_center) &&
        fabsf(white_center - base_ref) <= DETOUR_REF_ACCEPT_BAND)
    {
        weighted_sum += white_center * DETOUR_REF_WHITE_WEIGHT;
        weight_sum += DETOUR_REF_WHITE_WEIGHT;
    }

    if (weight_sum <= 0.0f)
        return false;

    *ref_col = detour_limit_ref_mid(weighted_sum / weight_sum);
    return true;
}

static bool detour_return_search_active(void)
{
    return detour.encoder_dist >= detour_d_back_current() &&
           detour.dir >= 1 && detour.dir <= 2 &&
           (!detour.edge_valid || detour.lost_count >= DETOUR_RECOVER_LOST_TRIGGER);
}

static float detour_return_inward_target(float ref)
{
    float sign = (detour.dir == 1) ? 1.0f : -1.0f;
    float bias = (detour.scene == DETOUR_SCENE_STRAIGHT)
                 ? DETOUR_STRAIGHT_RETURN_INWARD_BIAS
                 : DETOUR_RETURN_INWARD_BIAS;
    if (detour.scene == DETOUR_SCENE_STRAIGHT)
    {
        bias += detour_speed_adapt_level() * DETOUR_RETURN_INWARD_SPEED_GAIN;
        if (bias > DETOUR_STRAIGHT_RETURN_INWARD_MAX)
            bias = DETOUR_STRAIGHT_RETURN_INWARD_MAX;
    }
    return ref + sign * bias;
}

static float detour_force_return_bias(void)
{
    float outward = detour_outward_heading();
    float heading_excess = outward - detour_force_return_heading();
    if (heading_excess < 0.0f)
        heading_excess = 0.0f;

    float lost_excess = (float)detour.lost_count - (float)DETOUR_FORCE_RETURN_LOST_TRIGGER;
    if (lost_excess < 0.0f)
        lost_excess = 0.0f;

    float bias = DETOUR_FORCE_RETURN_BIAS +
                 detour_speed_adapt_level() * DETOUR_FORCE_RETURN_BIAS_SPEED_GAIN +
                 heading_excess * DETOUR_FORCE_RETURN_BIAS_HEADING_GAIN +
                 lost_excess * DETOUR_FORCE_RETURN_BIAS_LOST_GAIN;
    if (bias > DETOUR_FORCE_RETURN_BIAS_MAX)
        bias = DETOUR_FORCE_RETURN_BIAS_MAX;
    return bias;
}

static bool detour_return_gyro_lag_needed(void)
{
    if (detour.state != DETOUR_DETOURING ||
        detour.sub_phase != DETOUR_SUB_RETURN_HOME ||
        !detour.body_clear ||
        detour.dir < 1 || detour.dir > 2)
    {
        return false;
    }

    int32_t return_dist = detour.encoder_dist - detour.sub_phase_start_dist;
    if (return_dist < DETOUR_RETURN_GYRO_GRACE_DIST)
        return false;

    float peak = fabsf(detour.out_yaw_peak);
    if (peak < DETOUR_RETURN_HEADING_LIMIT)
        return false;

    float outward = detour_outward_heading();
    if (outward > peak + DETOUR_RETURN_GYRO_PEAK_MARGIN)
        return true;

    float required_drop = peak * DETOUR_RETURN_GYRO_DROP_RATIO;
    if (required_drop < DETOUR_RETURN_GYRO_DROP_MIN)
        required_drop = DETOUR_RETURN_GYRO_DROP_MIN;
    float max_allowed = peak - required_drop;
    if (max_allowed < DETOUR_EXIT_HEADING_MAX)
        max_allowed = DETOUR_EXIT_HEADING_MAX;

    return outward > max_allowed;
}

static bool detour_force_return_needed(void)
{
    if (detour.state != DETOUR_DETOURING ||
        detour.dir < 1 || detour.dir > 2 ||
        detour.target_col <= 0.0f ||
        !detour.body_clear ||
        detour_straight_red_guard_priority())
    {
        return false;
    }

    float outward = detour_outward_heading();
    if (detour_return_gyro_lag_needed())
        return true;

    if (outward < detour_force_return_heading())
        return false;

    bool lost_risk = detour.encoder_dist >= DETOUR_D_OUT &&
                     detour.lost_count >= DETOUR_FORCE_RETURN_LOST_TRIGGER;
    bool return_risk = detour.encoder_dist >= detour_d_back_current() ||
                       detour.yaw_return_active ||
                       detour_yaw_return_needed();
    return lost_risk || return_risk;
}

static float detour_force_return_target(void)
{
    float ref = (detour.entry_mid_col > 0.0f) ? detour.entry_mid_col : (float)START_MIDDLE_COLUMN;
    float sign = (detour.dir == 1) ? 1.0f : -1.0f;
    return ref + sign * detour_force_return_bias();
}

static bool detour_yaw_return_scene(void)
{
    return detour.scene == DETOUR_SCENE_OUTER_CURVE ||
           detour.scene == DETOUR_SCENE_HAIRPIN_OUTER ||
           detour.scene == DETOUR_SCENE_CROSS_OUTER;
}

static bool detour_yaw_return_phase_needed(void)
{
    if (detour.state != DETOUR_DETOURING ||
        detour.sub_phase != DETOUR_SUB_YAW_RETURN ||
        !detour.body_clear ||
        detour.dir < 1 || detour.dir > 2)
    {
        return false;
    }
    return detour_outward_heading() >= DETOUR_YAW_RETURN_HEADING_TRIGGER ||
           fabsf(detour.out_yaw_peak) >= DETOUR_YAW_RETURN_HEADING_TRIGGER;
}

static bool detour_yaw_return_heading_risk(void)
{
    if (detour.scene != DETOUR_SCENE_STRAIGHT || detour.dir < 1 || detour.dir > 2)
        return false;

    float outward_heading = detour_outward_heading();
    return outward_heading >= DETOUR_YAW_RETURN_HEADING_TRIGGER;
}

static bool detour_yaw_return_needed(void)
{
    return detour_yaw_return_scene() ||
           detour_yaw_return_heading_risk() ||
           detour_yaw_return_phase_needed();
}

static float detour_outward_heading(void)
{
    if (detour.dir == 1)
        return detour.dr_heading;
    if (detour.dir == 2)
        return -detour.dr_heading;
    return 0.0f;
}

static float detour_yaw_return_reference(void)
{
    float yaw_ref = detour.out_yaw_peak;
    if (fabsf(yaw_ref) < 0.5f)
        yaw_ref = detour.dr_heading;
    if (fabsf(yaw_ref) < 0.5f)
        yaw_ref = (detour.dir == 1) ? 1.0f : -1.0f;
    return yaw_ref;
}

static float detour_yaw_return_target_abs(void)
{
    float ratio = DETOUR_YAW_RETURN_RATIO;
    if (detour.scene == DETOUR_SCENE_STRAIGHT)
        ratio = DETOUR_YAW_RETURN_RATIO_STRAIGHT;
    else if (detour.scene == DETOUR_SCENE_INNER_CURVE)
        ratio = DETOUR_YAW_RETURN_RATIO_INNER;
    else if (detour.scene == DETOUR_SCENE_OUTER_CURVE)
        ratio = DETOUR_YAW_RETURN_RATIO_OUTER;
    else if (detour.scene == DETOUR_SCENE_HAIRPIN_OUTER ||
             detour.scene == DETOUR_SCENE_CROSS_OUTER)
        ratio = DETOUR_YAW_RETURN_RATIO_CROSS;

    float target = fabsf(detour_yaw_return_reference()) * ratio;
    if (target < DETOUR_YAW_RETURN_MIN)
        target = DETOUR_YAW_RETURN_MIN;
    if (target > DETOUR_YAW_RETURN_MAX)
        target = DETOUR_YAW_RETURN_MAX;
    return target;
}

static void detour_yaw_return_start_if_needed(void)
{
    if (!detour.body_clear)
        return;
    if (!detour_yaw_return_needed() || detour.yaw_return_done || detour.yaw_return_active)
        return;
    float outward_heading = (detour.dir == 1) ? detour.dr_heading : -detour.dr_heading;
    bool early_return = outward_heading >= DETOUR_YAW_RETURN_EARLY_HEADING;
    if (detour.encoder_dist < detour_d_back_current() && !early_return)
        return;

    detour.yaw_return_active = true;
    detour.yaw_return_start = detour.dr_heading;
    detour.yaw_return_target = detour_yaw_return_target_abs();
    detour.yaw_return_start_dist = detour.encoder_dist;
}

static bool detour_yaw_return_finished(void)
{
    if (!detour.yaw_return_active)
        return false;

    float returned_yaw = fabsf(detour.dr_heading - detour.yaw_return_start);
    float outward_heading = (detour.dir == 1) ? detour.dr_heading : -detour.dr_heading;
    int32_t returned_dist = detour.encoder_dist - detour.yaw_return_start_dist;
    bool heading_done = outward_heading <= DETOUR_YAW_RETURN_DONE_HEADING;
    bool yaw_done = returned_yaw >= detour.yaw_return_target &&
                    outward_heading <= DETOUR_YAW_RETURN_HEADING_TRIGGER;
    bool timeout_done = returned_dist >= DETOUR_YAW_RETURN_MAX_DIST &&
                        outward_heading <= DETOUR_YAW_RETURN_TIMEOUT_HEADING_MAX;
    return heading_done || yaw_done || timeout_done;
}

static float detour_yaw_return_limit_target(float target)
{
    target = limit_value(target, (float)(RIGHT_BOUNDARY_COLUMN - 1), (float)(LEFT_BOUNDARY_COLUMN + 1));

    DetourRedBox red = detour_red_box_half();
    if (!red.valid && detour.red_guard_valid)
    {
        red.valid = true;
        red.left = detour.red_guard_left;
        red.right = detour.red_guard_right;
        red.top = WANT_END_ROW;
        red.bottom = WANT_START_ROW;
        red.mid = (red.left + red.right) / 2;
    }

    if (detour.scene == DETOUR_SCENE_CROSS_OUTER &&
        detour.encoder_dist >= detour_d_back_current())
    {
        float ref = detour_curve_track_ref();
        target = limit_value(target,
                             ref + DETOUR_CROSS_RETURN_OUT_LIMIT,
                             ref - DETOUR_CROSS_RETURN_OUT_LIMIT);
    }

    if (detour.body_clear && detour.sub_phase == DETOUR_SUB_YAW_RETURN)
        return target;

    if (!red.valid || detour.dir < 1 || detour.dir > 2)
        return target;

    if (detour.body_clear &&
        detour_straight_heading_guard_needed() &&
        !detour_straight_red_guard_priority())
    {
        float ref = (detour.entry_mid_col > 0.0f) ? detour.entry_mid_col : (float)START_MIDDLE_COLUMN;
        detour.straight_heading_guard_active = true;
        return limit_value(target,
                           ref + DETOUR_TARGET_OUT_RETURN_LIMIT,
                           ref - DETOUR_TARGET_OUT_RETURN_LIMIT);
    }

    int16_t clearance = (detour.body_clear &&
                         detour.encoder_dist >= detour_d_back_current() &&
                         detour_target_returns_inward(target))
                        ? DETOUR_GUARD_RETURN_MIN_CLEARANCE
                        : detour_red_guard_clearance();
    float safe_left = (float)(red.left - clearance);
    float safe_right = (float)(red.right + clearance);

    if (detour.dir == 1 && target > safe_left)
        target = safe_left;
    else if (detour.dir == 2 && target < safe_right)
        target = safe_right;

    return limit_value(target, (float)(RIGHT_BOUNDARY_COLUMN - 1), (float)(LEFT_BOUNDARY_COLUMN + 1));
}

static float detour_apply_straight_body_return_cap(float target)
{
    if (detour.state != DETOUR_DETOURING ||
        !detour.body_clear ||
        detour.scene != DETOUR_SCENE_STRAIGHT ||
        detour.dir < 1 || detour.dir > 2 ||
        detour.encoder_dist < detour_d_back_current())
    {
        return target;
    }

    float ref = (detour.entry_mid_col > 0.0f) ? detour.entry_mid_col : (float)START_MIDDLE_COLUMN;
    float limit = DETOUR_STRAIGHT_BODY_RETURN_LIMIT;
    if (limit < DETOUR_TARGET_OUT_RETURN_LIMIT)
        limit = DETOUR_TARGET_OUT_RETURN_LIMIT;

    if (detour.dir == 1)
    {
        float inward_max = ref + limit;
        if (target > inward_max)
            target = inward_max;
    }
    else
    {
        float inward_min = ref - limit;
        if (target < inward_min)
            target = inward_min;
    }
    return target;
}

static float detour_apply_yaw_return_progress_limit(float planned)
{
    if (!detour.body_clear ||
        !detour.yaw_return_active ||
        detour.target_col <= 0.0f)
    {
        return planned;
    }

    float return_ref = (detour.entry_mid_col > 0.0f) ? detour.entry_mid_col : (float)START_MIDDLE_COLUMN;
    if (detour.dir == 1)
    {
        float inward_target = detour.target_col + DETOUR_YAW_RETURN_INWARD_STEP;
        if (inward_target > return_ref)
            inward_target = return_ref;
        if (planned < inward_target)
            planned = inward_target;
    }
    else if (detour.dir == 2)
    {
        float inward_target = detour.target_col - DETOUR_YAW_RETURN_INWARD_STEP;
        if (inward_target < return_ref)
            inward_target = return_ref;
        if (planned > inward_target)
            planned = inward_target;
    }

    return detour_yaw_return_limit_target(planned);
}

static bool detour_hold_yaw_zero_needed(void)
{
    return detour.state == DETOUR_DETOURING &&
           detour.locked_once &&
           detour.body_clear &&
           detour.encoder_dist >= DETOUR_D_OUT &&
           detour.encoder_dist < detour_d_back_current() &&
           detour.lost_count >= DETOUR_HOLD_YAW_ZERO_LOST_TRIGGER &&
           detour_outward_heading() >= detour_hold_yaw_zero_heading();
}

static bool detour_straight_heading_guard_needed(void)
{
    return detour.state == DETOUR_DETOURING &&
           detour.scene == DETOUR_SCENE_STRAIGHT &&
           detour.dir >= 1 && detour.dir <= 2 &&
           detour.target_col > 0.0f &&
           detour.body_clear &&
           !detour_near_red_cutout_active() &&
           detour.encoder_dist < detour_d_back_current() &&
           detour_outward_heading() >= detour_straight_heading_trigger();
}

static float detour_apply_straight_heading_guard(float planned)
{
    if (!detour_straight_heading_guard_needed())
        return planned;
    if (detour_straight_red_guard_priority())
    {
        detour.straight_heading_guard_active = true;
        return planned;
    }

    float return_ref = (detour.entry_mid_col > 0.0f) ? detour.entry_mid_col : (float)START_MIDDLE_COLUMN;
    float step = detour_straight_heading_step();
    if (detour.dir == 1)
    {
        float inward_target = detour.target_col + step;
        if (inward_target > return_ref)
            inward_target = return_ref;
        if (planned < inward_target)
            planned = inward_target;
    }
    else
    {
        float inward_target = detour.target_col - step;
        if (inward_target < return_ref)
            inward_target = return_ref;
        if (planned > inward_target)
            planned = inward_target;
    }

    detour.straight_heading_guard_active = true;
    return detour_yaw_return_limit_target(planned);
}

static float detour_apply_hold_yaw_zero_assist(float planned)
{
    if (!detour_hold_yaw_zero_needed() || detour.target_col <= 0.0f)
        return planned;

    float return_ref = (detour.entry_mid_col > 0.0f) ? detour.entry_mid_col : (float)START_MIDDLE_COLUMN;
    float step = detour_hold_yaw_zero_step();
    if (detour.dir == 1)
    {
        float inward_target = detour.target_col + step;
        if (inward_target > return_ref)
            inward_target = return_ref;
        if (planned < inward_target)
            planned = inward_target;
    }
    else if (detour.dir == 2)
    {
        float inward_target = detour.target_col - step;
        if (inward_target < return_ref)
            inward_target = return_ref;
        if (planned > inward_target)
            planned = inward_target;
    }
    else
    {
        return planned;
    }

    detour.hold_yaw_zero_active = true;
    return detour_yaw_return_limit_target(planned);
}

static float detour_apply_force_return_assist(float planned)
{
    if (!detour_force_return_needed())
        return planned;

    float force_target = detour_force_return_target();
    if (detour.target_col > 0.0f)
        force_target = detour_step_to_ref(detour.target_col, force_target, detour_force_return_step());

    if (detour.dir == 1)
    {
        if (planned < force_target)
            planned = force_target;
    }
    else if (detour.dir == 2)
    {
        if (planned > force_target)
            planned = force_target;
    }
    else
    {
        return planned;
    }

    detour.force_return_active = true;
    return detour_yaw_return_limit_target(planned);
}

static float detour_curve_target(float corridor_col, bool corridor_ok)
{
    float ref = detour_curve_track_ref();
    float curve_limit = detour_curve_target_limit();

    if (!corridor_ok && detour_return_search_active())
    {
        return limit_value(detour_return_inward_target(ref),
                           ref + curve_limit,
                           ref - curve_limit);
    }

    float sign = (detour.dir == 1) ? -1.0f : 1.0f;
    float offset = detour_is_outer_scene()
                   ? DETOUR_OUTER_SAFE_OFFSET
                   : DETOUR_CURVE_SAFE_OFFSET;
    float curve_target = ref + sign * offset * detour_curve_offset_scale();
    curve_target = limit_value(curve_target, ref + curve_limit, ref - curve_limit);

    float target = curve_target;
    if (corridor_ok)
    {
        float blend = detour_is_outer_scene() ? DETOUR_OUTER_BLEND : DETOUR_INNER_BLEND;
        if (detour.scene == DETOUR_SCENE_CROSS_OUTER)
            blend = 0.0f;
        else if (detour.scene == DETOUR_SCENE_HAIRPIN_OUTER)
            blend *= 0.5f;
        target = curve_target * (1.0f - blend) + corridor_col * blend;
    }

    return limit_value(target, ref + curve_limit, ref - curve_limit);
}

static float detour_filter_target(float planned)
{
    if (detour.target_col == 0.0f)
        return planned;

    if (detour_counter_yaw_active())
        return detour_step_to_ref(detour.target_col, planned,
                                  detour.body_clear ? detour_counter_yaw_step()
                                                    : detour_clear_counter_step());
    if (detour.force_return_active || detour_force_return_needed())
        return detour_step_to_ref(detour.target_col, planned, detour_force_return_step());
    if (!detour.body_clear)
        return detour_step_to_ref(detour.target_col, planned, detour_pre_body_target_step());

    float filtered = DETOUR_FILTER_ALPHA * planned + (1.0f - DETOUR_FILTER_ALPHA) * detour.target_col;
    float delta = filtered - detour.target_col;
    if (delta > DETOUR_MAX_DELTA) filtered = detour.target_col + DETOUR_MAX_DELTA;
    if (delta < -DETOUR_MAX_DELTA) filtered = detour.target_col - DETOUR_MAX_DELTA;
    return filtered;
}

static float detour_limit_target_col(float target)
{
    float base_ref = detour_is_curve_scene()
                     ? detour_curve_track_ref()
                     : ((detour.entry_mid_col > 0.0f) ? detour.entry_mid_col : (float)START_MIDDLE_COLUMN);
    float out_limit = detour_is_curve_scene()
                      ? detour_curve_target_limit()
                      : detour_target_out_limit();
    bool straight_guard = detour_straight_heading_guard_needed() &&
                          !detour_straight_red_guard_priority();
    target = limit_value(target, (float)(RIGHT_BOUNDARY_COLUMN - 1), (float)(LEFT_BOUNDARY_COLUMN + 1));

    if (detour.dir == 1)
    {
        float outer_min = base_ref - out_limit;
        if (target < outer_min)
            target = outer_min;

        DetourRedBox red = detour_red_box_half();
        if (!straight_guard &&
            red.valid && (detour.encoder_dist < detour_d_back_current() || detour_return_search_active()))
        {
            int16_t clearance = (detour.encoder_dist >= detour_d_back_current() &&
                                 detour_target_returns_inward(target))
                                ? DETOUR_GUARD_RETURN_MIN_CLEARANCE
                                : detour_corridor_clearance();
            float safe_max = (float)(red.left - clearance);
            if (target > safe_max)
                target = safe_max;
        }
    }
    else if (detour.dir == 2)
    {
        float outer_max = base_ref + out_limit;
        if (target > outer_max)
            target = outer_max;

        DetourRedBox red = detour_red_box_half();
        if (!straight_guard &&
            red.valid && (detour.encoder_dist < detour_d_back_current() || detour_return_search_active()))
        {
            int16_t clearance = (detour.encoder_dist >= detour_d_back_current() &&
                                 detour_target_returns_inward(target))
                                ? DETOUR_GUARD_RETURN_MIN_CLEARANCE
                                : detour_corridor_clearance();
            float safe_min = (float)(red.right + clearance);
            if (target < safe_min)
                target = safe_min;
        }
    }

    if (detour_is_curve_scene())
    {
        float curve_limit = detour_curve_target_limit();
        target = limit_value(target, base_ref + curve_limit, base_ref - curve_limit);
    }

    target = detour_apply_straight_body_return_cap(target);
    target = detour_apply_red_guard(target);
    target = detour_apply_sub_phase_hard_limit(target);
    target = detour_apply_return_heading_cap(target);
    target = detour_apply_straight_body_return_cap(target);
    return limit_value(target, (float)(RIGHT_BOUNDARY_COLUMN - 1), (float)(LEFT_BOUNDARY_COLUMN + 1));
}

static float detour_finalize_target(float target)
{
    target = limit_value(target, (float)(RIGHT_BOUNDARY_COLUMN - 1), (float)(LEFT_BOUNDARY_COLUMN + 1));

    if (detour.state != DETOUR_DETOURING ||
        detour.body_clear ||
        detour.dir < 1 || detour.dir > 2)
    {
        return target;
    }

    float ref = (detour.entry_mid_col > 0.0f) ? detour.entry_mid_col : (float)START_MIDDLE_COLUMN;
    float out_limit = detour_pre_body_out_limit();
    float front_cut_target = detour_front_cut_min_target();
    if (front_cut_target > 0.0f)
    {
        float required_out = (detour.dir == 1) ? (ref - front_cut_target)
                                               : (front_cut_target - ref);
        if (required_out > out_limit)
        {
            out_limit = required_out;
            if (out_limit > DETOUR_FRONT_CUT_MAX_OUT)
                out_limit = DETOUR_FRONT_CUT_MAX_OUT;
        }
    }

    if (detour.dir == 1)
    {
        float outer_min = ref - out_limit;
        if (target < outer_min)
            target = outer_min;
    }
    else
    {
        float outer_max = ref + out_limit;
        if (target > outer_max)
            target = outer_max;
    }

    target = detour_apply_front_cut_min_target(target);
    target = detour_apply_pre_body_heading_cap(target);

    float previous = (detour.target_col > 0.0f) ? detour.target_col : ref;
    target = detour_step_to_ref(previous, target, detour_pre_body_target_step());
    target = detour_apply_front_cut_min_target(target);
    target = detour_apply_pre_body_heading_cap(target);

    if (detour.dir == 1)
    {
        float outer_min = ref - out_limit;
        if (target < outer_min)
            target = outer_min;
    }
    else
    {
        float outer_max = ref + out_limit;
        if (target > outer_max)
            target = outer_max;
    }

    target = detour_apply_front_cut_min_target(target);
    return limit_value(target, (float)(RIGHT_BOUNDARY_COLUMN - 1), (float)(LEFT_BOUNDARY_COLUMN + 1));
}

static void detour_init_corridor_target(void)
{
    float corridor_col = detour.entry_mid_col;
    bool corridor_ok = detour_corridor_target(detour.dir, detour.entry_mid_col, &corridor_col);
    float edge_col = detour.entry_mid_col;
    bool edge_ok = detour_pre_body_edge_target(&edge_col);

    if (edge_ok)
    {
        detour.target_col = detour_finalize_target(detour_limit_target_col(edge_col));
        detour.edge_valid = true;
        detour.locked_once = true;
        detour.lost_count = 0;
    }
    else if (detour_is_curve_scene())
    {
        detour.target_col = detour_finalize_target(detour_limit_target_col(detour_curve_target(corridor_col, corridor_ok)));
        detour.edge_valid = corridor_ok;
        detour.locked_once = true;
        detour.lost_count = 0;
    }
    else if (corridor_ok)
    {
        detour.target_col = detour_finalize_target(detour_limit_target_col(corridor_col));
        detour.edge_valid = true;
        detour.locked_once = true;
        detour.lost_count = 0;
    }
    else
    {
        detour.target_col = detour_finalize_target(detour_limit_target_col(detour.entry_mid_col));
        detour.edge_valid = false;
        detour.locked_once = false;
    }
    detour.edge_col = (uint8_t)(detour.target_col + 0.5f);

#if DETOUR_DEBUG == 1
    DetourRedBox red = detour_red_box_half();
    printf("[DETOUR] enter: dir=%d scene=%s entry=%.1f target=%.1f red=%d rb=[%d,%d,%d,%d] block=(%d,%d) area=%.1f\n",
           detour.dir, detour_scene_name(), detour.entry_mid_col, detour.target_col,
           red.valid ? 1 : 0, red.left, red.right, red.top, red.bottom,
           model_control.block_x, model_control.block_y, Red.area);
#endif
}

// 扫贴边侧边缘外缘:切分单行白行程,选本车所在段,取贴边侧端点作为命中列。
// dir=1 左绕咬左线(向左扫); dir=2 右绕咬右线(向右扫)。
// 命中:detour.edge_valid=true,返回命中行列均值;否则 edge_valid=false 返回0。
uint8_t detour_edge_scan(uint8_t dir)
{
    static const uint8_t DETOUR_MAX_ROW_RUNS = 12;
    uint8_t scan_start_row = WANT_START_ROW;                 // 近(底)
    uint8_t scan_end_row   = (WANT_START_ROW >= (WANT_END_ROW + DETOUR_SCAN_ROWS - 1))
                             ? (WANT_START_ROW - (DETOUR_SCAN_ROWS - 1)) : WANT_END_ROW;
    uint8_t valid_count = 0;
    uint16_t col_sum = 0;
    uint8_t valid_rows[DETOUR_SCAN_ROWS];
    float guide_col = (detour.target_col > 0.0f) ? detour.target_col : detour_entry_seed_from_track(dir);

    for (uint8_t row = scan_start_row; row >= scan_end_row && row < ROW; row--)
    {
        bool hit = false;
        uint8_t hit_col = 0;
        DetourWhiteRun runs[DETOUR_MAX_ROW_RUNS];
        uint8_t run_count = detour_scan_row_runs(row, runs, DETOUR_MAX_ROW_RUNS);
        hit = detour_pick_lane_segment(runs, run_count, dir, guide_col, &hit_col);

        if (hit)
        {
#if DETOUR_DEBUG == 1
            // printf("[DETOUR_SCAN] row=%d dir=%d segs=%d hit=%d tgt=%.1f ref=%.1f\n",
            //        row, dir, run_count, hit_col, guide_col,
            //        (detour.ref_mid_col > 0.0f) ? detour.ref_mid_col : (float)START_MIDDLE_COLUMN);
#endif
            col_sum += hit_col;
            valid_rows[valid_count] = row;
            valid_count++;
        }
    }

    // 门限1:命中行数 ≥ DETOUR_MIN_ROWS
    if (valid_count < DETOUR_MIN_ROWS)
    {
        detour.edge_valid = false;
        return 0;
    }
    // 门限2:≥ DETOUR_MIN_STREAK 连续行(行号从大到小递减视为连续)
    uint8_t max_streak = 1, streak = 1;
    for (uint8_t i = 1; i < valid_count; i++)
    {
        if (valid_rows[i] == (uint8_t)(valid_rows[i - 1] - 1)) streak++;
        else streak = 1;
        if (streak > max_streak) max_streak = streak;
    }
    if (max_streak < DETOUR_MIN_STREAK)
    {
        detour.edge_valid = false;
        return 0;
    }
    detour.edge_valid = true;
    return (uint8_t)(col_sum / valid_count);
}

static bool detour_pre_body_edge_target(float *target_col)
{
    if (target_col == nullptr ||
        detour.state != DETOUR_DETOURING ||
        detour.body_clear ||
        detour.dir < 1 || detour.dir > 2)
    {
        return false;
    }

    uint8_t edge_col = detour_edge_scan(detour.dir);
    if (!detour.edge_valid)
        return false;

    *target_col = (float)edge_col;
    return true;
}

// 车身未清障前优先咬原赛道边线/连通域;红块走廊只作安全约束和丢线兜底。
float detour_differ(void)
{
    if (detour.state == DETOUR_PRE_AIM)
    {
        detour_red_guard_update();

        float diff = detour.pre_aim_target_diff - detour.pre_aim_cmd_diff;
        if (diff > DETOUR_PRE_AIM_RATE) detour.pre_aim_cmd_diff += DETOUR_PRE_AIM_RATE;
        else if (diff < -DETOUR_PRE_AIM_RATE) detour.pre_aim_cmd_diff -= DETOUR_PRE_AIM_RATE;
        else detour.pre_aim_cmd_diff = detour.pre_aim_target_diff;

        detour.target_col = (float)START_MIDDLE_COLUMN - detour.pre_aim_cmd_diff;
        detour.target_col = limit_value(detour.target_col, (float)(RIGHT_BOUNDARY_COLUMN - 1), (float)(LEFT_BOUNDARY_COLUMN + 1));
        detour.edge_col = (uint8_t)(detour.target_col + 0.5f);
        detour.edge_valid = true;
        detour.target_source = DETOUR_TARGET_PRE_AIM;
        detour.debug_base_target = detour.target_col;
        detour.debug_planned_target = detour.target_col;
        detour.debug_filtered_target = detour.target_col;
        detour.debug_limited_target = detour.target_col;
        return detour.pre_aim_cmd_diff;
    }

    detour_red_guard_update();
    detour_sub_phase_update();
    detour.cross_return_used = false;
    detour.cross_return_target = 0.0f;
    detour.cross_long_white_used = false;
    detour.straight_heading_guard_active = false;
    detour.hold_yaw_zero_active = false;
    detour.force_return_active = false;
    detour.pre_body_yaw_guard_active = false;
    detour.front_cut_min_active = false;
    detour.front_cut_min_target = 0.0f;
    detour.front_cut_min_diff = 0.0f;
    detour.target_source = DETOUR_TARGET_NONE;
    detour.debug_base_target = 0.0f;
    detour.debug_planned_target = 0.0f;
    detour.debug_filtered_target = 0.0f;
    detour.debug_limited_target = 0.0f;

    float guide_col = (detour.target_col > 0.0f)
                      ? detour.target_col
                      : ((detour.ref_mid_col > 0.0f) ? detour.ref_mid_col : (float)START_MIDDLE_COLUMN);
    float corridor_col = guide_col;
    bool corridor_ok = detour_corridor_target(detour.dir, guide_col, &corridor_col);
    float edge_col = guide_col;
    bool pre_body_edge_ok = detour_pre_body_edge_target(&edge_col);

    bool heading_risk_return = (detour_yaw_return_heading_risk() ||
                                detour_straight_heading_guard_needed() ||
                                detour.sub_phase == DETOUR_SUB_YAW_RETURN) &&
                               !detour.yaw_return_done;
    if (detour_is_curve_scene() || heading_risk_return)
    {
        if (pre_body_edge_ok || corridor_ok)
        {
            detour.lost_count = 0;
            detour.edge_valid = true;
        }
        else
        {
            if (detour.lost_count < 255) detour.lost_count++;
            detour.edge_valid = false;
        }

        detour.locked_once = true;
        detour_yaw_return_start_if_needed();
        if (detour.yaw_return_active)
        {
            if (detour_yaw_return_finished())
            {
                detour.yaw_return_active = false;
                detour.yaw_return_done = true;
            }
        }

        float planned = pre_body_edge_ok ? edge_col : detour_curve_target(corridor_col, corridor_ok);
        detour.target_source = pre_body_edge_ok ? DETOUR_TARGET_EDGE : DETOUR_TARGET_CURVE;
        float cross_return = planned;
        bool cross_return_ok = !pre_body_edge_ok && detour_cross_return_target(&cross_return);
        if (cross_return_ok)
        {
            cross_return = detour_limit_cross_return_target(cross_return);
            planned = cross_return;
            detour.target_source = DETOUR_TARGET_CROSS_RETURN;
            detour.cross_return_used = true;
            detour.cross_return_target = cross_return;
        }
        bool long_white_ok = false;
        if (!pre_body_edge_ok &&
            (!corridor_ok || detour.lost_count >= DETOUR_RECOVER_LOST_TRIGGER))
        {
            long_white_ok = detour_cross_long_white_target(&cross_return,
                                                           &detour.cross_long_white_col,
                                                           &detour.cross_long_white_len);
        }
        if (long_white_ok)
        {
            cross_return = detour_limit_cross_return_target(cross_return);
            detour.cross_long_white_target = cross_return;
            detour.cross_long_white_lost = 0;
            detour.cross_long_white_used = true;
            detour.cross_return_target = cross_return;
            detour.target_source = DETOUR_TARGET_LONG_WHITE;
        }
        else if (!pre_body_edge_ok &&
                 detour.cross_long_white_target > 0.0f &&
                 detour.cross_long_white_lost < DETOUR_CROSS_LONG_WHITE_LATCH_FRAMES &&
                 (!corridor_ok || detour.lost_count >= DETOUR_RECOVER_LOST_TRIGGER))
        {
            detour.cross_long_white_lost++;
            cross_return = detour_limit_cross_return_target(detour.cross_long_white_target);
            detour.cross_long_white_used = true;
            detour.cross_return_target = cross_return;
            detour.target_source = DETOUR_TARGET_LONG_WHITE;
        }
        else if (!pre_body_edge_ok &&
                 !long_white_ok &&
                 detour.cross_long_white_lost < DETOUR_CROSS_LONG_WHITE_LATCH_FRAMES)
        {
            detour.cross_long_white_lost++;
        }
        detour.debug_base_target = planned;
        planned = detour_apply_yaw_return_progress_limit(planned);
        planned = detour_apply_straight_heading_guard(planned);
        planned = detour_apply_hold_yaw_zero_assist(planned);
        planned = detour_apply_force_return_assist(planned);
        planned = detour_apply_sub_phase_target(planned);
        detour.debug_planned_target = planned;
        planned = (detour.target_col > 0.0f)
                  ? detour_step_to_ref(detour.target_col, planned,
                                       detour_counter_yaw_active()
                                       ? (detour.body_clear ? detour_counter_yaw_step() : detour_clear_counter_step())
                                       : (!detour.body_clear ? detour_pre_body_target_step() : DETOUR_MAX_DELTA))
                  : planned;
        detour.debug_filtered_target = detour_filter_target(planned);
        detour.debug_limited_target = detour_limit_target_col(detour.debug_filtered_target);
        detour.target_col = detour_finalize_target(detour.debug_limited_target);
        detour.edge_col = (uint8_t)(detour.target_col + 0.5f);
    }
    else if (pre_body_edge_ok || corridor_ok)
    {
        detour.lost_count = 0;
        detour.locked_once = true;
        float planned = pre_body_edge_ok ? edge_col : corridor_col;
        detour.target_source = pre_body_edge_ok ? DETOUR_TARGET_EDGE : DETOUR_TARGET_CORRIDOR;
        detour.debug_base_target = planned;
        planned = detour_apply_force_return_assist(planned);
        planned = detour_apply_sub_phase_target(planned);
        detour.debug_planned_target = planned;
        detour.debug_filtered_target = detour_filter_target(planned);
        detour.debug_limited_target = detour_limit_target_col(detour.debug_filtered_target);
        detour.target_col = detour_finalize_target(detour.debug_limited_target);
        detour.edge_col = (uint8_t)(detour.target_col + 0.5f);
        detour.edge_valid = true;
    }
    else
    {
        if (detour.lost_count < 255) detour.lost_count++;
        float ref = (detour.ref_mid_col > 0.0f) ? detour.ref_mid_col : (float)START_MIDDLE_COLUMN;
        bool return_search = detour_return_search_active();
        float search_ref = return_search ? detour_return_inward_target(ref) : ref;
        if (detour.target_col == 0.0f)
        {
            detour.target_col = search_ref;
        }
        else if (!stop.detect_RGB_red || detour_in_recover_phase() || detour.encoder_dist >= detour_d_back_current())
        {
            float step = return_search ? detour_return_search_drift() : DETOUR_RETURN_DRIFT;
            detour.target_col = detour_step_to_ref(detour.target_col, search_ref, step);
        }
        detour.target_source = DETOUR_TARGET_RECOVER;
        detour.debug_base_target = detour.target_col;
        detour.target_col = detour_apply_hold_yaw_zero_assist(detour.target_col);
        detour.target_col = detour_apply_force_return_assist(detour.target_col);
        detour.target_col = detour_apply_sub_phase_target(detour.target_col);
        detour.debug_planned_target = detour.target_col;
        detour.debug_filtered_target = detour.target_col;
        detour.debug_limited_target = detour_limit_target_col(detour.target_col);
        detour.target_col = detour_finalize_target(detour.debug_limited_target);
        detour.edge_col = (uint8_t)(detour.target_col + 0.5f);
        detour.edge_valid = false;
    }

    if (detour.target_col == 0.0f)
        return 0.0f;

    float differ = (float)START_MIDDLE_COLUMN - detour.target_col;
    return differ;
}

// 显式状态机推进,运行在 5ms 速度线程
void detour_state_update(void)
{
    switch (detour.state)
    {
    case DETOUR_NORMAL:
        // 直行通过后必须等当前红块真正消失,再允许下一次触发。
        if (detour.wait_red_clear)
        {
            if (!detour_red_risk_active())
            {
                detour.wait_red_clear = false;
                model_type = 0;
                last_model_type = 0;
            }
            break;
        }
        // 退出绕行后的冷却期内,允许继续看红块,但不再因同一目标残留重新触发减速。
        if (detour_red_risk_active() && detour.rearm_frames == 0)
        {
            detour.state = DETOUR_SLOW_DOWN;
            detour.slowdown_frames = 0;
            detour.slow_red_lost_frames = 0;
            detour.dr_heading = 0.0f;
            DetourChainProfiler::mark_slow_enter();
        }
        break;

    case DETOUR_SLOW_DOWN:
        detour.slowdown_frames++;
        if (detour_red_risk_active())
            detour.slow_red_lost_frames = 0;
        else if (detour.slow_red_lost_frames < 255)
            detour.slow_red_lost_frames++;
        if (model_type == 1 || model_type == 2)
        {
            uint8_t candidate_dir = (uint8_t)model_type;
            float candidate_entry_mid = (middle_line.middle[differ.far].flag == 1)
                                        ? (float)middle_line.middle[differ.far].column
                                        : (float)START_MIDDLE_COLUMN;
            detour.entry_mid_col = candidate_entry_mid;
            float entry_white = (float)START_MIDDLE_COLUMN;
            float entry_score = detour_curve_score_at_entry(&entry_white);
            uint8_t branch_rows = 0;
            uint8_t branch_score = detour_branch_score_at_entry(&branch_rows);
            bool element_cross = detour_element_cross_confirmed(branch_rows, branch_score);
            int16_t element_cross_blank = detour_element_cross_blank_height();

            detour.state = DETOUR_DETOURING;
            detour.dir = candidate_dir;
            last_model_type = model_type;
            detour.encoder_dist = 0;
            detour.slow_red_lost_frames = 0;
            detour.sub_phase = DETOUR_SUB_CUT_OUT_FAST;
            detour.sub_phase_start_dist = 0;
            detour.parallel_target_col = 0.0f;
            detour.target_col = 0;
            detour.lost_count = 0;
            detour.recover_count = 0;
            detour.locked_once = false;
            detour.cross_long_white_used = false;
            detour.cross_long_white_col = 0;
            detour.cross_long_white_len = 0;
            detour.cross_long_white_target = 0.0f;
            detour.cross_long_white_lost = DETOUR_CROSS_LONG_WHITE_LATCH_FRAMES;
            detour.wait_red_clear = false;
            detour.rearm_frames = 0;
            stop.misjudge_flag = true;            // 绕行期间屏蔽出赛道误判停车
            freeze_element_state_for_detour();    // 冻结绕行前元素状态,绕行期间禁用元素判定
            // —— L3 入口快照:航向积分清零 + 记录入口中线列——
            detour.dr_heading = 0.0f;
            detour.entry_mid_col = candidate_entry_mid;
            detour.ref_mid_col = detour.entry_mid_col;
            detour.entry_curve_score = entry_score;
            detour.entry_white_center = entry_white;
            detour.entry_branch_rows = branch_rows;
            detour.entry_branch_score = branch_score;
            detour.entry_element_cross = element_cross;
            detour.entry_cross_blank = element_cross_blank;
            detour.entry_near_red = detour_red_too_near_for_pre_aim();
            detour.entry_red_bottom = detour_current_red_bottom();
            detour.entry_cut_urgent = detour.entry_near_red ||
                                      detour.entry_red_bottom >= DETOUR_CUT_URGENT_BOTTOM_ROW ||
                                      Red.area >= DETOUR_CUT_URGENT_AREA;
            detour.scene = detour_classify_scene(candidate_dir, entry_score, branch_rows, branch_score);
            if (element_cross)
                detour.scene = DETOUR_SCENE_CROSS_OUTER;
            bool near_red = detour.entry_cut_urgent;
            bool pre_aim_enabled = (detour.scene != DETOUR_SCENE_STRAIGHT) && !near_red;
            float pre_diff = detour_pre_aim_diff_abs();
            detour.pre_aim_target_diff = (detour.dir == 1) ? pre_diff : -pre_diff;
            detour.pre_aim_yaw_target = detour_pre_aim_yaw_abs();
            detour.pre_aim_cmd_diff = 0.0f;
            detour.pre_aim_yaw = 0.0f;
            detour.pre_aim_exit_reason = pre_aim_enabled ? 0 : 3;
            detour.out_yaw_peak = 0.0f;
            detour.yaw_return_start = 0.0f;
            detour.yaw_return_target = 0.0f;
            detour.yaw_return_start_dist = 0;
            detour.yaw_return_active = false;
            detour.yaw_return_done = false;
            detour.straight_heading_guard_active = false;
            detour.hold_yaw_zero_active = false;
            detour.force_return_active = false;
            detour.pre_body_yaw_guard_active = false;
            detour_red_guard_reset();
            detour_red_guard_update();
            detour_init_corridor_target();
            if (pre_aim_enabled)
                detour.state = DETOUR_PRE_AIM;
            DetourChainProfiler::mark_detour_enter(detour.dir, detour_phase_name(), detour.encoder_dist);
#if DETOUR_DEBUG == 1
            printf("[DETOUR] start: dir=%d phase=%s scene=%s entry=%.1f target=%.1f near=%d rbm=%d back=%d exit=%d force=%d\n",
                   detour.dir, detour_phase_name(), detour_scene_name(),
                   detour.entry_mid_col, detour.target_col,
                   near_red ? 1 : 0, detour.entry_red_bottom,
                   detour_d_back_current(), detour_d_exit_current(), detour_d_force_exit_current());
#endif
        }
        else if (model_type == 3)
        {
            // 直行:直接恢复原速,并锁住当前红块直到它真正消失后才允许再次触发。
            last_model_type = model_type;
            stop.misjudge_flag = true;
            detour.wait_red_clear = true;
            detour.rearm_frames = 0;
            detour.state = DETOUR_NORMAL;
            detour.slow_red_lost_frames = 0;
            DetourChainProfiler::mark_exit("vehicle", detour.encoder_dist);
        }
        else if (detour.slowdown_frames > SLOWDOWN_TIMEOUT_FRAMES)
        {
            // 超时:无论红块是否仍被(误)检,都放弃回正常,避免持续减速卡死
            detour.state = DETOUR_NORMAL;
            detour.slow_red_lost_frames = 0;
            DetourChainProfiler::mark_exit("slow_timeout", detour.encoder_dist);
        }
        else if (detour.slow_red_lost_frames >= DETOUR_SLOW_RED_LOST_EXIT_FRAMES)
        {
            detour.state = DETOUR_NORMAL;
            detour.slow_red_lost_frames = 0;
            model_type = 0;
            last_model_type = 0;
            DetourChainProfiler::mark_exit("red_lost", detour.encoder_dist);
        }
        break;

    case DETOUR_PRE_AIM:
    {
        float yaw_target = (detour.pre_aim_yaw_target > 0.0f) ? detour.pre_aim_yaw_target : DETOUR_PRE_AIM_YAW;
        bool yaw_done = fabsf(detour.pre_aim_yaw) >= yaw_target;
        bool dist_done = detour.encoder_dist >= DETOUR_PRE_AIM_MAX_DIST;
        if (yaw_done || dist_done)
        {
            int32_t pre_aim_dist = detour.encoder_dist;
            detour.pre_aim_exit_reason = yaw_done ? 1 : 2;
            detour.state = DETOUR_DETOURING;
            detour.encoder_dist = 0;
            detour.sub_phase = DETOUR_SUB_CUT_OUT_FAST;
            detour.sub_phase_start_dist = 0;
            detour.parallel_target_col = 0.0f;
            detour.lost_count = 0;
            detour.recover_count = 0;
#if DETOUR_DEBUG == 1
            printf("[DETOUR] pre aim exit: reason=%s dir=%d dist=%d yaw=%.1f yawt=%.1f cmd=%.1f aim=%.1f scene=%s score=%.1f\n",
                   detour_pre_aim_exit_name(), detour.dir, pre_aim_dist,
                   detour.pre_aim_yaw, yaw_target, detour.pre_aim_cmd_diff,
                   detour.pre_aim_target_diff, detour_scene_name(), detour.entry_curve_score);
#endif
        }
        break;
    }

    case DETOUR_DETOURING:
    {
        if (!detour.locked_once &&
            detour.encoder_dist >= detour_d_back_current() &&
            detour.lost_count >= (DETOUR_LOST_MAX / 2))
        {
            detour.locked_once = true;
            printf("[DETOUR] prelock promote: dist=%d lost=%d dir=%d\n",
                   detour.encoder_dist, detour.lost_count, detour.dir);
        }

        bool both_edge_valid = (boundary.left[differ.far].flag == 1 && boundary.right[differ.far].flag == 1);
        float deviation = (float)fabs((float)START_MIDDLE_COLUMN - (float)middle_line.middle[differ.far].column);
        // 正常退出A:里程到位 且 双边线恢复齐 且 中线偏差小
        int32_t d_exit = detour_d_exit_current();
        bool normal_exit = (detour.encoder_dist >= d_exit && both_edge_valid && deviation < DETOUR_RECOVER_DEVIATION);
        // 正常退出B(放宽):里程到位 且 贴边线已被咬住(edge_valid) 且 target 已靠近参考中线
        //   —— 切回段双边线常扫不齐,用「咬住的单边线 + 接近参考中线」作为可退出依据,不必死等双边线
        float ref_dev = (float)fabs(detour.target_col - detour.ref_mid_col);
        bool relaxed_exit = (detour.encoder_dist >= d_exit && detour.edge_valid && ref_dev < DETOUR_RECOVER_DEVIATION);
        bool center_exit = (detour.encoder_dist >= d_exit &&
                            detour.edge_valid &&
                            (float)fabs(detour.target_col - (float)START_MIDDLE_COLUMN) <
                            (DETOUR_RECOVER_DEVIATION * DETOUR_CENTER_EXIT_SCALE));
        // 强制退出只作为失败保护:避免掉进隔壁赛道后还把普通循迹交还出去。
        int32_t d_force_exit = detour_d_force_exit_current();
        bool force_exit = (detour.encoder_dist >= d_force_exit);
        bool exit_ready = (normal_exit || relaxed_exit || center_exit);
        bool red_exit_clear = (!stop.detect_RGB_red &&
                               (!detour.red_guard_valid ||
                                detour.red_guard_lost >= DETOUR_EXIT_RED_LOST_FRAMES));
        if (!detour.body_clear)
            exit_ready = false;
        if (!red_exit_clear)
            exit_ready = false;
        if (detour_yaw_return_needed() &&
            detour_outward_heading() > DETOUR_EXIT_HEADING_MAX)
        {
            exit_ready = false;
        }
        if (force_exit && !both_edge_valid)
            exit_ready = false;

        if (exit_ready)
            detour.recover_count++;
        else
            detour.recover_count = 0;
        if (detour.recover_count >= DETOUR_RECOVER_FRAMES)
        {
            DetourChainProfiler::mark_exit("normal", detour.encoder_dist);
            detour.state = DETOUR_NORMAL;
            detour.dir = 0;
            detour.target_col = 0;
            detour.lost_count = 0;
            detour.recover_count = 0;
            detour.locked_once = false;
            detour.scene = DETOUR_SCENE_STRAIGHT;
            detour.sub_phase = DETOUR_SUB_CUT_OUT_FAST;
            detour.sub_phase_start_dist = 0;
            detour.parallel_target_col = 0.0f;
            detour.entry_curve_score = 0.0f;
            detour.entry_white_center = (float)START_MIDDLE_COLUMN;
            detour.entry_branch_rows = 0;
            detour.entry_branch_score = 0;
            detour.entry_element_cross = false;
            detour.entry_cross_blank = 0;
            detour.entry_near_red = false;
            detour.entry_cut_urgent = false;
            detour.entry_red_bottom = 0;
            detour.pre_aim_target_diff = 0.0f;
            detour.pre_aim_yaw_target = 0.0f;
            detour.pre_aim_cmd_diff = 0.0f;
            detour.pre_aim_yaw = 0.0f;
            detour.pre_aim_exit_reason = 0;
            detour.out_yaw_peak = 0.0f;
            detour.yaw_return_start = 0.0f;
            detour.yaw_return_target = 0.0f;
            detour.yaw_return_start_dist = 0;
            detour.yaw_return_active = false;
            detour.yaw_return_done = false;
            detour.straight_heading_guard_active = false;
            detour.hold_yaw_zero_active = false;
            detour.force_return_active = false;
            detour.pre_body_yaw_guard_active = false;
            detour.cross_return_used = false;
            detour.cross_return_target = 0.0f;
            detour.cross_long_white_used = false;
            detour.cross_long_white_col = 0;
            detour.cross_long_white_len = 0;
            detour.cross_long_white_target = 0.0f;
            detour.cross_long_white_lost = DETOUR_CROSS_LONG_WHITE_LATCH_FRAMES;
            detour_red_guard_reset();
            detour.wait_red_clear = true;
            detour.rearm_frames = DETOUR_REARM_FRAMES;
            model_type = 0;
            last_model_type = 0;
            restore_element_state_after_detour();
        }
        else if (force_exit)
        {
            printf("[DETOUR] abort: phase=%s dist=%d force=%d tgt=%.1f ref=%.1f lost=%d both=%d front=%d body=%d dev=%.1f rg=%d gz=[%d,%d] hdg=%.1f\n",
                   detour_phase_name(), detour.encoder_dist, detour_d_force_exit_current(),
                   detour.target_col, detour.ref_mid_col, detour.lost_count,
                   both_edge_valid ? 1 : 0, detour.front_clear ? 1 : 0, detour.body_clear ? 1 : 0,
                   deviation, detour.red_guard_valid ? 1 : 0,
                   detour.red_guard_left, detour.red_guard_right, detour.dr_heading);
            DetourChainProfiler::mark_exit("force", detour.encoder_dist);
            detour.state = DETOUR_NORMAL;
            detour.dir = 0;
            detour.target_col = 0;
            detour.lost_count = 0;
            detour.recover_count = 0;
            detour.locked_once = false;
            detour.scene = DETOUR_SCENE_STRAIGHT;
            detour.sub_phase = DETOUR_SUB_CUT_OUT_FAST;
            detour.sub_phase_start_dist = 0;
            detour.parallel_target_col = 0.0f;
            detour.entry_curve_score = 0.0f;
            detour.entry_white_center = (float)START_MIDDLE_COLUMN;
            detour.entry_branch_rows = 0;
            detour.entry_branch_score = 0;
            detour.entry_element_cross = false;
            detour.entry_cross_blank = 0;
            detour.entry_near_red = false;
            detour.entry_cut_urgent = false;
            detour.entry_red_bottom = 0;
            detour.pre_aim_target_diff = 0.0f;
            detour.pre_aim_yaw_target = 0.0f;
            detour.pre_aim_cmd_diff = 0.0f;
            detour.pre_aim_yaw = 0.0f;
            detour.pre_aim_exit_reason = 0;
            detour.out_yaw_peak = 0.0f;
            detour.yaw_return_start = 0.0f;
            detour.yaw_return_target = 0.0f;
            detour.yaw_return_start_dist = 0;
            detour.yaw_return_active = false;
            detour.yaw_return_done = false;
            detour.straight_heading_guard_active = false;
            detour.hold_yaw_zero_active = false;
            detour.force_return_active = false;
            detour.pre_body_yaw_guard_active = false;
            detour.cross_return_used = false;
            detour.cross_return_target = 0.0f;
            detour.cross_long_white_used = false;
            detour.cross_long_white_col = 0;
            detour.cross_long_white_len = 0;
            detour.cross_long_white_target = 0.0f;
            detour.cross_long_white_lost = DETOUR_CROSS_LONG_WHITE_LATCH_FRAMES;
            detour_red_guard_reset();
            detour.wait_red_clear = true;
            detour.rearm_frames = DETOUR_REARM_FRAMES;
            model_type = 0;
            last_model_type = 0;
            restore_element_state_after_detour();
        }
        break;
    }
    }
}

// 绕行里程累加(DETOURING 时),由 speed_control 在 5ms 节拍调用,与 encoder 刷新同步
void detour_accumulate_distance(void)
{
    if (detour_is_active())
    {
        int32_t step = (int32_t)encoder.left + (int32_t)encoder.right;
        if (step < 0) step = -step;
        detour.encoder_dist += step;
    }
    else if (detour.rearm_frames > 0)
    {
        detour.rearm_frames--;
    }
}

// L3 航位推算:速度线程每帧积分航向,推算「原赛道中线当前应在图像哪一列」ref_mid_col
// 仅作 L2 切回段缓漂目标 + 退出辅助判据,不直接主导打角。DETOUR_DR_ENABLE=0 时退化为中心列。
void detour_dead_reckon_update(void)
{
    if (!detour_is_active() && detour.state != DETOUR_SLOW_DOWN)
        return;

    float yaw_delta = gyro.angular_velocity.yaw * 0.005f;
    detour.dr_heading += yaw_delta;
    if (detour.state == DETOUR_SLOW_DOWN)
        return;
    if (detour.state == DETOUR_PRE_AIM)
        detour.pre_aim_yaw += yaw_delta;

    if (detour.dir >= 1 && detour.dir <= 2 &&
        !detour.yaw_return_active &&
        !detour.yaw_return_done &&
        detour.encoder_dist < detour_d_back_current())
    {
        if (fabsf(detour.dr_heading) > fabsf(detour.out_yaw_peak))
            detour.out_yaw_peak = detour.dr_heading;
    }
#if DETOUR_DR_ENABLE == 1
    // 航向积分(°):yaw 为 °/s,速度线程周期 5ms = 0.005s(与 THREAD_SPEED_PERIOD_MS 一致)
    // 入口中线在 far 行的基准列(斜率外推到 far 行;斜率为列/行)
    float entry_col = (float)START_MIDDLE_COLUMN; // 入口中线列基准(用中心近似;弯向由斜率体现)
    // 参考中线列 = 入口基准 + 车相对入口转角带来的图像列偏移
    //   车朝绕行侧转过 dr_heading 度后,原中线相对车反向移动;符号/幅度以 DETOUR_DR_COL_PER_DEG 实车标定
    detour.ref_mid_col = entry_col - detour.dr_heading * DETOUR_DR_COL_PER_DEG;
    detour.ref_mid_col = limit_value(detour.ref_mid_col, (float)RIGHT_BOUNDARY_COLUMN, (float)LEFT_BOUNDARY_COLUMN);
    detour.ref_mid_col = detour_limit_ref_mid(detour.ref_mid_col);
#else
    float base_ref = detour_ref_base_col();
    if (detour.ref_mid_col <= 0.0f)
        detour.ref_mid_col = base_ref;
    if (detour.scene == DETOUR_SCENE_STRAIGHT)
    {
        detour.ref_mid_col = base_ref;
        return;
    }

    float visible_ref = base_ref;
    bool visible_ok = detour_visible_ref_col(&visible_ref);
    bool allow_visible_ref = (detour.encoder_dist >= DETOUR_D_OUT || detour_is_curve_scene());
    if (detour.lost_count > 0 || !detour.edge_valid)
        visible_ok = false;
    if (visible_ok &&
        (detour.scene == DETOUR_SCENE_HAIRPIN_OUTER || detour.scene == DETOUR_SCENE_CROSS_OUTER) &&
        fabsf(visible_ref - base_ref) > DETOUR_CURVE_REF_ACCEPT_BAND)
    {
        visible_ok = false;
    }
    if (visible_ok && allow_visible_ref)
    {
        float drift = visible_ref - detour.ref_mid_col;
        if (drift > DETOUR_REF_DRIFT) detour.ref_mid_col += DETOUR_REF_DRIFT;
        else if (drift < -DETOUR_REF_DRIFT) detour.ref_mid_col -= DETOUR_REF_DRIFT;
        else detour.ref_mid_col = visible_ref;
    }
    else if (detour.encoder_dist < DETOUR_D_OUT && !detour_is_curve_scene())
    {
        detour.ref_mid_col = base_ref;
    }
    detour.ref_mid_col = detour_limit_ref_mid(detour.ref_mid_col);
#endif
}

float detour_speed_factor(float base_factor)
{
    if (!detour_is_active())
        return base_factor;

    float factor = base_factor;
    float outward = detour_outward_heading();
    bool straight_risk = detour.scene == DETOUR_SCENE_STRAIGHT &&
                         (detour.straight_heading_guard_active ||
                          detour_straight_heading_guard_needed() ||
                          outward >= detour_straight_heading_trigger());
    bool critical = detour.red_guard_conflict ||
                    detour_counter_yaw_active() ||
                    detour.force_return_active ||
                    detour_force_return_needed() ||
                    (detour.scene == DETOUR_SCENE_STRAIGHT &&
                     outward >= (detour_straight_heading_trigger() + 6.0f));

    if (straight_risk && factor > DETOUR_STRAIGHT_RISK_SPEED_FACTOR)
        factor = DETOUR_STRAIGHT_RISK_SPEED_FACTOR;
    if (critical && factor > DETOUR_STRAIGHT_CRITICAL_SPEED_FACTOR)
        factor = DETOUR_STRAIGHT_CRITICAL_SPEED_FACTOR;
    if ((detour.force_return_active || detour_force_return_needed()) &&
        factor > DETOUR_FORCE_RETURN_SPEED_FACTOR)
    {
        factor = DETOUR_FORCE_RETURN_SPEED_FACTOR;
    }
    if (detour_counter_yaw_active() && factor > DETOUR_COUNTER_YAW_SPEED_FACTOR)
    {
        factor = DETOUR_COUNTER_YAW_SPEED_FACTOR;
    }
    if (detour.state == DETOUR_DETOURING &&
        !detour.body_clear &&
        detour.dir >= 1 && detour.dir <= 2 &&
        outward >= DETOUR_PRE_BODY_YAW_GUARD_STRONG_HEADING &&
        factor > DETOUR_PRE_BODY_YAW_GUARD_SPEED_FACTOR)
    {
        factor = DETOUR_PRE_BODY_YAW_GUARD_SPEED_FACTOR;
    }
    if (detour_cut_out_early_active() && factor > DETOUR_CUT_OUT_EARLY_SPEED_FACTOR)
    {
        factor = DETOUR_CUT_OUT_EARLY_SPEED_FACTOR;
    }
    if (detour_near_red_cutout_active() && factor > DETOUR_NEAR_RED_SPEED_FACTOR)
    {
        factor = DETOUR_NEAR_RED_SPEED_FACTOR;
    }
    return factor;
}

// 统一绕行调试输出:状态转移事件 + 节流周期状态
void detour_debug_print(void)
{
#if DETOUR_DEBUG == 1
    static DetourState last_state = DETOUR_NORMAL;
    if (detour.state != last_state)
    {
        const char* names[] = {"NORMAL", "SLOW_DOWN", "PRE_AIM", "DETOURING"};
        printf("[DETOUR] 状态: %s -> %s | dir=%d dist=%d\n",
               names[last_state], names[detour.state], detour.dir, detour.encoder_dist);
        last_state = detour.state;
    }
    if (detour.state == DETOUR_PRE_AIM)
    {
        static uint8_t pre_cnt = 0;
        if (++pre_cnt >= 20)
        {
            pre_cnt = 0;
            printf("[DETOUR] pre: dir=%d dist=%d cmd=%.1f yaw=%.1f/%.1f exit=%s red=%d\n",
                   detour.dir, detour.encoder_dist, detour.pre_aim_cmd_diff,
                   detour.pre_aim_yaw, detour.pre_aim_yaw_target,
                   detour_pre_aim_exit_name(), stop.detect_RGB_red ? 1 : 0);
        }
    }
    if (detour.state == DETOUR_SLOW_DOWN)
    {
        static uint8_t slow_cnt = 0;
        if (++slow_cnt >= 20)
        {
            slow_cnt = 0;
            printf("[DETOUR] slow: frames=%d lost=%d model=%d red=%d block=(%d,%d) rbm=%d hdg=%.1f\n",
                   detour.slowdown_frames, detour.slow_red_lost_frames,
                   model_type, stop.detect_RGB_red ? 1 : 0,
                   detour_red_risk_x(), detour_red_risk_y(),
                   detour_current_red_bottom(), detour.dr_heading);
        }
    }
    if (detour.state == DETOUR_DETOURING)
    {
        static uint8_t cnt = 0;
        if (++cnt >= 40) // 5ms*40=200ms
        {
            cnt = 0;
            bool both_edge_valid = (boundary.left[differ.far].flag == 1 && boundary.right[differ.far].flag == 1);
            float deviation = (float)fabs((float)START_MIDDLE_COLUMN - (float)middle_line.middle[differ.far].column);
            float ref_dev = (float)fabs(detour.target_col - detour.ref_mid_col);
            int32_t d_exit = detour_d_exit_current();
            bool normal_exit = (detour.encoder_dist >= d_exit && both_edge_valid && deviation < DETOUR_RECOVER_DEVIATION);
            bool relaxed_exit = (detour.encoder_dist >= d_exit && detour.edge_valid && ref_dev < DETOUR_RECOVER_DEVIATION);
            bool center_exit = (detour.encoder_dist >= d_exit &&
                                detour.edge_valid &&
                                (float)fabs(detour.target_col - (float)START_MIDDLE_COLUMN) <
                                (DETOUR_RECOVER_DEVIATION * DETOUR_CENTER_EXIT_SCALE));
            int32_t d_force_exit = detour_d_force_exit_current();
            bool force_exit = (detour.encoder_dist >= d_force_exit);
            bool red_exit_clear = (!stop.detect_RGB_red &&
                                   (!detour.red_guard_valid ||
                                    detour.red_guard_lost >= DETOUR_EXIT_RED_LOST_FRAMES));
            DetourRedBox red = detour_red_box_half();
            printf("[DETOUR] run: phase=%s dir=%d dist=%d tgt=%.1f ref=%.1f src=%s lost=%d both=%d front=%d body=%d rv=%d rb=[%d,%d] rg=%d gz=[%d,%d] yaw=%.1f pyg=%d dev=%.1f exit=%d/%d/%d/%d/%d red=%d\n",
                   detour_phase_name(), detour.dir, detour.encoder_dist,
                   detour.target_col, detour.ref_mid_col, detour_target_source_name(),
                   detour.lost_count, both_edge_valid ? 1 : 0,
                   detour.front_clear ? 1 : 0, detour.body_clear ? 1 : 0,
                   red.valid ? 1 : 0, red.left, red.right,
                   detour.red_guard_valid ? 1 : 0,
                   detour.red_guard_left, detour.red_guard_right,
                   detour.dr_heading, detour.pre_body_yaw_guard_active ? 1 : 0, deviation,
                   normal_exit ? 1 : 0, relaxed_exit ? 1 : 0, center_exit ? 1 : 0,
                   red_exit_clear ? 1 : 0, force_exit ? 1 : 0,
                   stop.detect_RGB_red ? 1 : 0);
        }
        // printf("[DETOUR] dist=%d\n", detour.encoder_dist);
    }
#endif
}
