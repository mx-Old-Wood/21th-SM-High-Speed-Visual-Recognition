#include "detour.h"
#include <atomic>

//=================================================== 绕行内部计算辅助 =================================================
// 这些结构和函数只服务于绕行状态机，不作为跨模块接口。
namespace detour_logic
{

struct ConfirmationState
{
    unsigned int hits;
    unsigned int losses;
    bool confirmed;

    ConfirmationState() : hits(0U), losses(0U), confirmed(false) {}
};

struct CorridorGeometry
{
    unsigned int rows;
    unsigned int streak;
    unsigned int center_rows;
    unsigned int near_center_rows;
    unsigned int branch_rows;
    float max_middle_step;
    float max_width_step;
    float mean_width;
    float local_slope;
    float local_fit_rms;
};

struct CorridorLimits
{
    unsigned int min_rows;
    unsigned int min_streak;
    unsigned int min_near_center_rows;
    unsigned int max_branch_rows;
    float max_middle_step;
    float max_width_step;
    float max_local_slope;
    float max_local_fit_rms;
    float min_width;
    float max_width;
    float min_width_ratio;
    float max_width_ratio;
};

enum CorridorFailure
{
    CORRIDOR_FAIL_PHASE       = 1U << 0,
    CORRIDOR_FAIL_SEED        = 1U << 1,
    CORRIDOR_FAIL_ROWS        = 1U << 2,
    CORRIDOR_FAIL_STREAK      = 1U << 3,
    CORRIDOR_FAIL_NEAR_CENTER = 1U << 4,
    CORRIDOR_FAIL_BRANCH      = 1U << 5,
    CORRIDOR_FAIL_MIDDLE_STEP = 1U << 6,
    CORRIDOR_FAIL_WIDTH_STEP  = 1U << 7,
    CORRIDOR_FAIL_WIDTH_RANGE = 1U << 8,
    CORRIDOR_FAIL_WIDTH_RATIO = 1U << 9,
    CORRIDOR_FAIL_LOCAL_FIT   = 1U << 10,
    CORRIDOR_FAIL_ENTRY_BAND  = 1U << 11
};

inline float clamp(float value, float minimum, float maximum)
{
    if (value < minimum) return minimum;
    if (value > maximum) return maximum;
    return value;
}

inline float direction_sign(unsigned int direction)
{
    if (direction == 1U) return 1.0f;
    if (direction == 2U) return -1.0f;
    return 0.0f;
}

inline float physical_yaw_rate(float outward_rate, unsigned int direction)
{
    return outward_rate * direction_sign(direction);
}

inline float heading_yaw_rate(float outward_heading, float target_heading,
                              float kp, float max_rate)
{
    return clamp((target_heading - outward_heading) * kp, -max_rate, max_rate);
}

inline float cut_out_yaw_rate(float outward_rate, float outward_heading,
                              float max_rate, float taper_start, float taper_end)
{
    if (outward_rate <= 0.0f)
        return outward_rate;

    float allowed = max_rate;
    if (outward_heading >= taper_end)
        allowed = 0.0f;
    else if (outward_heading > taper_start)
        allowed *= (taper_end - outward_heading) / (taper_end - taper_start);

    return (outward_rate > allowed) ? allowed : outward_rate;
}

inline float limit_inward_yaw_rate(float outward_rate, float max_inward_rate)
{
    return (outward_rate < -max_inward_rate) ? -max_inward_rate : outward_rate;
}

inline float pass_inward_yaw_rate(float outward_rate, float outward_heading,
                                  float safe_lower, float band_width,
                                  float max_inward_rate)
{
    if (outward_rate >= 0.0f)
        return outward_rate;

    float scale = clamp((outward_heading - safe_lower) / band_width,
                        0.0f, 1.0f);
    return limit_inward_yaw_rate(outward_rate, max_inward_rate * scale);
}

inline float slew(float current, float target, float max_step)
{
    return clamp(target, current - max_step, current + max_step);
}

inline bool lane_width_matches(float current_width, float reference_width,
                               float min_ratio, float max_ratio)
{
    if (current_width <= 0.0f || reference_width <= 0.0f)
        return false;
    return current_width >= reference_width * min_ratio &&
           current_width <= reference_width * max_ratio;
}

inline unsigned int corridor_geometry_failures(
    const CorridorGeometry &geometry,
    const CorridorLimits &limits,
    float reference_width)
{
    unsigned int failures = 0U;
    if (geometry.rows < limits.min_rows)
        failures |= CORRIDOR_FAIL_ROWS;
    if (geometry.streak < limits.min_streak)
        failures |= CORRIDOR_FAIL_STREAK;
    if (geometry.near_center_rows < limits.min_near_center_rows)
        failures |= CORRIDOR_FAIL_NEAR_CENTER;
    if (geometry.branch_rows > limits.max_branch_rows)
        failures |= CORRIDOR_FAIL_BRANCH;
    if (geometry.max_middle_step > limits.max_middle_step)
        failures |= CORRIDOR_FAIL_MIDDLE_STEP;
    if (geometry.max_width_step > limits.max_width_step)
        failures |= CORRIDOR_FAIL_WIDTH_STEP;
    if (geometry.mean_width < limits.min_width ||
        geometry.mean_width > limits.max_width)
    {
        failures |= CORRIDOR_FAIL_WIDTH_RANGE;
    }
    if (!lane_width_matches(geometry.mean_width, reference_width,
                            limits.min_width_ratio,
                            limits.max_width_ratio))
    {
        failures |= CORRIDOR_FAIL_WIDTH_RATIO;
    }
    if (geometry.local_slope < -limits.max_local_slope ||
        geometry.local_slope > limits.max_local_slope ||
        geometry.local_fit_rms > limits.max_local_fit_rms)
    {
        failures |= CORRIDOR_FAIL_LOCAL_FIT;
    }
    return failures;
}

inline void update_confirmation(ConfirmationState &state, bool candidate,
                                unsigned int required_hits,
                                unsigned int revoke_losses)
{
    if (candidate)
    {
        state.losses = 0U;
        if (state.hits < required_hits)
            state.hits++;
        if (state.hits >= required_hits)
            state.confirmed = true;
        return;
    }

    if (state.losses < revoke_losses)
        state.losses++;
    if (!state.confirmed || state.losses >= revoke_losses)
    {
        state.hits = 0U;
        if (state.losses >= revoke_losses)
            state.confirmed = false;
    }
}

} // namespace detour_logic

//=================================================== 绕行状态与主链路 =================================================
DetourCtrl detour;

static float detour_outward_heading(void);
static const char* detour_phase_name(void);
static int16_t detour_current_red_bottom(void);
static void detour_red_observation_reset(void);
static void detour_red_observation_update(void);
static void detour_shadow_clearance_reset(void);
static void detour_shadow_pose_update(int32_t encoder_step);
static std::atomic<uint32_t> detour_edge_observation(0);
static uint16_t detour_edge_publish_seq;
static std::atomic<uint32_t> detour_white_observation(0);
static uint16_t detour_white_publish_seq;
static bool detour_scan_edge_valid;
static bool detour_scan_corridor_candidate;
static bool detour_scan_bend_corridor_candidate;
static bool detour_scan_open_region_candidate;
static const uint32_t DETOUR_OBSERVATION_SINGLE_BIT = (1U << 25);
static const uint32_t DETOUR_OBSERVATION_CORRIDOR_BIT = (1U << 26);
static const uint32_t DETOUR_OBSERVATION_STRAIGHT_CROSS_BIT = (1U << 27);
static const uint32_t DETOUR_OBSERVATION_OPEN_REGION_BIT = (1U << 28);
static const uint32_t DETOUR_OBSERVATION_BEND_CORRIDOR_BIT = (1U << 29);
static std::atomic<uint32_t> detour_current_track_snapshot(0);
static std::atomic<uint32_t> detour_stable_track_snapshot(0);

struct DetourWhiteRun
{
    uint8_t left_col;
    uint8_t right_col;
};

static uint8_t detour_scan_row_runs(uint8_t row, DetourWhiteRun *segments,
                                    uint8_t max_segments);
static bool detour_runs_overlap(const DetourWhiteRun &a,
                                const DetourWhiteRun &b, int16_t margin);

struct DetourTrackSnapshot
{
    float mid_col;
    float lane_width;
    bool valid;
};

enum DetourEntryMidSource
{
    DETOUR_ENTRY_MID_CENTER = 0,
    DETOUR_ENTRY_MID_CURRENT,
    DETOUR_ENTRY_MID_HISTORY
};

static DetourEntryMidSource detour_entry_mid_source = DETOUR_ENTRY_MID_CENTER;

bool detour_is_active(void)
{
    return detour.state == DETOUR_DETOURING;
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

static uint32_t detour_pack_track_snapshot(const DetourTrackSnapshot &snapshot)
{
    if (!snapshot.valid)
        return 0U;
    uint32_t mid = (uint32_t)(snapshot.mid_col * 4.0f + 0.5f);
    uint32_t width = (uint32_t)(snapshot.lane_width * 4.0f + 0.5f);
    if (mid > 0x3ffU) mid = 0x3ffU;
    if (width > 0x3ffU) width = 0x3ffU;
    return mid | (width << 10) | (1U << 20);
}

static DetourTrackSnapshot detour_unpack_track_snapshot(uint32_t packed)
{
    DetourTrackSnapshot snapshot = {0.0f, 0.0f, false};
    if ((packed & (1U << 20)) == 0U)
        return snapshot;
    snapshot.mid_col = (float)(packed & 0x3ffU) * 0.25f;
    snapshot.lane_width = (float)((packed >> 10) & 0x3ffU) * 0.25f;
    snapshot.valid = true;
    return snapshot;
}

static DetourTrackSnapshot detour_measure_current_track(void)
{
    DetourTrackSnapshot snapshot = {0.0f, 0.0f, false};

    int far_row = (int)differ.far;
    if (far_row < WANT_END_ROW) far_row = WANT_END_ROW;
    if (far_row > WANT_START_ROW) far_row = WANT_START_ROW;

    int row_start = far_row - 2;
    int row_end = far_row + 2;
    if (row_start < WANT_END_ROW) row_start = WANT_END_ROW;
    if (row_end > WANT_START_ROW) row_end = WANT_START_ROW;

    float mid_sum = 0.0f;
    uint8_t mid_count = 0;
    for (int row = row_start; row <= row_end; row++)
    {
        if (boundary.left[row].flag != 1 ||
            boundary.right[row].flag != 1 ||
            boundary.right[row].column <= boundary.left[row].column)
        {
            continue;
        }
        mid_sum += 0.5f * ((float)boundary.left[row].column +
                           (float)boundary.right[row].column);
        mid_count++;
    }

    float width_sum = 0.0f;
    uint8_t width_count = 0;
    uint8_t max_streak = 0;
    uint8_t streak = 0;
    bool previous_valid = false;
    DetourWhiteRun previous = {};
    for (int row = WANT_START_ROW;
         row > WANT_START_ROW - DETOUR_SCAN_ROWS && row >= WANT_END_ROW;
         row--)
    {
        DetourWhiteRun runs[12] = {};
        uint8_t run_count = detour_scan_row_runs((uint8_t)row, runs, 12);
        int center_index = -1;
        for (uint8_t i = 0; i < run_count; i++)
        {
            if (runs[i].left_col <= START_MIDDLE_COLUMN &&
                runs[i].right_col >= START_MIDDLE_COLUMN)
            {
                center_index = (int)i;
                break;
            }
        }
        if (center_index < 0)
        {
            streak = 0;
            previous_valid = false;
            continue;
        }

        const DetourWhiteRun &run = runs[center_index];
        if (previous_valid &&
            !detour_runs_overlap(previous, run, DETOUR_TRACK_OVERLAP_MARGIN))
        {
            streak = 0;
            previous_valid = false;
            continue;
        }
        float width = (float)run.right_col - (float)run.left_col + 1.0f;
        if (width < DETOUR_ENTRY_LANE_WIDTH_MIN ||
            width > DETOUR_ENTRY_LANE_WIDTH_MAX)
        {
            streak = 0;
            previous_valid = false;
            continue;
        }
        width_sum += width;
        width_count++;
        streak++;
        if (streak > max_streak) max_streak = streak;
        previous = run;
        previous_valid = true;
    }

    if (mid_count < 3 || width_count < DETOUR_CORRIDOR_MIN_ROWS ||
        max_streak < DETOUR_CORRIDOR_MIN_STREAK)
    {
        return snapshot;
    }

    snapshot.mid_col = mid_sum / (float)mid_count;
    snapshot.lane_width = width_sum / (float)width_count;
    snapshot.valid = snapshot.mid_col > LEFT_BOUNDARY_COLUMN &&
                     snapshot.mid_col < RIGHT_BOUNDARY_COLUMN;
    return snapshot;
}

void detour_track_snapshot_update(void)
{
    static DetourTrackSnapshot candidate = {0.0f, 0.0f, false};
    static uint8_t candidate_frames = 0;

    if (detour.state != DETOUR_NORMAL)
        return;

    bool straight_cross_candidate = probe_straight_cross();

    // 红块、十字开口或其他十字状态下不更新入口参考，
    // 保留更早的干净HISTORY，避免合成边界或岔路宽白域污染中线。
    if (stop.detect_RGB_red || crossroad.active() || straight_cross_candidate)
    {
        detour_current_track_snapshot.store(0U, std::memory_order_release);
        candidate.valid = false;
        candidate_frames = 0;
        return;
    }

    DetourTrackSnapshot current = detour_measure_current_track();
    detour_current_track_snapshot.store(
        detour_pack_track_snapshot(current), std::memory_order_release);

    if (!current.valid)
    {
        candidate.valid = false;
        candidate_frames = 0;
        return;
    }

    bool consistent = candidate.valid &&
                      fabsf(current.mid_col - candidate.mid_col) <=
                          DETOUR_ENTRY_MID_STABLE_DELTA &&
                      fabsf(current.lane_width - candidate.lane_width) <=
                          DETOUR_ENTRY_WIDTH_STABLE_DELTA;
    if (!consistent)
    {
        candidate = current;
        candidate_frames = 1;
        return;
    }

    candidate.mid_col = 0.5f * (candidate.mid_col + current.mid_col);
    candidate.lane_width = 0.5f * (candidate.lane_width + current.lane_width);
    if (candidate_frames < DETOUR_ENTRY_STABLE_FRAMES)
        candidate_frames++;
    if (candidate_frames >= DETOUR_ENTRY_STABLE_FRAMES)
    {
        detour_stable_track_snapshot.store(
            detour_pack_track_snapshot(candidate), std::memory_order_release);
    }
}

static DetourTrackSnapshot detour_capture_entry_track(void)
{
    DetourTrackSnapshot snapshot = detour_unpack_track_snapshot(
        detour_stable_track_snapshot.load(std::memory_order_acquire));
    if (snapshot.valid)
    {
        detour_entry_mid_source = DETOUR_ENTRY_MID_HISTORY;
        return snapshot;
    }

    snapshot = detour_unpack_track_snapshot(
        detour_current_track_snapshot.load(std::memory_order_acquire));
    if (snapshot.valid)
    {
        detour_entry_mid_source = DETOUR_ENTRY_MID_CURRENT;
        return snapshot;
    }

    snapshot.mid_col = (float)START_MIDDLE_COLUMN;
    snapshot.lane_width = 0.0f;
    snapshot.valid = true;
    detour_entry_mid_source = DETOUR_ENTRY_MID_CENTER;
    return snapshot;
}

static const char *detour_entry_mid_source_name(void)
{
    switch (detour_entry_mid_source)
    {
    case DETOUR_ENTRY_MID_CURRENT:
        return "CURRENT";
    case DETOUR_ENTRY_MID_HISTORY:
        return "HISTORY";
    default:
        return "CENTER";
    }
}

static const char* detour_phase_name(void)
{
    switch (detour.phase)
    {
    case DETOUR_PHASE_CUT_OUT:
        return "CUT_OUT";
    case DETOUR_PHASE_PASS:
        return "PASS";
    case DETOUR_PHASE_RETURN:
        return "RETURN";
    default:
        return "UNKNOWN";
    }
}

static const char* detour_steer_mode_name(void)
{
    switch (detour.steer_mode)
    {
    case DETOUR_STEER_EDGE:
        return "EDGE";
    case DETOUR_STEER_HEADING:
        return "HEADING";
    default:
        return "NONE";
    }
}

struct DetourDistanceSample
{
    int16_t bottom_row;
    float distance_cm;
};

static bool detour_entry_distance_cm(int16_t bottom_row, float *distance_cm)
{
    static const DetourDistanceSample samples[] = {
        {52, 55.0f}, {54, 50.0f}, {55, 47.5f}, {56, 45.0f},
        {57, 42.5f}, {58, 40.0f}, {59, 38.8f}, {60, 37.5f},
        {61, 36.2f}, {62, 35.0f}, {63, 33.3f}, {64, 31.7f},
        {66, 29.0f}, {70, 25.0f}
    };
    const size_t count = sizeof(samples) / sizeof(samples[0]);
    if (distance_cm == nullptr || bottom_row < samples[0].bottom_row)
        return false;

    if (bottom_row >= samples[count - 1].bottom_row)
    {
        *distance_cm = samples[count - 1].distance_cm;
        return true;
    }

    for (size_t i = 1; i < count; i++)
    {
        if (bottom_row > samples[i].bottom_row)
            continue;

        float row_span = (float)(samples[i].bottom_row - samples[i - 1].bottom_row);
        float t = (row_span > 0.0f)
                  ? (float)(bottom_row - samples[i - 1].bottom_row) / row_span
                  : 0.0f;
        *distance_cm = samples[i - 1].distance_cm +
                       t * (samples[i].distance_cm - samples[i - 1].distance_cm);
        return true;
    }
    return false;
}

static float detour_lateral_clearance_limit(void)
{
    return DETOUR_OBSTACLE_HALF_WIDTH_CM +
           DETOUR_ENTRY_CLEARANCE_MARGIN_CM +
           DETOUR_ENTRY_REQUIRED_MARGIN_CM;
}

static void detour_shadow_clearance_reset(void)
{
    detour.front_clear = false;
    detour.body_clear = false;
    detour.shadow_entry_z_cm = 0.0f;
    detour.shadow_distance_valid = detour_entry_distance_cm(
        detour.entry_red_bottom, &detour.shadow_entry_z_cm);
    detour.shadow_forward_cm = 0.0f;
    detour.shadow_lateral_cm = 0.0f;
    detour.shadow_front_inner_cm = -DETOUR_VEHICLE_HALF_WIDTH_CM;
    detour.shadow_rear_inner_cm = -DETOUR_VEHICLE_HALF_WIDTH_CM;
    detour.shadow_front_forward_cm = DETOUR_CAMERA_TO_FRONT_CM;
    detour.shadow_rear_forward_cm = -DETOUR_CAMERA_TO_REAR_CM;
    detour.shadow_front_leading_cm = DETOUR_CAMERA_TO_FRONT_CM;
    detour.shadow_near_remaining_cm = detour.shadow_distance_valid
        ? detour.shadow_entry_z_cm - detour.shadow_front_leading_cm
        : 0.0f;
    detour.shadow_entry_lateral_margin_cm =
        detour.shadow_front_inner_cm - detour_lateral_clearance_limit();
    detour.approach_lateral_safe = false;
    detour.approach_deadline_missed = false;
    detour.shadow_front_safe_frames = 0;
    detour.shadow_body_safe_frames = 0;
    detour.shadow_front_reason = 0;
    detour.shadow_body_reason = 0;
}

static void detour_shadow_pose_update(int32_t encoder_step)
{
    if (detour.state != DETOUR_DETOURING || encoder_step == 0)
        return;

    float ds = (float)encoder_step / DETOUR_ENCODER_SUM_PULSES_PER_CM;
    float heading_rad = detour_outward_heading() * 0.017453292519943295f;
    detour.shadow_forward_cm += ds * cosf(heading_rad);
    detour.shadow_lateral_cm += ds * sinf(heading_rad);
}

static uint8_t detour_clear_reason(bool lateral_safe, bool longitudinal_safe)
{
    if (lateral_safe)
        return 1;
    if (longitudinal_safe)
        return 2;
    return 0;
}

struct DetourBodyCorners
{
    float front_leading_x;
    float front_inner_y;
    float front_trailing_x;
    float rear_inner_y;
    float rear_trailing_x;
};

static DetourBodyCorners detour_body_corners(float heading_rad)
{
    float sin_heading = sinf(heading_rad);
    float cos_heading = cosf(heading_rad);
    float half_width = DETOUR_VEHICLE_HALF_WIDTH_CM;
    float longitudinal_width = half_width * fabsf(sin_heading);
    DetourBodyCorners corners;
    corners.front_leading_x = detour.shadow_forward_cm +
        DETOUR_CAMERA_TO_FRONT_CM * cos_heading +
        longitudinal_width;
    corners.front_inner_y = detour.shadow_lateral_cm +
        DETOUR_CAMERA_TO_FRONT_CM * sin_heading -
        half_width * cos_heading;
    corners.front_trailing_x = detour.shadow_forward_cm +
        DETOUR_CAMERA_TO_FRONT_CM * cos_heading -
        longitudinal_width;
    corners.rear_inner_y = detour.shadow_lateral_cm -
        DETOUR_CAMERA_TO_REAR_CM * sin_heading -
        half_width * cos_heading;
    corners.rear_trailing_x = detour.shadow_forward_cm -
        DETOUR_CAMERA_TO_REAR_CM * cos_heading -
        longitudinal_width;
    return corners;
}

static const char *detour_clear_reason_name(uint8_t reason)
{
    return (reason == 1) ? "LATERAL" : ((reason == 2) ? "LONGITUDINAL" : "NONE");
}

static void detour_clearance_update(void)
{
    if (detour.state != DETOUR_DETOURING || detour.dir < 1 || detour.dir > 2)
        return;
    if (detour.body_clear)
    {
        detour.front_clear = true;
        return;
    }

    float heading_rad = detour_outward_heading() * 0.017453292519943295f;
    DetourBodyCorners corners = detour_body_corners(heading_rad);
    detour.shadow_front_inner_cm = corners.front_inner_y;
    detour.shadow_rear_inner_cm = corners.rear_inner_y;
    detour.shadow_front_forward_cm = corners.front_trailing_x;
    detour.shadow_rear_forward_cm = corners.rear_trailing_x;
    detour.shadow_front_leading_cm = corners.front_leading_x;

    float lateral_limit = detour_lateral_clearance_limit();
    detour.shadow_entry_lateral_margin_cm =
        detour.shadow_front_inner_cm - lateral_limit;
    detour.approach_lateral_safe =
        detour.shadow_entry_lateral_margin_cm >= 0.0f;
    detour.shadow_near_remaining_cm = detour.shadow_distance_valid
        ? detour.shadow_entry_z_cm - detour.shadow_front_leading_cm
        : 0.0f;
    if (!detour.approach_deadline_missed &&
        detour.phase == DETOUR_PHASE_CUT_OUT &&
        detour.shadow_distance_valid && !detour.approach_lateral_safe &&
        detour.shadow_near_remaining_cm <= DETOUR_APPROACH_RESERVE_CM)
    {
        detour.approach_deadline_missed = true;
#if DETOUR_DEBUG == 1
        printf("[DETOUR APPROACH MISS] dist=%d lead=%.1f near=%.1f "
               "remain=%.1f inner=%.1f limit=%.1f margin=%.1f\n",
               detour.encoder_dist, detour.shadow_front_leading_cm,
               detour.shadow_entry_z_cm, detour.shadow_near_remaining_cm,
               detour.shadow_front_inner_cm, lateral_limit,
               detour.shadow_entry_lateral_margin_cm);
#endif
    }

    float obstacle_far = detour.shadow_entry_z_cm +
                         DETOUR_OBSTACLE_DEPTH_CM + DETOUR_LONGITUDINAL_MARGIN_CM;
    float rear_lateral_limit = lateral_limit +
                               DETOUR_REAR_RELEASE_MARGIN_CM;
    bool front_lateral_safe = detour.shadow_front_inner_cm >= lateral_limit;
    bool rear_lateral_safe =
        detour.shadow_rear_inner_cm >= rear_lateral_limit;
    bool front_longitudinal_safe = detour.shadow_distance_valid &&
                                   detour.shadow_front_forward_cm >= obstacle_far;
    bool rear_longitudinal_safe = detour.shadow_distance_valid &&
                                  detour.shadow_rear_forward_cm >= obstacle_far;

    uint8_t front_reason = detour_clear_reason(front_lateral_safe, front_longitudinal_safe);
    if (front_reason != 0)
    {
        if (detour.shadow_front_safe_frames < 255)
            detour.shadow_front_safe_frames++;
    }
    else
    {
        detour.shadow_front_safe_frames = 0;
    }

    uint8_t body_reason = detour_clear_reason(rear_lateral_safe, rear_longitudinal_safe);
    if (body_reason != 0)
    {
        if (detour.shadow_body_safe_frames < 255)
            detour.shadow_body_safe_frames++;
    }
    else
    {
        detour.shadow_body_safe_frames = 0;
    }

    if (!detour.front_clear &&
        detour.shadow_front_safe_frames >= DETOUR_CLEAR_CONFIRM_FRAMES)
    {
        detour.front_clear = true;
        detour.shadow_front_reason = front_reason;
#if DETOUR_DEBUG == 1
        printf("[DETOUR CLEAR] front reason=%s dist=%d z=%.1f pos=%.1f/%.1f "
               "corner=%.1f long=%.1f lead=%.1f remain=%.1f margin=%.1f miss=%d\n",
               detour_clear_reason_name(front_reason), detour.encoder_dist,
               detour.shadow_entry_z_cm, detour.shadow_forward_cm,
               detour.shadow_lateral_cm, detour.shadow_front_inner_cm,
               detour.shadow_front_forward_cm,
               detour.shadow_front_leading_cm,
               detour.shadow_near_remaining_cm,
               detour.shadow_entry_lateral_margin_cm,
               detour.approach_deadline_missed ? 1 : 0);
#endif
    }
    if (detour.shadow_body_safe_frames >= DETOUR_CLEAR_CONFIRM_FRAMES)
    {
        detour.front_clear = true;
        detour.body_clear = true;
        detour.shadow_body_reason = body_reason;
#if DETOUR_DEBUG == 1
        printf("[DETOUR CLEAR] body reason=%s dist=%d z=%.1f pos=%.1f/%.1f "
               "corner=%.1f long=%.1f lead=%.1f remain=%.1f "
               "rear_limit=%.1f rear_margin=%.1f miss=%d\n",
               detour_clear_reason_name(body_reason), detour.encoder_dist,
               detour.shadow_entry_z_cm, detour.shadow_forward_cm,
               detour.shadow_lateral_cm, detour.shadow_rear_inner_cm,
               detour.shadow_rear_forward_cm,
               detour.shadow_front_leading_cm,
               detour.shadow_near_remaining_cm,
               rear_lateral_limit,
               detour.shadow_rear_inner_cm - rear_lateral_limit,
               detour.approach_deadline_missed ? 1 : 0);
#endif
    }
}

static float detour_front_inner_at_heading(float outward_heading)
{
    float heading_rad = outward_heading * 0.017453292519943295f;
    return detour.shadow_lateral_cm +
           DETOUR_CAMERA_TO_FRONT_CM * sinf(heading_rad) -
           DETOUR_VEHICLE_HALF_WIDTH_CM * cosf(heading_rad);
}

static bool detour_front_longitudinal_clear(void)
{
    float obstacle_far = detour.shadow_entry_z_cm +
                         DETOUR_OBSTACLE_DEPTH_CM +
                         DETOUR_LONGITUDINAL_MARGIN_CM;
    return detour.shadow_distance_valid &&
           detour.shadow_front_forward_cm >= obstacle_far;
}

static float detour_pass_safe_band_upper(void)
{
    float upper = detour.pass_safe_heading + DETOUR_PASS_SAFE_BAND_WIDTH;
    return (upper < DETOUR_CUT_OUT_YAW_TAPER_END)
           ? upper : DETOUR_CUT_OUT_YAW_TAPER_END;
}

static void detour_update_pass_safe_heading(void)
{
    if (detour.phase != DETOUR_PHASE_PASS)
        return;

    if (detour_front_longitudinal_clear())
    {
        detour.pass_safe_heading = 0.0f;
    }
    else
    {
        float candidate = detour.pass_safe_heading -
                          DETOUR_PASS_SAFE_HEADING_STEP;
        if (candidate < 0.0f)
            candidate = 0.0f;
        float lateral_limit = detour_lateral_clearance_limit();
        if (detour_front_inner_at_heading(candidate) >= lateral_limit)
            detour.pass_safe_heading = candidate;
    }

    float lateral_limit = detour_lateral_clearance_limit();
    detour.debug_pass_front_margin =
        detour_front_inner_at_heading(detour.pass_safe_heading) -
        lateral_limit;
    float upper = detour_pass_safe_band_upper();
    detour.pass_hold_heading = 0.5f *
        (detour.pass_safe_heading + upper);
}

static float detour_entry_reference_col(void)
{
    return (detour.entry_mid_col > 0.0f)
           ? detour.entry_mid_col
           : (float)START_MIDDLE_COLUMN;
}

static float detour_edge_target_col(uint8_t edge_col)
{
    float offset = (detour.dir == 1)
                   ? -DETOUR_EDGE_OUTWARD_OFFSET
                   : DETOUR_EDGE_OUTWARD_OFFSET;
    return (float)edge_col + offset;
}

static float detour_cross_search_edge_band(void)
{
    float band = detour.entry_lane_width *
                 DETOUR_CROSS_SEARCH_EDGE_BAND_RATIO;
    return detour_logic::clamp(
        band,
        DETOUR_CROSS_SEARCH_EDGE_BAND_MIN,
        DETOUR_CROSS_SEARCH_EDGE_BAND_MAX);
}

static bool detour_return_side_policy_active(void)
{
    return detour.phase == DETOUR_PHASE_PASS ||
           detour.phase == DETOUR_PHASE_RETURN;
}

static const char* detour_edge_preference_name(void)
{
    return detour_return_side_policy_active() ? "RET" : "OUT";
}

static float detour_return_side_edge_reference(uint8_t dir)
{
    float band = detour_cross_search_edge_band();
    float reference = (dir == 1)
                      ? (float)START_MIDDLE_COLUMN + band
                      : (float)START_MIDDLE_COLUMN - band;
    return limit_value(reference,
                       (float)(RIGHT_BOUNDARY_COLUMN - 1),
                       (float)(LEFT_BOUNDARY_COLUMN + 1));
}

static float detour_return_side_target_reference(void)
{
    return detour_edge_target_col((uint8_t)(
        detour_return_side_edge_reference(detour.dir) + 0.5f));
}

// 左绕返回时原赛道初始在图像右侧，右绕初始在左侧。
// 侧向限制只用于首次获取；同一边线确认后只检查帧间连续性，允许自然跨过图像中心。
static bool detour_return_side_edge_allowed(float edge_col)
{
    if (detour.dir == 1 &&
        edge_col >= (float)START_MIDDLE_COLUMN - DETOUR_EDGE_SIDE_DEADBAND)
    {
        return true;
    }
    if (detour.dir == 2 &&
        edge_col <= (float)START_MIDDLE_COLUMN + DETOUR_EDGE_SIDE_DEADBAND)
    {
        return true;
    }

    return detour_return_side_policy_active() &&
           detour.return_single_confirmed &&
           detour.return_single_edge_col > 0 &&
           abs((int)(edge_col + 0.5f) -
               (int)detour.return_single_edge_col) <=
               DETOUR_RETURN_EDGE_CROSS_MAX_STEP;
}

static float detour_cross_search_edge_deviation(uint8_t edge_col,
                                                bool edge_valid)
{
    if (!edge_valid || edge_col == 0)
        return 999.0f;
    return fabsf(detour_edge_target_col(edge_col) -
                 detour_return_side_target_reference());
}

// PASS/RETURN共用同一条返回边线确认。它可以控制回程，
// 但仍不能取代完整走廊授权退出。
static bool detour_return_edge_candidate(uint8_t edge_col,
                                         bool edge_valid)
{
    if (!detour_return_side_policy_active() ||
        !detour.entry_lane_width_valid || !edge_valid)
    {
        return false;
    }
    if (!detour_return_side_edge_allowed((float)edge_col))
        return false;
    if (detour.return_single_confirmed &&
        detour.return_single_edge_col > 0)
    {
        return abs((int)edge_col -
                   (int)detour.return_single_edge_col) <=
               DETOUR_RETURN_EDGE_CROSS_MAX_STEP;
    }
    return detour_cross_search_edge_deviation(edge_col, true) <=
           detour_cross_search_edge_band();
}

// 完整走廊交接仍要求绕行侧边界已经靠近入口中线，避免在十字支路上提前退出。
static bool detour_return_handoff_edge_candidate(uint8_t edge_col,
                                                 bool edge_valid)
{
    if (detour.phase != DETOUR_PHASE_RETURN || !edge_valid)
        return false;
    float target = detour_edge_target_col(edge_col);
    return fabsf(target - detour_entry_reference_col()) <=
           DETOUR_RETURN_EDGE_ACCEPT_DEVIATION;
}

static void detour_fit_samples(const float *x, const float *y, uint8_t count,
                               float *slope, float *fit_rms)
{
    *slope = 0.0f;
    *fit_rms = 999.0f;
    if (count < 2)
        return;

    float sum_x = 0.0f;
    float sum_y = 0.0f;
    float sum_xx = 0.0f;
    float sum_xy = 0.0f;
    for (uint8_t i = 0; i < count; i++)
    {
        sum_x += x[i];
        sum_y += y[i];
        sum_xx += x[i] * x[i];
        sum_xy += x[i] * y[i];
    }

    float n = (float)count;
    float denominator = n * sum_xx - sum_x * sum_x;
    if (fabsf(denominator) > 1.0e-5f)
        *slope = (n * sum_xy - sum_x * sum_y) / denominator;
    float intercept = (sum_y - *slope * sum_x) / n;
    float squared_error = 0.0f;
    for (uint8_t i = 0; i < count; i++)
    {
        float error = y[i] - (intercept + *slope * x[i]);
        squared_error += error * error;
    }
    *fit_rms = sqrtf(squared_error / n);
}

struct ReturnEvidence
{
    bool corridor_candidate;
    bool corridor_confirmed;
    bool lateral_guard_reached;
};

static ReturnEvidence detour_return_evidence(void)
{
    ReturnEvidence evidence = {};
    evidence.corridor_candidate = detour.return_corridor_candidate;
    evidence.corridor_confirmed = detour.return_corridor_confirmed;
    evidence.lateral_guard_reached = detour.return_lateral_guard_reached;
    return evidence;
}

static bool detour_confirmed_return_edge_current(void)
{
    return detour.return_single_candidate &&
           detour.return_single_confirmed &&
           detour.edge_valid;
}

static bool detour_return_edge_request_compatible(void)
{
    float outward_request = differ_dir_outer.actual_out *
                            detour_logic::direction_sign(detour.dir);
    return outward_request <= 0.0f;
}

struct DetourCrossSearchStatus
{
    bool primary;
    bool secondary;
    bool stopped;
    int32_t secondary_distance;
};

static DetourCrossSearchStatus detour_cross_search_status(void)
{
    DetourCrossSearchStatus status = {};
    status.secondary_distance = -1;

    if (detour.phase != DETOUR_PHASE_RETURN ||
        !detour.straight_cross_confirmed ||
        detour.return_corridor_confirmed)
    {
        return status;
    }

    status.primary =
        detour.shadow_lateral_cm > DETOUR_RETURN_INNER_LIMIT_CM;
    if (detour.cross_secondary_start_dist >= 0)
    {
        status.secondary_distance =
            detour.encoder_dist - detour.cross_secondary_start_dist;
        if (status.secondary_distance < 0)
            status.secondary_distance = 0;
        status.secondary =
            detour.return_single_confirmed &&
            detour.shadow_lateral_cm <= DETOUR_RETURN_INNER_LIMIT_CM &&
            detour.shadow_lateral_cm >
                DETOUR_CROSS_SECONDARY_INNER_LIMIT_CM &&
            status.secondary_distance < DETOUR_CROSS_SECONDARY_MAX_DIST;
    }
    status.stopped = !status.primary && !status.secondary;
    return status;
}

struct DetourExitStatus
{
    bool handoff;
    bool corridor_handoff;
    bool cross_pose_aligned;
    bool cross_pose_handoff;
    bool return_intent;
    bool red_clear;
    bool lateral_window;
    float track_deviation;
    float entry_deviation;
};

static bool detour_red_clear_for_exit(void)
{
    return !stop.detect_RGB_red &&
           (!detour.red_observation_valid ||
            detour.red_observation_lost >= DETOUR_EXIT_RED_LOST_FRAMES);
}

static DetourExitStatus detour_exit_status(void)
{
    DetourExitStatus status = {};
    ReturnEvidence evidence = detour_return_evidence();
    float entry_ref = detour_entry_reference_col();

    bool middle_valid = middle_line.middle[differ.far].flag == 1;
    status.track_deviation = middle_valid
                             ? fabsf((float)START_MIDDLE_COLUMN -
                                     (float)middle_line.middle[differ.far].column)
                             : 999.0f;
    status.entry_deviation = fabsf(detour.target_col - entry_ref);
    status.red_clear = detour_red_clear_for_exit();
    status.lateral_window =
        detour.shadow_lateral_cm >= DETOUR_RETURN_INNER_LIMIT_CM &&
        detour.shadow_lateral_cm <= DETOUR_RETURN_INWARD_GUARD_CM;
    float outward_heading = detour_outward_heading();
    float confirmed_edge_heading_limit = detour.straight_cross_confirmed
        ? DETOUR_CUT_OUT_EDGE_ENABLE_HEADING
        : DETOUR_CORRIDOR_HANDOFF_HEADING;
    bool corridor_edge_aligned =
        detour_confirmed_return_edge_current() &&
        outward_heading <= confirmed_edge_heading_limit;
    status.return_intent = evidence.lateral_guard_reached ||
                           outward_heading <= DETOUR_RETURN_HANDOFF_HEADING ||
                           corridor_edge_aligned;
    status.corridor_handoff = status.return_intent &&
                              evidence.corridor_candidate &&
                              evidence.corridor_confirmed;
    status.cross_pose_aligned = detour.straight_cross_confirmed &&
        fabsf(detour.shadow_lateral_cm) <=
            DETOUR_CROSS_HANDOFF_LATERAL_CM &&
        fabsf(detour_outward_heading()) <=
            DETOUR_CROSS_HANDOFF_HEADING_DEG;
    status.cross_pose_handoff = status.return_intent &&
                                status.cross_pose_aligned;
    // 图像走廊或严格十字位姿一旦授权，锁存到8个速度周期完成。
    status.handoff = status.corridor_handoff ||
                     status.cross_pose_handoff ||
                     detour.recover_count > 0;
    return status;
}

static bool detour_pass_normal_track_current(void)
{
    if (detour.phase != DETOUR_PHASE_PASS ||
        !detour_confirmed_return_edge_current() ||
        !detour_return_edge_request_compatible())
    {
        return false;
    }

    if (middle_line.middle[differ.far].flag != 1)
        return false;
    float track_deviation = fabsf(
        (float)START_MIDDLE_COLUMN -
        (float)middle_line.middle[differ.far].column);
    float entry_deviation = fabsf(
        detour.target_col - detour_entry_reference_col());
    return track_deviation <= DETOUR_PASS_HANDOFF_TRACK_DEVIATION &&
           entry_deviation <= DETOUR_RETURN_EDGE_ACCEPT_DEVIATION;
}

static void detour_update_pass_handoff_evidence(void)
{
    if (detour.phase != DETOUR_PHASE_PASS)
    {
        detour.pass_track_handoff_ttl = 0;
        return;
    }
    if (detour_pass_normal_track_current())
    {
        detour.pass_track_handoff_ttl = DETOUR_PASS_HANDOFF_TTL_CYCLES;
    }
    else if (detour.pass_track_handoff_ttl > 0)
    {
        detour.pass_track_handoff_ttl--;
    }
}

static bool detour_pass_normal_handoff_ready(void)
{
    return detour.phase == DETOUR_PHASE_PASS &&
           detour.body_clear && detour_red_clear_for_exit() &&
           detour.pass_track_handoff_ttl > 0;
}

static float detour_entry_seed_from_track(uint8_t dir)
{
    if (detour.entry_lane_width_valid)
    {
        float half_width = 0.5f * detour.entry_lane_width;
        float history_seed = (dir == 1)
                             ? (detour.entry_mid_col - half_width)
                             : (detour.entry_mid_col + half_width);
        return limit_value(history_seed,
                           (float)(RIGHT_BOUNDARY_COLUMN - 1),
                           (float)(LEFT_BOUNDARY_COLUMN + 1));
    }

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

static float detour_edge_scan_guide_col(uint8_t dir)
{
    if (!detour_return_side_policy_active())
    {
        return (detour.edge_col > 0)
               ? (float)detour.edge_col
               : detour_entry_seed_from_track(dir);
    }

    // PASS/RETURN不继承CUT_OUT侧的旧边线。优先连续跟踪已接受的
    // 返回侧观测；丢失时从图像中心的反侧带重新搜索。
    if (detour.edge_col > 0 &&
        detour_return_side_edge_allowed((float)detour.edge_col))
    {
        return (float)detour.edge_col;
    }
    if (detour.return_single_edge_col > 0 &&
        detour_return_side_edge_allowed(
            (float)detour.return_single_edge_col))
    {
        return (float)detour.return_single_edge_col;
    }
    return detour_return_side_edge_reference(dir);
}

static void detour_set_phase(DetourPhase phase)
{
    if (detour.phase == phase)
        return;

    detour.phase = phase;
    detour.phase_start_dist = detour.encoder_dist;
    if (phase == DETOUR_PHASE_PASS)
    {
        detour.pass_safe_heading = detour_logic::clamp(
            detour_outward_heading(), 0.0f,
            DETOUR_CUT_OUT_YAW_TAPER_END);
        detour.pass_hold_heading = detour.pass_safe_heading;
        detour_update_pass_safe_heading();
        // PASS开始改为观察返回侧；丢弃CUT_OUT旧边线和尚未消费的旧侧观测。
        detour.edge_col = 0;
        detour.edge_valid = false;
        detour.edge_confirm_count = 0;
        detour.return_single_candidate = false;
        detour.return_single_confirm_count = 0;
        detour.return_single_loss_count = 0;
        detour.return_single_confirmed = false;
        detour.return_single_edge_col = 0;
        detour.return_white_col = 0;
        detour.return_white_row = 0;
        detour.return_white_candidate = false;
        detour.return_white_confirm_count = 0;
        detour.return_white_loss_count = 0;
        detour.return_white_confirmed = false;
        detour.return_white_control_active = false;
        detour.pass_track_handoff_ttl = 0;
        uint32_t edge_snapshot =
            detour_edge_observation.load(std::memory_order_acquire);
        detour.edge_observation_seq =
            (uint16_t)((edge_snapshot >> 9) & 0xffffU);
        uint32_t white_snapshot = detour_white_observation.load(
            std::memory_order_acquire);
        detour.white_observation_seq =
            (uint16_t)(white_snapshot >> 16);
    }
    else if (phase == DETOUR_PHASE_RETURN)
    {
        detour.return_start_dist = detour.encoder_dist;
        detour.return_lateral_guard_reached =
            detour.shadow_lateral_cm <= DETOUR_RETURN_INWARD_GUARD_CM;
        detour.return_timeout_logged = false;
        detour.return_white_control_active = false;
        detour.return_single_candidate = false;
        detour.pass_track_handoff_ttl = 0;
        detour.return_corridor_candidate = false;
        detour.return_bend_corridor_candidate = false;
        detour.return_corridor_confirm_count = 0;
        detour.return_corridor_loss_count = 0;
        detour.return_corridor_confirmed = false;
        detour.cross_secondary_start_dist = -1;
        detour.edge_confirm_count = 0;
        detour.steer_mode = DETOUR_STEER_HEADING;
        detour.heading_target = DETOUR_RETURN_INWARD_HEADING_TARGET;
    }
#if DETOUR_DEBUG == 1
    printf("[DETOUR] phase=%s dist=%d heading=%.1f front=%d body=%d\n",
           detour_phase_name(), detour.encoder_dist, detour_outward_heading(),
           detour.front_clear ? 1 : 0, detour.body_clear ? 1 : 0);
#endif
}

static void detour_update_return_edge_tracking(bool candidate)
{
    if (!detour_return_side_policy_active())
        return;

    detour.return_single_candidate = candidate && detour.edge_valid;
    if (detour.return_single_candidate)
    {
        bool same_edge = detour.return_single_edge_col == 0 ||
            abs((int)detour.edge_col -
                (int)detour.return_single_edge_col) <=
                DETOUR_RETURN_EDGE_CROSS_MAX_STEP;
        if (!same_edge)
        {
            detour.return_single_confirm_count = 0;
            detour.return_single_loss_count = 0;
            detour.return_single_confirmed = false;
        }
        detour.return_single_edge_col = detour.edge_col;
        detour.return_single_loss_count = 0;
        if (detour.return_single_confirm_count <
            DETOUR_RETURN_CONFIRM_FRAMES)
        {
            detour.return_single_confirm_count++;
        }
        detour.return_single_confirmed =
            detour.return_single_confirm_count >=
                DETOUR_RETURN_CONFIRM_FRAMES;
        return;
    }

    if (detour.return_single_confirmed)
    {
        if (detour.return_single_loss_count <
            DETOUR_RETURN_REVOKE_LOSSES)
        {
            detour.return_single_loss_count++;
        }
        if (detour.return_single_loss_count <
            DETOUR_RETURN_REVOKE_LOSSES)
        {
            return;
        }
    }

    detour.return_single_confirm_count = 0;
    detour.return_single_loss_count = 0;
    detour.return_single_confirmed = false;
    detour.return_single_edge_col = 0;
}

static bool detour_consume_edge_observation(void)
{
    uint32_t packed = detour_edge_observation.load(std::memory_order_acquire);
    uint16_t seq = (uint16_t)((packed >> 9) & 0xffffU);
    if (seq == detour.edge_observation_seq)
        return false;

    detour.edge_observation_seq = seq;
    detour.edge_col = (uint8_t)(packed & 0xffU);
    detour.edge_valid = (packed & 0x100U) != 0;
    bool single_candidate = (packed & DETOUR_OBSERVATION_SINGLE_BIT) != 0U;
    bool corridor_candidate =
        (packed & DETOUR_OBSERVATION_CORRIDOR_BIT) != 0U;
    bool bend_corridor_candidate =
        (packed & DETOUR_OBSERVATION_BEND_CORRIDOR_BIT) != 0U;
    bool straight_cross_candidate =
        (packed & DETOUR_OBSERVATION_STRAIGHT_CROSS_BIT) != 0U;
    bool open_region_candidate =
        (packed & DETOUR_OBSERVATION_OPEN_REGION_BIT) != 0U;
    detour.straight_cross_candidate = straight_cross_candidate;
    detour.open_region_candidate = open_region_candidate;
    bool post_obstacle_window = detour.front_clear &&
                                (detour.phase == DETOUR_PHASE_PASS ||
                                 detour.phase == DETOUR_PHASE_RETURN);
    if (!post_obstacle_window)
    {
        detour.post_obstacle_cross_ttl = 0;
    }
    else if (straight_cross_candidate)
    {
        detour.post_obstacle_cross_ttl =
            DETOUR_POST_OBSTACLE_CROSS_TTL_FRAMES;
    }
    else if (detour.post_obstacle_cross_ttl > 0)
    {
        detour.post_obstacle_cross_ttl--;
    }

    if (!detour.straight_cross_confirmed)
    {
        // 十字必须先在障碍清除后看到严格双侧拐点，随后才能用
        // 车身连通开阔区确认进入。U弯/宽弯的纯开阔区不再改变返回策略。
        bool current_cross_candidate =
            detour.phase == DETOUR_PHASE_RETURN &&
            detour.body_clear &&
            detour.post_obstacle_cross_ttl > 0 &&
            open_region_candidate;
        if (current_cross_candidate)
        {
            if (detour.straight_cross_confirm_count <
                DETOUR_STRAIGHT_CROSS_CONFIRM_FRAMES)
            {
                detour.straight_cross_confirm_count++;
            }
            if (detour.straight_cross_confirm_count >=
                DETOUR_STRAIGHT_CROSS_CONFIRM_FRAMES)
            {
                // 严格拐点与开阔区均来自障碍后的本次现场图像。
                detour.straight_cross_confirmed = true;
                detour.straight_cross_confirm_source = 1U;
            }
        }
        else
        {
            detour.straight_cross_confirm_count = 0;
        }
    }

    detour_update_return_edge_tracking(single_candidate);
    bool return_tracking_phase = detour_return_side_policy_active();
    // 确认期间只预热图像外环，steer_mode仍保持HEADING；
    // 第3个独立图像帧确认后EDGE才会取得最终控制权。
    bool target_acceptable = !return_tracking_phase ||
                             corridor_candidate ||
                             (detour.return_single_candidate &&
                              detour.edge_valid);
    if (detour.edge_valid)
    {
        if (target_acceptable)
        {
            float offset = (detour.dir == 1)
                           ? -DETOUR_EDGE_OUTWARD_OFFSET
                           : DETOUR_EDGE_OUTWARD_OFFSET;
            float raw_target = limit_value((float)detour.edge_col + offset,
                                           (float)(RIGHT_BOUNDARY_COLUMN - 1),
                                           (float)(LEFT_BOUNDARY_COLUMN + 1));
            float filtered = DETOUR_EDGE_TARGET_ALPHA * raw_target +
                             (1.0f - DETOUR_EDGE_TARGET_ALPHA) * detour.target_col;
            detour.debug_edge_target_raw = raw_target;
            detour.target_col = detour_logic::slew(
                detour.target_col, filtered, DETOUR_EDGE_TARGET_MAX_STEP);
            detour.debug_edge_target_filtered = detour.target_col;
            detour.lost_count = 0;
            if (detour.phase == DETOUR_PHASE_CUT_OUT &&
                detour.edge_confirm_count < DETOUR_EDGE_REACQUIRE_FRAMES)
            {
                detour.edge_confirm_count++;
            }
        }
        else
        {
            if (detour.lost_count < 255)
                detour.lost_count++;
            if (detour.phase == DETOUR_PHASE_CUT_OUT)
                detour.edge_confirm_count = 0;
        }
    }
    else
    {
        if (detour.lost_count < 255)
            detour.lost_count++;
        if (detour.phase == DETOUR_PHASE_CUT_OUT)
            detour.edge_confirm_count = 0;
    }

    if (detour.phase == DETOUR_PHASE_RETURN)
    {
        detour.return_corridor_candidate = corridor_candidate;
        detour.return_bend_corridor_candidate = bend_corridor_candidate;

        // 完整走廊只作为正常循迹交接证据，不再生成RETURN转向。
        detour_logic::ConfirmationState corridor_state;
        corridor_state.hits = detour.return_corridor_confirm_count;
        corridor_state.losses = detour.return_corridor_loss_count;
        corridor_state.confirmed = detour.return_corridor_confirmed;
        detour_logic::update_confirmation(
            corridor_state, corridor_candidate,
            DETOUR_RETURN_CONFIRM_FRAMES,
            DETOUR_RETURN_REVOKE_LOSSES);
        detour.return_corridor_confirm_count = (uint8_t)corridor_state.hits;
        detour.return_corridor_loss_count = (uint8_t)corridor_state.losses;
        detour.return_corridor_confirmed = corridor_state.confirmed;
    }
    return true;
}

static bool detour_white_path_side_allowed(uint8_t column)
{
    if (detour.return_white_confirmed && detour.return_white_col > 0)
    {
        return abs((int)column - (int)detour.return_white_col) <=
               DETOUR_WHITE_PATH_MAX_COLUMN_STEP;
    }
    if (detour.dir == 1)
        return column >= START_MIDDLE_COLUMN - DETOUR_EDGE_SIDE_DEADBAND;
    if (detour.dir == 2)
        return column <= START_MIDDLE_COLUMN + DETOUR_EDGE_SIDE_DEADBAND;
    return false;
}

static bool detour_consume_white_observation(void)
{
    uint32_t packed = detour_white_observation.load(
        std::memory_order_acquire);
    uint16_t seq = (uint16_t)(packed >> 16);
    if (seq == detour.white_observation_seq)
        return false;

    detour.white_observation_seq = seq;
    uint8_t column = (uint8_t)(packed & 0xffU);
    uint8_t row = (uint8_t)((packed >> 8) & 0x7fU);
    bool valid = (packed & (1U << 15)) != 0U;
    bool tracking_phase = detour.phase == DETOUR_PHASE_PASS ||
                          detour.phase == DETOUR_PHASE_RETURN;
    bool candidate = tracking_phase && valid &&
                     detour_white_path_side_allowed(column);
    detour.return_white_candidate = candidate;

    if (candidate)
    {
        bool same_path = detour.return_white_col == 0 ||
            abs((int)column - (int)detour.return_white_col) <=
                DETOUR_WHITE_PATH_MAX_COLUMN_STEP;
        if (!same_path)
        {
            detour.return_white_confirm_count = 0;
            detour.return_white_loss_count = 0;
            detour.return_white_confirmed = false;
        }
        detour.return_white_col = column;
        detour.return_white_row = row;
        detour.return_white_loss_count = 0;
        if (detour.return_white_confirm_count <
            DETOUR_WHITE_PATH_CONFIRM_FRAMES)
        {
            detour.return_white_confirm_count++;
        }
        bool was_confirmed = detour.return_white_confirmed;
        detour.return_white_confirmed =
            detour.return_white_confirm_count >=
                DETOUR_WHITE_PATH_CONFIRM_FRAMES;
#if DETOUR_DEBUG == 1
        if (!was_confirmed && detour.return_white_confirmed)
        {
            printf("[DETOUR WHITE] confirmed col=%u row=%u width=%.1f "
                   "band=%u-%u score=%.1f phase=%s\n",
                   (unsigned)detour.return_white_col,
                   (unsigned)detour.return_white_row,
                   detour.debug_white_path_width,
                   (unsigned)detour.debug_white_band_left,
                   (unsigned)detour.debug_white_band_right,
                   detour.debug_white_best_score, detour_phase_name());
        }
#endif
        return true;
    }

    if (detour.return_white_confirmed &&
        detour.return_white_loss_count <
            DETOUR_WHITE_PATH_REVOKE_LOSSES)
    {
        detour.return_white_loss_count++;
        if (detour.return_white_loss_count <
            DETOUR_WHITE_PATH_REVOKE_LOSSES)
        {
            return true;
        }
    }

    detour.return_white_col = 0;
    detour.return_white_row = 0;
    detour.return_white_confirm_count = 0;
    detour.return_white_loss_count = 0;
    detour.return_white_confirmed = false;
    return true;
}

static void detour_update_return_lateral_guard(void)
{
    if (detour.phase != DETOUR_PHASE_RETURN ||
        detour.return_lateral_guard_reached ||
        detour.shadow_lateral_cm > DETOUR_RETURN_INWARD_GUARD_CM)
    {
        return;
    }

    detour.return_lateral_guard_reached = true;
#if DETOUR_DEBUG == 1
    printf("[DETOUR] return_guard: dist=%d lateral=%.1fcm limit=%.1fcm heading=%.1f\n",
           detour.encoder_dist, detour.shadow_lateral_cm,
           DETOUR_RETURN_INWARD_GUARD_CM, detour_outward_heading());
#endif
}

// 横向安全前的唯一入口保护条件，由航向、滚动差速和速度包络共用。
static bool detour_lateral_approach_protection_active(void)
{
    return detour.state == DETOUR_DETOURING &&
           detour.phase == DETOUR_PHASE_CUT_OUT &&
           (detour.entry_near_red || detour.shadow_distance_valid) &&
           !detour.front_clear &&
           !detour.approach_lateral_safe;
}

static void detour_update_command(void)
{
    // 每周期重新声明唯一控制来源，避免上一周期的白列状态污染EDGE限幅。
    detour.return_white_control_active = false;
    float outward = detour_outward_heading();
    switch (detour.phase)
    {
    case DETOUR_PHASE_CUT_OUT:
        if (detour.entry_near_red ||
            detour_lateral_approach_protection_active())
        {
            // 近障碍或已标定但尚未横向安全时，EDGE只预热不接管。
            detour.steer_mode = DETOUR_STEER_HEADING;
            if (detour.approach_lateral_safe)
            {
                // 前角已越过横向安全线，允许收到28deg等待front_clear确认。
                detour.heading_target = DETOUR_NEAR_CLEARANCE_HEADING_FLOOR;
            }
            else
            {
                float required_heading =
                    DETOUR_NEAR_CLEARANCE_HEADING_HOLD;
                if (detour.shadow_distance_valid &&
                    detour.shadow_near_remaining_cm <=
                        DETOUR_NEAR_CLEARANCE_EMERGENCY_REMAIN_CM &&
                    detour.shadow_entry_lateral_margin_cm < 0.0f)
                {
                    required_heading =
                        DETOUR_NEAR_CLEARANCE_HEADING_EMERGENCY;
                }

                // 横向安全前目标只能保持或增大，不允许接近截止线时提前收角。
                if (detour.heading_target < required_heading)
                    detour.heading_target = required_heading;
            }
        }
        else if (outward >= DETOUR_CUT_OUT_EDGE_ENABLE_HEADING &&
            detour.edge_valid &&
            detour.edge_confirm_count >= DETOUR_EDGE_REACQUIRE_FRAMES)
        {
            detour.steer_mode = DETOUR_STEER_EDGE;
        }
        else
        {
            detour.steer_mode = DETOUR_STEER_HEADING;
            detour.heading_target = DETOUR_CUT_OUT_FALLBACK_HEADING;
        }
        break;

    case DETOUR_PHASE_PASS:
    {
        detour_update_pass_safe_heading();
        float lower = detour.pass_safe_heading;
        float upper = detour_pass_safe_band_upper();
        bool confirmed_edge_current =
            detour.return_single_candidate &&
            detour.return_single_confirmed &&
            detour.edge_valid;
        bool outside_safe_band =
            outward < lower - DETOUR_PASS_MODE_HYSTERESIS ||
            outward > upper + DETOUR_PASS_MODE_HYSTERESIS;
        if (outside_safe_band || !confirmed_edge_current)
        {
            detour.steer_mode = DETOUR_STEER_HEADING;
            detour.heading_target = detour.pass_hold_heading;
        }
        else
        {
            detour.steer_mode = DETOUR_STEER_EDGE;
        }
        break;
    }

    case DETOUR_PHASE_RETURN:
    {
        ReturnEvidence evidence = detour_return_evidence();
        if (!detour.return_timeout_logged &&
            detour.encoder_dist - detour.return_start_dist >= DETOUR_RETURN_DIAGNOSTIC_DIST &&
            !evidence.corridor_confirmed)
        {
            detour.return_timeout_logged = true;
#if DETOUR_DEBUG == 1
            printf("[DETOUR] return_wait: dist=%d heading=%.1f lateral=%.1f "
                   "guard=%d single_conf=%d/%u/%u/%d corridor=%u/%d "
                   "bend=%d white=%d/%u/%u/%d/%u/%u/%.1f/%d "
                   "band=%u-%u score=%.1f/%.1f wrej=0x%02x "
                   "single_ref=%.1f/%.1f/%.1f "
                   "cross=%d/%d/%u/%d/%u/%u open=%.2f corrfail=0x%03x\n",
                   detour.encoder_dist - detour.return_start_dist,
                   outward, detour.shadow_lateral_cm,
                   evidence.lateral_guard_reached ? 1 : 0,
                   detour.return_single_candidate ? 1 : 0,
                   (unsigned)detour.return_single_confirm_count,
                   (unsigned)detour.return_single_loss_count,
                   detour.return_single_confirmed ? 1 : 0,
                   (unsigned)detour.return_corridor_confirm_count,
                   evidence.corridor_confirmed ? 1 : 0,
                   detour.return_bend_corridor_candidate ? 1 : 0,
                   detour.return_white_candidate ? 1 : 0,
                   (unsigned)detour.return_white_confirm_count,
                   (unsigned)detour.return_white_loss_count,
                   detour.return_white_confirmed ? 1 : 0,
                   (unsigned)detour.return_white_col,
                   (unsigned)detour.return_white_row,
                   detour.debug_white_path_width,
                   detour.return_white_control_active ? 1 : 0,
                   (unsigned)detour.debug_white_band_left,
                   (unsigned)detour.debug_white_band_right,
                   detour.debug_white_best_score,
                   detour.debug_white_second_score,
                   (unsigned)detour.debug_white_reject_mask,
                   detour_return_side_target_reference(),
                   detour_cross_search_edge_band(),
                   detour_cross_search_edge_deviation(
                       detour.edge_col, detour.edge_valid),
                   detour.straight_cross_candidate ? 1 : 0,
                   detour.open_region_candidate ? 1 : 0,
                   (unsigned)detour.straight_cross_confirm_count,
                   detour.straight_cross_confirmed ? 1 : 0,
                   (unsigned)detour.straight_cross_confirm_source,
                   (unsigned)detour.post_obstacle_cross_ttl,
                   detour.debug_open_width_ratio,
                   (unsigned)detour.debug_corridor_fail_mask);
#endif
        }

        bool confirmed_edge_current =
            detour_confirmed_return_edge_current();
        if (confirmed_edge_current &&
            detour_return_edge_request_compatible())
        {
            detour.steer_mode = DETOUR_STEER_EDGE;
            break;
        }

        if (detour.return_white_confirmed && detour.body_clear)
        {
            // 唯一主导白色深度带优先于十字位姿兜底，但不授权NORMAL交接。
            float raw_target = limit_value(
                (float)detour.return_white_col,
                (float)(RIGHT_BOUNDARY_COLUMN - 1),
                (float)(LEFT_BOUNDARY_COLUMN + 1));
            float filtered = DETOUR_EDGE_TARGET_ALPHA * raw_target +
                (1.0f - DETOUR_EDGE_TARGET_ALPHA) * detour.target_col;
            detour.debug_edge_target_raw = raw_target;
            detour.target_col = detour_logic::slew(
                detour.target_col, filtered, DETOUR_EDGE_TARGET_MAX_STEP);
            detour.debug_edge_target_filtered = detour.target_col;
            detour.return_white_control_active = true;
            detour.steer_mode = DETOUR_STEER_EDGE;
        }
        else if (detour.straight_cross_confirmed)
        {
            // 十字开放区内只有走廊重新出现才证明已回到原赛道。
            // 走廊缺失时保持有界内向搜索，影子到零不再使目标提前回正。
            float pose_heading = atan2f(
                -detour.shadow_lateral_cm,
                DETOUR_CROSS_RETURN_LOOKAHEAD_CM) * 57.29577951308232f;
            pose_heading = detour_logic::clamp(
                pose_heading,
                -DETOUR_CROSS_RETURN_HEADING_MAX,
                DETOUR_CROSS_RETURN_HEADING_MAX);

            if (!evidence.corridor_confirmed)
            {
                if (detour.shadow_lateral_cm <=
                        DETOUR_RETURN_INNER_LIMIT_CM &&
                    detour.shadow_lateral_cm >
                        DETOUR_CROSS_SECONDARY_INNER_LIMIT_CM &&
                    detour.return_single_confirmed &&
                    detour.cross_secondary_start_dist < 0)
                {
                    detour.cross_secondary_start_dist = detour.encoder_dist;
                }

                DetourCrossSearchStatus search =
                    detour_cross_search_status();
                if (search.primary)
                {
                    if (pose_heading > DETOUR_CROSS_SEARCH_INWARD_HEADING)
                        pose_heading = DETOUR_CROSS_SEARCH_INWARD_HEADING;
                }
                else if (search.secondary)
                {
                    if (pose_heading >
                        DETOUR_CROSS_SECONDARY_INWARD_HEADING)
                    {
                        pose_heading =
                            DETOUR_CROSS_SECONDARY_INWARD_HEADING;
                    }
                }
                else
                {
                    pose_heading = DETOUR_RETURN_NEUTRAL_HEADING_TARGET;
                }
            }
            detour.steer_mode = DETOUR_STEER_HEADING;
            detour.heading_target = pose_heading;
        }
        else if (!evidence.lateral_guard_reached)
        {
            detour.steer_mode = DETOUR_STEER_HEADING;
            detour.heading_target = DETOUR_RETURN_INWARD_HEADING_TARGET;
        }
        else
        {
            detour.steer_mode = DETOUR_STEER_HEADING;
            detour.heading_target = DETOUR_RETURN_NEUTRAL_HEADING_TARGET;
        }
        break;
    }

    default:
        detour.steer_mode = DETOUR_STEER_NONE;
        break;
    }
}

static void detour_finish(bool straight_cross_handoff)
{
    detour.state = DETOUR_NORMAL;
    detour.dir = 0;
    detour.target_col = (float)START_MIDDLE_COLUMN;
    detour.edge_col = 0;
    detour.edge_valid = false;
    detour.lost_count = 0;
    detour.edge_confirm_count = 0;
    detour.recover_count = 0;
    detour.phase = DETOUR_PHASE_CUT_OUT;
    detour.phase_start_dist = 0;
    detour.steer_mode = DETOUR_STEER_NONE;
    detour.heading_target = 0.0f;
    detour.debug_yaw_rate_desired = 0.0f;
    detour.debug_speed_factor = 0.0f;
    detour.debug_steer_factor = 0.0f;
    detour.pass_hold_heading = 0.0f;
    detour.pass_safe_heading = 0.0f;
    detour.debug_pass_front_margin = 0.0f;
    detour.return_start_dist = 0;
    detour.return_lateral_guard_reached = false;
    detour.return_timeout_logged = false;
    detour.white_observation_seq = 0;
    detour.return_white_col = 0;
    detour.return_white_row = 0;
    detour.return_white_candidate = false;
    detour.return_white_confirm_count = 0;
    detour.return_white_loss_count = 0;
    detour.return_white_confirmed = false;
    detour.return_white_control_active = false;
    detour.debug_white_path_width = 0.0f;
    detour.debug_white_band_left = 0;
    detour.debug_white_band_right = 0;
    detour.debug_white_best_score = 0.0f;
    detour.debug_white_second_score = 0.0f;
    detour.debug_white_reject_mask = 0;
    detour.return_single_candidate = false;
    detour.return_single_confirm_count = 0;
    detour.return_single_loss_count = 0;
    detour.return_single_confirmed = false;
    detour.return_single_edge_col = 0;
    detour.pass_track_handoff_ttl = 0;
    detour.return_corridor_candidate = false;
    detour.return_bend_corridor_candidate = false;
    detour.return_corridor_confirm_count = 0;
    detour.return_corridor_loss_count = 0;
    detour.return_corridor_confirmed = false;
    detour.straight_cross_candidate = false;
    detour.open_region_candidate = false;
    detour.post_obstacle_cross_ttl = 0;
    detour.straight_cross_confirm_count = 0;
    detour.straight_cross_confirmed = false;
    detour.straight_cross_confirm_source = 0;
    detour.cross_secondary_start_dist = -1;
    detour.entry_near_red = false;
    detour.entry_red_bottom = 0;
    detour.out_yaw_peak = 0.0f;
    detour_red_observation_reset();
    detour_shadow_clearance_reset();
    detour.wait_red_clear = true;
    detour.rearm_frames = DETOUR_REARM_FRAMES;
    model_type = 0;
    last_model_type = 0;
    restore_element_state_after_detour(straight_cross_handoff);
}

struct DetourRedBox
{
    bool valid;
    int16_t left;
    int16_t right;
    int16_t top;
    int16_t bottom;
    int16_t mid;
};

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
           detour.phase == DETOUR_PHASE_CUT_OUT &&
           detour.entry_near_red &&
           !detour.front_clear;
}

bool detour_cut_out_early_active(void)
{
    return detour.state == DETOUR_DETOURING &&
           detour.phase == DETOUR_PHASE_CUT_OUT &&
           (detour_outward_heading() < DETOUR_CUT_OUT_EARLY_YAW ||
            detour_lateral_approach_protection_active());
}

bool detour_rolling_cutout_active(void)
{
    return detour.state == DETOUR_DETOURING &&
           detour.phase == DETOUR_PHASE_CUT_OUT &&
           detour.dir >= 1 && detour.dir <= 2 &&
           detour_lateral_approach_protection_active() &&
           detour.steer_mode == DETOUR_STEER_HEADING;
}

float detour_yaw_rate_set(float edge_yaw_rate_set)
{
    if (!detour_is_active() || detour.dir < 1 || detour.dir > 2)
        return edge_yaw_rate_set;

    float outward_sign = detour_logic::direction_sign(detour.dir);
    if (detour.steer_mode == DETOUR_STEER_HEADING)
    {
        float outward_rate = detour_logic::heading_yaw_rate(
            detour_outward_heading(), detour.heading_target,
            DETOUR_HEADING_KP, DETOUR_HEADING_YAW_RATE_MAX);
        return detour_logic::physical_yaw_rate(outward_rate, detour.dir);
    }
    if (detour.steer_mode != DETOUR_STEER_EDGE)
        return 0.0f;

    float outward_rate = edge_yaw_rate_set * outward_sign;
    if (detour.phase == DETOUR_PHASE_CUT_OUT)
    {
        outward_rate = detour_logic::cut_out_yaw_rate(
            outward_rate, detour_outward_heading(),
            DETOUR_CUT_OUT_YAW_RATE_MAX,
            DETOUR_CUT_OUT_YAW_TAPER_START,
            DETOUR_CUT_OUT_YAW_TAPER_END);
        if (!detour.body_clear)
        {
            outward_rate = detour_logic::limit_inward_yaw_rate(
                outward_rate, DETOUR_PRE_BODY_INWARD_YAW_RATE_MAX);
        }
    }
    else if (detour.phase == DETOUR_PHASE_PASS)
    {
        float lower = detour.pass_safe_heading;
        float upper = detour_pass_safe_band_upper();
        outward_rate = detour_logic::cut_out_yaw_rate(
            outward_rate, detour_outward_heading(),
            DETOUR_CUT_OUT_YAW_RATE_MAX,
            upper - DETOUR_PASS_SAFE_BAND_WIDTH, upper);
        outward_rate = detour_logic::pass_inward_yaw_rate(
            outward_rate, detour_outward_heading(), lower,
            DETOUR_PASS_SAFE_BAND_WIDTH,
            DETOUR_PRE_BODY_INWARD_YAW_RATE_MAX);
    }
    else if (detour.phase == DETOUR_PHASE_RETURN)
    {
        if (detour.return_white_control_active)
        {
            float heading = detour_outward_heading();
            outward_rate = detour_logic::clamp(
                outward_rate,
                -DETOUR_WHITE_PATH_YAW_RATE_MAX,
                DETOUR_WHITE_PATH_YAW_RATE_MAX);

            // 靠近-22deg时平滑收紧内拉，越过下限后只允许向0deg恢复。
            float inward_guard = detour_logic::heading_yaw_rate(
                heading, DETOUR_WHITE_PATH_HEADING_FLOOR,
                DETOUR_HEADING_KP, DETOUR_WHITE_PATH_YAW_RATE_MAX);
            if (outward_rate < inward_guard)
                outward_rate = inward_guard;

            // 白列可纠正过度内拉，但不能把车头重新带到外向航向。
            if (outward_rate > 0.0f)
            {
                if (heading >= DETOUR_WHITE_PATH_OUTWARD_HEADING_LIMIT)
                {
                    outward_rate = 0.0f;
                }
                else
                {
                    float outward_guard = detour_logic::heading_yaw_rate(
                        heading, DETOUR_WHITE_PATH_OUTWARD_HEADING_LIMIT,
                        DETOUR_HEADING_KP,
                        DETOUR_WHITE_PATH_YAW_RATE_MAX);
                    if (outward_rate > outward_guard)
                        outward_rate = outward_guard;
                }
            }
            return detour_logic::physical_yaw_rate(
                outward_rate, detour.dir);
        }

        // RETURN只允许已确认边线取得EDGE控制，完整走廊交接前不允许主动外拉。
        if (outward_rate > 0.0f)
            outward_rate = 0.0f;
        outward_rate = detour_logic::limit_inward_yaw_rate(
            outward_rate, DETOUR_PRE_BODY_INWARD_YAW_RATE_MAX);
    }
    return detour_logic::physical_yaw_rate(outward_rate, detour.dir);
}

struct DetourEdgePath
{
    uint8_t rows[DETOUR_SCAN_ROWS];
    uint8_t edges[DETOUR_SCAN_ROWS];
    uint8_t left_cols[DETOUR_SCAN_ROWS];
    uint8_t right_cols[DETOUR_SCAN_ROWS];
    uint8_t widths[DETOUR_SCAN_ROWS];
    uint8_t count;
    uint8_t max_streak;
    uint8_t max_step;
    uint8_t center_rows;
    uint8_t near_center_rows;
    uint8_t near_branch_rows;
    float max_middle_step;
    float max_width_step;
    float mean_width;
    float local_middle_slope;
    float local_middle_fit_rms;
    float slope;
    float fit_rms;
    float score;
};

// 近端位置决定候选属于哪一侧；不用整条均值，避免弯道远端拉偏判断。
static float detour_edge_path_near_edge(const DetourEdgePath &path)
{
    if (path.count == 0)
        return 0.0f;

    uint8_t count = (path.count < 3U) ? path.count : 3U;
    float sum = 0.0f;
    for (uint8_t i = 0; i < count; i++)
        sum += (float)path.edges[i];
    return sum / (float)count;
}

static bool detour_return_edge_width_allowed(const DetourEdgePath &path)
{
    return detour.entry_lane_width_valid &&
           detour_logic::lane_width_matches(
               path.mean_width, detour.entry_lane_width,
               DETOUR_RETURN_EDGE_WIDTH_MIN_RATIO,
               DETOUR_RETURN_EDGE_WIDTH_MAX_RATIO);
}

static float detour_return_side_progress(const DetourEdgePath &path,
                                         uint8_t dir)
{
    float edge = detour_edge_path_near_edge(path);
    return (dir == 1) ? edge - (float)START_MIDDLE_COLUMN
                      : (float)START_MIDDLE_COLUMN - edge;
}

static bool detour_edge_path_geometry_valid(const DetourEdgePath &path)
{
    return path.count >= DETOUR_EDGE_MIN_CHAIN_ROWS &&
           path.max_streak >= DETOUR_EDGE_MIN_STREAK &&
           path.fit_rms <= DETOUR_EDGE_MAX_FIT_RMS;
}

static uint8_t detour_run_edge(const DetourWhiteRun &run, uint8_t dir)
{
    return (dir == 1) ? run.left_col : run.right_col;
}

static uint8_t detour_run_width(const DetourWhiteRun &run)
{
    return (uint8_t)(run.right_col - run.left_col + 1);
}

static bool detour_run_intersects_vehicle_band(const DetourWhiteRun &run)
{
    int16_t band_left = START_MIDDLE_COLUMN - DETOUR_CORRIDOR_CENTER_MARGIN;
    int16_t band_right = START_MIDDLE_COLUMN + DETOUR_CORRIDOR_CENTER_MARGIN;
    return (int16_t)run.right_col >= band_left &&
           (int16_t)run.left_col <= band_right;
}

static bool detour_red_masks_edge(const DetourRedBox &red, uint8_t row, uint8_t edge_col)
{
    if (!red.valid)
        return false;

    int row_min = red.top - DETOUR_EDGE_RED_MASK_ROWS;
    int row_max = red.bottom + DETOUR_EDGE_RED_MASK_ROWS;
    if ((int)row < row_min || (int)row > row_max)
        return false;

    int col_min = red.left - DETOUR_EDGE_RED_MASK_COLS;
    int col_max = red.right + DETOUR_EDGE_RED_MASK_COLS;
    return (int)edge_col >= col_min && (int)edge_col <= col_max;
}

static void detour_fit_edge_path(DetourEdgePath *path)
{
    if (path == nullptr || path->count == 0)
        return;

    float sum_x = 0.0f;
    float sum_y = 0.0f;
    float sum_xx = 0.0f;
    float sum_xy = 0.0f;
    for (uint8_t i = 0; i < path->count; i++)
    {
        float x = (float)path->rows[i];
        float y = (float)path->edges[i];
        sum_x += x;
        sum_y += y;
        sum_xx += x * x;
        sum_xy += x * y;
    }

    float n = (float)path->count;
    float denominator = n * sum_xx - sum_x * sum_x;
    path->slope = (fabsf(denominator) > 1.0e-5f)
                  ? (n * sum_xy - sum_x * sum_y) / denominator
                  : 0.0f;
    float intercept = (sum_y - path->slope * sum_x) / n;
    float squared_error = 0.0f;
    for (uint8_t i = 0; i < path->count; i++)
    {
        float predicted = intercept + path->slope * (float)path->rows[i];
        float error = (float)path->edges[i] - predicted;
        squared_error += error * error;
    }
    path->fit_rms = sqrtf(squared_error / n);

    float width_sum = 0.0f;
    float previous_middle = 0.0f;
    float previous_width = 0.0f;
    for (uint8_t i = 0; i < path->count; i++)
    {
        float width = (float)path->widths[i];
        float middle = 0.5f * ((float)path->left_cols[i] +
                               (float)path->right_cols[i]);
        width_sum += width;
        DetourWhiteRun run = {path->left_cols[i], path->right_cols[i]};
        if (detour_run_intersects_vehicle_band(run))
        {
            path->center_rows++;
            if (i < 3)
                path->near_center_rows++;
        }
        if (i > 0)
        {
            float middle_step = fabsf(middle - previous_middle);
            float width_step = fabsf(width - previous_width);
            if (middle_step > path->max_middle_step)
                path->max_middle_step = middle_step;
            if (width_step > path->max_width_step)
                path->max_width_step = width_step;
        }
        previous_middle = middle;
        previous_width = width;
    }
    path->mean_width = width_sum / n;

    float local_rows[4] = {};
    float local_middles[4] = {};
    uint8_t local_count = (path->count < 4) ? path->count : 4;
    for (uint8_t i = 0; i < local_count; i++)
    {
        local_rows[i] = (float)path->rows[i];
        local_middles[i] = 0.5f * ((float)path->left_cols[i] +
                                   (float)path->right_cols[i]);
    }
    detour_fit_samples(local_rows, local_middles, local_count,
                       &path->local_middle_slope,
                       &path->local_middle_fit_rms);
}

static uint8_t detour_edge_path_representative_edge(const DetourEdgePath &path)
{
    if (path.count == 0)
        return 0;
    uint16_t sum = 0;
    for (uint8_t i = 0; i < path.count; i++)
        sum += path.edges[i];
    return (uint8_t)((sum + path.count / 2U) / path.count);
}

static bool detour_edge_path_is_return_corridor(const DetourEdgePath &path,
                                                bool vehicle_seed_found,
                                                bool *bend_candidate)
{
    *bend_candidate = false;
    float width_error = detour.entry_lane_width_valid
                        ? fabsf(path.mean_width - detour.entry_lane_width)
                        : 999.0f;
    detour.debug_corridor_rows = path.count;
    detour.debug_corridor_streak = path.max_streak;
    detour.debug_corridor_center_rows = path.center_rows;
    detour.debug_corridor_near_center_rows = path.near_center_rows;
    detour.debug_corridor_branch_rows = path.near_branch_rows;
    detour.debug_corridor_max_middle_step = path.max_middle_step;
    detour.debug_corridor_max_width_step = path.max_width_step;
    detour.debug_corridor_width = path.mean_width;
    detour.debug_corridor_width_error = width_error;
    detour.debug_corridor_local_slope = path.local_middle_slope;
    detour.debug_corridor_local_fit_rms = path.local_middle_fit_rms;

    detour_logic::CorridorGeometry geometry = {
        path.count,
        path.max_streak,
        path.center_rows,
        path.near_center_rows,
        path.near_branch_rows,
        path.max_middle_step,
        path.max_width_step,
        path.mean_width,
        path.local_middle_slope,
        path.local_middle_fit_rms
    };
    detour_logic::CorridorLimits limits = {
        DETOUR_CORRIDOR_MIN_ROWS,
        DETOUR_CORRIDOR_MIN_STREAK,
        DETOUR_CORRIDOR_NEAR_CENTER_ROWS,
        DETOUR_CORRIDOR_MAX_BRANCH_ROWS,
        DETOUR_CORRIDOR_MAX_MIDDLE_STEP,
        DETOUR_CORRIDOR_MAX_WIDTH_STEP,
        DETOUR_CORRIDOR_MAX_LOCAL_SLOPE,
        DETOUR_CORRIDOR_MAX_LOCAL_FIT_RMS,
        DETOUR_ENTRY_LANE_WIDTH_MIN,
        DETOUR_ENTRY_LANE_WIDTH_MAX,
        DETOUR_CORRIDOR_WIDTH_MIN_RATIO,
        DETOUR_CORRIDOR_WIDTH_MAX_RATIO
    };
    unsigned int failures = detour_logic::corridor_geometry_failures(
        geometry, limits, detour.entry_lane_width);
    if (detour.phase != DETOUR_PHASE_RETURN)
        failures |= detour_logic::CORRIDOR_FAIL_PHASE;
    if (!vehicle_seed_found)
        failures |= detour_logic::CORRIDOR_FAIL_SEED;
    uint8_t representative_edge = detour_edge_path_representative_edge(path);
    bool representative_valid = path.count > 0;
    if (!detour.entry_lane_width_valid || !representative_valid ||
        !detour_return_handoff_edge_candidate(representative_edge, true))
    {
        failures |= detour_logic::CORRIDOR_FAIL_ENTRY_BAND;
    }
    detour.debug_corridor_fail_mask = (uint16_t)failures;

    // 直角弯中，车身连通走廊可整体偏离冻结的入口列。只在RETURN初段、
    // 非十字且无分支时接纳“仅ENTRY_BAND失败”的走廊；其余几何门槛不放宽。
    int32_t return_dist = detour.encoder_dist - detour.return_start_dist;
    bool normal_track_valid = middle_line.middle[differ.far].flag == 1;
    *bend_candidate =
        failures == detour_logic::CORRIDOR_FAIL_ENTRY_BAND &&
        path.near_branch_rows == 0U &&
        normal_track_valid &&
        !detour.straight_cross_candidate &&
        !detour.open_region_candidate &&
        detour.straight_cross_confirm_count == 0U &&
        !detour.straight_cross_confirmed &&
        return_dist >= 0 &&
        return_dist <= DETOUR_BEND_CORRIDOR_MAX_RETURN_DIST;
    return failures == 0U;
}

static bool detour_edge_path_is_open_region(const DetourEdgePath &path,
                                            bool vehicle_seed_found)
{
    detour.debug_open_width_ratio = detour.entry_lane_width_valid
        ? path.mean_width / detour.entry_lane_width : 0.0f;

    int32_t return_dist = detour.encoder_dist - detour.return_start_dist;
    bool red_clear = !stop.detect_RGB_red &&
                     (!detour.red_observation_valid ||
                      detour.red_observation_lost >=
                          DETOUR_EXIT_RED_LOST_FRAMES);
    return detour.phase == DETOUR_PHASE_RETURN &&
           vehicle_seed_found &&
           detour.entry_lane_width_valid &&
           red_clear &&
           return_dist >= 0 &&
           return_dist <= DETOUR_OPEN_REGION_MAX_RETURN_DIST &&
           path.count >= DETOUR_CORRIDOR_MIN_ROWS &&
           path.max_streak >= DETOUR_CORRIDOR_MIN_STREAK &&
           path.center_rows >= DETOUR_OPEN_REGION_MIN_CENTER_ROWS &&
           path.near_center_rows >= DETOUR_CORRIDOR_NEAR_CENTER_ROWS &&
           path.near_branch_rows <= DETOUR_CORRIDOR_MAX_BRANCH_ROWS &&
           path.max_middle_step <= DETOUR_CORRIDOR_MAX_MIDDLE_STEP &&
           path.local_middle_fit_rms <= DETOUR_CORRIDOR_MAX_LOCAL_FIT_RMS &&
           detour.debug_open_width_ratio >=
               DETOUR_OPEN_REGION_WIDTH_MIN_RATIO;
}

static float detour_edge_path_score(const DetourEdgePath &path, float guide_col, uint8_t dir)
{
    if (path.count == 0)
        return -1.0e9f;

    float edge_mean = 0.0f;
    float width_mean = 0.0f;
    for (uint8_t i = 0; i < path.count; i++)
    {
        edge_mean += (float)path.edges[i];
        width_mean += (float)path.widths[i];
    }
    edge_mean /= (float)path.count;
    width_mean /= (float)path.count;
    float near_edge = detour_edge_path_near_edge(path);
    float side_penalty = 0.0f;
    float return_side_bonus = 0.0f;
    if (detour_return_side_policy_active())
    {
        // 返回侧位置只在侧向、宽度和链路几何已通过后用于排序。
        return_side_bonus = detour_return_side_progress(path, dir) *
                            DETOUR_RETURN_SIDE_POSITION_GAIN;
    }
    else if ((dir == 1 &&
              near_edge > (float)START_MIDDLE_COLUMN +
                              DETOUR_EDGE_SIDE_DEADBAND) ||
             (dir == 2 &&
              near_edge < (float)START_MIDDLE_COLUMN -
                              DETOUR_EDGE_SIDE_DEADBAND))
    {
        side_penalty = DETOUR_RUN_SIDE_PENALTY;
    }
    return (float)path.count * 100.0f + (float)path.max_streak * 20.0f -
           fabsf(edge_mean - guide_col) + width_mean * DETOUR_RUN_WIDTH_GAIN -
           path.fit_rms * 10.0f - side_penalty + return_side_bonus;
}

static DetourEdgePath detour_build_edge_path(
    const DetourWhiteRun runs[DETOUR_SCAN_ROWS][12],
    const uint8_t run_counts[DETOUR_SCAN_ROWS],
    const bool usable[DETOUR_SCAN_ROWS][12],
    const uint8_t scan_rows[DETOUR_SCAN_ROWS],
    uint8_t start_row_index, uint8_t start_run_index,
    uint8_t dir, float guide_col)
{
    DetourEdgePath path = {};
    path.score = -1.0e9f;
    if (start_row_index >= DETOUR_SCAN_ROWS ||
        start_run_index >= run_counts[start_row_index] ||
        !usable[start_row_index][start_run_index])
    {
        return path;
    }

    DetourWhiteRun previous = runs[start_row_index][start_run_index];
    uint8_t previous_edge = detour_run_edge(previous, dir);
    path.rows[0] = scan_rows[start_row_index];
    path.edges[0] = previous_edge;
    path.left_cols[0] = previous.left_col;
    path.right_cols[0] = previous.right_col;
    path.widths[0] = detour_run_width(previous);
    path.count = 1;
    path.max_streak = 1;
    uint8_t streak = 1;
    uint8_t gap = 0;

    for (uint8_t row_index = start_row_index + 1;
         row_index < DETOUR_SCAN_ROWS; row_index++)
    {
        int best_index = -1;
        float best_score = -1.0e9f;
        uint8_t plausible_count = 0;
        for (uint8_t i = 0; i < run_counts[row_index]; i++)
        {
            if (!usable[row_index][i])
                continue;
            uint8_t edge = detour_run_edge(runs[row_index][i], dir);
            uint8_t delta = (edge > previous_edge) ? (edge - previous_edge)
                                                   : (previous_edge - edge);
            if (delta > DETOUR_EDGE_LINK_MAX_STEP ||
                !detour_runs_overlap(previous, runs[row_index][i],
                                     DETOUR_TRACK_OVERLAP_MARGIN))
            {
                continue;
            }
            plausible_count++;

            float score = -(float)delta * 2.0f -
                          fabsf((float)edge - guide_col) * 0.1f +
                          (float)detour_run_width(runs[row_index][i]) * DETOUR_RUN_WIDTH_GAIN;
            if (best_index < 0 || score > best_score)
            {
                best_index = (int)i;
                best_score = score;
            }
        }

        if (best_index < 0)
        {
            gap++;
            if (gap > DETOUR_EDGE_MAX_GAP)
                break;
            continue;
        }

        if (row_index < 4 && plausible_count > 1 &&
            path.near_branch_rows < 255)
        {
            path.near_branch_rows++;
        }

        uint8_t edge = detour_run_edge(runs[row_index][best_index], dir);
        uint8_t delta = (edge > previous_edge) ? (edge - previous_edge)
                                               : (previous_edge - edge);
        uint8_t path_index = path.count;
        path.rows[path_index] = scan_rows[row_index];
        path.edges[path_index] = edge;
        path.left_cols[path_index] = runs[row_index][best_index].left_col;
        path.right_cols[path_index] = runs[row_index][best_index].right_col;
        path.widths[path_index] = detour_run_width(runs[row_index][best_index]);
        path.count++;
        if (delta > path.max_step)
            path.max_step = delta;

        if (gap == 0)
            streak++;
        else
            streak = 1;
        if (streak > path.max_streak)
            path.max_streak = streak;
        gap = 0;
        previous = runs[row_index][best_index];
        previous_edge = edge;
    }

    detour_fit_edge_path(&path);
    path.score = detour_edge_path_score(path, guide_col, dir);
    return path;
}

// 退出证据必须从车身近端白域播种，不复用可能被外侧边线引导的最高分链。
static DetourEdgePath detour_build_vehicle_corridor(
    const DetourWhiteRun runs[DETOUR_SCAN_ROWS][12],
    const uint8_t run_counts[DETOUR_SCAN_ROWS],
    const bool usable[DETOUR_SCAN_ROWS][12],
    const uint8_t scan_rows[DETOUR_SCAN_ROWS],
    uint8_t dir, bool *seed_found)
{
    DetourEdgePath best = {};
    best.score = -1.0e9f;
    *seed_found = false;

    for (uint8_t row_index = 0;
         row_index < DETOUR_EDGE_ANCHOR_ROWS; row_index++)
    {
        for (uint8_t run_index = 0;
             run_index < run_counts[row_index]; run_index++)
        {
            const DetourWhiteRun &seed = runs[row_index][run_index];
            if (!usable[row_index][run_index] ||
                !detour_run_intersects_vehicle_band(seed))
            {
                continue;
            }

            *seed_found = true;
            float guide_col = (float)detour_run_edge(seed, dir);
            DetourEdgePath candidate = detour_build_edge_path(
                runs, run_counts, usable, scan_rows,
                row_index, run_index, dir, guide_col);
            candidate.score = (float)candidate.count * 100.0f +
                              (float)candidate.max_streak * 20.0f -
                              (float)candidate.near_branch_rows * 50.0f -
                              candidate.max_middle_step * 2.0f -
                              candidate.local_middle_fit_rms * 10.0f;
            if (candidate.score > best.score)
                best = candidate;
        }
    }
    return best;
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

static void detour_red_observation_reset(void)
{
    detour.red_observation_valid = false;
    detour.red_observation_left = 0;
    detour.red_observation_right = 0;
    detour.red_observation_top = 0;
    detour.red_observation_bottom = 0;
    detour.red_observation_lost = 0;
}

static void detour_red_observation_update(void)
{
    DetourRedBox red = detour_red_box_half();
    if (red.valid)
    {
        detour.red_observation_valid = true;
        detour.red_observation_left = red.left;
        detour.red_observation_right = red.right;
        detour.red_observation_top = red.top;
        detour.red_observation_bottom = red.bottom;
        detour.red_observation_lost = 0;
        return;
    }

    if (!detour.red_observation_valid)
        return;
    if (detour.red_observation_lost < DETOUR_RED_OBSERVATION_LOST_FRAMES)
    {
        detour.red_observation_lost++;
        return;
    }
    detour.red_observation_valid = false;
}

static float detour_outward_heading(void)
{
    if (detour.dir == 1)
        return detour.dr_heading;
    if (detour.dir == 2)
        return -detour.dr_heading;
    return 0.0f;
}

// 从近端锚点逐行追踪同一白域，只接受端点连续且拟合稳定的赛道边线。
uint8_t detour_edge_scan(uint8_t dir)
{
    static const uint8_t DETOUR_MAX_ROW_RUNS = 12;
    DetourWhiteRun runs[DETOUR_SCAN_ROWS][DETOUR_MAX_ROW_RUNS] = {};
    uint8_t run_counts[DETOUR_SCAN_ROWS] = {};
    uint8_t scan_rows[DETOUR_SCAN_ROWS] = {};
    bool usable[DETOUR_SCAN_ROWS][DETOUR_MAX_ROW_RUNS] = {};
    DetourRedBox red = detour_red_box_half();
    float guide_col = detour_edge_scan_guide_col(dir);

    detour_scan_edge_valid = false;
    detour_scan_corridor_candidate = false;
    detour_scan_bend_corridor_candidate = false;
    detour_scan_open_region_candidate = false;
    detour.raw_edge_col = 0;
    detour.edge_reject_reason = 0;
    detour.debug_scan_guide_col = guide_col;
    detour.debug_scan_mean_width = 0.0f;
    detour.debug_scan_total_runs = 0;
    detour.debug_scan_valid_rows = 0;
    detour.debug_scan_max_streak = 0;
    detour.debug_scan_masked_runs = 0;
    detour.debug_scan_max_step = 0;
    detour.debug_scan_slope = 0.0f;
    detour.debug_scan_fit_rms = 0.0f;
    detour.debug_return_width_reject_mean = 0.0f;
    detour.debug_return_width_reject_ratio = 0.0f;
    detour.debug_return_width_reject_near_edge = 0.0f;
    detour.debug_corridor_rows = 0;
    detour.debug_corridor_streak = 0;
    detour.debug_corridor_center_rows = 0;
    detour.debug_corridor_near_center_rows = 0;
    detour.debug_corridor_branch_rows = 0;
    detour.debug_corridor_max_middle_step = 0.0f;
    detour.debug_corridor_max_width_step = 0.0f;
    detour.debug_corridor_width = 0.0f;
    detour.debug_corridor_width_error = detour.entry_lane_width_valid
                                        ? detour.entry_lane_width : 999.0f;
    detour.debug_corridor_local_slope = 0.0f;
    detour.debug_corridor_local_fit_rms = 999.0f;
    detour.debug_corridor_fail_mask = 0;
    detour.debug_open_width_ratio = 0.0f;

    bool anchor_available = false;
    for (uint8_t row_index = 0; row_index < DETOUR_SCAN_ROWS; row_index++)
    {
        int row = WANT_START_ROW - (int)row_index;
        if (row < WANT_END_ROW)
            row = WANT_END_ROW;
        scan_rows[row_index] = (uint8_t)row;
        run_counts[row_index] = detour_scan_row_runs(
            (uint8_t)row, runs[row_index], DETOUR_MAX_ROW_RUNS);
        detour.debug_scan_total_runs += run_counts[row_index];

        for (uint8_t i = 0; i < run_counts[row_index]; i++)
        {
            uint8_t edge = detour_run_edge(runs[row_index][i], dir);
            usable[row_index][i] = !detour_red_masks_edge(red, (uint8_t)row, edge);
            if (!usable[row_index][i])
                detour.debug_scan_masked_runs++;
            else if (row_index < DETOUR_EDGE_ANCHOR_ROWS)
                anchor_available = true;
        }
    }

    bool vehicle_seed_found = false;
    DetourEdgePath vehicle_corridor = {};
    bool return_corridor = false;
    bool bend_corridor = false;
    bool open_region = false;
    if (detour.phase == DETOUR_PHASE_RETURN)
    {
        vehicle_corridor = detour_build_vehicle_corridor(
            runs, run_counts, usable, scan_rows, dir, &vehicle_seed_found);
        return_corridor = detour_edge_path_is_return_corridor(
            vehicle_corridor, vehicle_seed_found, &bend_corridor);
        open_region = detour_edge_path_is_open_region(
            vehicle_corridor, vehicle_seed_found);
        if (open_region)
            bend_corridor = false;
    }
    else
    {
        detour.debug_corridor_fail_mask = detour_logic::CORRIDOR_FAIL_PHASE;
    }
    detour_scan_corridor_candidate = return_corridor || bend_corridor;
    detour_scan_bend_corridor_candidate = bend_corridor;
    detour_scan_open_region_candidate = open_region;

    if (!anchor_available)
    {
        detour.edge_reject_reason = 1;
        return 0;
    }

    DetourEdgePath best = {};
    best.score = -1.0e9f;
    uint8_t return_geometry_reject = 0;
    bool return_side_rejected = false;
    bool return_width_rejected = false;
    float return_width_reject_score = -1.0e9f;
    for (uint8_t row_index = 0; row_index < DETOUR_EDGE_ANCHOR_ROWS; row_index++)
    {
        for (uint8_t run_index = 0; run_index < run_counts[row_index]; run_index++)
        {
            if (!usable[row_index][run_index])
                continue;
            const DetourWhiteRun &anchor = runs[row_index][run_index];
            uint8_t anchor_edge = detour_run_edge(anchor, dir);
            bool contains_vehicle = anchor.left_col <= START_MIDDLE_COLUMN &&
                                    anchor.right_col >= START_MIDDLE_COLUMN;
            float anchor_delta = fabsf((float)anchor_edge - guide_col);
            if (!contains_vehicle && anchor_delta > DETOUR_EDGE_ANCHOR_MAX_DELTA)
                continue;

            DetourEdgePath candidate = detour_build_edge_path(
                runs, run_counts, usable, scan_rows,
                row_index, run_index, dir, guide_col);

            if (detour_return_side_policy_active())
            {
                if (!detour_edge_path_geometry_valid(candidate))
                {
                    if (candidate.count < DETOUR_EDGE_MIN_CHAIN_ROWS ||
                        candidate.max_streak < DETOUR_EDGE_MIN_STREAK)
                    {
                        return_geometry_reject = 3;
                    }
                    else if (return_geometry_reject == 0)
                    {
                        return_geometry_reject = 4;
                    }
                    continue;
                }

                float near_edge = detour_edge_path_near_edge(candidate);
                if (!detour_return_side_edge_allowed(near_edge))
                {
                    return_side_rejected = true;
                    continue;
                }
                if (!detour_return_edge_width_allowed(candidate))
                {
                    float reject_score = candidate.score - anchor_delta;
                    if (!return_width_rejected ||
                        reject_score > return_width_reject_score)
                    {
                        return_width_reject_score = reject_score;
                        detour.debug_return_width_reject_mean =
                            candidate.mean_width;
                        detour.debug_return_width_reject_ratio =
                            candidate.mean_width / detour.entry_lane_width;
                        detour.debug_return_width_reject_near_edge = near_edge;
                    }
                    return_width_rejected = true;
                    continue;
                }

                // 返回侧候选不因“当前车身所在白域”获得额外控制权。
                // 车身连通性只由独立vehicle_corridor链用于退出验证。
                candidate.score -= anchor_delta;
            }
            else
            {
                candidate.score +=
                    (contains_vehicle ? 80.0f : 0.0f) * 4.0f -
                    anchor_delta * 4.0f;
            }
            if (candidate.score > best.score)
                best = candidate;
        }
    }

    // 走廊已经合格时，控制EDGE也必须来自同一车身连通白段。
    bool vehicle_corridor_authoritative = return_corridor || bend_corridor;
    if (vehicle_corridor_authoritative)
        best = vehicle_corridor;

    detour.debug_scan_valid_rows = best.count;
    detour.debug_scan_max_streak = best.max_streak;
    detour.debug_scan_max_step = best.max_step;
    detour.debug_scan_slope = best.slope;
    detour.debug_scan_fit_rms = best.fit_rms;
    if (best.count > 0)
        detour.debug_scan_mean_width = best.mean_width;

    if (best.count <= 1 || best.max_streak <= 1)
    {
        if (return_width_rejected)
            detour.edge_reject_reason = 6;
        else if (return_side_rejected)
            detour.edge_reject_reason = 5;
        else if (return_geometry_reject != 0)
            detour.edge_reject_reason = return_geometry_reject;
        else
            detour.edge_reject_reason = 2;
        return 0;
    }
    if (best.count < DETOUR_EDGE_MIN_CHAIN_ROWS ||
        best.max_streak < DETOUR_EDGE_MIN_STREAK)
    {
        detour.edge_reject_reason = 3;
        return 0;
    }
    if (best.fit_rms > DETOUR_EDGE_MAX_FIT_RMS &&
        !vehicle_corridor_authoritative)
    {
        detour.edge_reject_reason = 4;
        return 0;
    }

    // 弯道回程允许整体边线非线性；车身连通走廊的局部几何已负责拒绝断线和十字分支。
    uint8_t sorted_edges[DETOUR_SCAN_ROWS] = {};
    for (uint8_t i = 0; i < best.count; i++)
        sorted_edges[i] = best.edges[i];
    for (uint8_t i = 1; i < best.count; i++)
    {
        uint8_t value = sorted_edges[i];
        int j = (int)i - 1;
        while (j >= 0 && sorted_edges[j] > value)
        {
            sorted_edges[j + 1] = sorted_edges[j];
            j--;
        }
        sorted_edges[j + 1] = value;
    }

    uint8_t middle = best.count / 2;
    detour.raw_edge_col = (best.count & 1U)
                          ? sorted_edges[middle]
                          : (uint8_t)(((uint16_t)sorted_edges[middle - 1] +
                                       (uint16_t)sorted_edges[middle]) / 2U);
    detour_scan_edge_valid = true;
    return detour.raw_edge_col;
}

static void detour_publish_edge_observation(uint8_t edge_col, bool valid,
                                            bool single_candidate,
                                            bool corridor_candidate,
                                            bool bend_corridor_candidate,
                                            bool straight_cross_candidate,
                                            bool open_region_candidate)
{
    detour_edge_publish_seq++;
    uint32_t packed = (uint32_t)edge_col |
                      (valid ? 0x100U : 0U) |
                      ((uint32_t)detour_edge_publish_seq << 9) |
                      (single_candidate ? DETOUR_OBSERVATION_SINGLE_BIT : 0U) |
                      (corridor_candidate ? DETOUR_OBSERVATION_CORRIDOR_BIT : 0U) |
                      (bend_corridor_candidate
                           ? DETOUR_OBSERVATION_BEND_CORRIDOR_BIT : 0U) |
                      (straight_cross_candidate
                           ? DETOUR_OBSERVATION_STRAIGHT_CROSS_BIT : 0U) |
                      (open_region_candidate
                           ? DETOUR_OBSERVATION_OPEN_REGION_BIT : 0U);
    detour_edge_observation.store(packed, std::memory_order_release);
}

struct DetourWhiteDepthBand
{
    bool valid;
    uint8_t left;
    uint8_t right;
    uint8_t center;
    uint8_t deepest_row;
    float run_width;
    float score;
};

static uint8_t detour_white_column_end_row(uint8_t column)
{
    int gap = 0;
    int last_white = WANT_START_ROW;
    bool seen_white = false;
    for (int row = WANT_START_ROW; row >= WANT_END_ROW; row--)
    {
        if (image_buffer[row][column] == WHITE)
        {
            seen_white = true;
            last_white = row;
            gap = 0;
        }
        else if (!seen_white || ++gap > DETOUR_RUN_BRIDGE)
        {
            break;
        }
    }
    return seen_white ? (uint8_t)last_white : (uint8_t)WANT_START_ROW;
}

static bool detour_measure_white_path(uint8_t *column, uint8_t *row,
                                      float *path_width)
{
    *column = 0;
    *row = WANT_START_ROW;
    *path_width = 0.0f;
    detour.debug_white_band_left = 0;
    detour.debug_white_band_right = 0;
    detour.debug_white_best_score = 0.0f;
    detour.debug_white_second_score = 0.0f;
    detour.debug_white_reject_mask = 0;

    if (!detour.entry_lane_width_valid)
    {
        detour.debug_white_reject_mask |= 0x001U;
        return false;
    }

    DetourWhiteRun runs[12] = {};
    uint8_t run_count = detour_scan_row_runs(
        WANT_START_ROW, runs, (uint8_t)(sizeof(runs) / sizeof(runs[0])));
    if (run_count == 0)
    {
        detour.debug_white_reject_mask |= 0x002U;
        return false;
    }

    DetourWhiteDepthBand best = {};
    DetourWhiteDepthBand second = {};
    for (uint8_t run_index = 0; run_index < run_count; run_index++)
    {
        const DetourWhiteRun &run = runs[run_index];
        float run_width = (float)run.right_col - (float)run.left_col + 1.0f;
        if (!detour_logic::lane_width_matches(
                run_width, detour.entry_lane_width,
                DETOUR_WHITE_PATH_WIDTH_MIN_RATIO,
                DETOUR_WHITE_PATH_WIDTH_MAX_RATIO))
        {
            detour.debug_white_reject_mask |= 0x001U;
            continue;
        }

        uint8_t sample_cols[COL / DETOUR_WHITE_PATH_COLUMN_STEP + 1] = {};
        uint8_t sample_rows[COL / DETOUR_WHITE_PATH_COLUMN_STEP + 1] = {};
        uint8_t sample_count = 0;
        uint8_t deepest_row = WANT_START_ROW;
        int col_start = (int)run.left_col + 1;
        int col_end = (int)run.right_col - 1;
        for (int col = col_start;
             col <= col_end &&
             sample_count < sizeof(sample_cols) / sizeof(sample_cols[0]);
             col += DETOUR_WHITE_PATH_COLUMN_STEP)
        {
            uint8_t end_row = detour_white_column_end_row((uint8_t)col);
            sample_cols[sample_count] = (uint8_t)col;
            sample_rows[sample_count] = end_row;
            sample_count++;
            if (end_row < deepest_row)
                deepest_row = end_row;
        }
        if (sample_count == 0 || deepest_row > DETOUR_WHITE_PATH_MAX_ROW)
        {
            detour.debug_white_reject_mask |= 0x004U;
            continue;
        }

        int band_start = -1;
        float weighted_col = 0.0f;
        float weight_sum = 0.0f;
        float depth_sum = 0.0f;
        uint8_t band_deepest = WANT_START_ROW;
        for (uint8_t i = 0; i <= sample_count; i++)
        {
            bool in_depth_band = i < sample_count &&
                sample_rows[i] <= DETOUR_WHITE_PATH_MAX_ROW &&
                sample_rows[i] <= deepest_row +
                    DETOUR_WHITE_PATH_DEPTH_TOLERANCE;
            if (in_depth_band)
            {
                if (band_start < 0)
                {
                    band_start = (int)i;
                    weighted_col = 0.0f;
                    weight_sum = 0.0f;
                    depth_sum = 0.0f;
                    band_deepest = WANT_START_ROW;
                }
                float depth = (float)(WANT_START_ROW - sample_rows[i]);
                float weight = depth + 1.0f;
                weighted_col += (float)sample_cols[i] * weight;
                weight_sum += weight;
                depth_sum += depth;
                if (sample_rows[i] < band_deepest)
                    band_deepest = sample_rows[i];
                continue;
            }

            if (band_start < 0)
                continue;
            uint8_t first = (uint8_t)band_start;
            uint8_t last = (uint8_t)(i - 1U);
            int band_width = (int)sample_cols[last] -
                             (int)sample_cols[first] + 1;
            uint8_t band_samples = (uint8_t)(last - first + 1U);
            if (band_width < DETOUR_WHITE_PATH_MIN_BAND_WIDTH)
            {
                detour.debug_white_reject_mask |= 0x008U;
                band_start = -1;
                continue;
            }

            DetourWhiteDepthBand candidate = {};
            candidate.valid = true;
            candidate.left = sample_cols[first];
            candidate.right = sample_cols[last];
            candidate.center = (uint8_t)detour_logic::clamp(
                (weight_sum > 0.0f ? weighted_col / weight_sum
                                   : 0.5f * ((float)candidate.left +
                                             (float)candidate.right)) + 0.5f,
                (float)LEFT_BOUNDARY_COLUMN,
                (float)RIGHT_BOUNDARY_COLUMN);
            candidate.deepest_row = band_deepest;
            candidate.run_width = run_width;
            candidate.score = depth_sum / (float)band_samples +
                              0.25f * (float)band_width;
            if (!detour_white_path_side_allowed(candidate.center))
            {
                detour.debug_white_reject_mask |= 0x020U;
                band_start = -1;
                continue;
            }

            if (!best.valid || candidate.score > best.score)
            {
                second = best;
                best = candidate;
            }
            else if (!second.valid || candidate.score > second.score)
            {
                second = candidate;
            }
            band_start = -1;
        }
    }

    if (!best.valid)
        return false;

    detour.debug_white_band_left = best.left;
    detour.debug_white_band_right = best.right;
    detour.debug_white_best_score = best.score;
    detour.debug_white_second_score = second.valid ? second.score : 0.0f;
    *column = best.center;
    *row = best.deepest_row;
    *path_width = best.run_width;
    detour.debug_white_reject_mask = 0;
    if (second.valid &&
        best.score - second.score < DETOUR_WHITE_PATH_SCORE_MARGIN)
    {
        detour.debug_white_reject_mask |= 0x010U;
        return false;
    }

    return true;
}

static void detour_publish_white_observation(uint8_t column, uint8_t row,
                                             bool valid)
{
    detour_white_publish_seq++;
    uint32_t packed = (uint32_t)column |
                      ((uint32_t)(row & 0x7fU) << 8) |
                      (valid ? (1U << 15) : 0U) |
                      ((uint32_t)detour_white_publish_seq << 16);
    detour_white_observation.store(packed, std::memory_order_release);
}

// 图像线程只发布EDGE/白色深度带观测；阶段和steer_mode由5ms速度线程独占。
float detour_differ(void)
{
    uint8_t edge_col = detour_edge_scan(detour.dir);
    // 弯道例外的EDGE来自同一条车身连通走廊，可安全完成首次跨中心确认。
    bool single_candidate =
        (detour_scan_bend_corridor_candidate && detour_scan_edge_valid) ||
        detour_return_edge_candidate(edge_col, detour_scan_edge_valid);
    bool straight_cross_candidate = probe_straight_cross();
    if (straight_cross_candidate && detour_scan_bend_corridor_candidate)
    {
        detour_scan_bend_corridor_candidate = false;
        detour_scan_corridor_candidate = false;
        single_candidate = detour_return_edge_candidate(
            edge_col, detour_scan_edge_valid);
    }
    detour_publish_edge_observation(
        edge_col, detour_scan_edge_valid,
        single_candidate, detour_scan_corridor_candidate,
        detour_scan_bend_corridor_candidate,
        straight_cross_candidate, detour_scan_open_region_candidate);

    uint8_t white_col = 0;
    uint8_t white_row = WANT_START_ROW;
    float white_width = 0.0f;
    bool white_gate = detour.front_clear && !stop.detect_RGB_red &&
                      !detour_scan_open_region_candidate;
    bool white_valid = false;
    if (white_gate)
    {
        white_valid = detour_measure_white_path(
            &white_col, &white_row, &white_width);
    }
    else
    {
        detour.debug_white_band_left = 0;
        detour.debug_white_band_right = 0;
        detour.debug_white_best_score = 0.0f;
        detour.debug_white_second_score = 0.0f;
        detour.debug_white_reject_mask = 0x040U;
    }
    detour.debug_white_path_width = white_width;
    detour_publish_white_observation(white_col, white_row, white_valid);

    // HEADING控制期间也预热图像外环；最终转向仍只由当前steer_mode决定。
    if (!detour_scan_edge_valid && !detour.return_white_control_active)
        return 0.0f;
    return (float)START_MIDDLE_COLUMN - detour.target_col;
}

static void detour_begin(uint8_t candidate_dir, bool near_red)
{
    float candidate_entry_mid = (detour.entry_mid_col > 0.0f)
                                ? detour.entry_mid_col
                                : (float)START_MIDDLE_COLUMN;
    float candidate_lane_width = detour.entry_lane_width;
    bool candidate_lane_width_valid = detour.entry_lane_width_valid;

    detour.dir = candidate_dir;
    last_model_type = candidate_dir;
    detour.encoder_dist = 0;
    detour.slow_red_lost_frames = 0;
    detour.phase = DETOUR_PHASE_CUT_OUT;
    detour.phase_start_dist = 0;
    detour.steer_mode = DETOUR_STEER_HEADING;
    detour.heading_target = DETOUR_CUT_OUT_FALLBACK_HEADING;
    detour.pass_hold_heading = 0.0f;
    detour.pass_safe_heading = 0.0f;
    detour.debug_pass_front_margin = 0.0f;
    detour.return_start_dist = 0;
    detour.return_lateral_guard_reached = false;
    detour.return_timeout_logged = false;
    detour.return_white_col = 0;
    detour.return_white_row = 0;
    detour.return_white_candidate = false;
    detour.return_white_confirm_count = 0;
    detour.return_white_loss_count = 0;
    detour.return_white_confirmed = false;
    detour.return_white_control_active = false;
    detour.debug_white_path_width = 0.0f;
    detour.debug_white_band_left = 0;
    detour.debug_white_band_right = 0;
    detour.debug_white_best_score = 0.0f;
    detour.debug_white_second_score = 0.0f;
    detour.debug_white_reject_mask = 0;
    detour.return_single_candidate = false;
    detour.return_single_confirm_count = 0;
    detour.return_single_loss_count = 0;
    detour.return_single_confirmed = false;
    detour.return_single_edge_col = 0;
    detour.pass_track_handoff_ttl = 0;
    detour.return_corridor_candidate = false;
    detour.return_bend_corridor_candidate = false;
    detour.return_corridor_confirm_count = 0;
    detour.return_corridor_loss_count = 0;
    detour.return_corridor_confirmed = false;
    // 本次十字必须由进入DETOURING后的当前图像连续确认。
    detour.straight_cross_candidate = false;
    detour.open_region_candidate = false;
    detour.post_obstacle_cross_ttl = 0;
    detour.straight_cross_confirm_count = 0;
    detour.straight_cross_confirmed = false;
    detour.straight_cross_confirm_source = 0;
    detour.cross_secondary_start_dist = -1;
    detour.lost_count = 0;
    detour.edge_confirm_count = 0;
    detour.recover_count = 0;
    detour.wait_red_clear = false;
    detour.rearm_frames = 0;
    stop.misjudge_flag = true;
    freeze_element_state_for_detour();
    detour.dr_heading = 0.0f;
    detour.entry_mid_col = candidate_entry_mid;
    detour.entry_lane_width = candidate_lane_width;
    detour.entry_lane_width_valid = candidate_lane_width_valid;
    float edge_seed = detour_entry_seed_from_track(detour.dir);
    float edge_offset = (detour.dir == 1)
                        ? -DETOUR_EDGE_OUTWARD_OFFSET
                        : DETOUR_EDGE_OUTWARD_OFFSET;
    detour.edge_col = 0;
    detour.edge_valid = false;
    detour.target_col = limit_value(
        edge_seed + edge_offset,
        (float)(RIGHT_BOUNDARY_COLUMN - 1),
        (float)(LEFT_BOUNDARY_COLUMN + 1));
    detour.debug_edge_target_raw = detour.target_col;
    detour.debug_edge_target_filtered = detour.target_col;
    uint32_t edge_snapshot =
        detour_edge_observation.load(std::memory_order_acquire);
    detour.edge_observation_seq =
        (uint16_t)((edge_snapshot >> 9) & 0xffffU);
    uint32_t white_snapshot = detour_white_observation.load(
        std::memory_order_acquire);
    detour.white_observation_seq = (uint16_t)(white_snapshot >> 16);
    // SLOW_DOWN模型判断期间不允许短丢帧用0覆盖已有距离快照。
    int16_t current_red_bottom = detour_current_red_bottom();
    if (current_red_bottom > detour.entry_red_bottom)
        detour.entry_red_bottom = current_red_bottom;
    detour.entry_near_red = near_red;
    detour.out_yaw_peak = 0.0f;
    detour_red_observation_reset();
    detour_red_observation_update();
    detour_shadow_clearance_reset();
    if (detour.entry_near_red || detour.shadow_distance_valid)
        detour.heading_target = DETOUR_NEAR_CLEARANCE_HEADING_HOLD;
    // 所有入口快照和控制字段就绪后再向图像线程发布DETOURING。
    detour.state = DETOUR_DETOURING;
    DetourChainProfiler::mark_detour_enter(
        detour.dir, detour_phase_name(), detour.encoder_dist);
#if DETOUR_DEBUG == 1
    printf("[DETOUR] start: dir=%d phase=%s mode=%s entry=%.1f/%s width=%.1f/%d "
           "target=%.1f ht=%.1f roll=%d near=%d "
           "rbm=%d z=%d/%.1fcm raw=%d/%d\n",
           detour.dir, detour_phase_name(), detour_steer_mode_name(),
           detour.entry_mid_col, detour_entry_mid_source_name(),
           detour.entry_lane_width, detour.entry_lane_width_valid ? 1 : 0,
           detour.target_col, detour.heading_target,
           detour_rolling_cutout_active() ? 1 : 0,
           detour.entry_near_red ? 1 : 0,
           detour.entry_red_bottom,
           detour.shadow_distance_valid ? 1 : 0,
           detour.shadow_entry_z_cm,
           detour.raw_encoder_left, detour.raw_encoder_right);
#endif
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
            DetourTrackSnapshot entry = detour_capture_entry_track();
            detour.entry_mid_col = entry.mid_col;
            detour.entry_lane_width = entry.lane_width;
            detour.entry_lane_width_valid =
                detour_entry_mid_source != DETOUR_ENTRY_MID_CENTER &&
                entry.lane_width > 0.0f;
            detour.state = DETOUR_SLOW_DOWN;
            detour.slowdown_frames = 0;
            detour.slow_red_lost_frames = 0;
            detour.entry_near_red = false;
            detour.entry_red_bottom = detour_current_red_bottom();
            detour.dr_heading = 0.0f;
            DetourChainProfiler::mark_slow_enter();
        }
        break;

    case DETOUR_SLOW_DOWN:
    {
        detour.slowdown_frames++;
        if (detour_red_risk_active())
            detour.slow_red_lost_frames = 0;
        else if (detour.slow_red_lost_frames < 255)
            detour.slow_red_lost_frames++;
        // 只接纳有效且更靠近的红框，模型判断期间的丢帧不清空入口距离。
        int16_t current_bottom = detour_current_red_bottom();
        if (current_bottom > detour.entry_red_bottom)
            detour.entry_red_bottom = current_bottom;
        if (model_type == 1 || model_type == 2)
        {
            uint8_t candidate_dir = (uint8_t)model_type;
            float candidate_entry_mid = (detour.entry_mid_col > 0.0f)
                                        ? detour.entry_mid_col
                                        : (float)START_MIDDLE_COLUMN;
            float candidate_lane_width = detour.entry_lane_width;
            bool candidate_lane_width_valid = detour.entry_lane_width_valid;

            if (!candidate_lane_width_valid)
            {
                // 无入口宽度时无法排除邻道双边界。按赛题策略放弃绕行，
                // 避免进入一个永远无法安全退出的RETURN。
                last_model_type = model_type;
                stop.misjudge_flag = true;
                detour.wait_red_clear = true;
                detour.rearm_frames = DETOUR_REARM_FRAMES;
                detour.state = DETOUR_NORMAL;
                detour.slow_red_lost_frames = 0;
                DetourChainProfiler::mark_exit("entry_invalid", detour.encoder_dist);
#if DETOUR_DEBUG == 1
                printf("[DETOUR] skip: reason=entry_invalid entry=%.1f/%s width=%.1f\n",
                       candidate_entry_mid, detour_entry_mid_source_name(),
                       candidate_lane_width);
#endif
                break;
            }

            bool observed_near_red =
                current_bottom >= DETOUR_NEAR_RED_BOTTOM_ROW ||
                Red.area >= DETOUR_NEAR_RED_AREA;
            detour.entry_near_red =
                detour.entry_near_red || observed_near_red;
            bool near_red = detour.entry_near_red;
            detour_begin(candidate_dir, near_red);
        }
        else if (model_type == 3)
        {
            // 直行:直接恢复原速,并锁住当前红块直到它真正消失后才允许再次触发。
            last_model_type = model_type;
            stop.misjudge_flag = true;
            detour.wait_red_clear = true;
            detour.rearm_frames = DETOUR_REARM_FRAMES;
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
    }

    case DETOUR_DETOURING:
    {
        detour_consume_edge_observation();
        detour_consume_white_observation();
        detour_red_observation_update();
        detour_clearance_update();
        if (detour.phase == DETOUR_PHASE_CUT_OUT && detour.front_clear)
            detour_set_phase(DETOUR_PHASE_PASS);
        detour_update_pass_handoff_evidence();
        if (detour.phase == DETOUR_PHASE_PASS && detour.body_clear)
        {
            if (detour_pass_normal_handoff_ready())
            {
                DetourChainProfiler::mark_exit(
                    "pass_track_handoff", detour.encoder_dist);
                detour_finish(false);
                break;
            }
            detour_set_phase(DETOUR_PHASE_RETURN);
        }
        detour_update_return_lateral_guard();
        detour_update_command();

        DetourExitStatus exit = detour_exit_status();
        bool exit_ready = detour.phase == DETOUR_PHASE_RETURN &&
                          detour.body_clear && exit.red_clear &&
                          exit.return_intent && exit.handoff;

        if (exit_ready)
        {
#if DETOUR_DEBUG == 1
            if (detour.recover_count == 0 &&
                (exit.corridor_handoff || exit.cross_pose_handoff))
            {
                printf("[DETOUR] handoff_latch: dist=%d heading=%.1f guard=%d "
                       "corr=%d/%u/%d cross_pose=%d bend=%d red=%d\n",
                       detour.encoder_dist, detour_outward_heading(),
                       detour.return_lateral_guard_reached ? 1 : 0,
                       detour.return_corridor_candidate ? 1 : 0,
                       (unsigned)detour.return_corridor_confirm_count,
                       detour.return_corridor_confirmed ? 1 : 0,
                       exit.cross_pose_handoff ? 1 : 0,
                       detour.return_bend_corridor_candidate ? 1 : 0,
                       exit.red_clear ? 1 : 0);
            }
#endif
            detour.recover_count++;
        }
        else
            detour.recover_count = 0;
        if (detour.recover_count >= DETOUR_RECOVER_FRAMES)
        {
            DetourChainProfiler::mark_exit(
                detour.straight_cross_confirmed
                    ? "cross_handoff" : "handoff",
                detour.encoder_dist);
            detour_finish(detour.straight_cross_confirmed);
        }
        break;
    }
    }
}

// 旧阶段里程继续使用滤波编码器；影子航位使用左右轮有符号原始脉冲和。
void detour_accumulate_distance(int16_t raw_left, int16_t raw_right)
{
    detour.raw_encoder_left = raw_left;
    detour.raw_encoder_right = raw_right;
    if (detour_is_active())
    {
        int32_t step = (int32_t)encoder.left + (int32_t)encoder.right;
        if (step < 0) step = -step;
        detour.encoder_dist += step;

        detour_shadow_pose_update((int32_t)raw_left + (int32_t)raw_right);
    }
    else if (detour.rearm_frames > 0)
    {
        detour.rearm_frames--;
    }
}

// 只积分相对航向。航位结果不生成图像目标，也不参与清障判定。
void detour_dead_reckon_update(void)
{
    if (!detour_is_active() && detour.state != DETOUR_SLOW_DOWN)
        return;

    float yaw_delta = gyro.angular_velocity.yaw * 0.005f;
    detour.dr_heading += yaw_delta;
    if (detour.state == DETOUR_SLOW_DOWN)
        return;

    if (detour.dir >= 1 && detour.dir <= 2 &&
        detour.phase != DETOUR_PHASE_RETURN)
    {
        float outward = detour_outward_heading();
        if (outward > detour.out_yaw_peak)
            detour.out_yaw_peak = outward;
    }
}

static bool detour_return_reversal_active(void)
{
    return detour.phase == DETOUR_PHASE_RETURN &&
           detour_outward_heading() > 0.0f;
}

float detour_speed_factor(float base_factor)
{
    if (!detour_is_active())
        return base_factor;

    float phase_limit = DETOUR_RETURN_SPEED_FACTOR;
    if (detour.phase == DETOUR_PHASE_CUT_OUT)
        phase_limit = DETOUR_CUT_OUT_SPEED_FACTOR;
    else if (detour.phase == DETOUR_PHASE_PASS)
        phase_limit = DETOUR_PASS_SPEED_FACTOR;

    float factor = (base_factor < phase_limit) ? base_factor : phase_limit;
    bool protected_build_angle =
        detour_lateral_approach_protection_active() &&
        detour_outward_heading() <
            detour.heading_target - DETOUR_APPROACH_HEADING_RELEASE_TOLERANCE;
    if (protected_build_angle &&
        factor > DETOUR_APPROACH_BUILD_ANGLE_SPEED_FACTOR)
    {
        factor = DETOUR_APPROACH_BUILD_ANGLE_SPEED_FACTOR;
    }
    if (detour_cut_out_early_active() && factor > DETOUR_CUT_OUT_EARLY_SPEED_FACTOR)
        factor = DETOUR_CUT_OUT_EARLY_SPEED_FACTOR;
    if (detour_near_red_cutout_active() && factor > DETOUR_NEAR_RED_SPEED_FACTOR)
        factor = DETOUR_NEAR_RED_SPEED_FACTOR;
    if (detour_return_reversal_active() &&
        factor > DETOUR_CUT_OUT_EARLY_SPEED_FACTOR)
    {
        factor = DETOUR_CUT_OUT_EARLY_SPEED_FACTOR;
    }
    bool no_confirmed_return_visual =
        detour.phase == DETOUR_PHASE_RETURN &&
        !detour_confirmed_return_edge_current() &&
        !detour.return_corridor_confirmed;
    if (no_confirmed_return_visual &&
        factor > DETOUR_NO_VISUAL_RETURN_SPEED_FACTOR)
    {
        factor = DETOUR_NO_VISUAL_RETURN_SPEED_FACTOR;
    }
    DetourCrossSearchStatus cross_search = detour_cross_search_status();
    if (cross_search.secondary &&
        factor > DETOUR_CROSS_SECONDARY_SPEED_FACTOR)
    {
        factor = DETOUR_CROSS_SECONDARY_SPEED_FACTOR;
    }
    return factor;
}

float detour_steer_factor_limit(float base_factor)
{
    if (detour_near_red_cutout_active() &&
        detour_cut_out_early_active() &&
        base_factor > DETOUR_NEAR_ENTRY_STEER_FACTOR)
    {
        return DETOUR_NEAR_ENTRY_STEER_FACTOR;
    }
    return base_factor;
}

// 统一绕行调试输出:状态转移事件 + 节流周期状态
void detour_debug_print(void)
{
#if DETOUR_DEBUG == 1
    static DetourState last_state = DETOUR_NORMAL;
    if (detour.state != last_state)
    {
        const char* names[] = {"NORMAL", "SLOW_DOWN", "DETOURING"};
        printf("[DETOUR] 状态: %s -> %s | dir=%d dist=%d\n",
               names[last_state], names[detour.state], detour.dir, detour.encoder_dist);
        last_state = detour.state;
    }
    if (detour.state == DETOUR_SLOW_DOWN)
    {
        static uint8_t slow_cnt = 0;
        if (++slow_cnt >= 20)
        {
            slow_cnt = 0;
            printf("[DETOUR] slow: frames=%d lost=%d model=%d "
                   "red=%d block=(%d,%d) "
                   "rbm=%d hdg=%.1f track=%.1f gyro=%.1f/%.1f "
                   "wh=%.0f/%d,%.0f/%d raw=%d/%d\n",
                   detour.slowdown_frames, detour.slow_red_lost_frames,
                   model_type, stop.detect_RGB_red ? 1 : 0,
                   detour_red_risk_x(), detour_red_risk_y(),
                   detour_current_red_bottom(), detour.dr_heading,
                   differ_dir_outer.actual_out, gyro_dir_inner.set,
                   gyro_dir_inner.actual_out,
                   left_speed.set, encoder.left, right_speed.set, encoder.right,
                   detour.raw_encoder_left, detour.raw_encoder_right);
        }
    }
    if (detour.state == DETOUR_DETOURING)
    {
        static uint8_t entry_cnt = 0;
        bool entry_debug_active =
            detour.phase == DETOUR_PHASE_CUT_OUT &&
            detour.entry_near_red && !detour.front_clear &&
            detour.encoder_dist < 5000;
        if (entry_debug_active)
        {
            if (++entry_cnt >= 4) // 5ms*4=20ms，覆盖制动和建角瞬态
            {
                entry_cnt = 0;
                printf("[DETOUR ENTRY] dist=%d sf=%.2f df=%.2f heading=%.1f "
                       "rate=%.1f/%.1f/%.1f pos=%.1f/%.1f corner=%.1f front=%d "
                       "approach=%.1f/%.1f/%.1f/%d/%d "
                       "wh=%.0f/%d,%.0f/%d raw=%d/%d\n",
                       detour.encoder_dist,
                       detour.debug_speed_factor, detour.debug_steer_factor,
                       detour_outward_heading(), detour.debug_yaw_rate_desired,
                       gyro_dir_inner.set,
                       gyro_dir_inner.actual,
                       detour.shadow_forward_cm, detour.shadow_lateral_cm,
                       detour.shadow_front_inner_cm,
                       detour.front_clear ? 1 : 0,
                       detour.shadow_front_leading_cm,
                       detour.shadow_near_remaining_cm,
                       detour.shadow_entry_lateral_margin_cm,
                       detour.approach_lateral_safe ? 1 : 0,
                       detour.approach_deadline_missed ? 1 : 0,
                       left_speed.set, encoder.left,
                       right_speed.set, encoder.right,
                       detour.raw_encoder_left, detour.raw_encoder_right);
            }
        }
        else
        {
            entry_cnt = 0;
        }

        static uint8_t cnt = 0;
        if (++cnt >= 40) // 5ms*40=200ms
        {
            cnt = 0;
            DetourExitStatus exit = detour_exit_status();
            ReturnEvidence evidence = detour_return_evidence();
            DetourRedBox red = detour_red_box_half();
            DetourCrossSearchStatus cross_search =
                detour_cross_search_status();
            printf("[DETOUR] run: phase=%s mode=%s pref=%s dir=%d dist=%d "
                   "tgt=%.1f raw=%.1f edge=%u/%d/%u lost=%u "
                   "single_conf=%d/%u/%u/%d corr=%d/%u/%u/%d bend=%d guard=%d "
                   "white=%d/%u/%u/%d/%u/%u/%.1f/%d "
                   "band=%u-%u score=%.1f/%.1f wrej=0x%02x "
                   "single_ref=%.1f/%.1f/%.1f "
                   "cross=%d/%d/%u/%d/%u/%u open=%.2f/%d "
                   "xsearch=%d/%d/%d xsd=%d poseok=%d "
                   "corrgeo=%u/%u/%u/%u/%u/%.1f/%.1f/%.1f/%.1f/%.2f/%.2f "
                   "corrfail=0x%03x "
                   "chain=%.1f/%u/%u/%u/%.1f/%u/%u/%.2f/%.2f "
                   "widthrej=%.1f/%.2f/%.1f "
                   "heading=%.1f/%.1f peak=%.1f ht=%.1f "
                   "pass=%.1f/%.1f/%.1f/%u rev=%d wait=%d "
                   "front=%d body=%d "
                   "clear=%d/%.1f pos=%.1f/%.1f corner=%.1f/%.1f long=%.1f/%.1f "
                   "approach=%.1f/%.1f/%.1f/%d/%d "
                   "safe=%u/%u reason=%u/%u rv=%d rb=[%d,%d] ro=%d/%d ob=[%d,%d,%d] "
                   "mix=%.2f/%.2f/%d ctrl=%.1f/%.1f/%.1f/%.1f/%.1f "
                   "wh=%.0f/%d,%.0f/%d "
                   "dev=%.1f entrydev=%.1f "
                   "exit=handoff:%d/corr:%d/intent:%d/red:%d/lat:%d "
                   "rc=%u red=%d\n",
                   detour_phase_name(), detour_steer_mode_name(),
                   detour_edge_preference_name(),
                   detour.dir, detour.encoder_dist,
                   detour.target_col, detour.debug_edge_target_raw,
                   (unsigned)detour.edge_col, detour.edge_valid ? 1 : 0,
                   (unsigned)detour.edge_reject_reason,
                   (unsigned)detour.lost_count,
                   detour.return_single_candidate ? 1 : 0,
                   (unsigned)detour.return_single_confirm_count,
                   (unsigned)detour.return_single_loss_count,
                   detour.return_single_confirmed ? 1 : 0,
                   evidence.corridor_candidate ? 1 : 0,
                   (unsigned)detour.return_corridor_confirm_count,
                   (unsigned)detour.return_corridor_loss_count,
                   evidence.corridor_confirmed ? 1 : 0,
                   detour.return_bend_corridor_candidate ? 1 : 0,
                   evidence.lateral_guard_reached ? 1 : 0,
                   detour.return_white_candidate ? 1 : 0,
                   (unsigned)detour.return_white_confirm_count,
                   (unsigned)detour.return_white_loss_count,
                   detour.return_white_confirmed ? 1 : 0,
                   (unsigned)detour.return_white_col,
                   (unsigned)detour.return_white_row,
                   detour.debug_white_path_width,
                   detour.return_white_control_active ? 1 : 0,
                   (unsigned)detour.debug_white_band_left,
                   (unsigned)detour.debug_white_band_right,
                   detour.debug_white_best_score,
                   detour.debug_white_second_score,
                   (unsigned)detour.debug_white_reject_mask,
                   detour_return_side_target_reference(),
                   detour_cross_search_edge_band(),
                   detour_cross_search_edge_deviation(
                       detour.edge_col, detour.edge_valid),
                   detour.straight_cross_candidate ? 1 : 0,
                   detour.open_region_candidate ? 1 : 0,
                   (unsigned)detour.straight_cross_confirm_count,
                   detour.straight_cross_confirmed ? 1 : 0,
                   (unsigned)detour.straight_cross_confirm_source,
                   (unsigned)detour.post_obstacle_cross_ttl,
                   detour.debug_open_width_ratio,
                   detour.encoder_dist - detour.return_start_dist,
                   cross_search.primary ? 1 : 0,
                   cross_search.secondary ? 1 : 0,
                   cross_search.stopped ? 1 : 0,
                   cross_search.secondary_distance,
                   exit.cross_pose_aligned ? 1 : 0,
                   (unsigned)detour.debug_corridor_rows,
                   (unsigned)detour.debug_corridor_streak,
                   (unsigned)detour.debug_corridor_center_rows,
                   (unsigned)detour.debug_corridor_near_center_rows,
                   (unsigned)detour.debug_corridor_branch_rows,
                   detour.debug_corridor_max_middle_step,
                   detour.debug_corridor_max_width_step,
                   detour.debug_corridor_width,
                   detour.debug_corridor_width_error,
                   detour.debug_corridor_local_slope,
                   detour.debug_corridor_local_fit_rms,
                   (unsigned)detour.debug_corridor_fail_mask,
                   detour.debug_scan_guide_col,
                   (unsigned)detour.debug_scan_valid_rows,
                   (unsigned)detour.debug_scan_max_streak,
                   (unsigned)detour.debug_scan_total_runs,
                   detour.debug_scan_mean_width,
                   (unsigned)detour.debug_scan_masked_runs,
                   (unsigned)detour.debug_scan_max_step,
                   detour.debug_scan_slope,
                   detour.debug_scan_fit_rms,
                   detour.debug_return_width_reject_mean,
                   detour.debug_return_width_reject_ratio,
                   detour.debug_return_width_reject_near_edge,
                   detour.dr_heading, detour_outward_heading(), detour.out_yaw_peak,
                   detour.heading_target,
                   detour.pass_safe_heading, detour.pass_hold_heading,
                   detour.debug_pass_front_margin,
                   (unsigned)detour.pass_track_handoff_ttl,
                   detour_return_reversal_active() ? 1 : 0,
                   detour.return_timeout_logged ? 1 : 0,
                   detour.front_clear ? 1 : 0, detour.body_clear ? 1 : 0,
                   detour.shadow_distance_valid ? 1 : 0, detour.shadow_entry_z_cm,
                   detour.shadow_forward_cm, detour.shadow_lateral_cm,
                   detour.shadow_front_inner_cm, detour.shadow_rear_inner_cm,
                   detour.shadow_front_forward_cm, detour.shadow_rear_forward_cm,
                   detour.shadow_front_leading_cm,
                   detour.shadow_near_remaining_cm,
                   detour.shadow_entry_lateral_margin_cm,
                   detour.approach_lateral_safe ? 1 : 0,
                   detour.approach_deadline_missed ? 1 : 0,
                   (unsigned)detour.shadow_front_safe_frames,
                   (unsigned)detour.shadow_body_safe_frames,
                   (unsigned)detour.shadow_front_reason,
                   (unsigned)detour.shadow_body_reason,
                   red.valid ? 1 : 0, red.left, red.right,
                   detour.red_observation_valid ? 1 : 0,
                   detour.red_observation_lost,
                   detour.red_observation_left, detour.red_observation_right,
                   detour.red_observation_bottom,
                   detour.debug_speed_factor,
                   detour.debug_steer_factor,
                   detour_rolling_cutout_active() ? 1 : 0,
                   differ_dir_outer.actual_out,
                   detour.debug_yaw_rate_desired,
                   gyro_dir_inner.set, gyro_dir_inner.actual,
                   gyro_dir_inner.actual_out,
                   left_speed.set, encoder.left,
                   right_speed.set, encoder.right,
                   exit.track_deviation, exit.entry_deviation,
                   exit.handoff ? 1 : 0,
                   exit.corridor_handoff ? 1 : 0,
                   exit.return_intent ? 1 : 0,
                   exit.red_clear ? 1 : 0,
                   exit.lateral_window ? 1 : 0,
                   (unsigned)detour.recover_count,
                   stop.detect_RGB_red ? 1 : 0);
        }
        // printf("[DETOUR] dist=%d\n", detour.encoder_dist);
    }
#endif
}
