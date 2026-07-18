#include "deal_model.h"

// 色块检查
uint8_t model_coord_flag = 0; // 0:未获取坐标 1:已获取坐标
FindBlockResult Red;
RedTimingStats g_red_timing;
RedRuntimeState g_red_runtime;
std::atomic<bool> g_fast_size_obstacle_control{false};
// 模型识别
volatile uint8_t model_type = 0; // Weapon(left):1;Supplies(right):2;Vehicle:3  volatile: 跨核共享
volatile uint8_t last_model_type = 0;
const char* class_labels[] = {"Supplies", "Vehicle", "Weapon"}; // 需要与train.py提示顺序一致

//=================================================== 色块识别 =================================================

namespace
{
// ==================================================
// 红色四边形来源类型枚举 & 算法参数常量

// 红色四边形来源类型：记录四边形是通过哪种策略提取到的，用于统计和调试。
enum RedQuadSourceKind : uint8_t
{
    RedQuadSourceNone = 0,   // 无效/未设置
    RedQuadSourceEdge,       // 边缘直线拟合提取（quad_from_edge_lines）
    RedQuadSourceApprox,     // 凸包+多边形逼近提取（quad_from_approx_poly）
    RedQuadSourceCorner,     // 极值角点提取（quad_from_extremum_pts）
    RedQuadSourceRawRR,      // 直接从旋转矩形顶点获取（无轮廓点时的兜底）
    RedQuadSourceCount       // 来源种类计数（用于数组大小）
};

// ---- 色块粗提取与局部搜索相关常量 ----
constexpr float kCoarseHullLongScale = 1.27f;   // 粗提取凸包长轴放大系数
constexpr float kCoarseHullShortScale = 1.24f;  // 粗提取凸包短轴放大系数
constexpr int kRedTimingLogInterval = 10;        // 红色色块耗时日志打印间隔（帧）
constexpr int kLocalSearchMinMarginX = 56;       // 局部搜索时 X 方向最小内边距（像素）
constexpr int kLocalSearchMinMarginY = 40;       // 局部搜索时 Y 方向最小内边距（像素）
constexpr int kRedTrackMaskMargin = 5;           // 红色检测赛道边界内缩,减少边线外干扰
constexpr uint8_t kFastRedLogRearmFrames = 10;   // 完全无红约150ms后,为下一目标重新允许打印
constexpr float kModelRoiMinSourceHeight = 11.0f; // 透视源区高度下限,为10像素校验留浮点余量
constexpr int kModelRoiTrackingResetGapMs = 120;  // 较长调用间隔视为新目标,防止几何平滑跨障碍污染

// 各来源策略被选中的次数统计（用于调试和分析策略命中率）
unsigned int g_red_quad_pick_counts[RedQuadSourceCount] = {0};
unsigned int g_red_quad_pick_total = 0;          // 总选中次数
bool g_red_loose_precheck_latched = false;       // 宽松预检触发日志锁存,避免连续刷屏
bool g_red_detection_chain_reset_request = false; // 轻量检测后,下次严格检测前重置严格链路平滑状态
bool g_red_fast_log_latched = false;             // 同一红块检测过程只输出一次趋势结果
uint8_t g_red_fast_log_idle_frames = 0;

struct LooseRedResult
{
    bool found = false;
    cv::Rect rect;
    float area = 0.0f;
    double cx = 0.0;
    double cy = 0.0;
};

enum class FastRedShadowKind : uint8_t
{
    PanelLike,
    ObstacleLike,
    Unknown,
};

struct FastRedShadowTrack
{
    bool active = false;
    uint8_t samples = 0;
    FastRedResult first;
    FastRedResult previous;
    FastRedResult latest;
    float max_center_step = 0.0f;
};

FastRedShadowTrack g_fast_red_shadow_track;

float fast_red_growth_ratio(int current, int first)
{
    return static_cast<float>(current) / static_cast<float>(std::max(first, 1));
}

const char* fast_red_shadow_kind_name(FastRedShadowKind kind)
{
    switch (kind)
    {
        case FastRedShadowKind::PanelLike: return "PANEL_LIKE";
        case FastRedShadowKind::ObstacleLike: return "OBSTACLE_LIKE";
        default: return "UNKNOWN";
    }
}

FastRedShadowKind classify_fast_red_shadow(const FastRedShadowTrack& track)
{
    const FastRedResult& first = track.first;
    const FastRedResult& latest = track.latest;
    float width_growth = fast_red_growth_ratio(latest.width, first.width);
    float height_growth = fast_red_growth_ratio(latest.height, first.height);
    float continuity_limit = std::max(14.0f, 0.45f * std::max(first.width, latest.width));
    bool center_continuous = track.max_center_step <= continuity_limit;

    // 横向窄条且面积增长不由高度单独主导，更像绕行标志底部红条。
    bool panel_shape = latest.aspect >= 1.65f &&
                       latest.fill_ratio >= 0.22f &&
                       latest.height <= std::max(18, static_cast<int>(latest.width * 0.70f));
    bool panel_growth = track.samples < 2 ||
                        height_growth <= std::max(1.85f, width_growth * 1.45f);
    if (center_continuous && panel_shape && panel_growth)
        return FastRedShadowKind::PanelLike;

    // 近似方块，或接近过程中高度增长明显快于宽度，更像红色避障物。
    bool obstacle_shape = latest.aspect <= 1.25f && latest.fill_ratio >= 0.28f;
    bool vertical_growth = track.samples >= 2 &&
                           height_growth >= 1.35f &&
                           height_growth > width_growth * 1.25f &&
                           latest.aspect < 1.65f;
    if (center_continuous && (obstacle_shape || vertical_growth))
        return FastRedShadowKind::ObstacleLike;

    return FastRedShadowKind::Unknown;
}

void finish_fast_red_shadow_track(void)
{
    FastRedShadowTrack& track = g_fast_red_shadow_track;
    if (!track.active)
        return;

    if (!g_red_fast_log_latched)
    {
        const FastRedResult& first = track.first;
        const FastRedResult& latest = track.latest;
        float area_growth = fast_red_growth_ratio(latest.estimated_area, first.estimated_area);
        float width_growth = fast_red_growth_ratio(latest.width, first.width);
        float height_growth = fast_red_growth_ratio(latest.height, first.height);
        float center_move = latest.center_x - first.center_x;
        float continuity_limit = std::max(14.0f, 0.45f * std::max(first.width, latest.width));
        bool center_continuous = track.max_center_step <= continuity_limit;
        FastRedShadowKind kind = classify_fast_red_shadow(track);

        printf("[FAST RED] samples=%u first_area=%d area=%d growth=%.2f "
               "box=(%d,%d,%d,%d) aspect=%.2f fill=%.2f bottom=%d "
               "width_growth=%.2f height_growth=%.2f bottom_move=%d "
               "center_move=%.1f max_center_step=%.1f continuous=%d kind=%s\n",
               static_cast<unsigned int>(track.samples),
               first.estimated_area, latest.estimated_area, area_growth,
               latest.left, latest.top, latest.width, latest.height,
               latest.aspect, latest.fill_ratio, latest.bottom,
               width_growth, height_growth, latest.bottom - first.bottom,
               center_move, track.max_center_step, center_continuous ? 1 : 0,
               fast_red_shadow_kind_name(kind));
        g_red_fast_log_latched = true;
    }

    track = FastRedShadowTrack();
}

void update_fast_red_shadow_track(const FastRedResult& result)
{
    FastRedShadowTrack& track = g_fast_red_shadow_track;
    if (!result.found)
    {
        finish_fast_red_shadow_track();
        return;
    }
    if (g_red_fast_log_latched)
        return;

    if (track.active)
    {
        float center_limit = std::max(24.0f, 0.75f * std::max(track.latest.width, result.width));
        int bottom_limit = std::max(18, 2 * std::max(track.latest.height, result.height));
        bool same_candidate = std::fabs(result.center_x - track.latest.center_x) <= center_limit &&
                              std::abs(result.bottom - track.latest.bottom) <= bottom_limit;
        if (!same_candidate)
            finish_fast_red_shadow_track();
    }

    if (!track.active)
    {
        track.active = true;
        track.samples = 1;
        track.first = result;
        track.previous = result;
        track.latest = result;
        track.max_center_step = 0.0f;
    }
    else
    {
        track.max_center_step = std::max(
            track.max_center_step, std::fabs(result.center_x - track.previous.center_x));
        track.previous = result;
        track.latest = result;
        track.samples++;
    }

    if (track.samples >= 3)
        finish_fast_red_shadow_track();
}

void clear_formal_red_result(void)
{
    Red.found = false;
    Red.angle = 0.0f;
    Red.area = 0.0f;
    Red.rotated_box = cv::RotatedRect();
    Red.bounding_box = cv::Rect();
    Red.quad_valid = false;
    Red.panel_valid = false;
    Red.panel_score = 0.0f;
}

bool get_reliable_track_bounds(int16_t uvc_row, int16_t col_min, int16_t col_max,
                               int16_t& left_bound, int16_t& right_bound)
{
    int16_t gray_r = std::clamp<int16_t>(uvc_row / 2, 0, ROW - 1);
    bool left_valid = boundary.left[gray_r].flag == 1;
    bool right_valid = boundary.right[gray_r].flag == 1;
    if (!left_valid && !right_valid)
        return false;

    // 单边丢线时只放开丢失侧到图像边界；仍可见的一侧继续作为硬边界。
    // 双边都丢失时上面直接拒绝，禁止退化为全图红色搜索。
    left_bound = left_valid
        ? static_cast<int16_t>(boundary.left[gray_r].column * 2 + kRedTrackMaskMargin)
        : 0;
    right_bound = right_valid
        ? static_cast<int16_t>(boundary.right[gray_r].column * 2 - kRedTrackMaskMargin)
        : UVC_WIDTH;
    left_bound = std::max(left_bound, col_min);
    right_bound = std::min(right_bound, col_max);
    return left_bound < right_bound;
}

static inline bool is_red_bgr565_fast(uint16_t pixel)
{
    auto red_like = [](int r5, int g6, int b5) -> bool
    {
        int r = (r5 * 255) / 31;
        int g = (g6 * 255) / 63;
        int b = (b5 * 255) / 31;
        return (r >= 96) &&
               (r > g + 24) &&
               (r > b + 18) &&
               (r * 100 >= g * 135) &&
               (r * 100 >= b * 115);
    };

    int low5 = pixel & 0x1F;
    int mid6 = (pixel >> 5) & 0x3F;
    int high5 = (pixel >> 11) & 0x1F;
    // camera.cpp 固定使用 COLOR_BGR2BGR565：高5位为R，低5位为B。
    // 不再双向兼容，避免将强蓝色像素当成红色。
    return red_like(high5, mid6, low5);
}

bool fast_red_size_waiting(void)
{
    return g_red_runtime.fast_size_track_valid &&
           !g_red_runtime.fast_size_obstacle &&
           !g_red_runtime.fast_size_detour_ready;
}

void update_fast_red_size_state(bool fast_found, const FastRedResult& fast)
{
    RedRuntimeState& state = g_red_runtime;
    if (!fast_found)
    {
        if (state.fast_size_track_valid &&
            ++state.fast_size_missing_frames >= RED_FAST_SIZE_MISSING_FRAMES)
            reset_fast_red_size_state();
        return;
    }

    state.fast_size_missing_frames = 0;
    if (state.fast_size_obstacle || state.fast_size_detour_ready)
    {
        state.fast_size_center = fast.center_x;
        state.fast_size_bottom = fast.bottom;
        state.fast_size_width = fast.width;
        state.fast_size_height = fast.height;
        return;
    }

    bool same_candidate = false;
    if (state.fast_size_track_valid)
    {
        float center_limit = std::max(
            24.0f, 0.75f * std::max(
                static_cast<float>(fast.width),
                static_cast<float>(state.fast_size_width)));
        int bottom_limit = std::max(
            18, 2 * std::max(fast.height, state.fast_size_height));
        same_candidate =
            std::fabs(fast.center_x - state.fast_size_center) <= center_limit &&
            std::abs(fast.bottom - state.fast_size_bottom) <= bottom_limit;
    }

    if (!same_candidate)
    {
        state.fast_size_track_valid = true;
        state.fast_size_samples = 0;
        state.fast_size_large_frames = 0;
    }
    state.fast_size_center = fast.center_x;
    state.fast_size_bottom = fast.bottom;
    state.fast_size_width = fast.width;
    state.fast_size_height = fast.height;

    if (fast.bottom < RED_FAST_SIZE_JUDGE_BOTTOM)
        return;

    if (state.fast_size_samples < RED_FAST_SIZE_CONFIRM_FRAMES)
        state.fast_size_samples++;
    bool large = fast.height >= RED_FAST_SIZE_MIN_HEIGHT &&
                 fast.estimated_area >= RED_FAST_SIZE_MIN_AREA;
    if (large)
        state.fast_size_large_frames++;
    else
        state.fast_size_large_frames = 0;

    if (state.fast_size_large_frames >= RED_FAST_SIZE_CONFIRM_FRAMES)
    {
        state.fast_size_obstacle = true;
        g_fast_size_obstacle_control.store(true, std::memory_order_relaxed);
        printf("[FAST SIZE] OBSTACLE bottom=%d box=%dx%d area=%d aspect=%.2f\n",
               fast.bottom, fast.width, fast.height,
               fast.estimated_area, fast.aspect);
    }
    else if (state.fast_size_samples >= RED_FAST_SIZE_CONFIRM_FRAMES)
    {
        state.fast_size_detour_ready = true;
        printf("[FAST SIZE] DETOUR bottom=%d box=%dx%d area=%d aspect=%.2f\n",
               fast.bottom, fast.width, fast.height,
               fast.estimated_area, fast.aspect);
    }
}

bool detect_red_block_precheck_fast_impl(int16_t min_row, int16_t max_row,
                                         int16_t min_col, int16_t max_col,
                                         FastRedResult& result)
{
    result = FastRedResult();
    auto detect_start = std::chrono::high_resolution_clock::now();
    auto update_detect_time = [&]()
    {
        auto detect_end = std::chrono::high_resolution_clock::now();
        red_detect_time_us =
            std::chrono::duration_cast<std::chrono::microseconds>(detect_end - detect_start).count();
    };

#if ENABLE_RED_FAST_PRECHECK == 1
    if (rgb_image_ptr == nullptr)
    {
        update_detect_time();
        return false;
    }

    int16_t row_min = std::max<int16_t>(0, std::min(min_row, max_row));
    int16_t row_max = std::min<int16_t>(UVC_HEIGHT, std::max(min_row, max_row));
    int16_t col_min = std::max<int16_t>(0, std::min(min_col, max_col));
    int16_t col_max = std::min<int16_t>(UVC_WIDTH, std::max(min_col, max_col));
    if (row_max <= row_min || col_max <= col_min)
    {
        update_detect_time();
        return false;
    }

    int total_red = 0;
    int hit_rows = 0;
    int best_run = 0;
    int bottom_row = 0;
    int top_row = UVC_HEIGHT;
    int left_col = UVC_WIDTH;
    int right_col = -1;
    long long center_sum = 0;

    for (int16_t r = row_min; r < row_max; r += RED_FAST_ROW_STEP)
    {
        int16_t left_bound = 0;
        int16_t right_bound = 0;
        if (!get_reliable_track_bounds(r, col_min, col_max, left_bound, right_bound))
            continue;

        int row_red = 0;
        int row_run = 0;
        int row_best_run = 0;
        int row_left_col = UVC_WIDTH;
        int row_right_col = -1;
        long long row_center_sum = 0;
        const uint16_t* row_ptr = rgb_image_ptr + r * UVC_WIDTH;
        for (int16_t c = left_bound; c < right_bound; c += RED_FAST_COL_STEP)
        {
            if (is_red_bgr565_fast(row_ptr[c]))
            {
                row_red++;
                row_run++;
                row_best_run = std::max(row_best_run, row_run);
                row_left_col = std::min<int>(row_left_col, c);
                row_right_col = std::max<int>(row_right_col, c);
                row_center_sum += c;
            }
            else
            {
                row_run = 0;
            }
        }

        if (row_red >= RED_FAST_MIN_ROW_PIXELS || row_best_run >= RED_FAST_MIN_RUN)
        {
            hit_rows++;
            bottom_row = r;
            total_red += row_red;
            best_run = std::max(best_run, row_best_run);
            top_row = std::min<int>(top_row, r);
            left_col = std::min(left_col, row_left_col);
            right_col = std::max(right_col, row_right_col);
            center_sum += row_center_sum;
        }
    }

    bool found = (total_red >= RED_FAST_MIN_TOTAL_PIXELS) &&
                 (hit_rows >= RED_FAST_MIN_HIT_ROWS) &&
                 (best_run >= RED_FAST_MIN_RUN) &&
                 (bottom_row >= RED_FAST_MIN_BOTTOM_ROW);
    result.found = found;
    result.sampled_pixels = total_red;
    result.estimated_area = total_red * RED_FAST_ROW_STEP * RED_FAST_COL_STEP;
    if (total_red > 0 && right_col >= left_col && bottom_row >= top_row)
    {
        result.top = top_row;
        result.bottom = bottom_row;
        result.left = left_col;
        result.right = std::min(UVC_WIDTH - 1, right_col + RED_FAST_COL_STEP - 1);
        result.width = result.right - result.left + 1;
        result.height = result.bottom - result.top + RED_FAST_ROW_STEP;
        result.aspect = static_cast<float>(result.width) /
                        static_cast<float>(std::max(result.height, 1));
        int box_area = std::max(1, result.width * result.height);
        result.fill_ratio = std::clamp(
            static_cast<float>(result.estimated_area) / static_cast<float>(box_area),
            0.0f, 1.0f);
        result.center_x = static_cast<float>(center_sum) / static_cast<float>(total_red);
    }
    update_detect_time();
    return found;
#else
    (void)min_row;
    (void)max_row;
    (void)min_col;
    (void)max_col;
    result.found = true;
    update_detect_time();
    return true;
#endif
}

[[maybe_unused]] bool detect_red_block_loose_precheck(int16_t min_row, int16_t max_row,
                                                      int16_t min_col, int16_t max_col,
                                                      LooseRedResult& result)
{
    result = LooseRedResult();
#if ENABLE_RED_LOOSE_PRECHECK == 1
    if (rgb_image_ptr == nullptr) return false;

    int16_t row_min = std::min(min_row, max_row);
    int16_t row_max = std::max(min_row, max_row);
    int16_t col_min = std::min(min_col, max_col);
    int16_t col_max = std::max(min_col, max_col);
    row_min = std::max(static_cast<int16_t>(0),
                       static_cast<int16_t>(row_min - RED_LOOSE_ROW_EXPAND_UP));
    row_max = std::min(static_cast<int16_t>(UVC_HEIGHT), row_max);
    col_min = std::max(static_cast<int16_t>(0),
                       static_cast<int16_t>(col_min - RED_LOOSE_COL_EXPAND));
    col_max = std::min(static_cast<int16_t>(UVC_WIDTH),
                       static_cast<int16_t>(col_max + RED_LOOSE_COL_EXPAND));
    if (row_max <= row_min || col_max <= col_min) return false;

    int16_t roi_w = col_max - col_min;
    int16_t roi_h = row_max - row_min;
    static cv::Mat roi_rgb565;
    roi_rgb565.create(roi_h, roi_w, CV_8UC2);
    for (int16_t r = 0; r < roi_h; r++)
    {
        memcpy(roi_rgb565.ptr(r), rgb_image_ptr + (row_min + r) * UVC_WIDTH + col_min, roi_w * 2);
    }

    static cv::Mat roi_bgr, hsv;
    cv::cvtColor(roi_rgb565, roi_bgr, cv::COLOR_BGR5652BGR);
    cv::cvtColor(roi_bgr, hsv, cv::COLOR_BGR2HSV);

    static cv::Mat mask1, mask2, red_mask;
    mask1.create(roi_h, roi_w, CV_8UC1);
    mask2.create(roi_h, roi_w, CV_8UC1);
    red_mask.create(roi_h, roi_w, CV_8UC1);
    mask1.setTo(cv::Scalar(0));
    mask2.setTo(cv::Scalar(0));
    red_mask.setTo(cv::Scalar(0));

    for (int16_t r = row_min; r < row_max; r++)
    {
        int16_t local_r = r - row_min;
        int16_t left_bound = 0;
        int16_t right_bound = 0;
        if (!get_reliable_track_bounds(r, col_min, col_max, left_bound, right_bound))
            continue;

        int16_t local_left = left_bound - col_min;
        int16_t local_right = right_bound - col_min;
        cv::Mat hsv_span = hsv.row(local_r).colRange(local_left, local_right);
        cv::Mat mask1_span = mask1.row(local_r).colRange(local_left, local_right);
        cv::Mat mask2_span = mask2.row(local_r).colRange(local_left, local_right);
        cv::Mat red_span = red_mask.row(local_r).colRange(local_left, local_right);
        cv::inRange(hsv_span, cv::Scalar(0, 100, 100), cv::Scalar(10, 255, 255), mask1_span);
        cv::inRange(hsv_span, cv::Scalar(160, 100, 100), cv::Scalar(179, 255, 255), mask2_span);
        cv::bitwise_or(mask1_span, mask2_span, red_span);
    }
    if (cv::countNonZero(red_mask) == 0) return false;

    static std::vector<std::vector<cv::Point>> contours;
    contours.clear();
    cv::findContours(red_mask, contours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);

    float best_score = -1e9f;
    for (size_t i = 0; i < contours.size(); ++i)
    {
        float area = static_cast<float>(cv::contourArea(contours[i]));
        if (area < RED_LOOSE_MIN_AREA || area > RED_LOOSE_MAX_AREA) continue;
        cv::Rect rect = cv::boundingRect(contours[i]);
        int global_bottom = row_min + rect.y + rect.height;
        if (rect.width < RED_LOOSE_MIN_WIDTH || rect.height < RED_LOOSE_MIN_HEIGHT) continue;
        if (global_bottom < RED_LOOSE_MIN_BOTTOM_ROW) continue;
        if (static_cast<float>(rect.width) < static_cast<float>(rect.height) * RED_LOOSE_MIN_ASPECT) continue;
        if (rect.height > rect.width * 2) continue;
        cv::Moments m = cv::moments(contours[i]);
        if (m.m00 == 0.0) continue;

        double cx = m.m10 / m.m00 + col_min;
        double cy = m.m01 / m.m00 + row_min;
        bool box_center =
            ((cx - col_min) >= (col_max - col_min) * RED_LOOSE_CENTER_TOLERANCE) &&
            ((cx - col_min) <= (col_max - col_min) * (1.0f - RED_LOOSE_CENTER_TOLERANCE));
        if (!box_center) continue;

        float bottom_y = static_cast<float>(global_bottom);
        float center_offset = std::fabs(static_cast<float>(cx) - (col_min + col_max) * 0.5f);
        float score = area + bottom_y * 2.5f + rect.width * 0.7f - center_offset * 0.6f;
        if (score > best_score)
        {
            best_score = score;
            result.found = true;
            result.rect = cv::Rect(rect.x + col_min, rect.y + row_min, rect.width, rect.height);
            result.area = area;
            result.cx = cx;
            result.cy = cy;
        }
    }
    return result.found;
#else
    (void)min_row;
    (void)max_row;
    (void)min_col;
    (void)max_col;
    return false;
#endif
}

std::string build_default_model_roi_path(const char* prefix, int frame_count)
{
    std::time_t now = std::time(nullptr);
    std::tm time_info = {};
#if defined(_WIN32)
    localtime_s(&time_info, &now);
#else
    localtime_r(&now, &time_info);
#endif

    char path_buffer[160] = {0};
    std::snprintf(path_buffer,
                  sizeof(path_buffer),
                  "/home/root/%s_%04d%02d%02d_%02d%02d%02d_f%05d.jpg",
                  prefix,
                  time_info.tm_year + 1900,
                  time_info.tm_mon + 1,
                  time_info.tm_mday,
                  time_info.tm_hour,
                  time_info.tm_min,
                  time_info.tm_sec,
                  std::max(0, frame_count));
    return std::string(path_buffer);
}

#if ENABLE_MODEL_OUTPUT_JPG == 1 && ENABLE_MODEL_PACK_JPG == 1
std::string build_default_model_pack_base_path(int frame_count)
{
    std::time_t now = std::time(nullptr);
    std::tm time_info = {};
#if defined(_WIN32)
    localtime_s(&time_info, &now);
#else
    localtime_r(&now, &time_info);
#endif

    char path_buffer[160] = {0};
    std::snprintf(path_buffer,
                  sizeof(path_buffer),
                  "/home/root/model_pack_%04d%02d%02d_%02d%02d%02d_f%05d",
                  time_info.tm_year + 1900,
                  time_info.tm_mon + 1,
                  time_info.tm_mday,
                  time_info.tm_hour,
                  time_info.tm_min,
                  time_info.tm_sec,
                  std::max(0, frame_count));
    return std::string(path_buffer);
}
#endif

bool save_model_jpg(const cv::Mat& image, const std::string& save_path, int quality, const char* log_tag)
{
    if (image.empty())
    {
        printf("[%s] 保存失败: 当前图像为空\n", log_tag);
        return false;
    }

    const int clamped_quality = std::max(0, std::min(100, quality));
    std::vector<int> encode_params = {cv::IMWRITE_JPEG_QUALITY, clamped_quality};

    try
    {
        if (!cv::imwrite(save_path, image, encode_params))
        {
            printf("[%s] 保存失败: %s\n", log_tag, save_path.c_str());
            return false;
        }
    }
    catch (const cv::Exception& e)
    {
        printf("[%s] 保存异常: %s | %s\n", log_tag, save_path.c_str(), e.what());
        return false;
    }

    printf("[%s] 已保存: %s\n", log_tag, save_path.c_str());
    return true;
}

void finalize_model_symbol_roi(const cv::Mat& symbol_roi, cv::Mat& roi_img, cv::Mat* warped_symbol_roi)
{
    if (warped_symbol_roi != nullptr)
    {
        *warped_symbol_roi = symbol_roi.clone();
    }

    cv::resize(symbol_roi,
               roi_img,
               cv::Size(MODEL_INOUT_SIZE, MODEL_INOUT_SIZE),
               0, 0,
               MODEL_ROI_RESIZE_INTERP);
}

/**
 * @brief 混合策略确定符号区域底部：几何投影为主，BGR像素轻量校验兜底
 * @param warped_bgr       warp后的BGR图像
 * @param perspective_mat  透视变换矩阵
 * @param red_top_left     红条上边左端点（原图坐标）
 * @param red_top_right    红条上边右端点（原图坐标）
 * @param crop_x, crop_y   裁剪偏移
 * @param roi_height       warp后图像高度
 * @param far_ratio        远处因子，用于自适应回退比例
 * @return int 符号区域底部行号（≥6）
 * @note  几何投影零计算成本确定候选位置，仅在该位置±3行做BGR分量轻量校验，
 *        避免HSV转换全图扫描，也避免符号图案中红色元素的误判。
 */
int find_symbol_bottom_hybrid(const cv::Mat& warped_bgr,
                               const cv::Mat& perspective_mat,
                               const cv::Point2f& red_top_left,
                               const cv::Point2f& red_top_right,
                               int crop_x, int crop_y,
                               int roi_height,
                               float far_ratio)
{
    // ---- 回退值：基于固定比例，作为所有路径的保守下限 ----
    float fallback_ratio = std::clamp(0.040f + 0.025f * far_ratio, 0.035f, 0.085f);
    int fallback = roi_height - static_cast<int>(std::lround(roi_height * fallback_ratio));
    fallback = std::max(6, fallback);

    if (warped_bgr.empty() || roi_height <= 0)
        return fallback;

    // ---- 阶段1: 几何投影，找到红条上边在warp空间的位置 ----
    int geo_bottom = fallback; // 默认等于回退值
    if (!perspective_mat.empty())
    {
        std::vector<cv::Point2f> src = {
            cv::Point2f(red_top_left.x  - crop_x, red_top_left.y  - crop_y),
            cv::Point2f(red_top_right.x - crop_x, red_top_right.y - crop_y)
        };
        std::vector<cv::Point2f> dst;
        cv::perspectiveTransform(src, dst, perspective_mat);
        if (dst.size() == 2)
        {
            float red_top_y = std::min(dst[0].y, dst[1].y);
            if (std::isfinite(red_top_y) && red_top_y > 0)
            {
                int safe_margin = std::max(1, static_cast<int>(std::lround(roi_height * 0.025f)));
                int geom = static_cast<int>(std::floor(red_top_y)) - safe_margin;
                if (geom >= 6 && geom < roi_height)
                    geo_bottom = std::max(6, std::min(fallback, geom));
            }
        }
    }

    // ---- 阶段2: 轻量BGR校验 —— 只扫描候选行附近±3行，不做HSV转换 ----
    if (geo_bottom > 0 && geo_bottom < warped_bgr.rows)
    {
        int scan_start = std::max(0, geo_bottom - 3);
        int scan_end   = std::min(warped_bgr.rows - 1, geo_bottom + 3);
        int red_pixels = 0, total = 0;

        for (int y = scan_start; y <= scan_end; ++y)
        {
            const uchar* row = warped_bgr.ptr<uchar>(y);
            for (int x = 0; x < warped_bgr.cols; ++x)
            {
                uchar B = row[x * 3];
                uchar G = row[x * 3 + 1];
                uchar R = row[x * 3 + 2];
                // 简易红色判定: R主导，且R明显大于G和B
                if (R > 120 && R > G + 30 && R > B + 30)
                    red_pixels++;
                total++;
            }
        }

        float red_ratio = (total > 0)
            ? static_cast<float>(red_pixels) / static_cast<float>(total) : 0.0f;

        // 候选行附近红色占比超过8% → 几何投影可信，确认使用
        if (red_ratio > 0.08f)
            return geo_bottom;
    }

    // ---- 阶段3: 校验失败 → 更保守的兜底比例 ----
    float conservative_ratio = std::clamp(0.060f + 0.030f * far_ratio, 0.050f, 0.110f);
    int conservative = roi_height - static_cast<int>(std::lround(roi_height * conservative_ratio));
    return std::max(6, conservative);
}

// ==================================================
// 基础工具：旋转矩形 & 四边形顶点处理

/**
 * @brief 将旋转矩形的四个顶点整理为统一顺序：左上、右上、右下、左下
 * @param rr     输入的旋转矩形
 * @param ordered 输出，按 TL(0)/TR(1)/BR(2)/BL(3) 顺序排列的四个顶点
 * @note  先通过边长找出两条长边，再根据长边中点 Y 坐标区分上下边，
 *         最后在每条边上按 X 坐标区分左右顶点，供后续透视变换 ROI 直接使用。
 */
void order_rotated_rect_quad(const cv::RotatedRect& rr, cv::Point2f ordered[4])
{
    cv::Point2f rr_pts[4];
    rr.points(rr_pts);

    // 计算四条边的长度和中点
    float edge_len[4];
    cv::Point2f edge_mid[4];
    for (int i = 0; i < 4; i++)
    {
        int j = (i + 1) % 4;
        edge_len[i] = cv::norm(rr_pts[j] - rr_pts[i]);
        edge_mid[i] = (rr_pts[i] + rr_pts[j]) * 0.5f;
    }

    // 找出两条长边（矩形的对边，索引间隔为 2）
    int long_a = 0;
    for (int i = 1; i < 4; i++)
        if (edge_len[i] > edge_len[long_a]) long_a = i;
    int long_b = (long_a + 2) % 4;

    // 根据长边中点 Y 坐标区分上边和下边（Y 小的为上边）
    int top_edge = (edge_mid[long_a].y <= edge_mid[long_b].y) ? long_a : long_b;
    int bot_edge = (top_edge == long_a) ? long_b : long_a;

    // 上边两个端点按 X 坐标排序：左→ordered[0]，右→ordered[1]
    int ti0 = top_edge, ti1 = (top_edge + 1) % 4;
    ordered[0] = (rr_pts[ti0].x <= rr_pts[ti1].x) ? rr_pts[ti0] : rr_pts[ti1];
    ordered[1] = (rr_pts[ti0].x <= rr_pts[ti1].x) ? rr_pts[ti1] : rr_pts[ti0];

    // 下边两个端点按 X 坐标排序：左→ordered[3]，右→ordered[2]
    // 注意: 下边从左到右为 BL(3) → BR(2)
    int bi0 = bot_edge, bi1 = (bot_edge + 1) % 4;
    ordered[3] = (rr_pts[bi0].x <= rr_pts[bi1].x) ? rr_pts[bi0] : rr_pts[bi1];
    ordered[2] = (rr_pts[bi0].x <= rr_pts[bi1].x) ? rr_pts[bi1] : rr_pts[bi0];
}

/**
 * @brief 将任意四个无序点按参考旋转矩形的顶点顺序进行排列
 * @param pts_in 输入的四个无序点
 * @param ref_rr 参考旋转矩形，提供目标顶点顺序模板
 * @param ordered 输出，按 TL/TR/BR/BL 排列后的四个点
 * @return true 排列成功且结果有效，false 输入非法或结果退化
 * @note  通过全排列（4! = 24 种）搜索与参考矩形顶点距离平方和最小的匹配，
 *         然后进行边长、面积、方向一致性三重校验，过滤退化四边形。
 */
bool order_general_quad_points(const std::vector<cv::Point2f>& pts_in,
                               const cv::RotatedRect& ref_rr,
                               cv::Point2f ordered[4])
{
    if (pts_in.size() != 4) return false;

    // 获取参考矩形的有序顶点
    cv::Point2f ref_quad[4];
    order_rotated_rect_quad(ref_rr, ref_quad);

    // 全排列搜索：找到与参考顶点距离平方和最小的排列方式
    std::array<int, 4> perm = {0, 1, 2, 3};
    std::array<int, 4> best_perm = perm;
    float best_cost = FLT_MAX;
    do
    {
        float cost = 0.0f;
        for (int i = 0; i < 4; ++i)
        {
            cv::Point2f d = pts_in[perm[i]] - ref_quad[i];
            cost += d.dot(d);  // 使用点积计算平方距离，避免 sqrt
        }
        if (cost < best_cost)
        {
            best_cost = cost;
            best_perm = perm;
        }
    } while (std::next_permutation(perm.begin(), perm.end()));

    // 按最佳排列输出
    for (int i = 0; i < 4; ++i) ordered[i] = pts_in[best_perm[i]];

    // ---- 合法性校验 ----
    // 1. 任意相邻顶点距离不能过近（防止点重合导致退化）
    if (cv::norm(ordered[0] - ordered[1]) < 1.0f ||
        cv::norm(ordered[1] - ordered[2]) < 1.0f ||
        cv::norm(ordered[2] - ordered[3]) < 1.0f ||
        cv::norm(ordered[3] - ordered[0]) < 1.0f)
    {
        return false;
    }

    // 2. 四边形面积不能过小（面积 < 4px² 视为退化线或点）
    std::vector<cv::Point2f> ordered_pts(ordered, ordered + 4);
    if (std::fabs(static_cast<float>(cv::contourArea(ordered_pts))) < 4.0f) return false;

    // 3. 方向一致性校验：当前四边形的"上下方向"应与参考矩形一致（点积 > 0）
    cv::Point2f upper_mid = (ordered[0] + ordered[1]) * 0.5f;       // 上边中点
    cv::Point2f lower_mid = (ordered[3] + ordered[2]) * 0.5f;       // 下边中点
    cv::Point2f ref_upper_mid = (ref_quad[0] + ref_quad[1]) * 0.5f; // 参考上边中点
    cv::Point2f ref_lower_mid = (ref_quad[3] + ref_quad[2]) * 0.5f; // 参考下边中点
    cv::Point2f curr_up = upper_mid - lower_mid;   // 当前四边形从上到下的方向向量
    cv::Point2f ref_up = ref_upper_mid - ref_lower_mid; // 参考矩形从上到下的方向向量
    if (cv::norm(curr_up) < 1.0f || cv::norm(ref_up) < 1.0f) return false;
    return curr_up.dot(ref_up) > 0.0f;  // 方向一致则点积为正
}

/**
 * @brief 沿旋转矩形的长轴和短轴方向分别进行缩放膨胀
 * @param rr          原始旋转矩形
 * @param long_scale  长轴方向缩放系数（>1 膨胀，<1 收缩）
 * @param short_scale 短轴方向缩放系数
 * @return 缩放后的旋转矩形
 * @note  长轴对应 width 和 height 中较大的边，短轴对应较小的边。
 *         若宽高中有非法值（≤0）则直接返回原矩形不做处理。
 */
cv::RotatedRect inflate_rotated_rect_axes(const cv::RotatedRect& rr, float long_scale, float short_scale)
{
    cv::RotatedRect out = rr;
    if (out.size.width <= 0.0f || out.size.height <= 0.0f) return out;

    if (out.size.width >= out.size.height)
    {
        // width 为长轴
        out.size.width *= long_scale;
        out.size.height *= short_scale;
    }
    else
    {
        // height 为长轴
        out.size.width *= short_scale;
        out.size.height *= long_scale;
    }
    return out;
}


// ==================================================
// 四边形工具函数：统一处理四点数组的偏移/拷贝/清零/插值
// 均为 inline 函数，编译后内联展开，零调用开销

// 将四边形整体平移 (dx, dy)
inline void offset_quad(cv::Point2f quad[4], float dx, float dy)
{
    for (int i = 0; i < 4; i++) { quad[i].x += dx; quad[i].y += dy; }
}

// 深拷贝四边形顶点数组
inline void copy_quad(cv::Point2f dst[4], const cv::Point2f src[4])
{
    for (int i = 0; i < 4; i++) dst[i] = src[i];
}

// 清零四边形顶点（全部设为 (0,0)）
inline void zero_quad(cv::Point2f quad[4])
{
    for (int i = 0; i < 4; i++) quad[i] = cv::Point2f();
}

// 旋转矩形中心平移（原地修改）
inline void offset_rotated_rect(cv::RotatedRect& rr, float dx, float dy)
{
    rr.center.x += dx;
    rr.center.y += dy;
}

// 旋转矩形中心平移（返回副本，不修改原值）
inline cv::RotatedRect offset_rotated_rect_copy(cv::RotatedRect rr, float dx, float dy)
{
    rr.center.x += dx;
    rr.center.y += dy;
    return rr;
}

// 四边形线性插值：dst = a * (1-t) + b * t
inline void lerp_quad(cv::Point2f dst[4], const cv::Point2f a[4], const cv::Point2f b[4], float t)
{
    for (int i = 0; i < 4; i++) dst[i] = a[i] * (1.0f - t) + b[i] * t;
}

// 计算两个四边形对应顶点的平均移动距离（用于判断四边形是否稳定收敛）
inline float quad_avg_move(const cv::Point2f a[4], const cv::Point2f b[4])
{
    float sum = 0.0f;
    for (int i = 0; i < 4; i++) sum += cv::norm(a[i] - b[i]);
    return sum * 0.25f;
}


// ==================================================
// 调试图像采集器：生产模式下所有方法内联为空操作，零开销
// 仅在调试构建中保存各阶段中间图像，供 menu 逐阶段回放分析

struct RedDebugCapture
{
    bool active;  // 调试模式开关
    explicit RedDebugCapture(bool enabled) : active(enabled) {}

    /**
     * @brief Stage 0,6-11: roi_bgr 多阶段副本快照
     * @note  将同一帧原图写入 0 号和 6~11 号 stage，ROI 也一并记录，
     *         后续各阶段处理结果会分别覆盖对应 stage。
     */
    void snap_roi_bgr_all_stages(const cv::Mat& img, int col_min, int row_min, int roi_w, int roi_h) const
    {
        if (!active) return;
        cv::Rect r(col_min, row_min, roi_w, roi_h);
        img.copyTo(red_debug_stage_images[0]);  red_debug_stage_rois[0] = r;
        for (int i = 6; i <= 11; ++i) { img.copyTo(red_debug_stage_images[i]); red_debug_stage_rois[i] = r; }
    }

    /**
     * @brief 初始化 boundary_mask：仅调试时需要，避免生产模式下无谓的 create/setTo
     */
    void init_boundary(cv::Mat& bm, int rows, int cols) const
    {
        if (!active) return;
        bm.create(rows, cols, CV_8UC1);
        bm.setTo(cv::Scalar(0));
    }

    // 在 boundary_mask 上标记一行中的有效区间（白色=255）
    void mark_boundary_row(cv::Mat& bm, int local_r, int local_left, int local_right) const
    {
        if (!active) return;
        bm.row(local_r).colRange(local_left, local_right).setTo(cv::Scalar(255));
    }

    // 通用 stage 图像 + ROI 保存
    void save_stage(int id, const cv::Mat& img, const cv::Rect& roi) const
    {
        if (!active) return;
        img.copyTo(red_debug_stage_images[id]);
        red_debug_stage_rois[id] = roi;
    }
};



// 四边形拟合算法（三种策略，按优先级从高到低排列）
/**
 * @brief 策略1 - 极值角点法：从点集中按参考旋转框的上下/左右方向挑出 4 个极值角点
 * @param pts_in  输入轮廓点集（至少 4 个点）
 * @param ref_rr  参考旋转矩形，提供中心点和方向基准
 * @param ordered 输出，按 TL/TR/BR/BL 排列的四个角点
 * @return true 成功提取到有效的四个角点，false 提取失败（退回旋转矩形顶点兜底）
 * @note  将每个点投影到参考矩形的 up_axis（上下）和 side_axis（左右），
 *         分别取 u-s（左上）、u+s（右上）、-u+s（右下）、-u-s（左下）得分最大的点。
 *         该方案速度快但依赖于轮廓点分布均匀，适合轮廓较完整的场景。
 */
static bool quad_from_extremum_pts(const std::vector<cv::Point2f>& pts_in,
                                    const cv::RotatedRect& ref_rr,
                                    cv::Point2f ordered[4])
{
    if (pts_in.size() < 4) return false;

    // 计算参考矩形的有序顶点及上下/左右方向轴
    cv::Point2f ref_quad[4];
    order_rotated_rect_quad(ref_rr, ref_quad);
    cv::Point2f upper_mid = (ref_quad[0] + ref_quad[1]) * 0.5f;
    cv::Point2f lower_mid = (ref_quad[3] + ref_quad[2]) * 0.5f;
    cv::Point2f up_axis = upper_mid - lower_mid;
    float up_norm = cv::norm(up_axis);
    if (up_norm < 1.0f) return false;
    up_axis /= up_norm;  // 归一化上下方向向量

    cv::Point2f side_axis = ref_quad[1] - ref_quad[0];
    float side_norm = cv::norm(side_axis);
    if (side_norm < 1.0f) return false;
    side_axis /= side_norm;  // 归一化左右方向向量

    // 遍历所有轮廓点，在每个象限方向取投影得分最大的点
    float best_tl = -FLT_MAX, best_tr = -FLT_MAX, best_br = -FLT_MAX, best_bl = -FLT_MAX;
    cv::Point2f tl, tr, br, bl;
    for (const auto& p : pts_in)
    {
        cv::Point2f rel = p - ref_rr.center;
        float u = rel.dot(up_axis);    // 上下方向投影分量
        float s = rel.dot(side_axis);  // 左右方向投影分量
        // 四个象限的得分函数：左上(u-s)、右上(u+s)、右下(-u+s)、左下(-u-s)
        float score_tl = u - s, score_tr = u + s, score_br = -u + s, score_bl = -u - s;
        if (score_tl > best_tl) { best_tl = score_tl; tl = p; }
        if (score_tr > best_tr) { best_tr = score_tr; tr = p; }
        if (score_br > best_br) { best_br = score_br; br = p; }
        if (score_bl > best_bl) { best_bl = score_bl; bl = p; }
    }

    // 校验：任意两个极值点不能重合
    if (cv::norm(tl - tr) < 1.0f || cv::norm(tr - br) < 1.0f ||
        cv::norm(br - bl) < 1.0f || cv::norm(bl - tl) < 1.0f)
    {
        order_rotated_rect_quad(ref_rr, ordered);  // 退回旋转矩形自带角点
        return false;
    }
    ordered[0] = tl; ordered[1] = tr; ordered[2] = br; ordered[3] = bl;
    return true;
}

/**
 * @brief 策略2 - 多边形逼近法：凸包 + approxPolyDP 多级 ε 逼近到 4 边形
 * @param contour_pts 输入轮廓点集
 * @param ref_rr      参考旋转矩形
 * @param ordered     输出四个角点
 * @return true 成功逼近到四边形，false 失败
 * @note  先对轮廓点求凸包，然后用多级 ε 参数（0.015~0.075，共 6 档）
 *         依次做 approxPolyDP，首次得到 4 边形时立即用极值角点法精修。
 *         若所有 ε 档位都未得到 4 边形，回退到凸包做极值角点提取。
 */
static bool quad_from_approx_poly(const std::vector<cv::Point2f>& contour_pts,
                                   const cv::RotatedRect& ref_rr,
                                   cv::Point2f ordered[4])
{
    if (contour_pts.size() < 4) return false;

    // 计算凸包（returnPoints=true 返回点坐标）
    std::vector<cv::Point2f> hull_pts;
    cv::convexHull(contour_pts, hull_pts, true, true);
    if (hull_pts.size() < 4) return false;

    // 多级 ε 逼近：从小到大尝试，优先使用较小的 ε（更贴合原始形状）
    double peri = cv::arcLength(hull_pts, true);
    std::vector<cv::Point2f> approx_pts;
    const double eps_list[] = {0.015, 0.022, 0.030, 0.040, 0.055, 0.075};
    for (double eps_ratio : eps_list)
    {
        cv::approxPolyDP(hull_pts, approx_pts, peri * eps_ratio, true);
        if (approx_pts.size() == 4)
            return quad_from_extremum_pts(approx_pts, ref_rr, ordered);
    }
    // 所有 ε 均未得到 4 边形，回退到凸包做极值提取
    return quad_from_extremum_pts(hull_pts, ref_rr, ordered);
}

/**
 * @brief 计算两条参数化直线的交点
 * @param line_a  直线 A，格式为 (vx, vy, x0, y0)，(vx,vy) 为方向向量，(x0,y0) 为直线上一点
 * @param line_b  直线 B，格式同上
 * @param cross_pt 输出交点坐标
 * @return true 交点有效（非平行且坐标有限），false 平行或交点无效
 * @note  两条直线参数方程联立求解，det < 1e-4 视为平行。
 */
static bool intersect_lines(const cv::Vec4f& line_a, const cv::Vec4f& line_b, cv::Point2f& cross_pt)
{
    cv::Point2f pa(line_a[2], line_a[3]);  // 直线 A 上一点
    cv::Point2f pb(line_b[2], line_b[3]);  // 直线 B 上一点
    cv::Point2f va(line_a[0], line_a[1]);  // 直线 A 方向向量
    cv::Point2f vb(line_b[0], line_b[1]);  // 直线 B 方向向量
    float det = va.x * vb.y - va.y * vb.x;
    if (std::fabs(det) < 1e-4f) return false;  // 平行或近似平行
    cv::Point2f delta = pb - pa;
    float t = (delta.x * vb.y - delta.y * vb.x) / det;
    cross_pt = pa + va * t;
    return std::isfinite(cross_pt.x) && std::isfinite(cross_pt.y);
}

/**
 * @brief 策略3 - 边缘直线拟合法：将轮廓点按 4 条参考边分桶，每条边做直线拟合，4 线交点即为角点
 * @param contour_pts 输入轮廓点集（至少 12 个点）
 * @param ref_quad    参考四边形的有序顶点（TL/TR/BR/BL）
 * @param ordered     输出四个角点
 * @return true 拟合成功且四边形面积 ≥ 8px²，false 失败
 * @note  该方案不会像分位数厚度拟合那样天然向内收缩，更适合弯道斜视场景。
 *         算法流程：
 *         1. 将轮廓点分配到最近的参考边（按垂直距离 + 沿边方向范围约束）
 *         2. 短边点数不足时放宽门限重分配
 *         3. 每条边做两次带内点过滤的 fitLine 迭代
 *         4. 相邻拟合直线求交得到四个角点
 */
static bool quad_from_edge_lines(const std::vector<cv::Point2f>& contour_pts,
                                  const cv::Point2f ref_quad[4],
                                  cv::Point2f ordered[4])
{
    if (contour_pts.size() < 12) return false;

    // 边桶结构：存储参考边的起止点、方向、长度及分配到该边的轮廓点
    struct EdgeBucket {
        cv::Point2f a, b;      // 起止点
        cv::Point2f dir;       // 单位方向向量
        float len = 0.0f;      // 边长
        std::vector<cv::Point2f> pts;  // 分配到该边的轮廓点
        cv::Vec4f line = cv::Vec4f(0, 0, 0, 0);  // 拟合直线
        bool fitted = false;   // 直线是否拟合成功
    };

    EdgeBucket edges[4];
    float short_edge = FLT_MAX;
    for (int i = 0; i < 4; ++i)
    {
        edges[i].a = ref_quad[i];
        edges[i].b = ref_quad[(i + 1) % 4];
        cv::Point2f edge_vec = edges[i].b - edges[i].a;
        edges[i].len = cv::norm(edge_vec);
        if (edges[i].len < 1.0f) return false;
        edges[i].dir = edge_vec * (1.0f / edges[i].len);  // 归一化方向
        short_edge = std::min(short_edge, edges[i].len);
    }

    /**
     * @brief 将每个轮廓点分配到最近的参考边
     * @param endpoint_pad 沿边方向端点外延容忍距离
     * @param assign_margin 垂直距离分配上限
     * @note  对每个轮廓点，计算到每条边的垂直距离，选择垂直距离最小且满足
     *         沿边方向范围约束和垂直距离阈值的边进行分配。
     */
    auto assign_points_to_edges = [&](float endpoint_pad, float assign_margin)
    {
        for (const auto& p : contour_pts)
        {
            int best_edge = -1;
            float best_dist = FLT_MAX;
            for (int i = 0; i < 4; ++i)
            {
                cv::Point2f rel = p - edges[i].a;
                float along = rel.dot(edges[i].dir);
                // 沿边方向范围检查（允许端点外延 pad）
                if (along < -endpoint_pad || along > edges[i].len + endpoint_pad) continue;
                // 垂直距离（叉积）
                float dist = std::fabs(rel.x * edges[i].dir.y - rel.y * edges[i].dir.x);
                if (dist < best_dist) { best_dist = dist; best_edge = i; }
            }
            if (best_edge >= 0 && best_dist <= assign_margin)
                edges[best_edge].pts.push_back(p);
        }
    };

    // 第一轮分配：使用较紧的门限
    assign_points_to_edges(std::max(2.0f, short_edge * 0.22f), std::max(2.5f, short_edge * 0.80f));

    // 短边在低分辨率下点数可能偏少，第二轮放宽门限补点
    bool need_relaxed = false;
    for (int i = 0; i < 4; ++i)
        if (edges[i].pts.size() < 4) { need_relaxed = true; break; }
    if (need_relaxed)
    {
        for (int i = 0; i < 4; ++i) edges[i].pts.clear();
        assign_points_to_edges(std::max(3.5f, short_edge * 0.42f), std::max(3.8f, short_edge * 1.10f));
    }

    // 对每条边做带内点过滤的直线拟合（最多 2 次迭代）
    float inlier_thresh = std::clamp(short_edge * 0.18f, 1.5f, 3.5f);
    for (int i = 0; i < 4; ++i)
    {
        if (edges[i].pts.size() < 4) return false;
        std::vector<cv::Point2f> inliers = edges[i].pts;
        for (int pass = 0; pass < 2; ++pass)
        {
            if (inliers.size() < 4) break;
            cv::fitLine(inliers, edges[i].line, cv::DIST_L2, 0, 0.01, 0.01);
            // 过滤偏离拟合直线超过阈值的点
            std::vector<cv::Point2f> refined;
            refined.reserve(inliers.size());
            for (const auto& p : inliers)
            {
                cv::Point2f rel = p - cv::Point2f(edges[i].line[2], edges[i].line[3]);
                if (std::fabs(rel.x * edges[i].line[1] - rel.y * edges[i].line[0]) <= inlier_thresh)
                    refined.push_back(p);
            }
            if (refined.size() < 4 || refined.size() == inliers.size()) break;  // 收敛则停止
            inliers.swap(refined);
        }
        if (inliers.size() < 4) return false;
        cv::fitLine(inliers, edges[i].line, cv::DIST_L2, 0, 0.01, 0.01);
        edges[i].fitted = true;
    }

    // 4 条拟合直线求交得到最终角点
    for (int i = 0; i < 4; ++i)
        if (!edges[i].fitted || !edges[(i + 3) % 4].fitted) return false;

    // 相邻边求交：边[i-1] × 边[i] → 角点[i]
    cv::Point2f raw_quad[4];
    if (!intersect_lines(edges[3].line, edges[0].line, raw_quad[0])) return false;  // 左上
    if (!intersect_lines(edges[0].line, edges[1].line, raw_quad[1])) return false;  // 右上
    if (!intersect_lines(edges[1].line, edges[2].line, raw_quad[2])) return false;  // 右下
    if (!intersect_lines(edges[2].line, edges[3].line, raw_quad[3])) return false;  // 左下

    // 将交点按参考矩形排序并校验
    std::vector<cv::Point2f> ref_pts(ref_quad, ref_quad + 4);
    cv::RotatedRect ref_rr = cv::minAreaRect(ref_pts);
    std::vector<cv::Point2f> raw_pts(raw_quad, raw_quad + 4);
    if (!order_general_quad_points(raw_pts, ref_rr, ordered)) return false;
    float quad_area = std::fabs(static_cast<float>(cv::contourArea(raw_pts)));
    return quad_area >= 8.0f;  // 四边形面积至少 8px²
}


// ==================================================
// 红色色块验证：判断候选轮廓是否是真正的红色目标横条

/**
 * @brief 统计候选底部若干行的红色连续性，计算"横带得分"
 * @param mask_img 二值掩码图像（红色区域为 255）
 * @param contour  候选轮廓
 * @return 得分（0~54），越高越像一条稳定横带
 * @note  综合三项指标加权：
 *         - continuity（连续性）：底部有红色像素的行数占比 × 18
 *         - coverage（覆盖率）：平均红宽占 box 宽度的比例 × 22
 *         - stability（稳定性）：行间宽度波动（1 - (max-min)/max）× 14
 *         红条通常比图案色块更像一条稳定横带，该得分为 validate_red_strip 提供核心判别依据。
 */
static float score_bottom_band(const cv::Mat& mask_img, const std::vector<cv::Point>& contour)
{
    if (mask_img.empty() || contour.empty()) return 0.0f;
    cv::Rect box = cv::boundingRect(contour);
    box &= cv::Rect(0, 0, mask_img.cols, mask_img.rows);  // 裁剪到图像范围内
    if (box.width <= 2 || box.height <= 2) return 0.0f;

    // 取底部 band_rows 行（3~6 行）作为分析区域
    int band_rows = std::clamp(box.height / 3, 3, 6);
    int y0 = std::max(box.y, box.y + box.height - band_rows);
    int nonzero_rows = 0, max_width = 0, min_width = INT_MAX;
    float sum_width = 0.0f;
    for (int y = y0; y < box.y + box.height; y++)
    {
        int row_width = cv::countNonZero(mask_img.row(y).colRange(box.x, box.x + box.width));
        if (row_width <= 0) continue;
        nonzero_rows++;
        max_width = std::max(max_width, row_width);
        min_width = std::min(min_width, row_width);
        sum_width += static_cast<float>(row_width);
    }
    if (nonzero_rows <= 0 || max_width <= 0) return 0.0f;

    float continuity = static_cast<float>(nonzero_rows) / static_cast<float>(band_rows);
    float mean_width = sum_width / static_cast<float>(nonzero_rows);
    float coverage = std::clamp(mean_width / static_cast<float>(box.width), 0.0f, 1.0f);
    float stability = std::clamp(1.0f - static_cast<float>(max_width - min_width) / static_cast<float>(max_width), 0.0f, 1.0f);
    return continuity * 18.0f + coverage * 22.0f + stability * 14.0f;
}

/**
 * @brief 验证候选轮廓是否是真正的红色目标横条（而非块状红色物体/图案色块）
 * @param mask_img    二值掩码图像
 * @param contour     候选轮廓
 * @param box         轮廓的包围盒
 * @param coarse_rr   粗提取阶段的旋转矩形
 * @param contour_area 轮廓面积
 * @return true 通过验证，false 非目标（块状物/图案噪声等）
 * @note  目标红条应更像"底部连续、细长、下缘更聚集"的支撑条。验证规则：
 *         1. 红色像素总数 ≥ max(10, MIN_AREA × 0.12)
 *         2. 细长条件：旋转矩形长宽比 ≥ 2.0 或 包围盒宽高比 ≥ 1.6
 *         3. 底部横带得分 ≥ 22.0（由 score_bottom_band 计算）
 *         4. 下部 1/3 区域的红色像素占比 ≥ 22%
 *         5. 紧凑度不过高（排除接近圆形的块状物）
 */
static bool validate_red_strip(const cv::Mat& mask_img,
                                const std::vector<cv::Point>& contour,
                                const cv::Rect& box,
                                const cv::RotatedRect& coarse_rr,
                                float contour_area)
{
    if (mask_img.empty() || contour.empty() || box.width < 4 || box.height < 3) return false;

    // 裁剪包围盒到图像有效范围
    cv::Rect safe_box = box & cv::Rect(0, 0, mask_img.cols, mask_img.rows);
    if (safe_box.width < 4 || safe_box.height < 3) return false;
    cv::Mat box_mask = mask_img(safe_box);
    int total_red = cv::countNonZero(box_mask);
    // 红色像素总量必须达到最低阈值
    if (total_red < std::max(10.0f, static_cast<float>(MIN_AREA) * 0.12f)) return false;

    // ---- 计算各项判别指标 ----
    // 包围盒宽高比
    float bbox_aspect = static_cast<float>(safe_box.width) / std::max(1, safe_box.height);
    // 旋转矩形长宽比
    float rr_long = std::max(coarse_rr.size.width, coarse_rr.size.height);
    float rr_short = std::max(1.0f, std::min(coarse_rr.size.width, coarse_rr.size.height));
    float rr_aspect = rr_long / rr_short;
    // 底部横带得分
    float band_score = score_bottom_band(mask_img, contour);
    // 下部 1/3 区域的红色像素占比
    int lower_band_y = std::max(0, (safe_box.height * 2) / 3);
    int lower_band_red = cv::countNonZero(box_mask.rowRange(lower_band_y, safe_box.height));
    float lower_band_ratio = static_cast<float>(lower_band_red) / std::max(1, total_red);
    // 紧凑度（圆形=1.0，越细长越小）
    double peri = cv::arcLength(contour, true);
    float compactness = (peri > 1.0)
        ? static_cast<float>(4.0 * CV_PI * contour_area / (peri * peri))
        : 0.0f;

    // ---- 按优先级逐项判断 ----
    // 1. 细长条件（旋转矩形长宽比 或 包围盒宽高比满足其一即可）
    bool elongated = (rr_aspect >= 2.00f) || (bbox_aspect >= 1.60f);
    if (!elongated) return false;
    // 2. 底部横带得分不足
    if (band_score < 22.0f) return false;
    // 3. 下部红色像素占比不足（红色应当更集中在底部）
    if (lower_band_ratio < 0.22f) return false;
    // 4. 紧凑度过高（接近圆形），且旋转矩形长宽比不够大时拒绝
    if (compactness > 0.64f && rr_aspect < 2.05f) return false;
    return true;
}

} // namespace

void reset_fast_red_size_state(void)
{
    g_red_runtime.fast_size_track_valid = false;
    g_red_runtime.fast_size_center = 0.0f;
    g_red_runtime.fast_size_bottom = 0;
    g_red_runtime.fast_size_width = 0;
    g_red_runtime.fast_size_height = 0;
    g_red_runtime.fast_size_samples = 0;
    g_red_runtime.fast_size_large_frames = 0;
    g_red_runtime.fast_size_missing_frames = 0;
    g_red_runtime.fast_size_obstacle = false;
    g_red_runtime.fast_size_detour_ready = false;
    g_fast_size_obstacle_control.store(false, std::memory_order_relaxed);
}

bool fast_red_size_obstacle_active(void)
{
    return g_fast_size_obstacle_control.load(std::memory_order_relaxed);
}

bool detect_red_block_precheck_fast(int16_t min_row, int16_t max_row,
                                    int16_t min_col, int16_t max_col,
                                    FastRedResult* result)
{
    FastRedResult current;
    bool found = detect_red_block_precheck_fast_impl(
        min_row, max_row, min_col, max_col, current);
    if (result != nullptr)
        *result = current;
    update_fast_red_shadow_track(current);
    return found;
}

/**
 * @brief 搜索红色色块
 * @param void
 * @return bool 是否找到红色色块
 * @note 按元素补线后的边界逐行裁剪赛道域；单边丢失时仅在丢失侧回退到图像边界，双边丢失时拒绝该行。
 * @author YuYu
 */
bool detect_red_block(int16_t min_row, int16_t max_row, int16_t min_col, int16_t max_col)
{
    auto detect_start = std::chrono::high_resolution_clock::now();
    RedDebugCapture dbg(should_capture_red_debug_images());
    const char* detect_scope_name = "full";
    auto update_detect_time = [&]()
    {
        static int timing_log_counter = 0;
        auto detect_end = std::chrono::high_resolution_clock::now();
        red_detect_time_us =
            std::chrono::duration_cast<std::chrono::microseconds>(detect_end - detect_start).count();
        timing_log_counter++;
        if (false && timing_log_counter >= kRedTimingLogInterval)
        {
            timing_log_counter = 0;
            printf("[RED DETECT] found=%d strategy=%s candidate=%s scope=%s det=%lld us picks(edge/approx/corner/raw)=%u/%u/%u/%u total=%u\n",
                   Red.found ? 1 : 0, red_debug_strategy_name,
                   red_debug_candidate_name, detect_scope_name, red_detect_time_us,
                   g_red_quad_pick_counts[RedQuadSourceEdge],
                   g_red_quad_pick_counts[RedQuadSourceApprox],
                   g_red_quad_pick_counts[RedQuadSourceCorner],
                   g_red_quad_pick_counts[RedQuadSourceRawRR],
                   g_red_quad_pick_total);
        }
    };
    // 旋转矩形低通滤波状态（函数级静态，检测链中断时必须重置）
    static cv::RotatedRect smooth_rr;
    static bool smooth_valid = false;
    static float prev_area_smooth = 0.0f;
    static cv::Point2f smooth_quad[4];
    auto reset_red_detection_state = [&]()
    {
        stop.detect_RGB_red = false;
        model_coord_flag = 0;                                       //清除坐标系
        clear_formal_red_result();
        zero_quad(Red.quad);                                        //清除角点
        zero_quad(Red.panel_quad);                                  //验证后的面板四点归零
        smooth_rr = cv::RotatedRect();                              //平滑后的旋转矩形清空
        smooth_valid = false;
        prev_area_smooth = 0.0f;
        zero_quad(smooth_quad);                                     //平滑后角点归零
        for (int i = 0; i < RED_DEBUG_STAGE_COUNT; i++)
        {
            red_debug_stage_images[i].release();
            red_debug_stage_rois[i] = cv::Rect();
        }
        red_debug_coarse_rr = cv::RotatedRect();
        red_debug_refined_rr = cv::RotatedRect();
        red_debug_coarse_valid = false;
        red_debug_strategy_name = "None";
        red_debug_candidate_name = "None";
        g_red_roi_active_strategy = RedRoiStrategyNone;
        g_red_roi_locked_rr = cv::RotatedRect();
        g_red_roi_locked_confidence = 0.0f;
        g_red_roi_locked_source_kind = RedQuadSourceNone;
        g_red_roi_locked_valid = false;
        red_debug_refined_valid = false;
        red_debug_local_bbox_valid = false;
        red_debug_fallback_valid = false;
        red_debug_chosen_valid = false;
        zero_quad(red_debug_coarse_quad);
        zero_quad(red_debug_local_bbox_quad);
        zero_quad(red_debug_fallback_quad);
        zero_quad(red_debug_chosen_quad);
        zero_quad(red_debug_refined_quad);
        zero_quad(g_red_roi_locked_quad);
    };
    if (g_red_detection_chain_reset_request)
    {
        reset_red_detection_state();
        g_red_detection_chain_reset_request = false;
    }

    bool find_block = false;
    if (rgb_image_ptr == nullptr)
    {
        reset_red_detection_state();
        update_detect_time();
        return false;
    }
    // 边界处理
    int16_t request_row_min = std::min(min_row, max_row);
    int16_t request_row_max = std::max(min_row, max_row);
    int16_t request_col_min = std::min(min_col, max_col);
    int16_t request_col_max = std::max(min_col, max_col);
    request_row_min = std::max(static_cast<int16_t>(0), request_row_min);
    request_row_max = std::min(static_cast<int16_t>(UVC_HEIGHT), request_row_max);
    request_col_min = std::max(static_cast<int16_t>(0), request_col_min);
    request_col_max = std::min(static_cast<int16_t>(UVC_WIDTH), request_col_max);
    const int16_t full_row_min = request_row_min;
    const int16_t full_row_max = request_row_max;
    const int16_t full_col_min = request_col_min;
    const int16_t full_col_max = request_col_max;
    cv::Rect request_rect(full_col_min, full_row_min,
                          full_col_max - full_col_min,
                          full_row_max - full_row_min);
    cv::Rect search_rects[4];
    const char* search_rect_scope_names[4];
    int search_rect_count = 0;
    if (Red.found && Red.bounding_box.width > 0 && Red.bounding_box.height > 0)
    {
        auto build_search_rect = [&](float scale) -> cv::Rect
        {
            int base_margin_x = std::max(kLocalSearchMinMarginX, Red.bounding_box.width * 2);
            int base_margin_y = std::max(kLocalSearchMinMarginY, Red.bounding_box.height * 2);
            int margin_x = static_cast<int>(std::lround(base_margin_x * scale));
            int margin_y = static_cast<int>(std::lround(base_margin_y * scale));
            cv::Rect prev_search(
                std::max(0, Red.bounding_box.x - margin_x),
                std::max(0, Red.bounding_box.y - margin_y),
                std::min(UVC_WIDTH, Red.bounding_box.x + Red.bounding_box.width + margin_x) -
                    std::max(0, Red.bounding_box.x - margin_x),
                std::min(UVC_HEIGHT, Red.bounding_box.y + Red.bounding_box.height + margin_y) -
                    std::max(0, Red.bounding_box.y - margin_y));
            return prev_search & request_rect;
        };
        cv::Rect local_rect = build_search_rect(1.0f);
        cv::Rect expand1_rect = build_search_rect(1.8f);
        cv::Rect expand2_rect = build_search_rect(3.0f);
        if (local_rect.width >= 24 && local_rect.height >= 24)
        {
            search_rects[search_rect_count] = local_rect;
            search_rect_scope_names[search_rect_count++] = "local";
        }
        if (expand1_rect.width >= 24 && expand1_rect.height >= 24 &&
            (search_rect_count == 0 || expand1_rect != search_rects[search_rect_count - 1]))
        {
            search_rects[search_rect_count] = expand1_rect;
            search_rect_scope_names[search_rect_count++] = "expand1";
        }
        if (expand2_rect.width >= 24 && expand2_rect.height >= 24 &&
            (search_rect_count == 0 || expand2_rect != search_rects[search_rect_count - 1]))
        {
            search_rects[search_rect_count] = expand2_rect;
            search_rect_scope_names[search_rect_count++] = "expand2";
        }
    }
    search_rects[search_rect_count] = request_rect;
    search_rect_scope_names[search_rect_count++] = "full";
    auto apply_search_stage = [&](int stage)
    {
        stage = std::clamp(stage, 0, search_rect_count - 1);
        request_row_min = static_cast<int16_t>(search_rects[stage].y);
        request_row_max = static_cast<int16_t>(search_rects[stage].y + search_rects[stage].height);
        request_col_min = static_cast<int16_t>(search_rects[stage].x);
        request_col_max = static_cast<int16_t>(search_rects[stage].x + search_rects[stage].width);
        detect_scope_name = search_rect_scope_names[stage];
    };
    for (int search_stage = 0; search_stage < search_rect_count; search_stage++)
    {
        apply_search_stage(search_stage);
        if(request_row_max <= request_row_min || request_col_max <= request_col_min) continue;
        int16_t row_min = request_row_min;
        int16_t row_max = request_row_max;
        int16_t col_min = request_col_min;
        int16_t col_max = request_col_max;
        // 提取矩形框 ROI
        int16_t roi_w = col_max - col_min;
        int16_t roi_h = row_max - row_min;
        cv::Mat roi_rgb565(roi_h, roi_w, CV_8UC2);
        for(int16_t r = 0; r < roi_h; r++)
        {
            memcpy(roi_rgb565.ptr(r), rgb_image_ptr + (row_min + r) * UVC_WIDTH + col_min, roi_w * 2);
        }
        static cv::Mat roi_bgr;
        cv::cvtColor(roi_rgb565, roi_bgr, cv::COLOR_BGR5652BGR);
        dbg.snap_roi_bgr_all_stages(roi_bgr, col_min, row_min, roi_w, roi_h);
        static cv::Mat hsv;
        cv::cvtColor(roi_bgr, hsv, cv::COLOR_BGR2HSV);
        // 只在赛道边界内逐行做红色阈值，避免整幅 ROI 先生成红色 mask。
        static cv::Mat boundary_mask;
        static cv::Mat mask1, mask2, red_mask;
        dbg.init_boundary(boundary_mask, roi_h, roi_w);
        mask1.create(roi_h, roi_w, CV_8UC1);
        mask2.create(roi_h, roi_w, CV_8UC1);
        red_mask.create(roi_h, roi_w, CV_8UC1);
        mask1.setTo(cv::Scalar(0));
        mask2.setTo(cv::Scalar(0));
        red_mask.setTo(cv::Scalar(0));
        for(int16_t r = row_min; r < row_max; r++)
        {
            int16_t local_r = r - row_min;
            int16_t left_bound = 0;
            int16_t right_bound = 0;
            if (!get_reliable_track_bounds(r, col_min, col_max, left_bound, right_bound)) continue;
    
            int16_t local_left = left_bound - col_min;
            int16_t local_right = right_bound - col_min;
            cv::Mat hsv_span = hsv.row(local_r).colRange(local_left, local_right);
            cv::Mat mask1_span = mask1.row(local_r).colRange(local_left, local_right);
            cv::Mat mask2_span = mask2.row(local_r).colRange(local_left, local_right);
            cv::Mat red_span = red_mask.row(local_r).colRange(local_left, local_right);
            cv::inRange(hsv_span, cv::Scalar(0, 100, 100), cv::Scalar(10, 255, 255), mask1_span);
            cv::inRange(hsv_span, cv::Scalar(160, 100, 100), cv::Scalar(179, 255, 255), mask2_span);
            cv::bitwise_or(mask1_span, mask2_span, red_span);
            dbg.mark_boundary_row(boundary_mask, local_r, local_left, local_right);
        }
        cv::Rect red_mask_stage_roi(col_min, row_min, roi_w, roi_h);
        dbg.save_stage(1, red_mask, red_mask_stage_roi);
        // 无红色像素 → 尝试下一搜索窗
        if(cv::countNonZero(red_mask) == 0) continue;
        dbg.save_stage(2, boundary_mask, red_mask_stage_roi);
        static cv::Mat final_mask;
        static cv::Mat final_mask_raw;
        red_mask.copyTo(final_mask);
        final_mask.copyTo(final_mask_raw);
        dbg.save_stage(3, final_mask_raw, red_mask_stage_roi);
        // 形态学操作
        static cv::Mat kernel;
        if(kernel.empty())
        {
            kernel = cv::getStructuringElement(cv::MORPH_RECT, cv::Size(3, 3));
        }
        cv::morphologyEx(final_mask, final_mask, cv::MORPH_OPEN, kernel, cv::Point(-1, -1), 1);
        cv::morphologyEx(final_mask, final_mask, cv::MORPH_CLOSE, kernel, cv::Point(-1, -1), 1);
        dbg.save_stage(4, final_mask, red_mask_stage_roi);
        // 连通域分析
        static std::vector<std::vector<cv::Point>> contours;
        static std::vector<cv::Vec4i> hierarchy;
        contours.clear();
        hierarchy.clear();
        cv::findContours(final_mask, contours, hierarchy, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
        auto analyze_upper_panel_candidate =
            [&](const cv::RotatedRect& red_rr, cv::Point2f out_quad[4], bool& panel_valid) -> float
        {
            panel_valid = false;
            zero_quad(out_quad);
            if (roi_bgr.empty()) return 0.0f;
    
            cv::Point2f quad[4];
            order_rotated_rect_quad(red_rr, quad);
            cv::Point2f upper_left = quad[0], upper_right = quad[1];
            cv::Point2f lower_right = quad[2], lower_left = quad[3];
    
            cv::Point2f upper_mid = (upper_left + upper_right) * 0.5f;
            cv::Point2f lower_mid = (lower_left + lower_right) * 0.5f;
            cv::Point2f up_dir = upper_mid - lower_mid;
            float red_h = cv::norm(up_dir);
            if (red_h < 1.0f) return 0.0f;
            up_dir /= red_h;
    
            cv::Point2f side_dir = upper_right - upper_left;
            float red_w = cv::norm(side_dir);
            if (red_w < 1.0f) return 0.0f;
            side_dir /= red_w;
    
            cv::Point2f left_edge_dir = upper_left - lower_left;
            float left_len = cv::norm(left_edge_dir);
            if (left_len < 1.0f) return 0.0f;
            left_edge_dir /= left_len;
            if (left_edge_dir.dot(up_dir) < 0.0f) left_edge_dir = -left_edge_dir;
    
            cv::Point2f right_edge_dir = upper_right - lower_right;
            float right_len = cv::norm(right_edge_dir);
            if (right_len < 1.0f) return 0.0f;
            right_edge_dir /= right_len;
            if (right_edge_dir.dot(up_dir) < 0.0f) right_edge_dir = -right_edge_dir;
    
            float gap = std::clamp(red_h * 0.06f, 0.0f, 2.0f);
            float panel_h = std::clamp(red_h * 2.35f, 10.0f, 46.0f);
            float side_pad = std::clamp(red_w * 0.10f, 1.0f, 5.0f);
            cv::Point2f panel_src[4] = {
                upper_left  + left_edge_dir  * (panel_h + gap) - side_dir * side_pad,
                upper_right + right_edge_dir * (panel_h + gap) + side_dir * side_pad,
                upper_right + right_edge_dir * gap + side_dir * side_pad,
                upper_left  + left_edge_dir  * gap - side_dir * side_pad
            };
            copy_quad(out_quad, panel_src);
    
            float min_x = std::min({panel_src[0].x, panel_src[1].x, panel_src[2].x, panel_src[3].x});
            float max_x = std::max({panel_src[0].x, panel_src[1].x, panel_src[2].x, panel_src[3].x});
            float min_y = std::min({panel_src[0].y, panel_src[1].y, panel_src[2].y, panel_src[3].y});
            float max_y = std::max({panel_src[0].y, panel_src[1].y, panel_src[2].y, panel_src[3].y});
            int crop_x = std::max(0, static_cast<int>(std::floor(min_x)) - 1);
            int crop_y = std::max(0, static_cast<int>(std::floor(min_y)) - 1);
            int crop_w = std::min(roi_bgr.cols - crop_x, static_cast<int>(std::ceil(max_x - min_x)) + 3);
            int crop_h = std::min(roi_bgr.rows - crop_y, static_cast<int>(std::ceil(max_y - min_y)) + 3);
            if (crop_w < 6 || crop_h < 6) return 0.0f;
    
            cv::Mat crop_img = roi_bgr(cv::Rect(crop_x, crop_y, crop_w, crop_h));
            cv::Point2f crop_src[4];
            for (int i = 0; i < 4; i++)
            {
                crop_src[i].x = panel_src[i].x - crop_x;
                crop_src[i].y = panel_src[i].y - crop_y;
            }
    
            int dst_w = std::clamp(static_cast<int>(std::lround(red_w + side_pad * 2.0f)), 12, 48);
            int dst_h = std::clamp(static_cast<int>(std::lround(panel_h)), 10, 52);
            cv::Point2f dst_pts[4] = {
                cv::Point2f(0.0f, 0.0f),
                cv::Point2f(static_cast<float>(dst_w - 1), 0.0f),
                cv::Point2f(static_cast<float>(dst_w - 1), static_cast<float>(dst_h - 1)),
                cv::Point2f(0.0f, static_cast<float>(dst_h - 1))
            };
    
            cv::Mat panel_img;
            cv::Mat mat = cv::getPerspectiveTransform(crop_src, dst_pts);
            cv::warpPerspective(crop_img, panel_img, mat, cv::Size(dst_w, dst_h),
                                cv::INTER_LINEAR, cv::BORDER_CONSTANT, cv::Scalar(255, 255, 255));
            if (panel_img.empty()) return 0.0f;
    
            cv::Mat panel_hsv, panel_gray, white_mask, dark_mask, edges;
            cv::cvtColor(panel_img, panel_hsv, cv::COLOR_BGR2HSV);
            cv::cvtColor(panel_img, panel_gray, cv::COLOR_BGR2GRAY);
            cv::inRange(panel_hsv, cv::Scalar(0, 0, 115), cv::Scalar(180, 85, 255), white_mask);
            cv::inRange(panel_gray, cv::Scalar(0), cv::Scalar(105), dark_mask);
            cv::Canny(panel_gray, edges, 40, 110);
    
            float area = static_cast<float>(panel_img.rows * panel_img.cols);
            if (area <= 1.0f) return 0.0f;
            float white_ratio = static_cast<float>(cv::countNonZero(white_mask)) / area;
            float dark_ratio = static_cast<float>(cv::countNonZero(dark_mask)) / area;
            float edge_ratio = static_cast<float>(cv::countNonZero(edges)) / area;
            cv::Scalar mean_gray, std_gray;
            cv::meanStdDev(panel_gray, mean_gray, std_gray);
    
            float white_pref = 1.0f - std::clamp(std::fabs(white_ratio - 0.72f) / 0.42f, 0.0f, 1.0f);
            float info_score = std::clamp(edge_ratio / 0.055f, 0.0f, 1.0f) * 0.50f
                             + std::clamp(dark_ratio / 0.035f, 0.0f, 1.0f) * 0.20f
                             + std::clamp(static_cast<float>(std_gray[0]) / 24.0f, 0.0f, 1.0f) * 0.30f;
            float blank_penalty = (white_ratio > 0.90f && edge_ratio < 0.015f && dark_ratio < 0.012f) ? 1.0f : 0.0f;
            float dark_penalty = (mean_gray[0] < 95.0) ? 0.5f : 0.0f;
            float panel_score = white_pref * 14.0f + info_score * 22.0f - blank_penalty * 14.0f - dark_penalty * 6.0f;
            panel_valid = (panel_score > 10.0f &&
                           white_ratio > 0.34f && white_ratio < 0.95f &&
                           info_score > 0.18f &&
                           !(blank_penalty > 0.5f));
            return panel_score;
        };
        // 在未做形态学平滑的红色原始 mask 上局部精修，尽量保留梯形边界。
        auto refine_rotated_box_from_raw_mask =
            [&](const cv::Rect& candidate_rect, const cv::RotatedRect& coarse_rr,
                const std::vector<cv::Point>& seed_contour,
                cv::RotatedRect& refined_rr, cv::Point2f refined_quad[4], float& refined_confidence) -> bool
        {
            refined_confidence = 0.0f;
            if (red_mask.empty() || candidate_rect.width <= 0 || candidate_rect.height <= 0) return false;
    
            const int expand_px = 5;
            cv::Rect expanded = candidate_rect + cv::Size(expand_px * 2, expand_px * 2);
            expanded.x -= expand_px;
            expanded.y -= expand_px;
            expanded &= cv::Rect(0, 0, red_mask.cols, red_mask.rows);
            if (expanded.width <= 0 || expanded.height <= 0) return false;
    
            // 精修阶段改用未受赛道约束裁边的原始红色掩膜，减少弯道里把红条一侧切掉。
            cv::Mat local_raw = red_mask(expanded).clone();
            // 急救包这类红色图案可能与底部红条在竖直方向粘连。
            // 仅在行投影上出现明显“中间谷值”时，切掉上半部分，保留下方红条。
            auto keep_bottom_red_band = [&](cv::Mat& mask) -> bool
            {
                if (mask.empty()) return false;
    
                std::vector<int> row_counts(mask.rows, 0);
                int top_nz = -1, bottom_nz = -1;
                for (int y = 0; y < mask.rows; y++)
                {
                    row_counts[y] = cv::countNonZero(mask.row(y));
                    if (row_counts[y] > 0)
                    {
                        if (top_nz < 0) top_nz = y;
                        bottom_nz = y;
                    }
                }
                if (top_nz < 0 || bottom_nz - top_nz < 8) return false;
    
                std::vector<int> prefix(mask.rows + 1, 0);
                for (int y = 0; y < mask.rows; y++) prefix[y + 1] = prefix[y] + row_counts[y];
    
                int best_split = -1;
                float best_gain = 0.0f;
                for (int y = top_nz + 2; y <= bottom_nz - 2; y++)
                {
                    int top_peak = 0, bottom_peak = 0;
                    for (int ty = top_nz; ty < y; ty++) top_peak = std::max(top_peak, row_counts[ty]);
                    for (int by = y + 1; by <= bottom_nz; by++) bottom_peak = std::max(bottom_peak, row_counts[by]);
    
                    int top_sum = prefix[y] - prefix[top_nz];
                    int bottom_sum = prefix[bottom_nz + 1] - prefix[y + 1];
                    int valley = row_counts[y];
                    int support = std::min(top_peak, bottom_peak);
                    if (top_sum < 10 || bottom_sum < 12 || support < 4) continue;
                    if (valley > support * 0.45f) continue;
    
                    float gain = support - valley;
                    if (gain > best_gain)
                    {
                        best_gain = gain;
                        best_split = y;
                    }
                }
                if (best_split < 0) return false;
    
                cv::Mat bottom_mask = mask.clone();
                bottom_mask.rowRange(0, best_split + 1).setTo(cv::Scalar(0));
    
                std::vector<std::vector<cv::Point>> split_contours;
                cv::findContours(bottom_mask, split_contours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
                if (split_contours.empty()) return false;
    
                int best_idx = -1;
                float best_score = -1e9f;
                const float target_x = coarse_rr.center.x;
                for (size_t i = 0; i < split_contours.size(); i++)
                {
                    float area = static_cast<float>(cv::contourArea(split_contours[i]));
                    if (area < std::max(10.0f, static_cast<float>(MIN_AREA) * 0.12f)) continue;
                    cv::Moments m = cv::moments(split_contours[i]);
                    if (m.m00 == 0.0) continue;
                    float cx = static_cast<float>(m.m10 / m.m00);
                    cv::Rect band_box = cv::boundingRect(split_contours[i]);
                    float bottom_y = static_cast<float>(band_box.y + band_box.height);
                    float band_aspect = static_cast<float>(band_box.width) / std::max(1, band_box.height);
                    float flat_bonus = std::clamp((band_aspect - 1.2f) * 18.0f, 0.0f, 36.0f);
                    float width_bonus = band_box.width * 0.8f;
                    float band_score = score_bottom_band(bottom_mask, split_contours[i]);
                    float score = area
                                + bottom_y * 3.0f
                                + width_bonus
                                + flat_bonus
                                + band_score
                                - std::fabs(cx - target_x) * 3.5f;
                    if (score > best_score)
                    {
                        best_score = score;
                        best_idx = static_cast<int>(i);
                    }
                }
                if (best_idx < 0) return false;
    
                // 必须同时存在一个明显位于上方的红色部分，才认为确实发生了“图案+红条”粘连。
                bool has_upper_part = false;
                for (size_t i = 0; i < split_contours.size(); i++)
                {
                    if (static_cast<int>(i) == best_idx) continue;
                    float area = static_cast<float>(cv::contourArea(split_contours[i]));
                    if (area < std::max(8.0f, static_cast<float>(MIN_AREA) * 0.08f)) continue;
                    cv::Rect upper_box = cv::boundingRect(split_contours[i]);
                    if (upper_box.y + upper_box.height < best_split &&
                        upper_box.y + upper_box.height < mask.rows - 3)
                    {
                        has_upper_part = true;
                        break;
                    }
                }
                if (!has_upper_part) return false;
    
                cv::Rect band_box = cv::boundingRect(split_contours[best_idx]);
                float kept_area = static_cast<float>(cv::contourArea(split_contours[best_idx]));
                cv::Rect coarse_local_box = coarse_rr.boundingRect();
                coarse_local_box &= cv::Rect(0, 0, mask.cols, mask.rows);
                float width_ratio = static_cast<float>(band_box.width) / std::max(1, coarse_local_box.width);
                float height_ratio = static_cast<float>(band_box.height) / std::max(1, coarse_local_box.height);
                float area_ratio = kept_area / std::max(1.0f, static_cast<float>(cv::countNonZero(mask)));
                bool anchored_bottom = (band_box.y + band_box.height >= bottom_nz - 1);
                if (!anchored_bottom) return false;
                if (width_ratio < 0.45f) return false;
                if (height_ratio < 0.18f) return false;
                if (area_ratio < 0.16f || area_ratio > 0.78f) return false;
    
                cv::Mat selected = cv::Mat::zeros(mask.size(), CV_8UC1);
                cv::drawContours(selected, split_contours, best_idx, cv::Scalar(255), cv::FILLED);
                if (cv::countNonZero(selected) < std::max(10.0, static_cast<double>(MIN_AREA) * 0.12)) return false;
    
                mask = selected;
                return true;
            };
            keep_bottom_red_band(local_raw);
            dbg.save_stage(5, local_raw, expanded);
            red_debug_local_bbox_valid = false;
            red_debug_fallback_valid = false;
            red_debug_chosen_valid = false;
            zero_quad(red_debug_local_bbox_quad);
            zero_quad(red_debug_fallback_quad);
            zero_quad(red_debug_chosen_quad);
    
            struct RefineStrategyCandidate
            {
                bool valid = false;
                uint8_t strategy = RedRoiStrategyNone;
                uint8_t source_kind = RedQuadSourceNone;
                cv::RotatedRect rr;
                cv::Point2f quad[4];
                float confidence = 0.0f;
            };
    
            auto fallback_fit_quad_from_mask =
                [&](cv::RotatedRect& fallback_rr, cv::Point2f fallback_quad[4],
                    float& fallback_confidence, uint8_t& fallback_strategy) -> bool
            {
                fallback_confidence = 0.0f;
                fallback_strategy = RedRoiStrategyNone;
                std::vector<cv::Point2f> contour_pts;
                float contour_area = 0.0f;
                auto extract_primary_raw_contour =
                    [&](std::vector<cv::Point2f>& out_pts, float& out_area) -> bool
                {
                    cv::Mat contour_src = local_raw.clone();
                    std::vector<std::vector<cv::Point>> raw_contours;
                    cv::findContours(contour_src, raw_contours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_NONE);
                    if (raw_contours.empty()) return false;
    
                    int best_idx = -1;
                    float best_score = -1e9f;
                    for (size_t idx = 0; idx < raw_contours.size(); ++idx)
                    {
                        float area = static_cast<float>(cv::contourArea(raw_contours[idx]));
                        if (area < std::max(10.0f, static_cast<float>(MIN_AREA) * 0.12f)) continue;
                        cv::Moments m = cv::moments(raw_contours[idx]);
                        if (m.m00 == 0.0) continue;
                        cv::Rect box = cv::boundingRect(raw_contours[idx]);
                        cv::Point2f local_center(static_cast<float>(m.m10 / m.m00), static_cast<float>(m.m01 / m.m00));
                        cv::Point2f global_center(local_center.x + expanded.x, local_center.y + expanded.y);
                        float center_dist = cv::norm(global_center - coarse_rr.center);
                        float bottom_bonus = static_cast<float>(box.y + box.height) * 2.0f;
                        float width_bonus = static_cast<float>(box.width) * 0.6f;
                        float score = area + bottom_bonus + width_bonus - center_dist * 4.5f;
                        if (score > best_score)
                        {
                            best_score = score;
                            best_idx = static_cast<int>(idx);
                        }
                    }
                    if (best_idx < 0) return false;
    
                    out_pts.clear();
                    out_pts.reserve(raw_contours[best_idx].size());
                    for (const auto& pt : raw_contours[best_idx])
                    {
                        out_pts.emplace_back(static_cast<float>(pt.x + expanded.x),
                                             static_cast<float>(pt.y + expanded.y));
                    }
                    out_area = std::fabs(static_cast<float>(cv::contourArea(raw_contours[best_idx])));
                    return out_pts.size() >= 4;
                };
    
                if (!extract_primary_raw_contour(contour_pts, contour_area))
                {
                    contour_pts.reserve(seed_contour.size());
                    for (const auto& pt : seed_contour)
                    {
                        if (pt.x < expanded.x || pt.y < expanded.y ||
                            pt.x >= expanded.x + expanded.width || pt.y >= expanded.y + expanded.height)
                        {
                            continue;
                        }
                        int lx = pt.x - expanded.x;
                        int ly = pt.y - expanded.y;
                        if (lx < 0 || ly < 0 || lx >= local_raw.cols || ly >= local_raw.rows) continue;
                        if (local_raw.at<uint8_t>(ly, lx) > 0)
                        {
                            contour_pts.emplace_back(static_cast<float>(pt.x), static_cast<float>(pt.y));
                        }
                    }
                    contour_area = std::fabs(static_cast<float>(cv::contourArea(contour_pts)));
                }
                if (contour_pts.size() < 4) return false;
    
                const int mask_area = cv::countNonZero(local_raw);
                if (mask_area <= 0) return false;
    
                auto score_quad_candidate =
                    [&](const cv::Point2f quad[4]) -> float
                {
                    std::vector<cv::Point2f> quad_pts(quad, quad + 4);
                    float quad_area = std::fabs(static_cast<float>(cv::contourArea(quad_pts)));
                    if (quad_area < 8.0f) return -1.0f;
    
                    cv::Point local_poly[4];
                    for (int qi = 0; qi < 4; ++qi)
                    {
                        local_poly[qi] = cv::Point(
                            static_cast<int>(std::lround(quad[qi].x - expanded.x)),
                            static_cast<int>(std::lround(quad[qi].y - expanded.y)));
                    }
                    std::vector<cv::Point> local_poly_vec(local_poly, local_poly + 4);
                    cv::Rect box = cv::boundingRect(local_poly_vec);
                    box &= cv::Rect(0, 0, local_raw.cols, local_raw.rows);
                    if (box.width <= 1 || box.height <= 1) return -1.0f;
    
                    cv::Mat quad_mask = cv::Mat::zeros(box.height, box.width, CV_8UC1);
                    cv::Point shifted_poly[4];
                    for (int qi = 0; qi < 4; ++qi) shifted_poly[qi] = local_poly[qi] - box.tl();
                    cv::fillConvexPoly(quad_mask, shifted_poly, 4, cv::Scalar(255));
                    int quad_pixels = cv::countNonZero(quad_mask);
                    if (quad_pixels <= 0) return -1.0f;
    
                    cv::Mat overlap;
                    cv::bitwise_and(local_raw(box), quad_mask, overlap);
                    int inter_pixels = cv::countNonZero(overlap);
                    int union_pixels = mask_area + quad_pixels - inter_pixels;
                    if (union_pixels <= 0) return -1.0f;
    
                    float recall = static_cast<float>(inter_pixels) / static_cast<float>(mask_area);
                    float precision = static_cast<float>(inter_pixels) / static_cast<float>(quad_pixels);
                    float iou = static_cast<float>(inter_pixels) / static_cast<float>(union_pixels);
                    float ref_area = std::max(1.0f, contour_area > 1.0f ? contour_area : static_cast<float>(mask_area));
                    float area_ratio = quad_area / ref_area;
                    float area_score = 1.0f - std::clamp(std::fabs(area_ratio - 1.0f) / 0.70f, 0.0f, 1.0f);
                    return iou * 0.48f + recall * 0.28f + precision * 0.16f + area_score * 0.08f;
                };
    
                struct QuadCandidate
                {
                    bool valid = false;
                    uint8_t strategy = RedRoiStrategyNone;
                    uint8_t source_kind = RedQuadSourceNone;
                    cv::Point2f quad[4];
                    float score = -1.0f;
                };
                std::vector<QuadCandidate> quad_candidates;
                quad_candidates.reserve(4);
                auto strategy_rank =
                    [&](uint8_t strategy) -> int
                {
                    switch (strategy)
                    {
                    case RedRoiStrategyMain: return 3;
                    case RedRoiStrategyFallback: return 2;
                    case RedRoiStrategySafeguard: return 1;
                    default: return 0;
                    }
                };
                auto append_candidate =
                    [&](bool candidate_valid, const cv::Point2f quad[4], uint8_t strategy,
                        uint8_t source_kind)
                {
                    if (!candidate_valid) return;
                    float score = score_quad_candidate(quad);
                    if (score < 0.0f) return;
                    QuadCandidate candidate;
                    candidate.valid = true;
                    candidate.strategy = strategy;
                    candidate.source_kind = source_kind;
                    candidate.score = score;
                    copy_quad(candidate.quad, quad);
                    quad_candidates.push_back(candidate);
                };
                auto choose_better_candidate =
                    [&](const QuadCandidate& lhs, const QuadCandidate& rhs) -> bool
                {
                    if (!rhs.valid) return lhs.valid;
                    if (!lhs.valid) return false;
                    if (lhs.score > rhs.score + 0.015f) return true;
                    if (rhs.score > lhs.score + 0.015f) return false;
                    return strategy_rank(lhs.strategy) > strategy_rank(rhs.strategy);
                };
    
                cv::RotatedRect raw_rr = cv::minAreaRect(contour_pts);
                cv::Point2f raw_rr_quad[4];
                order_rotated_rect_quad(raw_rr, raw_rr_quad);
    
                cv::Point2f corner_quad[4];
                bool corner_ok = quad_from_extremum_pts(contour_pts, raw_rr, corner_quad);
    
                cv::Point2f edge_ref_quad[4];
                copy_quad(edge_ref_quad, raw_rr_quad);
                cv::Point2f edge_quad[4];
                bool edge_ok = quad_from_edge_lines(contour_pts, edge_ref_quad, edge_quad);
                if (edge_ok)
                {
                    red_debug_local_bbox_valid = true;
                    copy_quad(red_debug_local_bbox_quad, edge_quad);
                }
    
                cv::Point2f approx_quad[4];
                bool approx_ok = false;
                std::vector<cv::Point2f> hull_pts;
                cv::convexHull(contour_pts, hull_pts, true, true);
                if (hull_pts.size() >= 4)
                {
                    std::vector<cv::Point2f> approx_pts;
                    double peri = cv::arcLength(hull_pts, true);
                    const double eps_list[] = {0.008, 0.012, 0.018, 0.026, 0.036, 0.050};
                    for (double eps_ratio : eps_list)
                    {
                        if (peri <= 1.0) break;
                        cv::approxPolyDP(hull_pts, approx_pts, peri * eps_ratio, true);
                        if (approx_pts.size() == 4 && cv::isContourConvex(approx_pts) &&
                            order_general_quad_points(approx_pts, raw_rr, approx_quad))
                        {
                            approx_ok = true;
                            break;
                        }
                    }
                }
                if (approx_ok)
                {
                    red_debug_fallback_valid = true;
                    copy_quad(red_debug_fallback_quad, approx_quad);
                }
                else
                {
                    red_debug_fallback_valid = true;
                    copy_quad(red_debug_fallback_quad, raw_rr_quad);
                }
    
                append_candidate(edge_ok, edge_quad, RedRoiStrategyMain, RedQuadSourceEdge);
                append_candidate(approx_ok, approx_quad, RedRoiStrategyFallback, RedQuadSourceApprox);
                append_candidate(corner_ok, corner_quad, RedRoiStrategyFallback, RedQuadSourceCorner);
                append_candidate(true, raw_rr_quad, RedRoiStrategySafeguard, RedQuadSourceRawRR);
    
                QuadCandidate best_candidate;
                for (const auto& candidate : quad_candidates)
                {
                    if (!best_candidate.valid || choose_better_candidate(candidate, best_candidate))
                    {
                        best_candidate = candidate;
                    }
                }
                if (!best_candidate.valid) return false;
    
                copy_quad(fallback_quad, best_candidate.quad);
                std::vector<cv::Point2f> quad_pts(fallback_quad, fallback_quad + 4);
                fallback_rr = cv::minAreaRect(quad_pts);
                fallback_strategy = best_candidate.strategy;
                fallback_confidence = std::clamp(best_candidate.score * 0.98f + 0.01f, 0.0f, 0.98f);
                red_debug_candidate_name = red_quad_source_to_name(best_candidate.source_kind);
                if (best_candidate.source_kind > RedQuadSourceNone &&
                    best_candidate.source_kind < RedQuadSourceCount)
                {
                    g_red_quad_pick_counts[best_candidate.source_kind]++;
                    g_red_quad_pick_total++;
                }
                g_red_roi_locked_source_kind = best_candidate.source_kind;
                return true;
            };
    
            RefineStrategyCandidate fallback_candidate;
            {
                cv::RotatedRect fallback_rr;
                cv::Point2f fallback_quad[4];
                float fallback_confidence = 0.0f;
                uint8_t fallback_strategy = RedRoiStrategyNone;
                if (fallback_fit_quad_from_mask(fallback_rr, fallback_quad, fallback_confidence, fallback_strategy))
                {
                    fallback_candidate.valid = true;
                    fallback_candidate.strategy = fallback_strategy;
                    fallback_candidate.source_kind = g_red_roi_locked_source_kind;
                    fallback_candidate.rr = fallback_rr;
                    fallback_candidate.confidence = fallback_confidence;
                    copy_quad(fallback_candidate.quad, fallback_quad);
                    red_debug_fallback_valid = true;
                    copy_quad(red_debug_fallback_quad, fallback_quad);
                    copy_quad(red_debug_chosen_quad, fallback_quad);
                    red_debug_chosen_valid = true;
                }
            }
    
            auto lock_selected_candidate =
                [&](const RefineStrategyCandidate& candidate)
            {
                g_red_roi_locked_rr = candidate.rr;
                g_red_roi_locked_confidence = candidate.confidence;
                g_red_roi_locked_source_kind = candidate.source_kind;
                g_red_roi_locked_valid = true;
                copy_quad(g_red_roi_locked_quad, candidate.quad);
            };
            auto fill_output_from_candidate =
                [&](const RefineStrategyCandidate& candidate)
            {
                refined_rr = candidate.rr;
                refined_confidence = candidate.confidence;
                copy_quad(refined_quad, candidate.quad);
                copy_quad(red_debug_chosen_quad, candidate.quad);
                red_debug_chosen_valid = true;
                red_debug_strategy_name = red_roi_strategy_to_name(candidate.strategy);
                red_debug_candidate_name = red_quad_source_to_name(candidate.source_kind);
            };
    
            if (fallback_candidate.valid)
            {
                g_red_roi_active_strategy = fallback_candidate.strategy;
                lock_selected_candidate(fallback_candidate);
                fill_output_from_candidate(fallback_candidate);
                return true;
            }
    
            if (g_red_roi_locked_valid &&
                (g_red_roi_active_strategy == RedRoiStrategyFallback ||
                 g_red_roi_active_strategy == RedRoiStrategySafeguard))
            {
                refined_rr = g_red_roi_locked_rr;
                refined_confidence = g_red_roi_locked_confidence;
                copy_quad(refined_quad, g_red_roi_locked_quad);
                copy_quad(red_debug_chosen_quad, g_red_roi_locked_quad);
                red_debug_chosen_valid = true;
                red_debug_strategy_name = red_roi_strategy_to_name(g_red_roi_active_strategy);
                red_debug_candidate_name = red_quad_source_to_name(g_red_roi_locked_source_kind);
                return true;
            }
            return false;
        };
        bool best_candidate_valid = false;
        cv::Rect best_rect;
        cv::Point2f best_panel_quad[4];
        zero_quad(best_panel_quad);
        bool best_panel_valid = false;
        float best_panel_score = 0.0f;
        bool best_refined_ok = false;
        float best_bottom_y = -1.0f;
        float best_ratio_delta = 1e9f;
        float best_center_dist = 1e9f;
        float best_area = -1.0f;
        double best_cx = 0.0;
        double best_absolute_y = 0.0;
        constexpr float kTargetStripAspect = 12.0f / 5.0f;
        constexpr float kBottomTieTolerance = 2.0f;
        constexpr float kRatioTieTolerance = 0.18f;
        constexpr float kDistanceTieTolerance = 3.0f;
        constexpr int kMaxHeavyCandidates = 1;
        struct PreRedCandidate
        {
            size_t contour_idx = 0;
            cv::Rect rect;
            cv::RotatedRect coarse_rr;
            float contour_area = 0.0f;
            float bottom_y = 0.0f;
            float ratio_delta = 1e9f;
            float center_dist = 1e9f;
            double cx = 0.0;
            double absolute_y = 0.0;
        };
        auto is_better_red_candidate =
            [&](bool has_best, bool refined_ok, float bottom_y, float ratio_delta,
                float center_dist, float area) -> bool
        {
            if (!has_best) return true;
    
            if (refined_ok != best_refined_ok) return refined_ok && !best_refined_ok;
    
            if (bottom_y > best_bottom_y + kBottomTieTolerance) return true;
            if (best_bottom_y > bottom_y + kBottomTieTolerance) return false;
    
            if (ratio_delta + kRatioTieTolerance < best_ratio_delta) return true;
            if (best_ratio_delta + kRatioTieTolerance < ratio_delta) return false;
    
            if (smooth_valid)
            {
                if (center_dist + kDistanceTieTolerance < best_center_dist) return true;
                if (best_center_dist + kDistanceTieTolerance < center_dist) return false;
            }
    
            if (area > best_area + 1.0f) return true;
            if (best_area > area + 1.0f) return false;
    
            return false;
        };
        auto pre_candidate_better =
            [&](const PreRedCandidate& lhs, const PreRedCandidate& rhs) -> bool
        {
            if (lhs.bottom_y > rhs.bottom_y + kBottomTieTolerance) return true;
            if (rhs.bottom_y > lhs.bottom_y + kBottomTieTolerance) return false;
    
            if (lhs.ratio_delta + kRatioTieTolerance < rhs.ratio_delta) return true;
            if (rhs.ratio_delta + kRatioTieTolerance < lhs.ratio_delta) return false;
    
            if (smooth_valid)
            {
                if (lhs.center_dist + kDistanceTieTolerance < rhs.center_dist) return true;
                if (rhs.center_dist + kDistanceTieTolerance < lhs.center_dist) return false;
            }
    
            if (lhs.contour_area > rhs.contour_area + 1.0f) return true;
            if (rhs.contour_area > lhs.contour_area + 1.0f) return false;
    
            return lhs.contour_idx < rhs.contour_idx;
        };
        std::vector<PreRedCandidate> pre_candidates;
        pre_candidates.reserve(std::min<size_t>(contours.size(), static_cast<size_t>(kMaxHeavyCandidates + 2)));
        auto insert_pre_candidate =
            [&](const PreRedCandidate& candidate)
        {
            auto pos = pre_candidates.begin();
            while (pos != pre_candidates.end() && !pre_candidate_better(candidate, *pos)) ++pos;
            pre_candidates.insert(pos, candidate);
            if (pre_candidates.size() > static_cast<size_t>(kMaxHeavyCandidates))
            {
                pre_candidates.pop_back();
            }
        };
        for(size_t i = 0; i < contours.size(); ++i)
        {
            float contour_area = static_cast<float>(cv::contourArea(contours[i]));
            if(contour_area < MIN_AREA) continue;
            cv::Moments m = cv::moments(contours[i]);
            if(m.m00 == 0) continue;
            double cx = m.m10 / m.m00 + col_min;  // 绝对 x
            cv::Rect current_rect = cv::boundingRect(contours[i]);
            double absolute_y = current_rect.y + row_min + current_rect.height / 2;
            bool box_center = ((cx - col_min) >= (col_max - col_min) * CENTER_TOLERANCE) && ((cx - col_min) <= (col_max - col_min) * (1.0f - CENTER_TOLERANCE));
            bool box_enough = contour_area > MIN_AREA && contour_area < MAX_AREA;
            if(box_center && box_enough)
            {
                std::vector<cv::Point> coarse_hull;
                cv::convexHull(contours[i], coarse_hull, true, true);
                const std::vector<cv::Point>& coarse_rr_pts = (coarse_hull.size() >= 4) ? coarse_hull : contours[i];
                cv::RotatedRect coarse_rr = cv::minAreaRect(coarse_rr_pts);  // ROI局部坐标
                coarse_rr = inflate_rotated_rect_axes(coarse_rr, kCoarseHullLongScale, kCoarseHullShortScale);
                if (!validate_red_strip(final_mask, contours[i], current_rect, coarse_rr,
                                                  contour_area))
                {
                    continue;
                }
                float rr_long = std::max(coarse_rr.size.width, coarse_rr.size.height);
                float rr_short = std::max(1.0f, std::min(coarse_rr.size.width, coarse_rr.size.height));
                PreRedCandidate pre_candidate;
                pre_candidate.contour_idx = i;
                pre_candidate.rect = current_rect;
                pre_candidate.coarse_rr = coarse_rr;
                pre_candidate.contour_area = contour_area;
                pre_candidate.bottom_y = static_cast<float>(current_rect.y + current_rect.height);
                pre_candidate.ratio_delta = std::fabs(rr_long / rr_short - kTargetStripAspect);
                pre_candidate.center_dist = smooth_valid ? cv::norm(coarse_rr.center - smooth_rr.center) : 0.0f;
                pre_candidate.cx = cx;
                pre_candidate.absolute_y = absolute_y;
                insert_pre_candidate(pre_candidate);
            }
        }
        for (const auto& pre_candidate : pre_candidates)
        {
            const std::vector<cv::Point>& contour = contours[pre_candidate.contour_idx];
            cv::Point2f coarse_quad[4];
            std::vector<cv::Point2f> contour_f;
            contour_f.reserve(contour.size());
            for (const auto& pt : contour)
                contour_f.emplace_back(static_cast<float>(pt.x), static_cast<float>(pt.y));
            if (!quad_from_approx_poly(contour_f, pre_candidate.coarse_rr, coarse_quad))
                order_rotated_rect_quad(pre_candidate.coarse_rr, coarse_quad);
    
            cv::RotatedRect refined_rr;
            cv::Point2f raw_quad[4];
            float refined_confidence = 0.0f;
            bool refined_ok = refine_rotated_box_from_raw_mask(pre_candidate.rect, pre_candidate.coarse_rr,
                                                               contour,
                                                               refined_rr, raw_quad, refined_confidence);
            cv::RotatedRect panel_rr = refined_ok ? refined_rr : pre_candidate.coarse_rr;
            float rr_long = std::max(panel_rr.size.width, panel_rr.size.height);
            float rr_short = std::max(1.0f, std::min(panel_rr.size.width, panel_rr.size.height));
            float ratio_delta = std::fabs(rr_long / rr_short - kTargetStripAspect);
            float center_dist = smooth_valid ? cv::norm(panel_rr.center - smooth_rr.center) : 0.0f;
            if(is_better_red_candidate(best_candidate_valid, refined_ok, pre_candidate.bottom_y,
                                       ratio_delta, center_dist,
                                       pre_candidate.contour_area))
            {
                best_candidate_valid = true;
                red_debug_coarse_rr = pre_candidate.coarse_rr;
                red_debug_coarse_valid = true;
                copy_quad(red_debug_coarse_quad, coarse_quad);
                Red.rotated_box = refined_ok ? refined_rr : pre_candidate.coarse_rr;
                if (!refined_ok) red_debug_strategy_name = "Coarse";
                if (!refined_ok) order_rotated_rect_quad(Red.rotated_box, raw_quad);
                red_debug_refined_rr = Red.rotated_box;
                red_debug_refined_valid = true;
                copy_quad(red_debug_refined_quad, raw_quad);
                best_rect = Red.rotated_box.boundingRect();
                best_rect &= cv::Rect(0, 0, roi_w, roi_h);
                Red.area = pre_candidate.contour_area;
                Red.bounding_box = best_rect;
                best_panel_valid = false;
                best_panel_score = 0.0f;
                best_refined_ok = refined_ok;
                best_bottom_y = pre_candidate.bottom_y;
                best_ratio_delta = ratio_delta;
                best_center_dist = center_dist;
                best_area = pre_candidate.contour_area;
                best_cx = pre_candidate.cx;
                best_absolute_y = pre_candidate.absolute_y;
                zero_quad(best_panel_quad);
    
                // ---- 自适应低通滤波：抗翻转 + 动态平滑 ----
                float area_change = (prev_area_smooth > 0.0f)
                    ? std::fabs(Red.area - prev_area_smooth) / prev_area_smooth : 0.0f;
                prev_area_smooth = Red.area;
    
                float alpha_pos, alpha_ang, max_da;
                if (area_change < 0.05f)
                {
                    alpha_pos = 0.40f;  alpha_ang = 0.15f;  max_da = 2.0f;
                }
                else if (area_change < 0.20f)
                {
                    alpha_pos = 0.60f;  alpha_ang = 0.35f;  max_da = 10.0f;
                }
                else
                {
                    alpha_pos = 0.75f;  alpha_ang = 0.60f;  max_da = 20.0f;
                }
    
                if (smooth_valid)
                {
                    // 翻转检测：新角度与平滑角度差超过 40° → 判定为 minAreaRect 翻转
                    float raw_angle = Red.rotated_box.angle;
                    float da = raw_angle - smooth_rr.angle;
                    if (da >  90.0f) da -= 180.0f;
                    if (da < -90.0f) da += 180.0f;
                    bool flipped = (std::fabs(da) > 40.0f);
                    float center_move = cv::norm(Red.rotated_box.center - smooth_rr.center);
                    float motion_gate = std::max(4.0f, std::max(smooth_rr.size.width, smooth_rr.size.height) * 0.22f);
                    bool fast_realign = (center_move > motion_gate) || (std::fabs(da) > 12.0f);
                    float quad_move = quad_avg_move(raw_quad, smooth_quad);
    
                    float a_pos = flipped ? alpha_pos * 0.3f : alpha_pos;
                    if (fast_realign) a_pos = std::max(a_pos, 0.82f);
                    float a_quad = std::max(a_pos, 0.72f);
                    if (fast_realign || quad_move > std::max(3.0f, std::max(smooth_rr.size.width, smooth_rr.size.height) * 0.18f))
                    {
                        a_quad = 0.92f;
                    }
                    cv::Point2f sc(
                        smooth_rr.center.x * (1.0f - a_pos) + Red.rotated_box.center.x * a_pos,
                        smooth_rr.center.y * (1.0f - a_pos) + Red.rotated_box.center.y * a_pos);
                    cv::Size2f ss(
                        smooth_rr.size.width  * (1.0f - a_pos) + Red.rotated_box.size.width  * a_pos,
                        smooth_rr.size.height * (1.0f - a_pos) + Red.rotated_box.size.height * a_pos);
    
                    float sa;
                    if (flipped)
                    {
                        if (fast_realign)
                        {
                            sa = raw_angle;
                            copy_quad(Red.quad, raw_quad);
                        }
                        else
                        {
                            sa = smooth_rr.angle;  // 翻转：保持旧角度
                            // 同时恢复旧尺寸（翻转帧的宽高是交换过的，不可靠）
                            ss = smooth_rr.size;
                            copy_quad(Red.quad, smooth_quad);
                        }
                    }
                    else
                    {
                        float a_ang = fast_realign ? std::max(alpha_ang, 0.72f) : alpha_ang;
                        da = std::max(-max_da, std::min(max_da, da));
                        sa = smooth_rr.angle + da * a_ang;
                        if (sa < -90.0f) sa += 180.0f;
                        if (sa >=  0.0f) sa -= 180.0f;
                        lerp_quad(Red.quad, smooth_quad, raw_quad, a_quad);
                    }
                    Red.rotated_box = cv::RotatedRect(sc, ss, sa);
                }
                else
                {
                    copy_quad(Red.quad, raw_quad);
                }
                smooth_rr = Red.rotated_box;
                copy_quad(smooth_quad, Red.quad);
                smooth_valid = true;
                Red.quad_valid = true;
                Red.panel_valid = best_panel_valid;
                Red.panel_score = best_panel_score;
                copy_quad(Red.panel_quad, best_panel_quad);
            }
        }
        if (best_candidate_valid)
        {
            bool winner_panel_valid = false;
            cv::Point2f winner_panel_quad[4];
            float winner_panel_score = analyze_upper_panel_candidate(Red.rotated_box, winner_panel_quad, winner_panel_valid);
            best_panel_valid = winner_panel_valid;
            best_panel_score = winner_panel_score;
            copy_quad(best_panel_quad, winner_panel_quad);
            Red.panel_valid = best_panel_valid;
            Red.panel_score = best_panel_score;
            copy_quad(Red.panel_quad, best_panel_quad);
        }
        find_block = best_candidate_valid;
        bool first_red_coord = (find_block && model_coord_flag == 0);
        if(first_red_coord)
        {
            model_coord_flag = 1;
            model_control.block_x = (uint8_t)(best_cx/2); // y 轴坐标
            model_control.block_y = (uint8_t)(best_absolute_y/2); // x 轴坐标
            model_control.middle_end_row = middle_line.middle_end_row + 5;
            model_control.middle_end_column = middle_line.middle[middle_line.middle_end_row + 5].column - START_MIDDLE_COLUMN;
            printf("[SUCCESS] Red Block Found!\r\n");
            printf("\033[1;33m[DEBUG]\033[0m red block: (row = %d, column = %d)   end point = (row = %d, column = %d) \n", model_control.block_y, model_control.block_x, model_control.middle_end_row, model_control.middle_end_column);
        }
        if(find_block)
        {
            stop.detect_RGB_red = true;
            Red.bounding_box = cv::Rect(best_rect.x + col_min, best_rect.y + row_min,
                                        best_rect.width, best_rect.height);
            // 旋转矩形转全帧坐标
            cv::RotatedRect local_rr = Red.rotated_box;
            Red.rotated_box = offset_rotated_rect_copy(local_rr, col_min, row_min);
            if (Red.quad_valid)        offset_quad(Red.quad, col_min, row_min);
            if (Red.panel_valid)       offset_quad(Red.panel_quad, col_min, row_min);
            if (red_debug_coarse_valid)
            {
                offset_rotated_rect(red_debug_coarse_rr, col_min, row_min);
                offset_quad(red_debug_coarse_quad, col_min, row_min);
            }
            if (red_debug_local_bbox_valid)  offset_quad(red_debug_local_bbox_quad, col_min, row_min);
            if (red_debug_fallback_valid)    offset_quad(red_debug_fallback_quad, col_min, row_min);
            if (red_debug_chosen_valid)      offset_quad(red_debug_chosen_quad, col_min, row_min);
            if (red_debug_refined_valid)
            {
                offset_rotated_rect(red_debug_refined_rr, col_min, row_min);
                offset_quad(red_debug_refined_quad, col_min, row_min);
            }
            Red.angle = local_rr.angle;
            Red.found = true;
            g_red_loose_precheck_latched = false;
            if (first_red_coord)
            {
                int red_bottom = (Red.bounding_box.y + Red.bounding_box.height - 1) / 2;
                DetourChainProfiler::mark_red(model_control.block_y, model_control.block_x,
                                              red_bottom, Red.area);
            }
            update_detect_time();
            return true;
        }
        // 未找到 → 继续下一搜索窗
    }
    // 所有搜索窗耗尽
    reset_red_detection_state();
#if ENABLE_RED_LOOSE_EARLY_SLOWDOWN == 1
    {
        LooseRedResult loose_result;
        if (detect_red_block_loose_precheck(full_row_min, full_row_max,
                                            full_col_min, full_col_max,
                                            loose_result))
        {
            stop.detect_RGB_red = true;
            model_coord_flag = 1;
            model_control.block_x = (uint8_t)std::clamp<int>(static_cast<int>(std::lround(loose_result.cx / 2.0)), 0, 255);
            model_control.block_y = (uint8_t)std::clamp<int>(static_cast<int>(std::lround(loose_result.cy / 2.0)), 0, 255);
            model_control.middle_end_row = middle_line.middle_end_row + 5;
            model_control.middle_end_column =
                middle_line.middle[middle_line.middle_end_row + 5].column - START_MIDDLE_COLUMN;
            red_debug_strategy_name = "Loose";
            red_debug_candidate_name = "Color";
            if (!g_red_loose_precheck_latched)
            {
                g_red_loose_precheck_latched = true;
                printf("[RED LOOSE] early slowdown: area=%.1f rect=(%d,%d,%d,%d) center=(%.1f,%.1f) bottom=%d\n",
                       loose_result.area,
                       loose_result.rect.x, loose_result.rect.y,
                       loose_result.rect.width, loose_result.rect.height,
                       loose_result.cx, loose_result.cy,
                       loose_result.rect.y + loose_result.rect.height);
            }
            update_detect_time();
            return true;
        }
    }
#endif
    g_red_loose_precheck_latched = false;
    update_detect_time();
    return false;
}

bool detect_red_block_light(int16_t min_row, int16_t max_row, int16_t min_col, int16_t max_col)
{
    auto detect_start = std::chrono::high_resolution_clock::now();
    auto update_detect_time = [&]()
    {
        auto detect_end = std::chrono::high_resolution_clock::now();
        red_detect_time_us =
            std::chrono::duration_cast<std::chrono::microseconds>(detect_end - detect_start).count();
    };

    clear_formal_red_result();
    zero_quad(Red.quad);
    zero_quad(Red.panel_quad);
    Red.quad_valid = false;
    Red.panel_valid = false;
    g_red_detection_chain_reset_request = true;
    red_debug_strategy_name = "Light";
    red_debug_candidate_name = "Color";

    LooseRedResult light_result;
    if (detect_red_block_loose_precheck(min_row, max_row, min_col, max_col, light_result))
    {
        stop.detect_RGB_red = true;
        model_coord_flag = 1;
        model_control.block_x = (uint8_t)std::clamp<int>(
            static_cast<int>(std::lround(light_result.cx / 2.0)), 0, 255);
        model_control.block_y = (uint8_t)std::clamp<int>(
            static_cast<int>(std::lround(light_result.cy / 2.0)), 0, 255);
        model_control.middle_end_row = middle_line.middle_end_row + 5;
        model_control.middle_end_column =
            middle_line.middle[middle_line.middle_end_row + 5].column - START_MIDDLE_COLUMN;
        update_detect_time();
        return true;
    }

    stop.detect_RGB_red = false;
    model_coord_flag = 0;
    update_detect_time();
    return false;
}

void update_red_detection_image_chain(void)
{
    int16_t red_min_row = RED_DETECT_MIN_ROW;
    int16_t red_max_row = RED_DETECT_MAX_ROW;
    const int16_t red_min_col = 0;
    const int16_t red_max_col = UVC_WIDTH;
    bool detour_active_now = detour.active();

    if (detour_active_now)
        red_max_row = DETOUR_DETECT_MAX_ROW;

#if ENABLE_RED_LIGHT_AFTER_MODEL == 1
    bool use_light_red_detect = detour_active_now && model_type != 0;
#else
    bool use_light_red_detect = false;
#endif
    bool run_strict_red_detect = true;
    bool fast_red_detected = false;
    bool fast_red_observed = false;
    bool fast_size_obstacle = false;
    bool fast_size_waiting = false;
    FastRedResult fast_result;
    bool fast_pre_detour = !use_light_red_detect && !detour_active_now && model_type == 0;
    bool fast_behavior_gate = fast_pre_detour && !stop.detect_RGB_red && !Red.found;
    if (fast_pre_detour)
    {
        fast_red_observed = detect_red_block_precheck_fast(
            red_min_row, red_max_row, red_min_col, red_max_col, &fast_result);
        update_fast_red_size_state(fast_red_observed, fast_result);
        fast_size_obstacle = fast_red_size_obstacle_active();
        fast_size_waiting = fast_red_size_waiting();

        if (fast_size_obstacle)
        {
            // 避障已确认：禁止严格红框/模型，但不使用会变成左右等速的通用红色减速状态。
            run_strict_red_detect = false;
            fast_red_detected = false;
            stop.detect_RGB_red = false;
            model_coord_flag = 0;
            clear_formal_red_result();
            zero_quad(Red.quad);
            zero_quad(Red.panel_quad);
        }
        else if (fast_size_waiting)
        {
            // 固定距离尺寸判定完成前，保留原快速红检减速。
            run_strict_red_detect = false;
            fast_red_detected = fast_red_observed;
            model_coord_flag = 0;
            clear_formal_red_result();
            zero_quad(Red.quad);
            zero_quad(Red.panel_quad);
        }
        // 只有原有门控允许时，粗检结果才能触发严格检测和提前减速。
        // 其余帧的快速扫描仅供三帧趋势统计，不改变任何控制状态。
        else if (fast_behavior_gate)
        {
            fast_red_detected = fast_red_observed;
            run_strict_red_detect = fast_red_detected;
            if (!run_strict_red_detect)
            {
                stop.detect_RGB_red = false;
                model_coord_flag = 0;
                clear_formal_red_result();
                zero_quad(Red.quad);
                zero_quad(Red.panel_quad);
            }
        }
        else if (!fast_red_observed && !Red.found)
        {
            run_strict_red_detect = false;
            stop.detect_RGB_red = false;
            model_coord_flag = 0;
        }
    }
    else
    {
        // 模型已出结果或已进入绕行时，以当前累积帧数结算一次影子分类。
        finish_fast_red_shadow_track();
    }

    if (use_light_red_detect)
        detect_red_block_light(red_min_row, red_max_row, red_min_col, red_max_col);
    else if (run_strict_red_detect)
        detect_red_block(red_min_row, red_max_row, red_min_col, red_max_col);

    // 粗检本周期命中即触发提前减速；严格红框仍是模型推理的必要条件。
    if (fast_red_detected)
        stop.detect_RGB_red = true;

    bool red_chain_idle = !detour_active_now && !detour.cool() &&
                          !stop.detect_RGB_red && !Red.found &&
                          model_type == 0 && !fast_red_observed;
    if (red_chain_idle)
    {
        if (g_red_fast_log_idle_frames < kFastRedLogRearmFrames)
            g_red_fast_log_idle_frames++;
        if (g_red_fast_log_idle_frames >= kFastRedLogRearmFrames)
            g_red_fast_log_latched = false;
    }
    else
    {
        g_red_fast_log_idle_frames = 0;
    }
}

/**
 * @brief 检测绿色块
 *
 * @param min_row 最小行索引
 * @param max_row 最大行索引
 * @param min_col 最小列索引
 * @param max_col 最大列索引
 * @return float 绿色色块面积
 */
float detect_green_block(int16_t min_row, int16_t max_row, int16_t min_col, int16_t max_col)
{
    // 基础安全检查
    if (rgb_image_ptr == nullptr)
    {
        return 0.0f;
    }
    // 边界处理
    int16_t row_min = std::min(min_row, max_row);
    int16_t row_max = std::max(min_row, max_row);
    int16_t col_min = std::min(min_col, max_col);
    int16_t col_max = std::max(min_col, max_col);
    row_min = std::max(static_cast<int16_t>(0), row_min);
    row_max = std::min(static_cast<int16_t>(UVC_HEIGHT), row_max);
    col_min = std::max(static_cast<int16_t>(0), col_min);
    col_max = std::min(static_cast<int16_t>(UVC_WIDTH), col_max);
    // 检查是否有效
    if (row_max <= row_min || col_max <= col_min)
    {
        return 0.0f;
    }
    // 提取矩形框ROI
    int16_t roi_w = col_max - col_min;
    int16_t roi_h = row_max - row_min;
    cv::Mat roi_rgb565(roi_h, roi_w, CV_8UC2);
    for (int16_t r = 0; r < roi_h; r++)
    {
        memcpy(roi_rgb565.ptr(r), rgb_image_ptr + (row_min + r) * UVC_WIDTH + col_min, roi_w * 2);
    }
    // 颜色空间转换
    static cv::Mat roi_bgr, hsv;
    cv::cvtColor(roi_rgb565, roi_bgr, cv::COLOR_BGR5652BGR);
    cv::cvtColor(roi_bgr, hsv, cv::COLOR_BGR2HSV);
    // 绿色HSV阈值过滤
    // H: 35-77, S: 43-255, V: 46-255
    static cv::Mat green_mask;
    cv::inRange(hsv, cv::Scalar(35, 43, 46), cv::Scalar(77, 255, 255), green_mask);
    // 形态学操作
    static cv::Mat kernel = cv::getStructuringElement(cv::MORPH_RECT, cv::Size(3, 3));
    cv::morphologyEx(green_mask, green_mask, cv::MORPH_OPEN, kernel, cv::Point(-1, -1), 1);
    cv::morphologyEx(green_mask, green_mask, cv::MORPH_CLOSE, kernel, cv::Point(-1, -1), 1);
    // 查找轮廓,找出面积最大的绿色块
    static std::vector<std::vector<cv::Point>> contours;
    contours.clear();
    cv::findContours(green_mask, contours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
    float max_area = 0.0f; // 记录当前帧找到的最大面积
    for (size_t i = 0; i < contours.size(); ++i)
    {
        float area = cv::contourArea(contours[i]);
        if (area < MIN_AREA) 
        {
            continue; // 过滤掉太小的噪点
        }
        if (area > max_area)
        {
            max_area = area;
        }
    }
    return max_area;
}
//=================================================== 色块识别 =================================================

//=================================================== 模型识别 =================================================
#if MODEL_SELECTION == 2 && NCNN_OUTPUT_CLASS_NUM == 6
namespace
{
enum ModelMajorClass : uint8_t
{
    ModelMajorWeapon = 0,
    ModelMajorSupplies,
    ModelMajorVehicle,
    ModelMajorCount
};

constexpr float kModelSingleScore = 0.90f;
constexpr float kModelSingleMargin = 0.45f;
constexpr float kModelTwoFrameScore = 1.10f;
constexpr float kModelTwoFrameMargin = 0.30f;
constexpr float kModelThreeFrameAverage = 0.45f;
constexpr float kModelThreeFrameMargin = 0.25f;
constexpr int kModelDecisionMaxFrames = 3;
constexpr int kModelDecisionResetGapMs = 80;

struct ModelMajorDecisionState
{
    float score_sum[ModelMajorCount] = {0.0f, 0.0f, 0.0f};
    uint8_t top_votes[ModelMajorCount] = {0, 0, 0};
    int frame_count = 0;
    std::chrono::steady_clock::time_point last_frame;

    void reset()
    {
        memset(score_sum, 0, sizeof(score_sum));
        memset(top_votes, 0, sizeof(top_votes));
        frame_count = 0;
        last_frame = std::chrono::steady_clock::time_point();
    }
};

const char *model_major_name(int major)
{
    switch (major)
    {
    case ModelMajorWeapon: return "Weapon";
    case ModelMajorSupplies: return "Supplies";
    case ModelMajorVehicle: return "Vehicle";
    default: return "Unknown";
    }
}

uint8_t model_major_to_type(int major)
{
    switch (major)
    {
    case ModelMajorWeapon: return 1;
    case ModelMajorSupplies: return 2;
    case ModelMajorVehicle: return 3;
    default: return 3;
    }
}

void model_best_two(const float *scores, int *best_class,
                    float *best_score, float *second_score)
{
    *best_class = 0;
    *best_score = scores[0];
    *second_score = 0.0f;
    for (int i = 1; i < ModelMajorCount; ++i)
    {
        if (scores[i] > *best_score)
        {
            *second_score = *best_score;
            *best_score = scores[i];
            *best_class = i;
        }
        else if (scores[i] > *second_score)
        {
            *second_score = scores[i];
        }
    }
}

void model_current_major_scores(float *scores)
{
    scores[ModelMajorWeapon] =
        Active_classifier.getClassProbability(Firearms) +
        Active_classifier.getClassProbability(Explosive);
    scores[ModelMajorSupplies] =
        Active_classifier.getClassProbability(First_Aid_Kit) +
        Active_classifier.getClassProbability(Telescope);
    scores[ModelMajorVehicle] =
        Active_classifier.getClassProbability(Armoured) +
        Active_classifier.getClassProbability(Ambulance);
}
} // namespace
#endif

/**
 * @brief 搜索模型
 * @param void
 * @return void
 * @note 搜索模型，返回其类型
 * @author YuYu、毛线
 */
void detect_model(void)
{
    // 模型识别
    #if MODEL_TESTING == 1
    static int16_t i = 0;
    i++;
    if(i >= 2)
    {
        model_type = 2;
        DetourChainProfiler::mark_model_decide(model_type, i, "testing");
        printf("model type: %d\n", model_type);
    }
    if(i >= 4) // 假设0.03s识别完模型
    {
        // classifier.resetMajorityFilter(); // 清除滤波器状态，避免误判持续影响后续识别(静态测试保持注释状态,车辆动态识别时启用)
        i = 0;
    }
    #elif MODEL_SELECTION == 2 && NCNN_OUTPUT_CLASS_NUM == 6
    static ModelMajorDecisionState decision;
    auto now = std::chrono::steady_clock::now();
    if (decision.frame_count > 0)
    {
        long long gap_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            now - decision.last_frame).count();
        if (gap_ms > kModelDecisionResetGapMs)
            decision.reset();
    }
    decision.last_frame = now;

    float frame_scores[ModelMajorCount] = {0.0f, 0.0f, 0.0f};
    model_current_major_scores(frame_scores);

    int frame_best = 0;
    float frame_best_score = 0.0f;
    float frame_second_score = 0.0f;
    model_best_two(frame_scores, &frame_best,
                   &frame_best_score, &frame_second_score);

    for (int i = 0; i < ModelMajorCount; ++i)
        decision.score_sum[i] += frame_scores[i];
    if (decision.top_votes[frame_best] < 255)
        decision.top_votes[frame_best]++;
    decision.frame_count++;

    int cumulative_best = 0;
    float cumulative_best_score = 0.0f;
    float cumulative_second_score = 0.0f;
    model_best_two(decision.score_sum, &cumulative_best,
                   &cumulative_best_score, &cumulative_second_score);
    float frame_margin = frame_best_score - frame_second_score;
    float cumulative_margin = cumulative_best_score - cumulative_second_score;

    printf("[MODEL FRAME] n=%d raw=%s(%.2f) major=W%.2f/S%.2f/V%.2f top=%s margin=%.2f\n",
           decision.frame_count,
           Active_classifier.getPredictionLabel(),
           Active_classifier.getPredictionConfidence(),
           frame_scores[ModelMajorWeapon],
           frame_scores[ModelMajorSupplies],
           frame_scores[ModelMajorVehicle],
           model_major_name(frame_best), frame_margin);

    bool single = decision.frame_count == 1 &&
                  frame_best_score >= kModelSingleScore &&
                  frame_margin >= kModelSingleMargin;
    bool agree_two = decision.frame_count == 2 &&
                     decision.top_votes[cumulative_best] == 2 &&
                     cumulative_best_score >= kModelTwoFrameScore &&
                     cumulative_margin >= kModelTwoFrameMargin;
    bool resolve_three = decision.frame_count >= kModelDecisionMaxFrames &&
                         decision.top_votes[cumulative_best] >= 2 &&
                         cumulative_best_score / (float)decision.frame_count >=
                             kModelThreeFrameAverage &&
                         cumulative_margin >= kModelThreeFrameMargin;
    bool failed_three = decision.frame_count >= kModelDecisionMaxFrames &&
                        !resolve_three;

    if (single || agree_two || resolve_three || failed_three)
    {
        const char *reason = single ? "single" :
                             (agree_two ? "agree2" :
                              (resolve_three ? "resolve3" : "failed3"));
        int decided_major = failed_three ? ModelMajorVehicle : cumulative_best;
        int decided_frames = decision.frame_count;
        float decided_score = decision.score_sum[decided_major];
        float decided_margin = failed_three ? 0.0f : cumulative_margin;

        model_type = model_major_to_type(decided_major);
        DetourChainProfiler::mark_model_decide(
            model_type, decided_frames, reason);
        printf("model output(%s): major=%s score=%.2f margin=%.2f frames=%d | model type: %d\n",
               reason, model_major_name(decided_major), decided_score,
               decided_margin, decided_frames, model_type);

        decision.reset();
        Active_classifier.resetMajorityFilter();
    }
    #else
    // TFLite/3类后端没有六小类概率，保留直接大类映射。
    int prediction_index = Active_classifier.getPredictionIndex();
    switch (prediction_index)
    {
    case Weapon:
        model_type = DETOUR_TURN_LEFT;
        break;
    case Supplies:
        model_type = DETOUR_TURN_RIGHT;
        break;
    case Vehicle:
    default:
        model_type = DETOUR_STRAIGHT;
        break;
    }
    printf("model output(single): %s (%.2f) | model type: %d\n",
           Active_classifier.getPredictionLabel(),
           Active_classifier.getPredictionConfidence(), model_type);
    Active_classifier.resetMajorityFilter();
    #endif
}

/**
 * @brief 初始化多数投票滤波器
 * @param window_size 滑动窗口大小
 * @param max_classes 类别总数（假设类别ID从0到max_classes-1）
 * @return MajorityVoteFilter* 多数投票滤波器指针
 * @note 初始化多数投票滤波器，用于对模型识别结果进行滑动窗口滤波
 * @author 毛线
 */
MajorityVoteFilter* majority_vote_init(int16_t window_size, int16_t max_classes)
{
    if (window_size <= 0 || max_classes <= 0)
    {
        return nullptr;
    }
    MajorityVoteFilter *filter = (MajorityVoteFilter*)malloc(sizeof(MajorityVoteFilter));
    if (!filter) 
    {
        return nullptr;
    }
    // 初始化窗口
    filter->window_size = window_size;
    filter->max_classes = max_classes;
    filter->history = (int16_t*)calloc(window_size, sizeof(int16_t));
    filter->counts = (int16_t*)calloc(max_classes, sizeof(int16_t));
    filter->head = 0;
    filter->filled = 0;
    // 初始化计数数组
    if (!filter->history || !filter->counts)
    {
        free(filter->history);
        free(filter->counts);
        free(filter);
        return nullptr;
    }
    return filter;
}

/**
 * @brief 释放多数投票滤波器资源
 * @param filter 多数投票滤波器指针
 * @return void
 * @note 释放多数投票滤波器占用的内存资源
 * @author 毛线
 */
void majority_vote_free(MajorityVoteFilter *filter)
{
    if (filter)
    {
        free(filter->history);
        free(filter->counts);
        free(filter);
    }
}

/**
 * @brief 更新多数投票滤波器
 * @param filter 多数投票滤波器指针
 * @param class_id 类别ID（0到max_classes-1）
 * @return int 更新后的多数投票结果（0到max_classes-1）
 * @note 更新多数投票滤波器，根据当前类别ID更新窗口内的统计信息
 * @author 毛线
 */
int16_t majority_vote_update(MajorityVoteFilter *filter, int16_t class_id)
{
    if (!filter || class_id < 0 || class_id >= filter->max_classes)
    {
        return -1;
    }
    // 如果窗口已满，先移除将要被覆盖的旧类别
    if (filter->filled == filter->window_size)
    {
        int16_t old_class = filter->history[filter->head];
        filter->counts[old_class]--;
    } 
    else
    {
        filter->filled++;
    }
    // 插入新类别
    filter->history[filter->head] = class_id;
    filter->counts[class_id]++;
    filter->head = (filter->head + 1) % filter->window_size;
    // 统计当前窗口中出现次数最多的类别
    int16_t best_class = 0;
    int16_t best_count = 0;
    for (int16_t i = 0; i < filter->max_classes; i++)
    {
        if (filter->counts[i] > best_count)
        {
            best_count = filter->counts[i];
            best_class = i;
        }
    }
    return best_class;
}

/**
 * @brief 获取当前多数投票结果（不更新窗口）
 * @param filter 多数投票滤波器指针
 * @return int16_t 当前多数投票结果（0到max_classes-1）
 * @note 获取当前多数投票结果，不更新窗口内的统计信息
 * @author 毛线
 */
int16_t majority_vote_get(MajorityVoteFilter *filter)
{
    if (!filter) 
    {
        return -1;
    }
    int16_t best_class = 0;
    int16_t best_count = 0;
    for (int16_t i = 0; i < filter->max_classes; i++)
    {
        if (filter->counts[i] > best_count)
        {
            best_count = filter->counts[i];
            best_class = i;
        }
    }
    return best_class;
}

/**
 * @brief 从全帧BGR图像中根据色块坐标计算并裁剪ROI
 * @param src_bgr   源图像（BGR格式，全帧）
 * @param roi_img   输出参数，裁剪出的ROI图像
 * @param roi_rect  输出参数，计算出的ROI矩形
 * @return bool 是否成功提取ROI
 * @note 基于detect_red_block()输出的全局色块坐标和陀螺仪数据动态调整ROI区域
 * @author 毛线
 */
bool get_model_roi(cv::Mat& src_bgr, cv::Mat& roi_img, cv::Rect& roi_rect,
                   bool draw_result, cv::Mat* warped_symbol_roi)
{
    ModelChainProfiler::set_roi_result(ModelRoiResult::NotRun);
    auto roi_start = std::chrono::high_resolution_clock::now();
    auto update_roi_time = [&]()
    {
        auto roi_end = std::chrono::high_resolution_clock::now();
        red_roi_time_us =
            std::chrono::duration_cast<std::chrono::microseconds>(roi_end - roi_start).count();
        red_chain_time_us = red_detect_time_us + red_roi_time_us;
    };
    auto finish_roi = [&](ModelRoiResult result)
    {
        ModelChainProfiler::set_roi_result(result);
        update_roi_time();
        return result == ModelRoiResult::Success;
    };
    static float smooth_top_width = 0.0f;
    static float smooth_roi_height = 0.0f;
    static bool smooth_top_valid = false;
    // 方向向量时域平滑：抑制四边形帧间抖动导致的 ROI 顶部左右晃动
    // up_dir/side_dir 的角度误差会被 roi_height/width 放大数十倍到顶部角点
    static cv::Point2f smooth_up_dir(0.0f, -1.0f);
    static cv::Point2f smooth_side_dir(1.0f, 0.0f);
    static cv::Point2f smooth_bottom_center(0.0f, 0.0f);
    static bool smooth_geo_valid = false;
    static std::chrono::steady_clock::time_point last_roi_call;
    auto roi_call_now = std::chrono::steady_clock::now();
    bool reset_roi_tracking =
        last_roi_call.time_since_epoch().count() != 0 &&
        std::chrono::duration_cast<std::chrono::milliseconds>(
            roi_call_now - last_roi_call).count() > kModelRoiTrackingResetGapMs;
    last_roi_call = roi_call_now;
    if (reset_roi_tracking)
    {
        smooth_top_width = 0.0f;
        smooth_roi_height = 0.0f;
        smooth_top_valid = false;
        smooth_up_dir = cv::Point2f(0.0f, -1.0f);
        smooth_side_dir = cv::Point2f(1.0f, 0.0f);
        smooth_bottom_center = cv::Point2f(0.0f, 0.0f);
        smooth_geo_valid = false;
    }
    auto safe_normalize =
        [](const cv::Point2f& vec, const cv::Point2f& fallback) -> cv::Point2f
    {
        float n = cv::norm(vec);
        if (n < 1e-4f) return fallback;
        return vec * (1.0f / n);
    };
    roi_img.release();
    if (warped_symbol_roi != nullptr)
    {
        warped_symbol_roi->release();
    }
    roi_rect = cv::Rect();
    if (!Red.found)
    {
        smooth_top_valid = false;
        smooth_geo_valid = false;
        return finish_roi(ModelRoiResult::NoFormalRed);
    }

    cv::Point2f upper_left, upper_right, lower_right, lower_left;
    if (Red.quad_valid)
    {
        upper_left = Red.quad[0];
        upper_right = Red.quad[1];
        lower_right = Red.quad[2];
        lower_left = Red.quad[3];
    }
    else
    {
        cv::Point2f ordered[4];
        order_rotated_rect_quad(Red.rotated_box, ordered);
        upper_left = ordered[0];
        upper_right = ordered[1];
        lower_right = ordered[2];
        lower_left = ordered[3];
    }

    // 红块上边朝图案区延长，下边仅轻微回收，尽量减少底部背景进入透视结果。
    cv::Point2f upper_mid = (upper_left + upper_right) * 0.5f;
    cv::Point2f lower_mid = (lower_left + lower_right) * 0.5f;
    cv::Point2f up_dir = upper_mid - lower_mid;
    float red_height = cv::norm(up_dir);
    if (red_height < 1.0f)
    {
        return finish_roi(ModelRoiResult::RedHeight);
    }

    up_dir /= red_height;
    cv::Point2f top_edge_vec = upper_right - upper_left;
    float top_edge_width = cv::norm(top_edge_vec);
    if (top_edge_width < 1.0f)
    {
        return finish_roi(ModelRoiResult::RedWidth);
    }
    cv::Point2f bottom_edge_vec = lower_right - lower_left;
    float bottom_edge_width = cv::norm(bottom_edge_vec);
    if (bottom_edge_width < 1.0f) bottom_edge_width = top_edge_width;

    cv::Point2f side_dir = safe_normalize(top_edge_vec + bottom_edge_vec,
                                          safe_normalize(top_edge_vec, cv::Point2f(1.0f, 0.0f)));

    // ---- 方向向量时域平滑：角度噪声被投影距离放大，是 ROI 顶部晃动的主因 ----
    if (smooth_geo_valid)
    {
        // dot 越大 → 方向变化越小 → alpha 越小(强平滑)；dot 越小 → alpha 越大(快速响应)
        float up_dot   = std::abs(up_dir.dot(smooth_up_dir));
        float side_dot = std::abs(side_dir.dot(smooth_side_dir));
        float min_dot  = std::min(up_dot, side_dot);
        // [可调] 基础平滑强度与响应速度
        const float MODEL_ROI_DIR_SMOOTH_BASE  = 0.15f;  // dot≈1 时的 alpha (越小越平滑)
        const float MODEL_ROI_DIR_SMOOTH_GAIN  = 3.00f;  // 方向变化放大系数 (越大响应越快)
        float dir_alpha = std::clamp(MODEL_ROI_DIR_SMOOTH_BASE + (1.0f - min_dot) * MODEL_ROI_DIR_SMOOTH_GAIN,
                                     0.12f, 0.65f);
        smooth_up_dir = safe_normalize(
            smooth_up_dir * (1.0f - dir_alpha) + up_dir * dir_alpha, up_dir);
        smooth_side_dir = safe_normalize(
            smooth_side_dir * (1.0f - dir_alpha) + side_dir * dir_alpha, side_dir);
    }
    else
    {
        smooth_up_dir = up_dir;
        smooth_side_dir = side_dir;
    }
    up_dir   = smooth_up_dir;
    side_dir = smooth_side_dir;

    float red_top_width = 0.5f * (top_edge_width + bottom_edge_width);
    // 以 -90 度为近似正视基准，转向越大只做轻度模板放大，不再让 ROI 结构随多路观测联动漂移。
    float angle_error = Red.angle + 90.0f;
    if (angle_error > 90.0f) angle_error -= 180.0f;
    if (angle_error < -90.0f) angle_error += 180.0f;
    float angle_ratio = std::min(1.0f, std::fabs(angle_error) / 60.0f);
    float skew_ratio = std::min(1.0f, std::fabs(up_dir.x));
    float far_ratio_h = std::clamp((12.0f - red_height) / 8.0f, 0.0f, 1.0f);
    float far_ratio_a = std::clamp((260.0f - Red.area) / 180.0f, 0.0f, 1.0f);
    float far_ratio_w = std::clamp((20.0f - red_top_width) / 10.0f, 0.0f, 1.0f);
    float far_ratio = std::max(std::max(far_ratio_h, far_ratio_a), far_ratio_w);
    float curve_ratio = std::max(angle_ratio, skew_ratio);

    float panel_height = 0.0f;
    if (Red.panel_valid)
    {
        cv::Point2f panel_tl = Red.panel_quad[0];
        cv::Point2f panel_tr = Red.panel_quad[1];
        panel_height = std::max(std::max(0.0f, (panel_tl - upper_left).dot(up_dir)),
                                std::max(0.0f, (panel_tr - upper_right).dot(up_dir)));
    }

    // 简化模板：底边只做左右微扩和轻微上抬，图象区整体由少量固定模板参数决定。
    float bottom_pad = std::clamp(red_top_width * (0.050f + 0.010f * far_ratio), 0.6f, 2.2f);
    float anchor_lift = std::clamp(0.25f + 0.35f * far_ratio, 0.2f, 0.9f);
    cv::Point2f bottom_left_anchor = upper_left - side_dir * bottom_pad + up_dir * anchor_lift;
    cv::Point2f bottom_right_anchor = upper_right + side_dir * bottom_pad + up_dir * anchor_lift;
    float bottom_width = cv::norm(bottom_right_anchor - bottom_left_anchor);
    if (bottom_width < 1.0f)
    {
        return finish_roi(ModelRoiResult::AnchorWidth);
    }

    // 符号区高度自适应：直道时符号紧贴红条上方，弯道时透视拉伸需要更多高度
    const float MODEL_ROI_HEIGHT_STRAIGHT = 0.10f;  // 直道高度倍率
    const float MODEL_ROI_HEIGHT_CURVE   = 2.10f;   // 弯道高度倍率
    float height_mult = MODEL_ROI_HEIGHT_STRAIGHT
                      + (MODEL_ROI_HEIGHT_CURVE - MODEL_ROI_HEIGHT_STRAIGHT) * curve_ratio;

    // far_ratio 对高度的影响也随 curve_ratio 缩放：直道几乎不加，弯道保持充分补偿
    float far_height_factor = 0.02f + 0.18f * curve_ratio;
    float top_margin_px     = 0.5f + 0.5f * far_ratio * (0.2f + 0.8f * curve_ratio);
    float roi_height_meas = red_height * (height_mult + far_height_factor * far_ratio) + top_margin_px;
    if (panel_height > 2.0f)
    {
        float panel_target_height = panel_height + 1.2f + top_margin_px * 0.25f;
        roi_height_meas = std::max(roi_height_meas, panel_target_height);
    }
    // clamp 上限也随 curve_ratio 缩放：直道紧上限，弯道宽上限
    float clamp_upper_margin = 0.20f + 0.50f * curve_ratio;
    roi_height_meas = std::clamp(roi_height_meas,
                                 red_height * (height_mult - 0.20f) + top_margin_px * 0.40f,
                                 red_height * (height_mult + clamp_upper_margin + 0.12f * far_ratio) + top_margin_px);
    roi_height_meas = std::max(roi_height_meas, kModelRoiMinSourceHeight);

    float top_expand = bottom_width * (0.015f + 0.020f * far_ratio + 0.030f * curve_ratio);
    float top_width_meas = std::clamp(bottom_width + top_expand * 2.0f,
                                      bottom_width,
                                      bottom_width * (1.16f + 0.04f * far_ratio));
    if (smooth_top_valid)
    {
        float width_change = std::fabs(top_width_meas - smooth_top_width) / std::max(1.0f, smooth_top_width);
        float height_change = std::fabs(roi_height_meas - smooth_roi_height) / std::max(1.0f, smooth_roi_height);
        float alpha_size = std::clamp(0.12f + 0.55f * std::max(width_change, height_change) / 0.12f,
                                      0.10f, 0.72f);
        smooth_roi_height = smooth_roi_height * (1.0f - alpha_size) + roi_height_meas * alpha_size;
        smooth_top_width = smooth_top_width * (1.0f - alpha_size) + top_width_meas * alpha_size;
    }
    else
    {
        smooth_roi_height = roi_height_meas;
        smooth_top_width = top_width_meas;
        smooth_top_valid = true;
    }
    smooth_roi_height = std::max(smooth_roi_height, kModelRoiMinSourceHeight);

    if (curve_ratio < 0.18f)
    {
        smooth_top_width = smooth_top_width * 0.18f + bottom_width * 0.82f;
    }

    cv::Point2f bottom_center = (bottom_left_anchor + bottom_right_anchor) * 0.5f;
    // 锚点时域平滑：抑制底部参考点的帧间抖动
    if (smooth_geo_valid)
    {
        float center_move = cv::norm(bottom_center - smooth_bottom_center);
        float pos_alpha = std::clamp(0.18f + center_move * 0.15f, 0.12f, 0.60f);
        smooth_bottom_center = smooth_bottom_center * (1.0f - pos_alpha) + bottom_center * pos_alpha;
        bottom_center = smooth_bottom_center;
    }
    else
    {
        smooth_bottom_center = bottom_center;
        smooth_geo_valid = true;
    }
    cv::Point2f top_center = bottom_center + up_dir * smooth_roi_height;
    cv::Point2f src_bottom_left = bottom_left_anchor;
    cv::Point2f src_bottom_right = bottom_right_anchor;
    cv::Point2f src_top_left = top_center - side_dir * (smooth_top_width * 0.5f);
    cv::Point2f src_top_right = top_center + side_dir * (smooth_top_width * 0.5f);

    // 高度不足时扩展原图中红条上方的真实符号区，而不是只放大透视输出画布。
    auto required_top_growth = [&](const cv::Point2f& top, const cv::Point2f& bottom)
    {
        cv::Point2f side = top - bottom;
        float length = cv::norm(side);
        if (length >= kModelRoiMinSourceHeight)
            return 0.0f;

        // |side + up_dir * grow| = min_height 的正根，up_dir 已归一化。
        float projection = side.dot(up_dir);
        float radicand = projection * projection +
                         kModelRoiMinSourceHeight * kModelRoiMinSourceHeight -
                         length * length;
        return -projection + std::sqrt(std::max(0.0f, radicand));
    };
    float grow = std::max(required_top_growth(src_top_left, src_bottom_left),
                          required_top_growth(src_top_right, src_bottom_right));
    if (grow > 0.0f)
    {
        grow += 0.5f;
        src_top_left += up_dir * grow;
        src_top_right += up_dir * grow;
    }
    cv::Point2f src_pts[4] = {
        src_top_left,
        src_top_right,
        src_bottom_right,
        src_bottom_left
    };

// 透视矫正路径（USE_PERSPECTIVE_CORRECT=1 始终启用）
    // ---- 透视矫正路径 ----
    float dst_width  = std::max(cv::norm(src_pts[1] - src_pts[0]), cv::norm(src_pts[2] - src_pts[3]));
    float dst_height = cv::max(cv::norm(src_pts[0] - src_pts[3]), cv::norm(src_pts[1] - src_pts[2]));
    dst_width  = std::min(dst_width,  200.0f);
    dst_height = std::min(dst_height, 300.0f);
    if (dst_width < 10.0f)
    {
        return finish_roi(ModelRoiResult::WarpWidth);
    }
    if (dst_height < 10.0f)
    {
        return finish_roi(ModelRoiResult::WarpHeight);
    }

    int iw = static_cast<int>(dst_width);
    int ih = static_cast<int>(dst_height);

    cv::Point2f dst_pts[4] = {
        cv::Point2f(0.0f, 0.0f),
        cv::Point2f(dst_width - 1.0f, 0.0f),
        cv::Point2f(dst_width - 1.0f, dst_height - 1.0f),
        cv::Point2f(0.0f, dst_height - 1.0f)
    };

    float min_x = std::min({src_pts[0].x, src_pts[1].x, src_pts[2].x, src_pts[3].x});
    float max_x = std::max({src_pts[0].x, src_pts[1].x, src_pts[2].x, src_pts[3].x});
    float min_y = std::min({src_pts[0].y, src_pts[1].y, src_pts[2].y, src_pts[3].y});
    float max_y = std::max({src_pts[0].y, src_pts[1].y, src_pts[2].y, src_pts[3].y});

    int pad = 5 + static_cast<int>(std::lround(6.0f * angle_ratio + 5.0f * far_ratio)) + MODEL_ROI_EXTRA_PAD;
    int crop_x = std::max(0, static_cast<int>(std::floor(min_x)) - pad);
    int crop_y = std::max(0, static_cast<int>(std::floor(min_y)) - pad);
    int crop_w = std::min(src_bgr.cols - crop_x, static_cast<int>(std::ceil(max_x - min_x)) + pad * 2);
    int crop_h = std::min(src_bgr.rows - crop_y, static_cast<int>(std::ceil(max_y - min_y)) + pad * 2);
    if (crop_w <= 0 || crop_h <= 0)
    {
        return finish_roi(ModelRoiResult::Crop);
    }

    cv::Mat crop_img = src_bgr(cv::Rect(crop_x, crop_y, crop_w, crop_h));
    cv::Point2f crop_src[4];
    for (int i = 0; i < 4; i++)
    {
        crop_src[i].x = src_pts[i].x - crop_x;
        crop_src[i].y = src_pts[i].y - crop_y;
    }
    cv::Mat perspective_mat = cv::getPerspectiveTransform(crop_src, dst_pts);
    cv::warpPerspective(crop_img, roi_img, perspective_mat,
                        cv::Size(iw, ih),
                        MODEL_ROI_WARP_INTERP, cv::BORDER_CONSTANT, cv::Scalar(0, 0, 0));

    int symbol_bottom = find_symbol_bottom_hybrid(
        roi_img, perspective_mat, upper_left, upper_right,
        crop_x, crop_y, ih, far_ratio);
    if (symbol_bottom < 4)
    {
        return finish_roi(ModelRoiResult::SymbolBottom);
    }
    cv::Mat symbol_roi = roi_img(cv::Range(0, symbol_bottom), cv::Range::all()).clone();
    finalize_model_symbol_roi(symbol_roi, roi_img, warped_symbol_roi);

    // 将实际送入分类器的顶部符号区反投影回原图，并输出其外接矩形。
    cv::Point2f cls_warped[4] = {
        {0.0f, 0.0f}, {(float)iw - 1, 0.0f},
        {(float)iw - 1, (float)symbol_bottom - 1}, {0.0f, (float)symbol_bottom - 1}};
    cv::Mat inv_M;
    if (cv::invert(perspective_mat, inv_M) <= 0.0)
    {
        roi_img.release();
        return finish_roi(ModelRoiResult::InverseTransform);
    }
    std::vector<cv::Point2f> cls_warped_vec(cls_warped, cls_warped + 4);
    std::vector<cv::Point2f> cls_crop_vec;
    cv::perspectiveTransform(cls_warped_vec, cls_crop_vec, inv_M);
    std::vector<cv::Point2f> cls_src_vec;
    cls_src_vec.reserve(4);
    for (const auto& pt : cls_crop_vec)
    {
        cls_src_vec.emplace_back(pt.x + crop_x, pt.y + crop_y);
    }
    roi_rect = cv::boundingRect(cls_src_vec);
    roi_rect &= cv::Rect(0, 0, src_bgr.cols, src_bgr.rows);
    if (roi_rect.area() <= 0)
    {
        roi_img.release();
        roi_rect = cv::Rect();
        return finish_roi(ModelRoiResult::OutputRect);
    }

    // ---- 逆透视：分类区4角点映射回原图 → 画绿框 ----
    if (draw_result)
    {
        cv::Point src_pts_int[4];
        for (int i = 0; i < 4; i++)
            src_pts_int[i] = cv::Point((int)src_pts[i].x, (int)src_pts[i].y);
        cv::polylines(src_bgr,
            std::vector<std::vector<cv::Point>>{{src_pts_int[0], src_pts_int[1], src_pts_int[2], src_pts_int[3]}},
            true, cv::Scalar(0, 255, 255), 1);
        cv::putText(src_bgr, "SRC ROI",
            cv::Point(src_pts_int[0].x, std::max(10, src_pts_int[0].y - 6)),
            cv::FONT_HERSHEY_SIMPLEX, 0.4, cv::Scalar(0, 255, 255), 1);

        cv::Point pts_int[4];
        for (int i = 0; i < 4; i++)
            pts_int[i] = cv::Point((int)cls_src_vec[i].x,
                                   (int)cls_src_vec[i].y);
        cv::polylines(src_bgr,
            std::vector<std::vector<cv::Point>>{{pts_int[0], pts_int[1], pts_int[2], pts_int[3]}},
            true, cv::Scalar(0, 255, 0), 2);
        cv::putText(src_bgr, "ROI 48x48",
            cv::Point(pts_int[0].x, std::max(10, pts_int[0].y - 5)),
            cv::FONT_HERSHEY_SIMPLEX, 0.4, cv::Scalar(0, 255, 0), 1);
    }

    if (roi_img.empty())
    {
        return finish_roi(ModelRoiResult::OutputEmpty);
    }
    if (roi_img.rows * roi_img.cols <= ROI_MIN_AREA)
    {
        return finish_roi(ModelRoiResult::OutputSmall);
    }

    return finish_roi(ModelRoiResult::Success);
}
//=================================================== 模型识别 =================================================

//=================================================== tensorflow =================================================
/**
 * @brief 初始化TFLite相机分类器
 * @param void
 * @return void
 * @note 初始化TFLite相机分类器，加载模型并配置解释器
 * @author 毛线
 */
TFLiteCameraClassifier::TFLiteCameraClassifier()
    : model_(nullptr),
      resolver_(),
      interpreter_(nullptr),          // 初始化为空指针
      frame_count_(0),
      first_frame_logged_(false),
      last_inference_time_us_(0),
      max_index_(-1),
      max_confidence_(0.0f),
      is_quantized_(false),
      input_scale_(1.0f),
      input_zero_point_(0),
      output_scale_(1.0f),
      output_zero_point_(0),
      majority_filter_(nullptr)
{

}

/**
 * @brief 释放TFLite相机分类器资源
 * @param void
 * @return void
 * @note 释放TFLite相机分类器占用的内存资源
 * @author 毛线
 */
TFLiteCameraClassifier::~TFLiteCameraClassifier()
{
    delete interpreter_;  // 释放内存
    if (majority_filter_)
    {
        majority_vote_free(majority_filter_);
        majority_filter_ = nullptr;
    }
}

/**
 * @brief 初始化TFLite相机分类器
 * @param uvc 摄像头对象指针
 * @return bool 是否初始化成功
 * @note 初始化TFLite相机分类器，加载模型并配置解释器
 * @author 毛线
 */
bool TFLiteCameraClassifier::init(zf_device_uvc* uvc)
{
    uvc_ptr_ = uvc;   // 保存指针
    if (uvc_ptr_ == nullptr)
    {
        return false;
    }
    RegisterDebugLogCallback(debug_log_printf_callback);
    tflite::InitializeTarget();
    model_ = tflite::GetModel(loong_cnn_model_simple_tflite);
    if (model_->version() != TFLITE_SCHEMA_VERSION)
    {
        printf("TFLITE: 模型版本不匹配！\n");
        return false;
    }
    majority_filter_ = majority_vote_init(MAJORITY_FILTER_SIZE, TFLITE_OUTPUT_CLASS_NUM);
    if (!majority_filter_)
    {
        printf("TFLITE: 多数投票滤波器初始化失败\n");
        return false;
    }
    // 添加算子
    resolver_.AddConv2D();
    resolver_.AddDepthwiseConv2D();
    resolver_.AddMaxPool2D();
    resolver_.AddFullyConnected();
    resolver_.AddRelu6();
    resolver_.AddSoftmax();
    resolver_.AddReshape();
    resolver_.AddShape();
    resolver_.AddSlice();
    resolver_.AddQuantize();
    resolver_.AddDequantize();
    resolver_.AddCast();
    resolver_.AddSqueeze();
    resolver_.AddExpandDims();
    resolver_.AddConcatenation();
    resolver_.AddTranspose();
    resolver_.AddStridedSlice();
    resolver_.AddPack();
    resolver_.AddMean();
    // 创建解释器
    interpreter_ = new tflite::MicroInterpreter(model_, resolver_, tensor_arena_, TENSOR_ARENA_SIZE);
    if (interpreter_ == nullptr)
    {
        printf("TFLITE: 解释器创建失败！\n");
        return false;
    }
    if (interpreter_->AllocateTensors() != kTfLiteOk)
    {
        printf("TFLITE: 分配张量失败, 张量空间太小!\n");
        return false;
    }
    // 检测输入张量类型，保存量化参数
    TfLiteTensor* input_tensor = interpreter_->input(0);
    TfLiteTensor* output_tensor = interpreter_->output(0);
    if (input_tensor->type == kTfLiteInt8) 
    {
        is_quantized_ = true;
        input_scale_ = input_tensor->params.scale;
        input_zero_point_ = input_tensor->params.zero_point;
        output_scale_ = output_tensor->params.scale;
        output_zero_point_ = output_tensor->params.zero_point;
        printf("TFLITE: 模型量化: int8, input scale=%.6f zp=%d, output scale=%.6f zp=%d\n",
               input_scale_, input_zero_point_, output_scale_, output_zero_point_);
    } else {
        is_quantized_ = false;
        printf("TFLITE: 模型量化: float32\n");
    }
    printf("===== TFLITE模型初始化成功 =====\n");
    return true;
}

/**
 * @brief 捕获一帧图像
 * @param void
 * @return bool 是否捕获成功
 * @note 从摄像头捕获一帧图像，返回是否成功
 * @author 毛线
 */
bool TFLiteCameraClassifier::captureFrame()
{
    ModelChainProfiler::set_roi_result(ModelRoiResult::NotRun);
    if (uvc_ptr_ == nullptr)
    {
        ModelChainProfiler::set_roi_result(ModelRoiResult::NotReady);
        return false;
    }

#if CAMERA_MODEL_USE_BGR_DIRECT
    // 纯 BGR 路径: 绕过 BGR565 精度损失 (8bit/通道 → 8bit/通道, 无损)
    if (camera.get_frame_bgr(src_img_) != 0)
    {
        printf("TFLITE第%d帧:图像为空 (BGR直通)\n", frame_count_ + 1);
        ModelChainProfiler::set_roi_result(ModelRoiResult::FrameUnavailable);
        return false;
    }
#else
    // BGR565 路径: BGR565(5-6-5bit) → BGR(8bit) 精度损失 (兼容旧逻辑)
    if (rgb_image_ptr == nullptr)
    {
        ModelChainProfiler::set_roi_result(ModelRoiResult::FrameUnavailable);
        return false;
    }

    cv::Mat rgb565_img(UVC_HEIGHT, UVC_WIDTH, CV_8UC2, rgb_image_ptr);
    cv::cvtColor(rgb565_img, src_img_, cv::COLOR_BGR5652BGR);
    if (src_img_.empty())
    {
        printf("TFLITE第%d帧:图像为空\n", frame_count_ + 1);
        ModelChainProfiler::set_roi_result(ModelRoiResult::FrameUnavailable);
        return false;
    }
#endif
    // 提取ROI区域
    if (!get_model_roi(src_img_, roi_img_, roi_rect_, false, &warped_symbol_img_))
    {
        return false;
    }
    frame_count_++;
    return true;
}

bool TFLiteCameraClassifier::save_current_roi_jpg(const char *path, int quality) const
{
#if ENABLE_MODEL_OUTPUT_JPG == 0 || ENABLE_MODEL_ROI_JPG == 0
    (void)path;
    (void)quality;
    printf("[MODEL ROI] 保存已禁用: ENABLE_MODEL_OUTPUT_JPG=%d ENABLE_MODEL_ROI_JPG=%d\n",
           ENABLE_MODEL_OUTPUT_JPG, ENABLE_MODEL_ROI_JPG);
    return false;
#else
    if (roi_img_.empty())
    {
        printf("[MODEL ROI] 保存失败: 当前 ROI 图像为空\n");
        return false;
    }

    const std::string save_path =
        (path != nullptr && path[0] != '\0') ? std::string(path) : build_default_model_roi_path("model_roi", frame_count_);
    return save_model_jpg(roi_img_, save_path, quality, "MODEL ROI");
#endif
}

bool TFLiteCameraClassifier::save_current_training_pack_jpgs(const char *path_prefix, int quality) const
{
#if ENABLE_MODEL_OUTPUT_JPG == 0 || ENABLE_MODEL_PACK_JPG == 0
    (void)path_prefix;
    (void)quality;
    printf("[MODEL PACK] 保存已禁用: ENABLE_MODEL_OUTPUT_JPG=%d ENABLE_MODEL_PACK_JPG=%d\n",
           ENABLE_MODEL_OUTPUT_JPG, ENABLE_MODEL_PACK_JPG);
    return false;
#else
    if (src_img_.empty())
    {
        printf("[MODEL PACK] 保存失败: 当前原图为空\n");
        return false;
    }
    if (warped_symbol_img_.empty())
    {
        printf("[MODEL PACK] 保存失败: 当前透视中间图为空\n");
        return false;
    }
    if (roi_img_.empty())
    {
        printf("[MODEL PACK] 保存失败: 当前 ROI 图像为空\n");
        return false;
    }

    const std::string base_path =
        (path_prefix != nullptr && path_prefix[0] != '\0') ? std::string(path_prefix)
                                                           : build_default_model_pack_base_path(frame_count_);
    const bool src_ok = save_model_jpg(src_img_, base_path + "_src.jpg", quality, "MODEL PACK SRC");
    const bool warp_ok = save_model_jpg(warped_symbol_img_, base_path + "_warp.jpg", quality, "MODEL PACK WARP");
    const bool roi_ok = save_model_jpg(roi_img_, base_path + "_roi.jpg", quality, "MODEL PACK ROI");
    return src_ok && warp_ok && roi_ok;
#endif
}

/**
 * @brief 预处理图像
 * @param void
 * @return bool 是否预处理成功
 * @note 对图像进行缩放、归一化和颜色转换，准备输入模型
 * @author 毛线
 */
bool TFLiteCameraClassifier::preprocessImage()
{
    resize(roi_img_, resized_img_, cv::Size(TFLITE_INPUT_WIDTH, TFLITE_INPUT_HEIGHT), cv::INTER_LINEAR);
    resized_img_.convertTo(float_img_, CV_32FC3, 1.0);  // 若需归一化改为 1.0/255.0
    cvtColor(float_img_, float_img_, cv::COLOR_BGR2RGB);
    if (!float_img_.isContinuous())
    {
        float_img_ = float_img_.clone();
    }
    if (ENABLE_FIRST_FRAME_DEBUG && !first_frame_logged_ && frame_count_ == 1)
    {
        printf("\n===== TFLITE第1帧预处理日志 =====\n");
        printf("原始尺寸：%d x %d\n", src_img_.cols, src_img_.rows);
        printf("原始图像数据类型：%s\n", src_img_.type() == CV_8UC3 ? "CV_8UC3 (8位BGR)" : "未知类型");
        printf("ROI 矩形:x=%d, y=%d, w=%d, h=%d\n", roi_rect_.x, roi_rect_.y, roi_rect_.width, roi_rect_.height);
        printf("ROI 图像尺寸：%d x %d\n", roi_img_.cols, roi_img_.rows);
        printf("ROI 图像数据类型：%s\n", roi_img_.type() == CV_8UC3 ? "CV_8UC3 (8位BGR)" : "未知类型");
        printf("缩放后尺寸：%d x %d\n", resized_img_.cols, resized_img_.rows);
        printf("缩放后图像数据类型：%s\n", resized_img_.type() == CV_8UC3 ? "CV_8UC3 (8位BGR)" : "未知类型");
        printf("输入数据大小：%zu 字节\n", float_img_.total() * float_img_.elemSize());
        first_frame_logged_ = true;
    }
    return true;
}

/**
 * @brief 运行推理
 * @param void
 * @return bool 是否推理成功
 * @note 运行模型推理，返回是否成功
 * @author 毛线
 */
bool TFLiteCameraClassifier::runInference()
{
    if (!interpreter_ || src_img_.empty() || roi_img_.empty())
    {
        return false;
    }
    if (!preprocessImage())
    {
        return false;
    }
    if (is_quantized_) {
        int8_t* input_data = interpreter_->input(0)->data.int8;
        float* float_data = float_img_.ptr<float>(0);
        for (int i = 0; i < TFLITE_INPUT_SIZE; ++i) {
            float val = roundf(float_data[i] / input_scale_ + input_zero_point_);
            val = std::max(-128.0f, std::min(127.0f, val));
            input_data[i] = static_cast<int8_t>(val);
        }
    } else {
        float* input_data = interpreter_->input(0)->data.f;
        memcpy(input_data, float_img_.ptr<float>(0), TFLITE_INPUT_SIZE * sizeof(float));
    }
    auto start = std::chrono::high_resolution_clock::now();
    interpreter_->Invoke();
    auto end = std::chrono::high_resolution_clock::now();
    last_inference_time_us_ = std::chrono::duration_cast<std::chrono::microseconds>(end - start).count();
    parseOutput();
    if (frame_count_ % LOG_PRINT_FREQUENCY == 0 )
    {
        printf("\033[1;32m[TFLITE第%d帧] %s (%.4f) | 耗时 %lld us\033[0m\n",frame_count_, class_labels[max_index_], max_confidence_, last_inference_time_us_);
        printf("ROI 矩形:x=%d, y=%d, w=%d, h=%d\n", roi_rect_.x, roi_rect_.y, roi_rect_.width, roi_rect_.height);
        printf("红色块: 左下(%d,%d) 长：%d 宽：%d\n", Red.bounding_box.x, Red.bounding_box.y + Red.bounding_box.height, Red.bounding_box.width, Red.bounding_box.height);
    }
    return true;
}

/**
 * @brief 解析推理输出
 * @param void
 * @return void
 * @note 解析模型推理输出，提取类别ID和置信度
 * @author 毛线
 */
void TFLiteCameraClassifier::parseOutput()
{
    float dequant_output[TFLITE_OUTPUT_CLASS_NUM];
    float* output;
    if (is_quantized_) {
        int8_t* int8_output = interpreter_->output(0)->data.int8;
        for (int i = 0; i < TFLITE_OUTPUT_CLASS_NUM; ++i) {
            dequant_output[i] = (int8_output[i] - output_zero_point_) * output_scale_;
        }
        output = dequant_output;
    } else {
        output = interpreter_->output(0)->data.f;
    }
    int current_class = 0;
    float current_confidence = output[0];
    max_index_ = 0;
    max_confidence_ = output[0];
    for (int16_t i = 1; i < TFLITE_OUTPUT_CLASS_NUM; ++i)
    {
        if (output[i] > current_confidence)
        {
            current_confidence = output[i];
            current_class = i;
        }
    }
    int16_t filtered_class = majority_vote_update(majority_filter_, current_class);
    max_index_ = filtered_class;
    max_confidence_ = output[filtered_class];
}

/**
 * @brief 重置多数投票滤波器
 * @param void
 * @return void
 * @note 重置多数投票滤波器，清除窗口内的统计信息
 * @author 毛线
 */
void TFLiteCameraClassifier::resetMajorityFilter()
{
    if (majority_filter_)
    {
        // 清空计数数组
        memset(majority_filter_->counts, 0, majority_filter_->max_classes * sizeof(int16_t));
        // 清空历史数组
        memset(majority_filter_->history, 0, majority_filter_->window_size * sizeof(int16_t));
        // 重置指针
        majority_filter_->head = 0;
        majority_filter_->filled = 0;
    }
}
//=================================================== tensorflow =================================================

//=================================================== NCNN =================================================
/**
 * @brief NCNN推理类构造函数
 * @param void
 * @return void
 * @note 初始化NCNN推理器，设置默认输入尺寸、blob名称和归一化参数
 * @author 毛线
 */
NCNNCameraClassifier::NCNNCameraClassifier()
    : initialized_(false),
      input_width_(NCNN_INPUT_WIDTH),
      input_height_(NCNN_INPUT_HEIGHT),
      input_name_("in0"),
      output_name_("out0"),
      frame_count_(0),
      first_frame_logged_(false),
      last_inference_time_us_(0),
      max_index_(-1),
      max_confidence_(0.0f)
{
    memset(class_probabilities_, 0, sizeof(class_probabilities_));
    // 默认使用ImageNet标准归一化
    mean_vals_[0] = 123.675f;
    mean_vals_[1] = 116.28f;
    mean_vals_[2] = 103.53f;
    norm_vals_[0] = 0.01712475f;
    norm_vals_[1] = 0.017507f;
    norm_vals_[2] = 0.01742919f;
}

/**
 * @brief NCNN推理类析构函数
 * @param void
 * @return void
 * @note NCNN网络自动管理资源
 * @author 毛线
 */
NCNNCameraClassifier::~NCNNCameraClassifier()
{
}

/**
 * @brief 初始化NCNN模型
 * @param void
 * @return bool 是否初始化成功
 * @note 配置NCNN选项并加载模型参数和权重文件
 * @author 毛线
 */
bool NCNNCameraClassifier::init()
{
    // 模型路径：若未通过SetModelPath设置则使用默认值
    if (param_path_.empty())
    {
        param_path_ = NCNN_DEFAULT_PARAM_PATH;
        bin_path_   = NCNN_DEFAULT_BIN_PATH;
    }

    // 设置NCNN选项
    net_.opt.use_vulkan_compute = false;
    net_.opt.num_threads = NCNN_NUM_THREADS;

    // 加载模型参数
    if (net_.load_param(param_path_.c_str()) != 0)
    {
        printf("NCNN: 加载参数文件失败: %s\n", param_path_.c_str());
        return false;
    }

    // 加载模型权重
    if (net_.load_model(bin_path_.c_str()) != 0)
    {
        printf("NCNN: 加载模型文件失败: %s\n", bin_path_.c_str());
        return false;
    }

    initialized_ = true;
    printf("===== NCNN模型初始化成功 =====\n");
    return true;
}

/**
 * @brief 捕获一帧图像
 * @param void
 * @return bool 是否捕获成功
 * @note 从全局rgb_image_ptr获取摄像头帧，转换为BGR后调用get_model_roi提取ROI
 * @author 毛线
 */
bool NCNNCameraClassifier::captureFrame()
{
    ModelChainProfiler::set_roi_result(ModelRoiResult::NotRun);
    if (!initialized_)
    {
        printf("NCNN: 模型未初始化，请先调用 init()\n");
        ModelChainProfiler::set_roi_result(ModelRoiResult::NotReady);
        return false;
    }

#if CAMERA_MODEL_USE_BGR_DIRECT
    // 纯 BGR 路径: 绕过 BGR565 精度损失 (8bit/通道 → 8bit/通道, 无损)
    if (camera.get_frame_bgr(src_img_) != 0)
    {
        printf("NCNN: 第%d帧:图像为空 (BGR直通)\n", frame_count_ + 1);
        ModelChainProfiler::set_roi_result(ModelRoiResult::FrameUnavailable);
        return false;
    }
#else
    // BGR565 路径: BGR565(5-6-5bit) → BGR(8bit) 精度损失 (兼容旧逻辑)
    if (rgb_image_ptr == nullptr)
    {
        ModelChainProfiler::set_roi_result(ModelRoiResult::FrameUnavailable);
        return false;
    }

    cv::Mat rgb565_img(UVC_HEIGHT, UVC_WIDTH, CV_8UC2, rgb_image_ptr);
    cv::cvtColor(rgb565_img, src_img_, cv::COLOR_BGR5652BGR);
    if (src_img_.empty())
    {
        printf("NCNN: 第%d帧:图像为空\n", frame_count_ + 1);
        ModelChainProfiler::set_roi_result(ModelRoiResult::FrameUnavailable);
        return false;
    }
#endif

    // 提取ROI区域
    if (!get_model_roi(src_img_, roi_img_, roi_rect_, false, &warped_symbol_img_))
    {
        return false;
    }
    frame_count_++;
    return true;
}

bool NCNNCameraClassifier::save_current_roi_jpg(const char *path, int quality) const
{
    if (roi_img_.empty())
    {
        printf("[MODEL ROI] 保存失败: 当前 ROI 图像为空\n");
        return false;
    }

    const std::string save_path =
        (path != nullptr && path[0] != '\0') ? std::string(path) : build_default_model_roi_path("model_roi", frame_count_);
    return save_model_jpg(roi_img_, save_path, quality, "MODEL ROI");
}

bool NCNNCameraClassifier::save_current_training_pack_jpgs(const char *path_prefix, int quality) const
{
    if (src_img_.empty())
    {
        printf("[MODEL PACK] 保存失败: 当前原图为空\n");
        return false;
    }
    if (warped_symbol_img_.empty())
    {
        printf("[MODEL PACK] 保存失败: 当前透视中间图为空\n");
        return false;
    }
    if (roi_img_.empty())
    {
        printf("[MODEL PACK] 保存失败: 当前 ROI 图像为空\n");
        return false;
    }

    const std::string base_path =
        (path_prefix != nullptr && path_prefix[0] != '\0') ? std::string(path_prefix)
                                                           : build_default_model_pack_base_path(frame_count_);
    const bool src_ok = save_model_jpg(src_img_, base_path + "_src.jpg", quality, "MODEL PACK SRC");
    const bool warp_ok = save_model_jpg(warped_symbol_img_, base_path + "_warp.jpg", quality, "MODEL PACK WARP");
    const bool roi_ok = save_model_jpg(roi_img_, base_path + "_roi.jpg", quality, "MODEL PACK ROI");
    return src_ok && warp_ok && roi_ok;
}

/**
 * @brief 预处理图像
 * @param void
 * @return bool 是否预处理成功
 * @note 缩放、BGR→RGB转换、from_pixels、归一化，准备输入模型
 * @author 毛线
 */
bool NCNNCameraClassifier::preprocessImage()
{
    cv::resize(roi_img_, resized_img_, cv::Size(input_width_, input_height_));
    cv::cvtColor(resized_img_, rgb_img_, cv::COLOR_BGR2RGB);

    // 转换为NCNN格式并归一化
    ncnn_input_ = ncnn::Mat::from_pixels
    (
        rgb_img_.data,
        ncnn::Mat::PIXEL_RGB,
        input_width_,
        input_height_
    );
    ncnn_input_.substract_mean_normalize(mean_vals_, norm_vals_);

    if (ENABLE_FIRST_FRAME_DEBUG && !first_frame_logged_ && frame_count_ == 1)
    {
        printf("\n===== NCNN第1帧预处理日志 =====\n");
        printf("原始尺寸：%d x %d\n", src_img_.cols, src_img_.rows);
        printf("原始图像数据类型：%s\n", src_img_.type() == CV_8UC3 ? "CV_8UC3 (8位BGR)" : "未知类型");
        printf("ROI 矩形:x=%d, y=%d, w=%d, h=%d\n", roi_rect_.x, roi_rect_.y, roi_rect_.width, roi_rect_.height);
        printf("ROI 图像尺寸：%d x %d\n", roi_img_.cols, roi_img_.rows);
        printf("ROI 图像数据类型：%s\n", roi_img_.type() == CV_8UC3 ? "CV_8UC3 (8位BGR)" : "未知类型");
        printf("缩放后尺寸：%d x %d\n", resized_img_.cols, resized_img_.rows);
        printf("NCNN输入尺寸：%d x %d x %d\n", ncnn_input_.w, ncnn_input_.h, ncnn_input_.c);
        printf("归一化参数: mean=[%.2f, %.2f, %.2f] norm=[%.6f, %.6f, %.6f]\n",
               mean_vals_[0], mean_vals_[1], mean_vals_[2],
               norm_vals_[0], norm_vals_[1], norm_vals_[2]);
        first_frame_logged_ = true;
    }
    return true;
}

/**
 * @brief 运行推理
 * @param void
 * @return bool 是否推理成功
 * @note 调用预处理、执行NCNN推理、计时、解析输出
 * @author 毛线
 */
bool NCNNCameraClassifier::runInference()
{
    if (!initialized_ || roi_img_.empty())
    {
        return false;
    }

    if (!preprocessImage())
    {
        return false;
    }

    // 推理计时
    auto start = std::chrono::high_resolution_clock::now();
    ncnn::Extractor ex = net_.create_extractor();
    ex.input(input_name_.c_str(), ncnn_input_);

    ncnn::Mat logits;
    ex.extract(output_name_.c_str(), logits);
    auto end = std::chrono::high_resolution_clock::now();
    last_inference_time_us_ = std::chrono::duration_cast<std::chrono::microseconds>(end - start).count();

    parseOutput(logits);

    if (frame_count_ % LOG_PRINT_FREQUENCY == 0)
    {
        printf("\033[1;32m[NCNN第%d帧] %s (%.4f) | 耗时 %lld us\033[0m\n",
               frame_count_, getPredictionLabel(), max_confidence_, last_inference_time_us_);
        printf("ROI 矩形:x=%d, y=%d, w=%d, h=%d\n", roi_rect_.x, roi_rect_.y, roi_rect_.width, roi_rect_.height);
        printf("红色块: 左下(%d,%d) 长：%d 宽：%d\n", Red.bounding_box.x, Red.bounding_box.y + Red.bounding_box.height, Red.bounding_box.width, Red.bounding_box.height);
    }
    return true;
}

/**
 * @brief 解析推理输出
 * @param logits NCNN输出矩阵
 * @return void
 * @note 保存当前帧原始六小类Softmax概率和Argmax，不做时序滤波
 * @author 毛线
 */
void NCNNCameraClassifier::parseOutput(const ncnn::Mat& logits)
{
    memset(class_probabilities_, 0, sizeof(class_probabilities_));
    max_index_ = -1;
    max_confidence_ = 0.0f;

    int class_count = std::min(logits.w, (int)NCNN_OUTPUT_CLASS_NUM);
    if (class_count <= 0)
        return;

    // 减去最大logit后再做Softmax，避免exp溢出。
    float max_logit = logits[0];
    for (int i = 1; i < class_count; ++i)
    {
        if (logits[i] > max_logit)
            max_logit = logits[i];
    }

    float exp_sum = 0.0f;
    for (int i = 0; i < class_count; ++i)
    {
        class_probabilities_[i] = expf(logits[i] - max_logit);
        exp_sum += class_probabilities_[i];
    }
    if (exp_sum <= 0.0f)
        return;

    for (int i = 0; i < class_count; ++i)
    {
        class_probabilities_[i] /= exp_sum;
    }

    int class_id = 0;
    float best_prob = class_probabilities_[0];
    for (int i = 1; i < class_count; ++i)
    {
        if (class_probabilities_[i] > best_prob)
        {
            best_prob = class_probabilities_[i];
            class_id = i;
        }
    }

    max_index_ = class_id;
    max_confidence_ = best_prob;
}

/**
 * @brief 清除当前NCNN预测
 * @param void
 * @return void
 * @note 兼容现有界面调用；NCNN不再维护多数投票窗口
 * @author 毛线
 */
void NCNNCameraClassifier::resetMajorityFilter()
{
    memset(class_probabilities_, 0, sizeof(class_probabilities_));
    max_index_ = -1;
    max_confidence_ = 0.0f;
}

/**
 * @brief 获取预测类别标签
 * @param void
 * @return const char* 预测类别名称，非法时返回"Unknown"
 * @note 根据max_index_从labels_中获取对应的类别名称
 * @author 毛线
 */
const char* NCNNCameraClassifier::getPredictionLabel() const
{
    if (max_index_ >= 0 && max_index_ < static_cast<int>(labels_.size()))
    {
        return labels_[max_index_].c_str();
    }
    return "Unknown";
}

/**
 * @brief 设置模型路径
 * @param param_path 模型参数文件路径(.param)
 * @param bin_path   模型权重文件路径(.bin)
 * @return void
 * @note 应在 init() 之前调用，不设置则使用默认路径
 * @author 毛线
 */
void NCNNCameraClassifier::SetModelPath(const std::string& param_path, const std::string& bin_path)
{
    param_path_ = param_path;
    bin_path_ = bin_path;
}

/**
 * @brief 设置输入尺寸
 * @param width  输入宽度
 * @param height 输入高度
 * @return void
 * @note 应在 init() 之前调用
 * @author 毛线
 */
void NCNNCameraClassifier::SetInputSize(int width, int height)
{
    input_width_ = width;
    input_height_ = height;
}

/**
 * @brief 设置类别标签
 * @param labels 类别名称列表
 * @return void
 * @note 应在 init() 之前调用，需与模型输出顺序一致
 * @author 毛线
 */
void NCNNCameraClassifier::SetLabels(const std::vector<std::string>& labels)
{
    labels_ = labels;
}

/**
 * @brief 设置归一化参数
 * @param mean_vals 均值数组（3个值，对应RGB三通道）
 * @param norm_vals 标准差数组（3个值，对应RGB三通道）
 * @return void
 * @note 应在 init() 之前调用，默认使用ImageNet标准归一化
 * @author 毛线
 */
void NCNNCameraClassifier::SetNormalize(const float mean_vals[3], const float norm_vals[3])
{
    mean_vals_[0] = mean_vals[0];
    mean_vals_[1] = mean_vals[1];
    mean_vals_[2] = mean_vals[2];
    norm_vals_[0] = norm_vals[0];
    norm_vals_[1] = norm_vals[1];
    norm_vals_[2] = norm_vals[2];
}
//=================================================== NCNN =================================================

//=================================================== 模型调试 =================================================
/**
 * @brief 调试日志回调函数
 * @param s 调试日志字符串
 * @return void
 * @note 打印调试日志，用于调试和查看模型运行状态
 * @author 毛线
 */
void debug_log_printf_callback(const char* s)
{
    if (s == nullptr)
    {
        return;
    }
    printf("%s", s);
}
//=================================================== 模型调试 =================================================
