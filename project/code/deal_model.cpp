#include "deal_model.h"

// model
uint8_t model_type = 0; // Weapon(left):1;Supplies(right):2;Vehicle:3
uint8_t last_model_type = 0;
uint8_t model_coord_flag = 0; // 0:未获取坐标 1:已获取坐标
float red_block_area = 0.0f; // 红色色块面积
int16_t bottom_left_x = 0, bottom_left_y = 0, red_block_w = 0, red_block_h = 0;
int8_t model_output[5] = {-1, -1, -1, -1, -1}; // 模型输出缓冲区（根据实际模型输出调整）
const char* class_labels[] = {"Supplies", "Vehicle", "Weapon"}; // 需要与train.py提示顺序一致
FindBlockResult Red;
cv::Mat red_mask_debug;
cv::Rect red_mask_debug_roi;
cv::Mat red_debug_stage_images[RED_DEBUG_STAGE_COUNT];
cv::Rect red_debug_stage_rois[RED_DEBUG_STAGE_COUNT];
cv::RotatedRect red_debug_coarse_rr;
cv::Point2f red_debug_coarse_quad[4];
bool red_debug_coarse_valid = false;
cv::Point2f red_debug_projected_quad[4];
bool red_debug_projected_valid = false;
cv::Point2f red_debug_local_bbox_quad[4];
bool red_debug_local_bbox_valid = false;
cv::Point2f red_debug_fallback_quad[4];
bool red_debug_fallback_valid = false;
cv::Point2f red_debug_chosen_quad[4];
bool red_debug_chosen_valid = false;
cv::RotatedRect red_debug_refined_rr;
cv::Point2f red_debug_refined_quad[4];
bool red_debug_refined_valid = false;
const char* red_debug_strategy_name = "None";
uint8_t red_roi_strategy_mode = RedRoiStrategyAuto;
uint8_t red_roi_default_strategy = RedRoiStrategyMain;
uint8_t red_roi_switch_fail_frames = 1;
uint8_t red_roi_switch_recover_frames = 1;
float red_roi_switch_conf_margin = 0.08f;
const char* red_debug_stage_names[RED_DEBUG_STAGE_COUNT] =
{
    "ROI",
    "RedMask",
    "Boundary",
    "Masked",
    "Morph",
    "Refined",
    "CoarseRR",
    "ProjectedQuad",
    "LocalBBoxQuad",
    "FallbackQuad",
    "CoarseQuad",
    "ChosenQuad",
    "FinalQuad"
};
/****************************** model ******************************/

namespace
{
constexpr float kCoarseHullLongScale = 1.27f;
constexpr float kCoarseHullShortScale = 1.24f;
constexpr int kPatchWidth = 96;
constexpr int kPatchHeight = 48;
uint8_t g_red_roi_active_strategy = RedRoiStrategyNone;
uint8_t g_red_roi_pending_strategy = RedRoiStrategyNone;
uint8_t g_red_roi_pending_frames = 0;
cv::RotatedRect g_red_roi_locked_rr;
cv::Point2f g_red_roi_locked_quad[4];
float g_red_roi_locked_confidence = 0.0f;
bool g_red_roi_locked_valid = false;

const char* red_roi_strategy_to_name(uint8_t strategy)
{
    switch (strategy)
    {
    case RedRoiStrategyMain: return "Main";
    case RedRoiStrategyFallback: return "Fallback";
    case RedRoiStrategySafeguard: return "Safeguard";
    case RedRoiStrategyCoarse: return "Coarse";
    default: return "None";
    }
}

bool intersect_fit_lines(const cv::Vec4f& lhs, const cv::Vec4f& rhs, cv::Point2f& out)
{
    cv::Point2f p(lhs[2], lhs[3]);
    cv::Point2f q(rhs[2], rhs[3]);
    cv::Point2f r(lhs[0], lhs[1]);
    cv::Point2f s(rhs[0], rhs[1]);
    float det = r.x * s.y - r.y * s.x;
    if (std::fabs(det) < 1e-5f) return false;
    cv::Point2f qp = q - p;
    float t = (qp.x * s.y - qp.y * s.x) / det;
    out = p + r * t;
    return true;
}

float point_line_distance(const cv::Point2f& pt, const cv::Vec4f& line)
{
    cv::Point2f anchor(line[2], line[3]);
    cv::Point2f dir(line[0], line[1]);
    float norm = cv::norm(dir);
    if (norm < 1e-5f) return 1e6f;
    cv::Point2f diff = pt - anchor;
    return std::fabs(diff.x * dir.y - diff.y * dir.x) / norm;
}

float mean_line_distance(const std::vector<cv::Point2f>& pts, const cv::Vec4f& line)
{
    if (pts.empty()) return 1e6f;
    float sum = 0.0f;
    for (const auto& pt : pts) sum += point_line_distance(pt, line);
    return sum / static_cast<float>(pts.size());
}

float angle_between_lines_deg(const cv::Vec4f& lhs, const cv::Vec4f& rhs)
{
    cv::Point2f a(lhs[0], lhs[1]);
    cv::Point2f b(rhs[0], rhs[1]);
    float an = cv::norm(a);
    float bn = cv::norm(b);
    if (an < 1e-5f || bn < 1e-5f) return 180.0f;
    float cosine = std::clamp((a.dot(b)) / (an * bn), -1.0f, 1.0f);
    float angle = std::acos(cosine) * 57.29578f;
    if (angle > 90.0f) angle = 180.0f - angle;
    return angle;
}

// 将旋转矩形统一整理为左上、右上、右下、左下，供后续透视 ROI 直接使用。
void order_rotated_rect_quad(const cv::RotatedRect& rr, cv::Point2f ordered[4])
{
    cv::Point2f rr_pts[4];
    rr.points(rr_pts);
    float edge_len[4];
    cv::Point2f edge_mid[4];
    for (int i = 0; i < 4; i++)
    {
        int j = (i + 1) % 4;
        edge_len[i] = cv::norm(rr_pts[j] - rr_pts[i]);
        edge_mid[i] = (rr_pts[i] + rr_pts[j]) * 0.5f;
    }
    int long_a = 0;
    for (int i = 1; i < 4; i++)
        if (edge_len[i] > edge_len[long_a]) long_a = i;
    int long_b = (long_a + 2) % 4;
    int top_edge = (edge_mid[long_a].y <= edge_mid[long_b].y) ? long_a : long_b;
    int bot_edge = (top_edge == long_a) ? long_b : long_a;

    int ti0 = top_edge, ti1 = (top_edge + 1) % 4;
    ordered[0] = (rr_pts[ti0].x <= rr_pts[ti1].x) ? rr_pts[ti0] : rr_pts[ti1];
    ordered[1] = (rr_pts[ti0].x <= rr_pts[ti1].x) ? rr_pts[ti1] : rr_pts[ti0];

    int bi0 = bot_edge, bi1 = (bot_edge + 1) % 4;
    ordered[3] = (rr_pts[bi0].x <= rr_pts[bi1].x) ? rr_pts[bi0] : rr_pts[bi1];
    ordered[2] = (rr_pts[bi0].x <= rr_pts[bi1].x) ? rr_pts[bi1] : rr_pts[bi0];
}

bool order_general_quad_points(const std::vector<cv::Point2f>& pts_in,
                               const cv::RotatedRect& ref_rr,
                               cv::Point2f ordered[4])
{
    if (pts_in.size() != 4) return false;
    cv::Point2f ref_quad[4];
    order_rotated_rect_quad(ref_rr, ref_quad);

    std::array<int, 4> perm = {0, 1, 2, 3};
    std::array<int, 4> best_perm = perm;
    float best_cost = FLT_MAX;
    do
    {
        float cost = 0.0f;
        for (int i = 0; i < 4; ++i)
        {
            cv::Point2f d = pts_in[perm[i]] - ref_quad[i];
            cost += d.dot(d);
        }
        if (cost < best_cost)
        {
            best_cost = cost;
            best_perm = perm;
        }
    } while (std::next_permutation(perm.begin(), perm.end()));

    for (int i = 0; i < 4; ++i) ordered[i] = pts_in[best_perm[i]];
    if (cv::norm(ordered[0] - ordered[1]) < 1.0f ||
        cv::norm(ordered[1] - ordered[2]) < 1.0f ||
        cv::norm(ordered[2] - ordered[3]) < 1.0f ||
        cv::norm(ordered[3] - ordered[0]) < 1.0f)
    {
        return false;
    }
    std::vector<cv::Point2f> ordered_pts(ordered, ordered + 4);
    if (std::fabs(static_cast<float>(cv::contourArea(ordered_pts))) < 4.0f) return false;

    cv::Point2f upper_mid = (ordered[0] + ordered[1]) * 0.5f;
    cv::Point2f lower_mid = (ordered[3] + ordered[2]) * 0.5f;
    cv::Point2f ref_upper_mid = (ref_quad[0] + ref_quad[1]) * 0.5f;
    cv::Point2f ref_lower_mid = (ref_quad[3] + ref_quad[2]) * 0.5f;
    cv::Point2f curr_up = upper_mid - lower_mid;
    cv::Point2f ref_up = ref_upper_mid - ref_lower_mid;
    if (cv::norm(curr_up) < 1.0f || cv::norm(ref_up) < 1.0f) return false;
    return curr_up.dot(ref_up) > 0.0f;
}

cv::RotatedRect inflate_rotated_rect_axes(const cv::RotatedRect& rr, float long_scale, float short_scale)
{
    cv::RotatedRect out = rr;
    if (out.size.width <= 0.0f || out.size.height <= 0.0f) return out;

    if (out.size.width >= out.size.height)
    {
        out.size.width *= long_scale;
        out.size.height *= short_scale;
    }
    else
    {
        out.size.width *= short_scale;
        out.size.height *= long_scale;
    }
    return out;
}

} // namespace

bool detect_red_block(int16_t min_row, int16_t max_row, int16_t min_col, int16_t max_col)
{
    // 旋转矩形低通滤波状态（函数级静态，检测链中断时必须重置）
    static cv::RotatedRect smooth_rr;
    static bool smooth_valid = false;
    static float prev_area_smooth = 0.0f;
    static cv::Point2f smooth_quad[4];
    auto reset_red_detection_state = [&]()
    {
        stop.detect_RGB_red = false;
        model_coord_flag = 0;                                       //清除坐标系
        Red.found = false;
        Red.angle = 0.0f;
        Red.area = 0.0f;
        Red.rotated_box = cv::RotatedRect();                        //清空最小外接矩形
        Red.bounding_box = cv::Rect();                              //清空边界框
        Red.quad_valid = false;                                     //清除角点标志位
        for (int i = 0; i < 4; i++)
        {
            Red.quad[i] = cv::Point2f();                            //清除角点
        }
        Red.panel_valid = false;
        Red.panel_score = 0.0f;
        for (int i = 0; i < 4; i++)
        {
            Red.panel_quad[i] = cv::Point2f();                      //验证后的面板四点归零
        }
        smooth_rr = cv::RotatedRect();                              //平滑后的旋转矩形清空
        smooth_valid = false;
        prev_area_smooth = 0.0f;
        for (int i = 0; i < 4; i++)
        {
            smooth_quad[i] = cv::Point2f();                         //平滑后角点归零
        }
        red_mask_debug.release();
        red_mask_debug_roi = cv::Rect();
        for (int i = 0; i < RED_DEBUG_STAGE_COUNT; i++)
        {
            red_debug_stage_images[i].release();
            red_debug_stage_rois[i] = cv::Rect();
        }
        red_debug_coarse_rr = cv::RotatedRect();
        red_debug_refined_rr = cv::RotatedRect();
        red_debug_coarse_valid = false;
        red_debug_strategy_name = "None";
        g_red_roi_active_strategy = RedRoiStrategyNone;
        g_red_roi_pending_strategy = RedRoiStrategyNone;
        g_red_roi_pending_frames = 0;
        g_red_roi_locked_rr = cv::RotatedRect();
        g_red_roi_locked_confidence = 0.0f;
        g_red_roi_locked_valid = false;
        red_debug_refined_valid = false;
        red_debug_projected_valid = false;
        red_debug_local_bbox_valid = false;
        red_debug_fallback_valid = false;
        red_debug_chosen_valid = false;
        for (int i = 0; i < 4; i++)
        {
            red_debug_coarse_quad[i] = cv::Point2f();
            red_debug_projected_quad[i] = cv::Point2f();
            red_debug_local_bbox_quad[i] = cv::Point2f();
            red_debug_fallback_quad[i] = cv::Point2f();
            red_debug_chosen_quad[i] = cv::Point2f();
            red_debug_refined_quad[i] = cv::Point2f();
            g_red_roi_locked_quad[i] = cv::Point2f();
        }
    };

    if(model_control.turn_flag == true || model_control.return_flag == true)
    {
        reset_red_detection_state();
        return false;
    }
    bool find_block = false;
    if(rgb_image == NULL)
    {
        reset_red_detection_state();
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
    if(request_row_max <= request_row_min || request_col_max <= request_col_min)
    {
        reset_red_detection_state();
        return false;
    }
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
        memcpy(roi_rgb565.ptr(r), rgb_image + (row_min + r) * UVC_WIDTH + col_min, roi_w * 2);
    }
    static cv::Mat roi_bgr;
    cv::cvtColor(roi_rgb565, roi_bgr, cv::COLOR_BGR5652BGR);
    roi_bgr.copyTo(red_debug_stage_images[0]);
    red_debug_stage_rois[0] = cv::Rect(col_min, row_min, roi_w, roi_h);
    roi_bgr.copyTo(red_debug_stage_images[6]);
    red_debug_stage_rois[6] = cv::Rect(col_min, row_min, roi_w, roi_h);
    roi_bgr.copyTo(red_debug_stage_images[7]);
    red_debug_stage_rois[7] = cv::Rect(col_min, row_min, roi_w, roi_h);
    roi_bgr.copyTo(red_debug_stage_images[8]);
    red_debug_stage_rois[8] = cv::Rect(col_min, row_min, roi_w, roi_h);
    roi_bgr.copyTo(red_debug_stage_images[9]);
    red_debug_stage_rois[9] = cv::Rect(col_min, row_min, roi_w, roi_h);
    roi_bgr.copyTo(red_debug_stage_images[10]);
    red_debug_stage_rois[10] = cv::Rect(col_min, row_min, roi_w, roi_h);
    roi_bgr.copyTo(red_debug_stage_images[11]);
    red_debug_stage_rois[11] = cv::Rect(col_min, row_min, roi_w, roi_h);
    roi_bgr.copyTo(red_debug_stage_images[12]);
    red_debug_stage_rois[12] = cv::Rect(col_min, row_min, roi_w, roi_h);
    static cv::Mat hsv;
    cv::cvtColor(roi_bgr, hsv, cv::COLOR_BGR2HSV);
    // 红色 HSV 检测
    static cv::Mat mask1, mask2, red_mask;
    // 低红
    cv::inRange(hsv, cv::Scalar(0, 100, 100), cv::Scalar(10, 255, 255), mask1);
    // 高红
    cv::inRange(hsv, cv::Scalar(160, 100, 100), cv::Scalar(179, 255, 255), mask2);
    red_mask = mask1 | mask2;
    red_mask.copyTo(red_mask_debug);
    red_mask_debug_roi = cv::Rect(col_min, row_min, roi_w, roi_h);
    red_mask.copyTo(red_debug_stage_images[1]);
    red_debug_stage_rois[1] = red_mask_debug_roi;
    // 无红色像素直接返回
    if(cv::countNonZero(red_mask) == 0)
    {
        reset_red_detection_state();
        return false;
    }
    // 用左右边界生成 mask, 裁剪到赛道内
    static cv::Mat boundary_mask;
    boundary_mask.create(red_mask.size(), CV_8UC1);
    boundary_mask.setTo(cv::Scalar(0));  // 全黑
    for(int16_t r = row_min; r < row_max; r++)
    {
        int16_t local_r = r - row_min;  // 相对于 roi 的行索引
        int16_t gray_r = r / 2; // 相对于 gray_img 的行索引
        int16_t left_bound = col_min;
        int16_t right_bound = col_max;
        if(verge.left[gray_r].flag == 1 && verge.right[gray_r].flag == 1)
        {
            left_bound = (verge.left[gray_r].column * 2) + 5;
            right_bound = (verge.right[gray_r].column * 2) - 5;
        }
        else if(verge.left[gray_r].flag == 1 && verge.right[gray_r].flag == 0)
        {
            left_bound = (verge.left[gray_r].column * 2) + 5;
            right_bound = (verge.right[verge.right_last_point.row + 5].column * 2) - 5; // verge.right[verge.right_last_point.row + 5].column RIGHT_BOUNDARY_COLUMN
        }
        else if(verge.left[gray_r].flag == 0 && verge.right[gray_r].flag == 1)
        {
            left_bound = (verge.left[verge.left_last_point.row + 5].column * 2) + 5; // verge.left[verge.left_last_point.row + 5].column LEFT_BOUNDARY_COLUMN
            right_bound = (verge.right[gray_r].column * 2) - 5;
        }
        // 与矩形框取交集
        left_bound = std::max(left_bound, col_min);
        right_bound = std::min(right_bound, col_max);
        if(left_bound < right_bound)
        {
            int16_t local_left = left_bound - col_min;
            int16_t local_right = right_bound - col_min;
            boundary_mask.row(local_r).colRange(local_left, local_right).setTo(cv::Scalar(255));
        }
    }
    boundary_mask.copyTo(red_debug_stage_images[2]);
    red_debug_stage_rois[2] = red_mask_debug_roi;
    // 红色 mask AND 边界 mask = 只保留赛道内的红色区域
    static cv::Mat final_mask;
    static cv::Mat final_mask_raw;
    cv::bitwise_and(red_mask, boundary_mask, final_mask);
    final_mask.copyTo(final_mask_raw);
    final_mask_raw.copyTo(red_debug_stage_images[3]);
    red_debug_stage_rois[3] = red_mask_debug_roi;
    // 形态学操作
    static cv::Mat kernel;
    if(kernel.empty())
    {
        kernel = cv::getStructuringElement(cv::MORPH_RECT, cv::Size(3, 3));
    }
    cv::morphologyEx(final_mask, final_mask, cv::MORPH_OPEN, kernel, cv::Point(-1, -1), 1);
    cv::morphologyEx(final_mask, final_mask, cv::MORPH_CLOSE, kernel, cv::Point(-1, -1), 1);
    final_mask.copyTo(red_debug_stage_images[4]);
    red_debug_stage_rois[4] = red_mask_debug_roi;
    // 连通域分析
    static std::vector<std::vector<cv::Point>> contours;
    static std::vector<cv::Vec4i> hierarchy;
    contours.clear();
    hierarchy.clear();
    cv::findContours(final_mask, contours, hierarchy, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
    // 按参考旋转框的上下/左右方向，从点集中挑出稳定的四边形顶点。
    auto build_quad_from_points =
        [&](const std::vector<cv::Point2f>& pts_in, const cv::RotatedRect& ref_rr, cv::Point2f ordered[4]) -> bool
    {
        if (pts_in.size() < 4)
        {
            return false;
        }
        cv::Point2f ref_quad[4];
        order_rotated_rect_quad(ref_rr, ref_quad);
        cv::Point2f upper_mid = (ref_quad[0] + ref_quad[1]) * 0.5f;
        cv::Point2f lower_mid = (ref_quad[3] + ref_quad[2]) * 0.5f;
        cv::Point2f up_axis = upper_mid - lower_mid;
        float up_norm = cv::norm(up_axis);
        if (up_norm < 1.0f)
        {
            return false;
        }
        up_axis /= up_norm;

        cv::Point2f side_axis = ref_quad[1] - ref_quad[0];
        float side_norm = cv::norm(side_axis);
        if (side_norm < 1.0f)
        {
            return false;
        }
        side_axis /= side_norm;
        float best_tl = -FLT_MAX, best_tr = -FLT_MAX, best_br = -FLT_MAX, best_bl = -FLT_MAX;
        cv::Point2f tl, tr, br, bl;
        for (const auto& p : pts_in)
        {
            cv::Point2f rel = p - ref_rr.center;
            float u = rel.dot(up_axis);
            float s = rel.dot(side_axis);

            float score_tl = u - s;                             //左上
            float score_tr = u + s;                             //右上
            float score_br = -u + s;                            //右下
            float score_bl = -u - s;                            //左下

            if (score_tl > best_tl)
            { 
                best_tl = score_tl; tl = p; 
            }
            if (score_tr > best_tr) 
            { 
                best_tr = score_tr; tr = p; 
            }
            if (score_br > best_br) 
            { 
                best_br = score_br; br = p; 
            }
            if (score_bl > best_bl) 
            { 
                best_bl = score_bl; bl = p; 
            }
        }
        if (cv::norm(tl - tr) < 1.0f || cv::norm(tr - br) < 1.0f || cv::norm(br - bl) < 1.0f || cv::norm(bl - tl) < 1.0f)
        {
            order_rotated_rect_quad(ref_rr, ordered);           // 退回用旋转矩形自带角点
            return false;
        }

        ordered[0] = tl;                                        //左上
        ordered[1] = tr;                                        //右上
        ordered[2] = br;                                        //右下
        ordered[3] = bl;                                        //左下
        return true;
    };
    auto percentile_value =
        [&](std::vector<float> values, float q) -> float
    {
        if (values.empty()) return 0.0f;
        q = std::clamp(q, 0.0f, 1.0f);
        std::sort(values.begin(), values.end());
        float idx_f = q * static_cast<float>(values.size() - 1);
        int idx0 = static_cast<int>(std::floor(idx_f));
        int idx1 = std::min(static_cast<int>(values.size() - 1), idx0 + 1);
        float t = idx_f - static_cast<float>(idx0);
        return values[idx0] * (1.0f - t) + values[idx1] * t;
    };
    auto fit_projected_quad_from_points =
        [&](const std::vector<cv::Point2f>& contour_pts, cv::Point2f ordered[4]) -> bool
    {
        if (contour_pts.size() < 8) return false;

        cv::Mat samples((int)contour_pts.size(), 2, CV_32F);
        cv::Point2f mean_pt(0.0f, 0.0f);
        for (size_t i = 0; i < contour_pts.size(); ++i)
        {
            samples.at<float>((int)i, 0) = contour_pts[i].x;
            samples.at<float>((int)i, 1) = contour_pts[i].y;
            mean_pt += contour_pts[i];
        }
        mean_pt *= (1.0f / static_cast<float>(contour_pts.size()));

        cv::PCA pca(samples, cv::Mat(), cv::PCA::DATA_AS_ROW);
        if (pca.eigenvectors.rows < 2) return false;
        cv::Point2f side_axis(pca.eigenvectors.at<float>(0, 0), pca.eigenvectors.at<float>(0, 1));
        cv::Point2f up_axis(pca.eigenvectors.at<float>(1, 0), pca.eigenvectors.at<float>(1, 1));
        float side_norm = cv::norm(side_axis);
        float up_norm = cv::norm(up_axis);
        if (side_norm < 1e-4f || up_norm < 1e-4f) return false;
        side_axis /= side_norm;
        up_axis /= up_norm;
        if (side_axis.x < 0.0f)
        {
            side_axis = -side_axis;
            up_axis = -up_axis;
        }
        if (up_axis.y > 0.0f) up_axis = -up_axis;

        std::vector<float> s_vals;
        std::vector<float> u_vals;
        s_vals.reserve(contour_pts.size());
        u_vals.reserve(contour_pts.size());
        for (const auto& p : contour_pts)
        {
            cv::Point2f rel = p - mean_pt;
            s_vals.push_back(rel.dot(side_axis));
            u_vals.push_back(rel.dot(up_axis));
        }

        float s_lo = percentile_value(s_vals, 0.03f);
        float s_hi = percentile_value(s_vals, 0.97f);
        float side_span = s_hi - s_lo;
        if (side_span < 3.0f) return false;

        float mid_s = percentile_value(s_vals, 0.50f);
        float center_band_half = std::max(1.8f, side_span * 0.16f);
        std::vector<float> center_u_vals;
        std::vector<float> left_s_vals, left_u_vals, right_s_vals, right_u_vals;
        center_u_vals.reserve(contour_pts.size());
        left_s_vals.reserve(contour_pts.size());
        left_u_vals.reserve(contour_pts.size());
        right_s_vals.reserve(contour_pts.size());
        right_u_vals.reserve(contour_pts.size());

        float end_band = std::max(1.6f, side_span * 0.18f);
        for (size_t i = 0; i < contour_pts.size(); ++i)
        {
            float s = s_vals[i];
            float u = u_vals[i];
            if (std::fabs(s - mid_s) <= center_band_half) center_u_vals.push_back(u);
            if (s <= s_lo + end_band)
            {
                left_s_vals.push_back(s);
                left_u_vals.push_back(u);
            }
            if (s >= s_hi - end_band)
            {
                right_s_vals.push_back(s);
                right_u_vals.push_back(u);
            }
        }
        if (center_u_vals.size() < 4) center_u_vals = u_vals;
        if (left_u_vals.size() < 4 || right_u_vals.size() < 4) return false;

        float center_u_lo = percentile_value(center_u_vals, 0.12f);
        float center_u_hi = percentile_value(center_u_vals, 0.88f);
        float center_half_thickness = std::max(0.8f, (center_u_hi - center_u_lo) * 0.5f);

        auto build_end_bounds =
            [&](const std::vector<float>& s_end_vals, const std::vector<float>& u_end_vals,
                float& out_s, float& out_u_top, float& out_u_bottom) -> bool
        {
            if (s_end_vals.size() < 4 || u_end_vals.size() < 4) return false;
            out_s = percentile_value(s_end_vals, 0.50f);
            float u_mid = percentile_value(u_end_vals, 0.50f);
            float raw_half = (percentile_value(u_end_vals, 0.85f) - percentile_value(u_end_vals, 0.15f)) * 0.5f;
            float half_thickness = std::clamp(raw_half, center_half_thickness * 0.75f, center_half_thickness * 1.20f);
            out_u_top = u_mid + half_thickness;
            out_u_bottom = u_mid - half_thickness;
            float hard_top = percentile_value(u_end_vals, 0.96f);
            float hard_bottom = percentile_value(u_end_vals, 0.04f);
            out_u_top = std::min(out_u_top, hard_top + 0.8f);
            out_u_bottom = std::max(out_u_bottom, hard_bottom - 0.8f);
            return (out_u_top - out_u_bottom) >= 1.0f;
        };

        float s_left = 0.0f, s_right = 0.0f;
        float u_top_left = 0.0f, u_bottom_left = 0.0f;
        float u_top_right = 0.0f, u_bottom_right = 0.0f;
        if (!build_end_bounds(left_s_vals, left_u_vals, s_left, u_top_left, u_bottom_left)) return false;
        if (!build_end_bounds(right_s_vals, right_u_vals, s_right, u_top_right, u_bottom_right)) return false;
        if (s_right - s_left < 2.5f) return false;

        ordered[0] = mean_pt + side_axis * s_left + up_axis * u_top_left;
        ordered[1] = mean_pt + side_axis * s_right + up_axis * u_top_right;
        ordered[2] = mean_pt + side_axis * s_right + up_axis * u_bottom_right;
        ordered[3] = mean_pt + side_axis * s_left + up_axis * u_bottom_left;
        return true;
    };
    auto fit_fallback_quad_from_contour =
        [&](const std::vector<cv::Point2f>& contour_pts, const cv::RotatedRect& ref_rr, cv::Point2f ordered[4]) -> bool
    {
        if (contour_pts.size() < 4) return false;

        std::vector<cv::Point2f> hull_pts;
        cv::convexHull(contour_pts, hull_pts, true, true);
        if (hull_pts.size() < 4) return false;

        double peri = cv::arcLength(hull_pts, true);
        std::vector<cv::Point2f> approx_pts;
        const double eps_list[] = {0.015, 0.022, 0.030, 0.040, 0.055, 0.075};
        for (double eps_ratio : eps_list)
        {
            cv::approxPolyDP(hull_pts, approx_pts, peri * eps_ratio, true);
            if (approx_pts.size() == 4)
            {
                return build_quad_from_points(approx_pts, ref_rr, ordered);
            }
        }

        return build_quad_from_points(hull_pts, ref_rr, ordered);
    };
    // 优先用点集投影重建四边形；若失败，再退回到凸包/极值点方案。
    auto fit_quad_from_contour =
        [&](const std::vector<cv::Point2f>& contour_pts, const cv::RotatedRect& ref_rr, cv::Point2f ordered[4]) -> bool
    {
        if (contour_pts.size() < 4) return false;
        if (fit_projected_quad_from_points(contour_pts, ordered)) return true;
        return fit_fallback_quad_from_contour(contour_pts, ref_rr, ordered);
    };
    // 统计候选底部若干行的红色连续性，红条通常比图案色块更像一条稳定横带。
    auto compute_bottom_band_score =
        [&](const cv::Mat& mask_img, const std::vector<cv::Point>& contour) -> float
    {
        if (mask_img.empty() || contour.empty()) return 0.0f;
        cv::Rect box = cv::boundingRect(contour);
        box &= cv::Rect(0, 0, mask_img.cols, mask_img.rows);
        if (box.width <= 2 || box.height <= 2) return 0.0f;

        int band_rows = std::clamp(box.height / 3, 3, 6);
        int y0 = std::max(box.y, box.y + box.height - band_rows);
        int nonzero_rows = 0;
        int max_width = 0;
        int min_width = INT_MAX;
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
        float coverage = mean_width / static_cast<float>(box.width);
        float stability = 1.0f - static_cast<float>(max_width - min_width) / static_cast<float>(max_width);
        stability = std::clamp(stability, 0.0f, 1.0f);
        coverage = std::clamp(coverage, 0.0f, 1.0f);
        return continuity * 18.0f + coverage * 22.0f + stability * 14.0f;
    };
    auto analyze_upper_panel_candidate =
        [&](const cv::RotatedRect& red_rr, cv::Point2f out_quad[4], bool& panel_valid) -> float
    {
        panel_valid = false;
        for (int i = 0; i < 4; i++) out_quad[i] = cv::Point2f();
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
        for (int i = 0; i < 4; i++) out_quad[i] = panel_src[i];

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
        cv::Mat local_bgr;
        if (!roi_bgr.empty())
        {
            local_bgr = roi_bgr(expanded).clone();
        }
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
                float band_score = compute_bottom_band_score(bottom_mask, split_contours[i]);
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
        local_raw.copyTo(red_debug_stage_images[5]);
        red_debug_stage_rois[5] = expanded;
        red_debug_projected_valid = false;
        red_debug_local_bbox_valid = false;
        red_debug_fallback_valid = false;
        red_debug_chosen_valid = false;
        for (int qi = 0; qi < 4; qi++)
        {
            red_debug_projected_quad[qi] = cv::Point2f();
            red_debug_local_bbox_quad[qi] = cv::Point2f();
            red_debug_fallback_quad[qi] = cv::Point2f();
            red_debug_chosen_quad[qi] = cv::Point2f();
        }

        struct RefineStrategyCandidate
        {
            bool valid = false;
            uint8_t strategy = RedRoiStrategyNone;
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
            std::vector<std::vector<cv::Point>> raw_contours;
            cv::findContours(local_raw, raw_contours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
            if (raw_contours.empty()) return false;

            int best_idx = -1;
            float best_score = -1e9f;
            for (size_t idx = 0; idx < raw_contours.size(); ++idx)
            {
                float area = static_cast<float>(cv::contourArea(raw_contours[idx]));
                if (area < std::max(10.0f, static_cast<float>(MIN_AREA) * 0.12f)) continue;
                cv::Moments m = cv::moments(raw_contours[idx]);
                if (m.m00 == 0.0) continue;
                cv::Point2f local_center(static_cast<float>(m.m10 / m.m00), static_cast<float>(m.m01 / m.m00));
                cv::Point2f global_center(local_center.x + expanded.x, local_center.y + expanded.y);
                float center_dist = cv::norm(global_center - coarse_rr.center);
                float score = area - center_dist * 5.0f;
                if (score > best_score)
                {
                    best_score = score;
                    best_idx = static_cast<int>(idx);
                }
            }
            if (best_idx < 0) return false;

            std::vector<cv::Point2f> contour_pts;
            contour_pts.reserve(raw_contours[best_idx].size());
            for (const auto& pt : raw_contours[best_idx])
            {
                contour_pts.emplace_back(pt.x + expanded.x, pt.y + expanded.y);
            }
            if (contour_pts.size() < 4) return false;

            std::vector<cv::Point2f> hull_pts;
            cv::convexHull(contour_pts, hull_pts, true, true);
            std::vector<cv::Point2f> approx_pts;
            double peri = cv::arcLength(hull_pts, true);
            const double eps_list[] = {0.010, 0.016, 0.024, 0.034, 0.050, 0.070};
            bool used_poly = false;
            for (double eps_ratio : eps_list)
            {
                if (peri <= 1.0) break;
                cv::approxPolyDP(hull_pts, approx_pts, peri * eps_ratio, true);
                if (approx_pts.size() == 4 && cv::isContourConvex(approx_pts) &&
                    order_general_quad_points(approx_pts, coarse_rr, fallback_quad))
                {
                    used_poly = true;
                    break;
                }
            }
            if (!used_poly)
            {
                fallback_rr = cv::minAreaRect(contour_pts);
                order_rotated_rect_quad(fallback_rr, fallback_quad);
                fallback_strategy = RedRoiStrategySafeguard;
            }
            else
            {
                fallback_strategy = RedRoiStrategyFallback;
            }

            std::vector<cv::Point2f> quad_pts(fallback_quad, fallback_quad + 4);
            fallback_rr = cv::minAreaRect(quad_pts);
            float quad_area = std::fabs(static_cast<float>(cv::contourArea(quad_pts)));
            float mask_area = static_cast<float>(cv::countNonZero(local_raw));
            float area_ratio = quad_area / std::max(1.0f, mask_area);
            fallback_confidence = used_poly ? 0.66f : 0.38f;
            if (area_ratio < 0.55f || area_ratio > 1.85f) fallback_confidence *= 0.75f;
            return true;
        };

        auto fit_quad_from_patch_edges =
            [&](cv::RotatedRect& patch_rr, cv::Point2f patch_quad_global[4], float& patch_confidence) -> bool
        {
            patch_confidence = 0.0f;
            if (local_bgr.empty()) return false;
            cv::RotatedRect patch_rr_seed = inflate_rotated_rect_axes(coarse_rr, 1.18f, 2.10f);
            cv::Point2f src_quad[4];
            order_rotated_rect_quad(patch_rr_seed, src_quad);
            for (int qi = 0; qi < 4; ++qi)
            {
                src_quad[qi].x -= expanded.x;
                src_quad[qi].y -= expanded.y;
            }

            cv::Point2f dst_quad[4] = {
                {0.0f, 0.0f},
                {static_cast<float>(kPatchWidth - 1), 0.0f},
                {static_cast<float>(kPatchWidth - 1), static_cast<float>(kPatchHeight - 1)},
                {0.0f, static_cast<float>(kPatchHeight - 1)}
            };

            cv::Mat patch_M = cv::getPerspectiveTransform(src_quad, dst_quad);
            if (patch_M.empty()) return false;
            cv::Mat patch_bgr;
            cv::Mat patch_mask;
            cv::warpPerspective(local_bgr, patch_bgr, patch_M, cv::Size(kPatchWidth, kPatchHeight),
                                cv::INTER_LINEAR, cv::BORDER_REPLICATE);
            cv::warpPerspective(local_raw, patch_mask, patch_M, cv::Size(kPatchWidth, kPatchHeight),
                                cv::INTER_NEAREST, cv::BORDER_CONSTANT, cv::Scalar(0));
            if (patch_mask.empty() || patch_bgr.empty() || cv::countNonZero(patch_mask) < 12) return false;

            cv::Mat patch_mask_dilated;
            cv::dilate(patch_mask, patch_mask_dilated,
                       cv::getStructuringElement(cv::MORPH_RECT, cv::Size(3, 3)));

            std::vector<cv::Mat> bgr_ch;
            cv::split(patch_bgr, bgr_ch);
            if (bgr_ch.size() != 3) return false;

            cv::Mat b32, g32, r32;
            bgr_ch[0].convertTo(b32, CV_32F);
            bgr_ch[1].convertTo(g32, CV_32F);
            bgr_ch[2].convertTo(r32, CV_32F);

            cv::Mat max_bg;
            cv::max(b32, g32, max_bg);
            cv::Mat red_strength = r32 - max_bg;
            cv::max(red_strength, 0.0f, red_strength);

            cv::Mat gray, gray32;
            cv::cvtColor(patch_bgr, gray, cv::COLOR_BGR2GRAY);
            gray.convertTo(gray32, CV_32F);

            cv::Mat grad_rx, grad_ry, grad_gx, grad_gy;
            cv::Sobel(red_strength, grad_rx, CV_32F, 1, 0, 3);
            cv::Sobel(red_strength, grad_ry, CV_32F, 0, 1, 3);
            cv::Sobel(gray32, grad_gx, CV_32F, 1, 0, 3);
            cv::Sobel(gray32, grad_gy, CV_32F, 0, 1, 3);

            cv::Mat abs_grad_x = 0.70f * cv::abs(grad_rx) + 0.30f * cv::abs(grad_gx);
            cv::Mat abs_grad_y = 0.70f * cv::abs(grad_ry) + 0.30f * cv::abs(grad_gy);

            double mean_grad_x = cv::mean(abs_grad_x, patch_mask_dilated)[0];
            double mean_grad_y = cv::mean(abs_grad_y, patch_mask_dilated)[0];
            float min_score_y = std::max(8.0f, static_cast<float>(mean_grad_y) * 0.65f);
            float min_score_x = std::max(8.0f, static_cast<float>(mean_grad_x) * 0.65f);

            cv::Mat debug_edge_vis = cv::Mat::zeros(patch_mask.size(), CV_8UC1);
            for (int y = 0; y < patch_mask.rows; ++y)
            {
                for (int x = 0; x < patch_mask.cols; ++x)
                {
                    float score = 0.45f * abs_grad_x.at<float>(y, x) + 0.55f * abs_grad_y.at<float>(y, x);
                    if (patch_mask_dilated.at<uint8_t>(y, x) > 0) score += 18.0f;
                    debug_edge_vis.at<uint8_t>(y, x) = static_cast<uint8_t>(std::clamp(score, 0.0f, 255.0f));
                }
            }
            debug_edge_vis.copyTo(red_debug_stage_images[5]);
            red_debug_stage_rois[5] = expanded;

            std::vector<cv::Point2f> top_pts, bottom_pts, left_pts, right_pts;
            top_pts.reserve(kPatchWidth);
            bottom_pts.reserve(kPatchWidth);
            left_pts.reserve(kPatchHeight);
            right_pts.reserve(kPatchHeight);

            for (int x = 0; x < patch_mask.cols; ++x)
            {
                int top = -1, bottom = -1;
                int count = 0;
                for (int y = 0; y < patch_mask.rows; ++y)
                {
                    if (patch_mask.at<uint8_t>(y, x) == 0) continue;
                    if (top < 0) top = y;
                    bottom = y;
                    count++;
                }
                if (count < 2) continue;

                int top_search0 = std::max(0, top - 2);
                int top_search1 = std::min(patch_mask.rows - 1, top + std::clamp(count / 2, 3, 10));
                float best_top_score = -FLT_MAX;
                int best_top_y = top;
                for (int y = top_search0; y <= top_search1; ++y)
                {
                    float score = abs_grad_y.at<float>(y, x)
                                + red_strength.at<float>(y, x) * 0.22f
                                + (patch_mask_dilated.at<uint8_t>(y, x) > 0 ? 12.0f : 0.0f);
                    if (score > best_top_score)
                    {
                        best_top_score = score;
                        best_top_y = y;
                    }
                }
                if (best_top_score >= min_score_y)
                {
                    top_pts.emplace_back(static_cast<float>(x), static_cast<float>(best_top_y));
                }

                int bottom_search0 = std::max(0, bottom - std::clamp(count / 2, 3, 10));
                int bottom_search1 = std::min(patch_mask.rows - 1, bottom + 2);
                float best_bottom_score = -FLT_MAX;
                int best_bottom_y = bottom;
                for (int y = bottom_search0; y <= bottom_search1; ++y)
                {
                    float score = abs_grad_y.at<float>(y, x)
                                + red_strength.at<float>(y, x) * 0.22f
                                + (patch_mask_dilated.at<uint8_t>(y, x) > 0 ? 12.0f : 0.0f);
                    if (score > best_bottom_score)
                    {
                        best_bottom_score = score;
                        best_bottom_y = y;
                    }
                }
                if (best_bottom_score >= min_score_y)
                {
                    bottom_pts.emplace_back(static_cast<float>(x), static_cast<float>(best_bottom_y));
                }
            }
            for (int y = 0; y < patch_mask.rows; ++y)
            {
                int left = -1, right = -1;
                int count = 0;
                for (int x = 0; x < patch_mask.cols; ++x)
                {
                    if (patch_mask.at<uint8_t>(y, x) == 0) continue;
                    if (left < 0) left = x;
                    right = x;
                    count++;
                }
                if (count < 3) continue;

                int left_search0 = std::max(0, left - 2);
                int left_search1 = std::min(patch_mask.cols - 1, left + std::clamp(count / 3, 3, 10));
                float best_left_score = -FLT_MAX;
                int best_left_x = left;
                for (int x = left_search0; x <= left_search1; ++x)
                {
                    float score = abs_grad_x.at<float>(y, x)
                                + red_strength.at<float>(y, x) * 0.22f
                                + (patch_mask_dilated.at<uint8_t>(y, x) > 0 ? 12.0f : 0.0f);
                    if (score > best_left_score)
                    {
                        best_left_score = score;
                        best_left_x = x;
                    }
                }
                if (best_left_score >= min_score_x)
                {
                    left_pts.emplace_back(static_cast<float>(best_left_x), static_cast<float>(y));
                }

                int right_search0 = std::max(0, right - std::clamp(count / 3, 3, 10));
                int right_search1 = std::min(patch_mask.cols - 1, right + 2);
                float best_right_score = -FLT_MAX;
                int best_right_x = right;
                for (int x = right_search0; x <= right_search1; ++x)
                {
                    float score = abs_grad_x.at<float>(y, x)
                                + red_strength.at<float>(y, x) * 0.22f
                                + (patch_mask_dilated.at<uint8_t>(y, x) > 0 ? 12.0f : 0.0f);
                    if (score > best_right_score)
                    {
                        best_right_score = score;
                        best_right_x = x;
                    }
                }
                if (best_right_score >= min_score_x)
                {
                    right_pts.emplace_back(static_cast<float>(best_right_x), static_cast<float>(y));
                }
            }

            const int min_vertical_support = patch_mask.cols / 5;
            const int min_horizontal_support = patch_mask.rows / 4;
            if (static_cast<int>(top_pts.size()) < min_vertical_support ||
                static_cast<int>(bottom_pts.size()) < min_vertical_support ||
                static_cast<int>(left_pts.size()) < min_horizontal_support ||
                static_cast<int>(right_pts.size()) < min_horizontal_support)
            {
                return false;
            }

            cv::Vec4f top_line, bottom_line, left_line, right_line;
            cv::fitLine(top_pts, top_line, cv::DIST_L2, 0, 0.01, 0.01);
            cv::fitLine(bottom_pts, bottom_line, cv::DIST_L2, 0, 0.01, 0.01);
            cv::fitLine(left_pts, left_line, cv::DIST_L2, 0, 0.01, 0.01);
            cv::fitLine(right_pts, right_line, cv::DIST_L2, 0, 0.01, 0.01);

            cv::Point2f patch_quad[4];
            if (!intersect_fit_lines(top_line, left_line, patch_quad[0])) return false;
            if (!intersect_fit_lines(top_line, right_line, patch_quad[1])) return false;
            if (!intersect_fit_lines(bottom_line, right_line, patch_quad[2])) return false;
            if (!intersect_fit_lines(bottom_line, left_line, patch_quad[3])) return false;

            auto sample_mat_nearest =
                [&](const cv::Mat& mat, const cv::Point2f& pt) -> float
            {
                int x = std::clamp(static_cast<int>(std::lround(pt.x)), 0, mat.cols - 1);
                int y = std::clamp(static_cast<int>(std::lround(pt.y)), 0, mat.rows - 1);
                return mat.at<float>(y, x);
            };
            auto sample_mask_nearest =
                [&](const cv::Mat& mat, const cv::Point2f& pt) -> int
            {
                int x = std::clamp(static_cast<int>(std::lround(pt.x)), 0, mat.cols - 1);
                int y = std::clamp(static_cast<int>(std::lround(pt.y)), 0, mat.rows - 1);
                return mat.at<uint8_t>(y, x) > 0 ? 1 : 0;
            };
            auto collect_edge_points_by_normal =
                [&](const cv::Point2f& a, const cv::Point2f& b,
                    const cv::Mat& dominant_grad,
                    float inward_radius, float outward_radius,
                    int sample_count, float min_score,
                    std::vector<cv::Point2f>& out_pts) -> bool
            {
                out_pts.clear();
                cv::Point2f edge = b - a;
                float edge_len = cv::norm(edge);
                if (edge_len < 2.0f) return false;
                cv::Point2f edge_dir = edge * (1.0f / edge_len);
                cv::Point2f center = (patch_quad[0] + patch_quad[1] + patch_quad[2] + patch_quad[3]) * 0.25f;
                cv::Point2f mid = (a + b) * 0.5f;
                cv::Point2f normal(-edge_dir.y, edge_dir.x);
                if (normal.dot(center - mid) < 0.0f) normal = -normal; // 指向内部

                sample_count = std::max(sample_count, 6);
                for (int i = 0; i < sample_count; ++i)
                {
                    float t = (sample_count == 1) ? 0.5f : static_cast<float>(i) / static_cast<float>(sample_count - 1);
                    cv::Point2f base = a * (1.0f - t) + b * t;
                    float best_score = -FLT_MAX;
                    cv::Point2f best_pt = base;
                    bool found = false;
                    for (float d = -outward_radius; d <= inward_radius; d += 0.5f)
                    {
                        cv::Point2f cand = base + normal * d;
                        if (cand.x < 1.0f || cand.x > patch_mask.cols - 2.0f ||
                            cand.y < 1.0f || cand.y > patch_mask.rows - 2.0f)
                        {
                            continue;
                        }
                        cv::Point2f inside_probe = cand + normal * 1.5f;
                        cv::Point2f outside_probe = cand - normal * 1.5f;
                        float grad_score = sample_mat_nearest(dominant_grad, cand);
                        float red_here = sample_mat_nearest(red_strength, cand);
                        float red_in = sample_mat_nearest(red_strength, inside_probe);
                        float red_out = sample_mat_nearest(red_strength, outside_probe);
                        int mask_in = sample_mask_nearest(patch_mask, inside_probe);
                        int mask_out = sample_mask_nearest(patch_mask, outside_probe);
                        float transition = (mask_in ? 9.0f : -4.0f) + (!mask_out ? 7.0f : -3.0f);
                        float red_step = std::clamp(red_in - red_out, -40.0f, 80.0f) * 0.18f;
                        float shell_bonus = sample_mask_nearest(patch_mask_dilated, cand) ? 4.0f : 0.0f;
                        float center_penalty = std::fabs(d) * 0.7f;
                        float score = grad_score + red_here * 0.08f + transition + red_step + shell_bonus - center_penalty;
                        if (score > best_score)
                        {
                            best_score = score;
                            best_pt = cand;
                            found = true;
                        }
                    }
                    if (found && best_score >= min_score)
                    {
                        out_pts.push_back(best_pt);
                    }
                }
                return static_cast<int>(out_pts.size()) >= std::max(5, sample_count / 2);
            };

            std::vector<cv::Point2f> top_pts_refined, bottom_pts_refined, left_pts_refined, right_pts_refined;
            float refine_score_y = std::max(min_score_y - 2.5f, 7.0f);
            float refine_score_x = std::max(min_score_x - 2.5f, 7.0f);
            bool top_refined = collect_edge_points_by_normal(
                patch_quad[0], patch_quad[1], abs_grad_y, 5.0f, 4.0f,
                std::max(10, static_cast<int>(cv::norm(patch_quad[1] - patch_quad[0]) / 2.5f)),
                refine_score_y, top_pts_refined);
            bool bottom_refined = collect_edge_points_by_normal(
                patch_quad[3], patch_quad[2], abs_grad_y, 5.0f, 4.0f,
                std::max(10, static_cast<int>(cv::norm(patch_quad[2] - patch_quad[3]) / 2.5f)),
                refine_score_y, bottom_pts_refined);
            bool left_refined = collect_edge_points_by_normal(
                patch_quad[0], patch_quad[3], abs_grad_x, 4.5f, 3.5f,
                std::max(8, static_cast<int>(cv::norm(patch_quad[3] - patch_quad[0]) / 1.8f)),
                refine_score_x, left_pts_refined);
            bool right_refined = collect_edge_points_by_normal(
                patch_quad[1], patch_quad[2], abs_grad_x, 4.5f, 3.5f,
                std::max(8, static_cast<int>(cv::norm(patch_quad[2] - patch_quad[1]) / 1.8f)),
                refine_score_x, right_pts_refined);

            if (top_refined && bottom_refined && left_refined && right_refined)
            {
                top_pts = std::move(top_pts_refined);
                bottom_pts = std::move(bottom_pts_refined);
                left_pts = std::move(left_pts_refined);
                right_pts = std::move(right_pts_refined);

                cv::fitLine(top_pts, top_line, cv::DIST_L2, 0, 0.01, 0.01);
                cv::fitLine(bottom_pts, bottom_line, cv::DIST_L2, 0, 0.01, 0.01);
                cv::fitLine(left_pts, left_line, cv::DIST_L2, 0, 0.01, 0.01);
                cv::fitLine(right_pts, right_line, cv::DIST_L2, 0, 0.01, 0.01);

                if (!intersect_fit_lines(top_line, left_line, patch_quad[0])) return false;
                if (!intersect_fit_lines(top_line, right_line, patch_quad[1])) return false;
                if (!intersect_fit_lines(bottom_line, right_line, patch_quad[2])) return false;
                if (!intersect_fit_lines(bottom_line, left_line, patch_quad[3])) return false;
            }

            for (int qi = 0; qi < 4; ++qi)
            {
                if (patch_quad[qi].x < -6.0f || patch_quad[qi].x > patch_mask.cols + 6.0f ||
                    patch_quad[qi].y < -6.0f || patch_quad[qi].y > patch_mask.rows + 6.0f)
                {
                    return false;
                }
            }

            float top_bottom_angle = angle_between_lines_deg(top_line, bottom_line);
            float left_right_angle = angle_between_lines_deg(left_line, right_line);
            if (top_bottom_angle > 10.0f || left_right_angle > 12.0f) return false;

            float top_err = mean_line_distance(top_pts, top_line);
            float bottom_err = mean_line_distance(bottom_pts, bottom_line);
            float left_err = mean_line_distance(left_pts, left_line);
            float right_err = mean_line_distance(right_pts, right_line);
            float mean_err = (top_err + bottom_err + left_err + right_err) * 0.25f;
            if (mean_err > 1.9f) return false;

            std::vector<cv::Point2f> quad_pts_patch(patch_quad, patch_quad + 4);
            float quad_area = std::fabs(static_cast<float>(cv::contourArea(quad_pts_patch)));
            float mask_area = static_cast<float>(cv::countNonZero(patch_mask));
            float area_ratio = quad_area / std::max(1.0f, mask_area);
            if (area_ratio < 0.68f || area_ratio > 1.48f) return false;

            float top_len = cv::norm(patch_quad[1] - patch_quad[0]);
            float bottom_len = cv::norm(patch_quad[2] - patch_quad[3]);
            float left_len = cv::norm(patch_quad[3] - patch_quad[0]);
            float right_len = cv::norm(patch_quad[2] - patch_quad[1]);
            float width = 0.5f * (top_len + bottom_len);
            float height = 0.5f * (left_len + right_len);
            if (width < 8.0f || height < 3.0f) return false;
            float aspect = width / std::max(1.0f, height);
            if (aspect < 1.5f || aspect > 7.8f) return false;

            cv::Mat inv_patch_M;
            if (cv::invert(patch_M, inv_patch_M) <= 0.0) return false;
            std::vector<cv::Point2f> patch_vec(patch_quad, patch_quad + 4);
            std::vector<cv::Point2f> global_vec;
            cv::perspectiveTransform(patch_vec, global_vec, inv_patch_M);
            if (global_vec.size() != 4) return false;
            for (int qi = 0; qi < 4; ++qi)
            {
                patch_quad_global[qi].x = global_vec[qi].x + expanded.x;
                patch_quad_global[qi].y = global_vec[qi].y + expanded.y;
            }
            std::vector<cv::Point2f> global_quad_pts(patch_quad_global, patch_quad_global + 4);
            patch_rr = cv::minAreaRect(global_quad_pts);
            patch_confidence = 0.55f
                             + std::clamp((area_ratio - 0.72f) / 0.60f, 0.0f, 0.25f)
                             + std::clamp((2.2f - mean_err) / 2.2f, 0.0f, 0.20f);
            patch_confidence = std::clamp(patch_confidence, 0.0f, 0.98f);
            return true;
        };

        RefineStrategyCandidate main_candidate;
        {
            cv::RotatedRect patch_rr;
            cv::Point2f patch_quad[4];
            float patch_confidence = 0.0f;
            bool patch_ok = fit_quad_from_patch_edges(patch_rr, patch_quad, patch_confidence);
            if (patch_ok)
            {
                main_candidate.valid = true;
                main_candidate.strategy = RedRoiStrategyMain;
                main_candidate.rr = patch_rr;
                main_candidate.confidence = patch_confidence;
                for (int qi = 0; qi < 4; ++qi) main_candidate.quad[qi] = patch_quad[qi];
                red_debug_projected_valid = true;
                red_debug_local_bbox_valid = true;
                for (int qi = 0; qi < 4; ++qi)
                {
                    red_debug_projected_quad[qi] = patch_quad[qi];
                    red_debug_local_bbox_quad[qi] = patch_quad[qi];
                }
            }
        }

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
                fallback_candidate.rr = fallback_rr;
                fallback_candidate.confidence = fallback_confidence;
                for (int qi = 0; qi < 4; ++qi) fallback_candidate.quad[qi] = fallback_quad[qi];
                red_debug_fallback_valid = true;
                for (int qi = 0; qi < 4; ++qi) red_debug_fallback_quad[qi] = fallback_quad[qi];
            }
        }

        auto candidate_available =
            [&](uint8_t strategy) -> bool
        {
            return (main_candidate.valid && main_candidate.strategy == strategy) ||
                   (fallback_candidate.valid && fallback_candidate.strategy == strategy);
        };
        auto get_candidate =
            [&](uint8_t strategy) -> const RefineStrategyCandidate*
        {
            if (main_candidate.valid && main_candidate.strategy == strategy) return &main_candidate;
            if (fallback_candidate.valid && fallback_candidate.strategy == strategy) return &fallback_candidate;
            return nullptr;
        };
        auto choose_backup_for_target =
            [&](uint8_t desired_strategy) -> uint8_t
        {
            if (candidate_available(desired_strategy)) return desired_strategy;
            if (desired_strategy == RedRoiStrategyFallback)
            {
                if (candidate_available(RedRoiStrategySafeguard)) return RedRoiStrategySafeguard;
                if (candidate_available(RedRoiStrategyMain)) return RedRoiStrategyMain;
            }
            else if (desired_strategy == RedRoiStrategyMain)
            {
                if (candidate_available(RedRoiStrategyFallback)) return RedRoiStrategyFallback;
                if (candidate_available(RedRoiStrategySafeguard)) return RedRoiStrategySafeguard;
            }
            else if (desired_strategy == RedRoiStrategySafeguard)
            {
                if (candidate_available(RedRoiStrategyFallback)) return RedRoiStrategyFallback;
                if (candidate_available(RedRoiStrategyMain)) return RedRoiStrategyMain;
            }
            if (candidate_available(RedRoiStrategyMain)) return RedRoiStrategyMain;
            if (candidate_available(RedRoiStrategyFallback)) return RedRoiStrategyFallback;
            if (candidate_available(RedRoiStrategySafeguard)) return RedRoiStrategySafeguard;
            return RedRoiStrategyNone;
        };
        auto clear_pending_switch = [&]()
        {
            g_red_roi_pending_strategy = RedRoiStrategyNone;
            g_red_roi_pending_frames = 0;
        };
        auto update_pending_switch =
            [&](uint8_t target_strategy, uint8_t required_frames) -> bool
        {
            if (target_strategy == RedRoiStrategyNone) return false;
            if (g_red_roi_pending_strategy != target_strategy)
            {
                g_red_roi_pending_strategy = target_strategy;
                g_red_roi_pending_frames = 1;
            }
            else
            {
                g_red_roi_pending_frames++;
            }
            if (g_red_roi_pending_frames >= std::max<uint8_t>(1, required_frames))
            {
                g_red_roi_active_strategy = target_strategy;
                clear_pending_switch();
                return true;
            }
            return false;
        };
        auto lock_selected_candidate =
            [&](const RefineStrategyCandidate& candidate)
        {
            g_red_roi_locked_rr = candidate.rr;
            g_red_roi_locked_confidence = candidate.confidence;
            g_red_roi_locked_valid = true;
            for (int qi = 0; qi < 4; ++qi) g_red_roi_locked_quad[qi] = candidate.quad[qi];
        };
        auto fill_output_from_candidate =
            [&](const RefineStrategyCandidate& candidate)
        {
            refined_rr = candidate.rr;
            refined_confidence = candidate.confidence;
            for (int qi = 0; qi < 4; ++qi)
            {
                refined_quad[qi] = candidate.quad[qi];
                red_debug_chosen_quad[qi] = candidate.quad[qi];
            }
            red_debug_chosen_valid = true;
            red_debug_strategy_name = red_roi_strategy_to_name(candidate.strategy);
        };
        uint8_t preferred_strategy = red_roi_default_strategy;
        if (red_roi_strategy_mode == RedRoiStrategyLockMain) preferred_strategy = RedRoiStrategyMain;
        else if (red_roi_strategy_mode == RedRoiStrategyLockFallback) preferred_strategy = RedRoiStrategyFallback;
        else if (red_roi_strategy_mode == RedRoiStrategyLockSafeguard) preferred_strategy = RedRoiStrategySafeguard;
        auto choose_frame_best_strategy =
            [&]() -> uint8_t
        {
            const RefineStrategyCandidate* main = get_candidate(RedRoiStrategyMain);
            const RefineStrategyCandidate* fallback = get_candidate(RedRoiStrategyFallback);
            const RefineStrategyCandidate* safeguard = get_candidate(RedRoiStrategySafeguard);

            if (main && fallback)
            {
                if (main->confidence > fallback->confidence + red_roi_switch_conf_margin) return RedRoiStrategyMain;
                if (fallback->confidence > main->confidence + red_roi_switch_conf_margin) return RedRoiStrategyFallback;
                if (g_red_roi_active_strategy == RedRoiStrategyMain || g_red_roi_active_strategy == RedRoiStrategyFallback)
                    return g_red_roi_active_strategy;
                if (preferred_strategy == RedRoiStrategyFallback) return RedRoiStrategyFallback;
                return RedRoiStrategyMain;
            }
            if (main) return RedRoiStrategyMain;
            if (fallback) return RedRoiStrategyFallback;
            if (safeguard) return RedRoiStrategySafeguard;
            return RedRoiStrategyNone;
        };

        // 手动模式：优先锁定指定方案；若该方案当前不可用，则按更安全的备份顺序降级。
        if (red_roi_strategy_mode != RedRoiStrategyAuto)
        {
            uint8_t locked_choice = choose_backup_for_target(preferred_strategy);
            const RefineStrategyCandidate* chosen = get_candidate(locked_choice);
            if (!chosen) return false;
            g_red_roi_active_strategy = locked_choice;
            clear_pending_switch();
            lock_selected_candidate(*chosen);
            fill_output_from_candidate(*chosen);
            return true;
        }

        // 自动模式：首次进入时先锁到默认方案，避免每帧重新从 Main/Fallback 中抢占。
        if (g_red_roi_active_strategy == RedRoiStrategyNone)
        {
            g_red_roi_active_strategy = choose_backup_for_target(preferred_strategy);
            clear_pending_switch();
        }

        uint8_t frame_strategy = choose_frame_best_strategy();
        if (frame_strategy == RedRoiStrategyNone)
        {
            if (g_red_roi_locked_valid && g_red_roi_active_strategy != RedRoiStrategyNone)
            {
                // 仅当本帧完全没有任何可用候选时，才短暂复用上一帧锁定结果。
                refined_rr = g_red_roi_locked_rr;
                refined_confidence = g_red_roi_locked_confidence;
                for (int qi = 0; qi < 4; ++qi)
                {
                    refined_quad[qi] = g_red_roi_locked_quad[qi];
                    red_debug_chosen_quad[qi] = g_red_roi_locked_quad[qi];
                }
                red_debug_chosen_valid = true;
                red_debug_strategy_name = red_roi_strategy_to_name(g_red_roi_active_strategy);
                return true;
            }
            return false;
        }

        // 只对“方案身份切换”加迟滞；本帧输出始终优先跟随本帧最佳候选。
        if (frame_strategy != g_red_roi_active_strategy)
        {
            uint8_t required_frames =
                (frame_strategy == preferred_strategy) ? red_roi_switch_recover_frames : red_roi_switch_fail_frames;
            update_pending_switch(frame_strategy, required_frames);
        }
        else
        {
            clear_pending_switch();
        }

        const RefineStrategyCandidate* chosen = get_candidate(frame_strategy);
        if (!chosen) return false;
        lock_selected_candidate(*chosen);
        fill_output_from_candidate(*chosen);
        return true;
    };
    float best_outer_score = -1e9f;
    cv::Rect best_rect;
    cv::Point2f best_panel_quad[4];
    for (int i = 0; i < 4; i++) best_panel_quad[i] = cv::Point2f();
    bool best_panel_valid = false;
    float best_panel_score = 0.0f;
    for(size_t i = 0; i < contours.size(); ++i)
    {
        red_block_area = cv::contourArea(contours[i]);
        if(red_block_area < MIN_AREA) continue;
        // printf("area: %.2f\n", red_block_area);
        cv::Moments m = cv::moments(contours[i]);
        if(m.m00 == 0) continue;
        double cx = m.m10 / m.m00 + col_min;  // 绝对 x
        cv::Rect current_rect = cv::boundingRect(contours[i]);
        // // 过滤宽高比不符的候选区域
        // if(current_rect.height >= current_rect.width) continue;
        double absolute_y = current_rect.y + row_min + current_rect.height / 2;
        bool box_center = ((cx - col_min) >= (col_max - col_min) * CENTER_TOLERANCE) && ((cx - col_min) <= (col_max - col_min) * (1.0f - CENTER_TOLERANCE));
        bool box_enough = red_block_area > MIN_AREA && red_block_area < MAX_AREA;
        if(box_center && box_enough)
        {
            find_block = true;
            std::vector<cv::Point> coarse_hull;
            cv::convexHull(contours[i], coarse_hull, true, true);
            const std::vector<cv::Point>& coarse_rr_pts = (coarse_hull.size() >= 4) ? coarse_hull : contours[i];
            cv::RotatedRect coarse_rr = cv::minAreaRect(coarse_rr_pts);  // ROI局部坐标
            coarse_rr = inflate_rotated_rect_axes(coarse_rr, kCoarseHullLongScale, kCoarseHullShortScale);
            cv::Point2f coarse_quad[4];
            std::vector<cv::Point2f> contour_f;
            contour_f.reserve(contours[i].size());
            for (const auto& pt : contours[i])
                contour_f.emplace_back(static_cast<float>(pt.x), static_cast<float>(pt.y));
            if (!fit_quad_from_contour(contour_f, coarse_rr, coarse_quad))
                order_rotated_rect_quad(coarse_rr, coarse_quad);
            float box_w = static_cast<float>(std::max(1, current_rect.width));
            float bottom_y = static_cast<float>(current_rect.y + current_rect.height);
            float center_offset = static_cast<float>(std::fabs(cx - (col_min + col_max) * 0.5));
            cv::RotatedRect refined_rr;
            cv::Point2f raw_quad[4];
            float refined_confidence = 0.0f;
            bool refined_ok = refine_rotated_box_from_raw_mask(current_rect, coarse_rr, refined_rr, raw_quad, refined_confidence);
            cv::RotatedRect panel_rr = refined_ok ? refined_rr : coarse_rr;
            cv::Point2f candidate_panel_quad[4];
            bool candidate_panel_valid = false;
            float upper_panel_score = analyze_upper_panel_candidate(panel_rr, candidate_panel_quad, candidate_panel_valid);
            float outer_score = (refined_ok ? 180.0f : 0.0f)
                              + refined_confidence * 140.0f
                              + static_cast<float>(red_block_area)
                              + bottom_y * 1.2f
                              + box_w * 0.8f
                              - center_offset * 1.35f;
            if(outer_score > best_outer_score)
            {
                best_outer_score = outer_score;
                best_rect = current_rect;
                red_debug_coarse_rr = coarse_rr;
                red_debug_coarse_valid = true;
                for (int qi = 0; qi < 4; qi++) red_debug_coarse_quad[qi] = coarse_quad[qi];
                Red.rotated_box = refined_ok ? refined_rr : coarse_rr;
                if (!refined_ok) red_debug_strategy_name = "Coarse";
                if (!refined_ok) order_rotated_rect_quad(Red.rotated_box, raw_quad);
                red_debug_refined_rr = Red.rotated_box;
                red_debug_refined_valid = true;
                for (int qi = 0; qi < 4; qi++) red_debug_refined_quad[qi] = raw_quad[qi];
                best_rect = Red.rotated_box.boundingRect();
                best_rect &= cv::Rect(0, 0, roi_w, roi_h);
                Red.area = red_block_area;
                Red.bounding_box = best_rect;
                best_panel_valid = candidate_panel_valid;
                best_panel_score = upper_panel_score;
                for (int qi = 0; qi < 4; qi++) best_panel_quad[qi] = candidate_panel_quad[qi];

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
                    float quad_move = 0.0f;
                    for (int qi = 0; qi < 4; qi++) quad_move += cv::norm(raw_quad[qi] - smooth_quad[qi]);
                    quad_move *= 0.25f;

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
                            for (int qi = 0; qi < 4; qi++) Red.quad[qi] = raw_quad[qi];
                        }
                        else
                        {
                            sa = smooth_rr.angle;  // 翻转：保持旧角度
                            // 同时恢复旧尺寸（翻转帧的宽高是交换过的，不可靠）
                            ss = smooth_rr.size;
                            for (int qi = 0; qi < 4; qi++) Red.quad[qi] = smooth_quad[qi];
                        }
                    }
                    else
                    {
                        float a_ang = fast_realign ? std::max(alpha_ang, 0.72f) : alpha_ang;
                        da = std::max(-max_da, std::min(max_da, da));
                        sa = smooth_rr.angle + da * a_ang;
                        if (sa < -90.0f) sa += 180.0f;
                        if (sa >=  0.0f) sa -= 180.0f;
                        for (int qi = 0; qi < 4; qi++)
                            Red.quad[qi] = smooth_quad[qi] * (1.0f - a_quad) + raw_quad[qi] * a_quad;
                    }
                    Red.rotated_box = cv::RotatedRect(sc, ss, sa);
                }
                else
                {
                    for (int qi = 0; qi < 4; qi++) Red.quad[qi] = raw_quad[qi];
                }
                smooth_rr = Red.rotated_box;
                for (int qi = 0; qi < 4; qi++) smooth_quad[qi] = Red.quad[qi];
                smooth_valid = true;
                Red.quad_valid = true;
                Red.panel_valid = best_panel_valid;
                Red.panel_score = best_panel_score;
                for (int qi = 0; qi < 4; qi++) Red.panel_quad[qi] = best_panel_quad[qi];
            }
            if(model_coord_flag == 0)
            {
                model_coord_flag = 1;
                model_control.block_x = (uint8_t)(cx/2); // y 轴坐标
                model_control.block_y = (uint8_t)(absolute_y/2); // x 轴坐标
                model_control.middle_end_row = center.middle_end_row + 5;
                model_control.middle_end_column = center.middle[center.middle_end_row + 5].column - START_MIDDLE_COLUMN;
                printf("[SUCCESS] Red Block Found!\r\n");
                printf("\033[1;33m[DEBUG]\033[0m red block: (row = %d, column = %d)   end point = (row = %d, column = %d) \n", model_control.block_y, model_control.block_x, model_control.middle_end_row, model_control.middle_end_column);
            }
        }
    }
    if(find_block)
    {
        bottom_left_x = best_rect.x + col_min;
        bottom_left_y = best_rect.y + row_min + best_rect.height;
        red_block_w = best_rect.width;
        red_block_h = best_rect.height;
        stop.detect_RGB_red = true;
        // 旋转矩形转全帧坐标
        cv::RotatedRect local_rr = Red.rotated_box;
        Red.rotated_box = cv::RotatedRect(cv::Point2f(local_rr.center.x + col_min, local_rr.center.y + row_min), local_rr.size, local_rr.angle);
        if (Red.quad_valid)
        {
            for (int qi = 0; qi < 4; qi++)
            {
                Red.quad[qi].x += col_min;
                Red.quad[qi].y += row_min;
            }
        }
        if (Red.panel_valid)
        {
            for (int qi = 0; qi < 4; qi++)
            {
                Red.panel_quad[qi].x += col_min;
                Red.panel_quad[qi].y += row_min;
            }
        }
        if (red_debug_coarse_valid)
        {
            red_debug_coarse_rr = cv::RotatedRect(
                cv::Point2f(red_debug_coarse_rr.center.x + col_min, red_debug_coarse_rr.center.y + row_min),
                red_debug_coarse_rr.size,
                red_debug_coarse_rr.angle);
            for (int qi = 0; qi < 4; qi++)
            {
                red_debug_coarse_quad[qi].x += col_min;
                red_debug_coarse_quad[qi].y += row_min;
            }
        }
        if (red_debug_projected_valid)
        {
            for (int qi = 0; qi < 4; qi++)
            {
                red_debug_projected_quad[qi].x += col_min;
                red_debug_projected_quad[qi].y += row_min;
            }
        }
        if (red_debug_local_bbox_valid)
        {
            for (int qi = 0; qi < 4; qi++)
            {
                red_debug_local_bbox_quad[qi].x += col_min;
                red_debug_local_bbox_quad[qi].y += row_min;
            }
        }
        if (red_debug_fallback_valid)
        {
            for (int qi = 0; qi < 4; qi++)
            {
                red_debug_fallback_quad[qi].x += col_min;
                red_debug_fallback_quad[qi].y += row_min;
            }
        }
        if (red_debug_chosen_valid)
        {
            for (int qi = 0; qi < 4; qi++)
            {
                red_debug_chosen_quad[qi].x += col_min;
                red_debug_chosen_quad[qi].y += row_min;
            }
        }
        if (red_debug_refined_valid)
        {
            red_debug_refined_rr = cv::RotatedRect(
                cv::Point2f(red_debug_refined_rr.center.x + col_min, red_debug_refined_rr.center.y + row_min),
                red_debug_refined_rr.size,
                red_debug_refined_rr.angle);
            for (int qi = 0; qi < 4; qi++)
            {
                red_debug_refined_quad[qi].x += col_min;
                red_debug_refined_quad[qi].y += row_min;
            }
        }
        Red.angle = local_rr.angle;
        Red.found = true;
    }
    else
    {
        reset_red_detection_state();
    }
    return find_block;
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
    if(rgb_image == NULL)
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
    if(row_max <= row_min || col_max <= col_min)
    {
        return 0.0f;
    }
    // 提取矩形框ROI
    int16_t roi_w = col_max - col_min;
    int16_t roi_h = row_max - row_min;
    cv::Mat roi_rgb565(roi_h, roi_w, CV_8UC2);
    for(int16_t r = 0; r < roi_h; r++)
    {
        memcpy(roi_rgb565.ptr(r), rgb_image + (row_min + r) * UVC_WIDTH + col_min, roi_w * 2);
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
    for(size_t i = 0; i < contours.size(); ++i)
    {
        float area = cv::contourArea(contours[i]);
        if(area < MIN_AREA) 
        {
            continue; // 过滤掉太小的噪点
        }
        if(area > max_area)
        {
            max_area = area;
        }
    }
    return max_area;
}

uint8_t model_index_categorize(void)
{
    uint8_t type = 0;
    #if (MODEL_SELECTION == 2 && NCNN_OUTPUT_CLASS_NUM == 3) || (MODEL_SELECTION == 1 && TFLITE_OUTPUT_CLASS_NUM == 3)
    switch (Active_classifier.getPredictionIndex())
    {
        case Weapon:        //武器
            type = 1;
            break;
        case Supplies:      //物资
            type = 2;
            break;
        case Vehicle:       //载具
            type = 3;
            break;
        default:
            break;
    }
    #elif (MODEL_SELECTION == 2 && NCNN_OUTPUT_CLASS_NUM == 6) || (MODEL_SELECTION == 1 && TFLITE_OUTPUT_CLASS_NUM == 6)
    switch (Active_classifier.getPredictionIndex())
    {
        case Firearms:      //武器-枪械
            type = 1;
            break;
        case Explosive:     //武器-炸药
            type = 1;
            break;
        case First_Aid_Kit: //物资-急救包
            type = 2;
            break;
        case Telescope:     //物资-望远镜
            type = 2;
            break;
        case Armoured:      //载具-装甲车
            type = 3;
            break;
        case Ambulance:     //载具-救护车   
            type = 3;
            break;
        default:
            break;
    }
    #endif
    return type;
}

/**
 * @brief 搜索模型
 * @param void
 * @return void
 * @note 搜索模型，返回其类型
 * @author YuYu
 */
#if MODEL_TESTING == 0
static bool model_finish_flag = false;
#endif

void detect_model(void)
{
    // 模型识别
    #if MODEL_TESTING == 1
    static int16_t i = 0;
    i++;
    if(i >= 2)
    {
        model_type = 2;
        printf("model type: %d\n", model_type);
    }
    if(i >= 4) // 假设0.03s识别完模型
    {
        // classifier.resetMajorityFilter(); // 清除滤波器状态，避免误判持续影响后续识别(静态测试保持注释状态,车辆动态识别时启用)
        i = 0;
    }
    #else
    static uint8_t i = 0;
    float confidence = Active_classifier.getPredictionConfidence();
    if(confidence >= CONFIDENCE_THRESHOLD)
    {
        model_output[i] = Active_classifier.getPredictionIndex();
    }
    else
    {
        model_output[i] = -1; // 低于阈值，丢弃本次预测
    }
    i = (i + 1) % 5;
    // 5帧窗口多数投票：统计各类别出现次数
    int count[NCNN_OUTPUT_CLASS_NUM] = {0};
    int valid_frames = 0;
    for(int j = 0; j < 5; j++)
    {
        if(model_output[j] >= 0)
        {
            count[model_output[j]]++;
            valid_frames++;
        }
    }
    int best_class = -1, best_cnt = 0;
    for(int j = 0; j < NCNN_OUTPUT_CLASS_NUM; j++)
    {
        if(count[j] > best_cnt)
        {
            best_cnt = count[j];
            best_class = j;
        }
    }
    // 强力共识(≥3票) 或 窗口满5帧且有≥2票 → 输出结果
    if(!model_finish_flag && (best_cnt >= 3 || (valid_frames >= 5 && best_cnt >= 2)))
    {
        model_type = model_index_categorize();
        model_finish_flag = true;
        printf("model output: %s (%.2f) | votes: %d/%d | model type: %d\n",
               Active_classifier.getPredictionLabel(), confidence, best_cnt, valid_frames, model_type);
    }
    else if(!model_finish_flag && valid_frames >= 5 && best_cnt < 2) // 5帧满但无2票一致
    {
        model_type = 3; // 识别失败默认载具
        model_finish_flag = true;
        printf("model output failed (best=%d cnt=%d/%d); model type: %d (default Vehicle)\n",
               best_class, best_cnt, valid_frames, model_type);
    }
    if(model_finish_flag == true)
    {
        i = 0;
        Active_classifier.resetMajorityFilter(); // 清除滤波器状态，避免误判持续影响后续识别(静态测试保持注释状态,车辆动态识别时启用)
        memset(model_output, -1, sizeof(model_output));
        model_finish_flag = false;
    }
    #endif
}
/****************************** model ******************************/
  
/****************************** filter ******************************/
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
    if(window_size <= 0 || max_classes <= 0)
    {
        return NULL;
    }
    MajorityVoteFilter *filter = (MajorityVoteFilter*)malloc(sizeof(MajorityVoteFilter));
    if(!filter) 
    {
        return NULL;
    }
    // 初始化窗口
    filter->window_size = window_size;
    filter->max_classes = max_classes;
    filter->history = (int16_t*)calloc(window_size, sizeof(int16_t));
    filter->counts = (int16_t*)calloc(max_classes, sizeof(int16_t));
    filter->head = 0;
    filter->filled = 0;
    // 初始化计数数组
    if(!filter->history || !filter->counts)
    {
        free(filter->history);
        free(filter->counts);
        free(filter);
        return NULL;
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
    if(filter)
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
    if(!filter || class_id < 0 || class_id >= filter->max_classes)
    {
        return -1;
    }
    // 如果窗口已满，先移除将要被覆盖的旧类别
    if(filter->filled == filter->window_size)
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

/****************************** filter ******************************/

/****************************** model_roi ******************************/
bool get_model_roi(cv::Mat& src_bgr, cv::Mat& roi_img, cv::Rect& roi_rect,
                   bool draw_result)
{
    static cv::Point2f smooth_src_pts[4];
    static bool smooth_src_valid = false;
    roi_img.release();
    roi_rect = cv::Rect();
    if (!Red.found)
    {
        smooth_src_valid = false;
        return false;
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
    if (red_height < 1.0f) return false;

    up_dir /= red_height;
    cv::Point2f side_dir = upper_right - upper_left;
    float red_top_width = cv::norm(side_dir);
    if (red_top_width < 1.0f) return false;
    side_dir /= red_top_width;
    cv::Point2f left_edge_dir = upper_left - lower_left;
    float left_edge_len = cv::norm(left_edge_dir);
    if (left_edge_len < 1.0f) return false;
    left_edge_dir /= left_edge_len;
    if (left_edge_dir.dot(up_dir) < 0.0f) left_edge_dir = -left_edge_dir;

    cv::Point2f right_edge_dir = upper_right - lower_right;
    float right_edge_len = cv::norm(right_edge_dir);
    if (right_edge_len < 1.0f) return false;
    right_edge_dir /= right_edge_len;
    if (right_edge_dir.dot(up_dir) < 0.0f) right_edge_dir = -right_edge_dir;

    // 以 -90 度为近似正视基准，转向越大越保守地放大 ROI，优先避免弯道斜视时图案被截断。
    float angle_error = Red.angle + 90.0f;
    if (angle_error > 90.0f) angle_error -= 180.0f;
    if (angle_error < -90.0f) angle_error += 180.0f;
    float angle_ratio = std::min(1.0f, std::fabs(angle_error) / 60.0f);
    float skew_ratio = std::min(1.0f, std::fabs(up_dir.x));
    float far_ratio_h = std::clamp((12.0f - red_height) / 8.0f, 0.0f, 1.0f);
    float far_ratio_a = std::clamp((260.0f - Red.area) / 180.0f, 0.0f, 1.0f);
    float far_ratio_w = std::clamp((20.0f - red_top_width) / 10.0f, 0.0f, 1.0f);
    float far_ratio = std::max(std::max(far_ratio_h, far_ratio_a), far_ratio_w);
    float top_width_lift = std::clamp(red_top_width * (0.08f + 0.03f * angle_ratio + 0.05f * far_ratio), 0.0f, 6.0f);
    float extra_top_raise = std::clamp(red_top_width * (0.04f + 0.02f * skew_ratio + 0.03f * angle_ratio + 0.05f * far_ratio), 0.0f, 4.0f);
    float extend = red_height * (1.48f + 0.16f * angle_ratio + 0.24f * far_ratio) + top_width_lift;
    float top_side_pad = std::clamp(red_top_width * (0.005f + 0.015f * skew_ratio + 0.015f * angle_ratio + 0.020f * far_ratio), 0.0f, 4.0f);
    float bottom_side_pad = std::clamp(red_top_width * (0.0f + 0.005f * skew_ratio + 0.005f * angle_ratio + 0.010f * far_ratio), 0.0f, 2.0f);
    float top_extra_up = std::clamp(red_height * (0.05f + 0.06f * skew_ratio + 0.10f * angle_ratio + 0.12f * far_ratio) + extra_top_raise, 0.0f, 10.0f);
    float bottom_backoff = std::clamp(red_height * (0.08f + 0.05f * far_ratio) + red_top_width * 0.015f, 0.0f, 4.0f);

    cv::Point2f src_pts[4] = {
        upper_left  + left_edge_dir  * (extend + top_extra_up) - side_dir * top_side_pad,
        upper_right + right_edge_dir * (extend + top_extra_up) + side_dir * top_side_pad,
        lower_right - right_edge_dir * bottom_backoff + side_dir * bottom_side_pad,
        lower_left  - left_edge_dir  * bottom_backoff - side_dir * bottom_side_pad
    };

    // A2：若上方面板候选可靠，则将其作为模板上边界参与ROI构造，而不是只依赖红条上延。
    if (Red.panel_valid)
    {
        cv::Point2f panel_tl = Red.panel_quad[0];
        cv::Point2f panel_tr = Red.panel_quad[1];
        cv::Point2f panel_side = panel_tr - panel_tl;
        float panel_top_width = cv::norm(panel_side);
        if (panel_top_width >= 1.0f)
        {
            panel_side /= panel_top_width;
            cv::Point2f panel_left_dir = panel_tl - lower_left;
            float panel_left_len = cv::norm(panel_left_dir);
            cv::Point2f panel_right_dir = panel_tr - lower_right;
            float panel_right_len = cv::norm(panel_right_dir);
            if (panel_left_len >= 1.0f && panel_right_len >= 1.0f)
            {
                panel_left_dir /= panel_left_len;
                panel_right_dir /= panel_right_len;
                if (panel_left_dir.dot(up_dir) < 0.0f) panel_left_dir = -panel_left_dir;
                if (panel_right_dir.dot(up_dir) < 0.0f) panel_right_dir = -panel_right_dir;

                float panel_trust = std::clamp((Red.panel_score - 10.0f) / 16.0f, 0.0f, 0.85f);
                // 远处小目标时，上方面板候选更容易受像素量不足影响而把ROI带偏。
                panel_trust *= (1.0f - 0.42f * far_ratio);
                float panel_top_extra = std::clamp(red_height * (0.02f + 0.04f * angle_ratio + 0.04f * far_ratio), 0.0f, 4.0f);
                float panel_top_pad = std::clamp(panel_top_width * (0.01f + 0.01f * skew_ratio + 0.01f * angle_ratio), 0.0f, 3.0f);
                float panel_bottom_pad = std::clamp(panel_top_width * 0.006f, 0.0f, 1.5f);
                cv::Point2f panel_src_pts[4] = {
                    panel_tl + panel_left_dir * panel_top_extra - panel_side * panel_top_pad,
                    panel_tr + panel_right_dir * panel_top_extra + panel_side * panel_top_pad,
                    lower_right - panel_right_dir * bottom_backoff + panel_side * panel_bottom_pad,
                    lower_left  - panel_left_dir  * bottom_backoff - panel_side * panel_bottom_pad
                };
                for (int i = 0; i < 4; i++)
                {
                    src_pts[i] = src_pts[i] * (1.0f - panel_trust) + panel_src_pts[i] * panel_trust;
                }
            }
        }
    }

    // 弯道/斜视时，红条短边更容易被局部轮廓带偏，导致ROI左右不对称。
    // 此时额外构造一份“中心线主导”的对称梯形，并与原ROI做有限融合，
    // 只在明显弯道时启用，避免影响直道的稳定性。
    float edge_len_max = std::max(left_edge_len, right_edge_len);
    float edge_len_min = std::max(1.0f, std::min(left_edge_len, right_edge_len));
    float edge_asym = std::clamp((edge_len_max - edge_len_min) / edge_len_max, 0.0f, 1.0f);
    float curve_ratio = std::max(angle_ratio, skew_ratio * 1.15f);
    float center_guided_blend = std::clamp((curve_ratio - 0.22f) * 1.05f
                                         + edge_asym * 0.48f
                                         + far_ratio * 0.52f, 0.0f, 0.82f);
    if (center_guided_blend > 0.01f)
    {
        float top_half_w = red_top_width * (0.52f + 0.05f * curve_ratio + 0.06f * edge_asym + 0.12f * far_ratio) + top_side_pad;
        float bottom_half_w = red_top_width * (0.50f + 0.02f * curve_ratio + 0.08f * far_ratio) + bottom_side_pad;
        top_half_w = std::clamp(top_half_w, red_top_width * 0.50f, red_top_width * (0.80f + 0.08f * far_ratio));
        bottom_half_w = std::clamp(bottom_half_w, red_top_width * 0.47f, red_top_width * (0.68f + 0.06f * far_ratio));

        float center_top_extra = std::clamp(red_height * (0.03f + 0.05f * far_ratio) + red_top_width * 0.03f * far_ratio, 0.0f, 4.0f);
        cv::Point2f top_center = upper_mid + up_dir * (extend + top_extra_up + center_top_extra);
        cv::Point2f bottom_center = lower_mid - up_dir * bottom_backoff;
        cv::Point2f center_guided_src[4] = {
            top_center    - side_dir * top_half_w,
            top_center    + side_dir * top_half_w,
            bottom_center + side_dir * bottom_half_w,
            bottom_center - side_dir * bottom_half_w
        };
        for (int i = 0; i < 4; i++)
        {
            src_pts[i] = src_pts[i] * (1.0f - center_guided_blend) + center_guided_src[i] * center_guided_blend;
        }
    }

    // ROI 四边形单独做一层自适应平滑：
    // 静止时优先压住细抖动，姿态/位置明显变化时优先快速跟随。
    if (smooth_src_valid)
    {
        cv::Point2f curr_c = (src_pts[0] + src_pts[1] + src_pts[2] + src_pts[3]) * 0.25f;
        cv::Point2f prev_c = (smooth_src_pts[0] + smooth_src_pts[1] + smooth_src_pts[2] + smooth_src_pts[3]) * 0.25f;
        float center_move = cv::norm(curr_c - prev_c);
        float curr_h = 0.5f * (cv::norm(src_pts[0] - src_pts[3]) + cv::norm(src_pts[1] - src_pts[2]));
        float prev_h = 0.5f * (cv::norm(smooth_src_pts[0] - smooth_src_pts[3]) + cv::norm(smooth_src_pts[1] - smooth_src_pts[2]));
        float curr_w = 0.5f * (cv::norm(src_pts[1] - src_pts[0]) + cv::norm(src_pts[2] - src_pts[3]));
        float prev_w = 0.5f * (cv::norm(smooth_src_pts[1] - smooth_src_pts[0]) + cv::norm(smooth_src_pts[2] - smooth_src_pts[3]));
        float scale_change_h = std::fabs(curr_h - prev_h) / std::max(1.0f, prev_h);
        float scale_change_w = std::fabs(curr_w - prev_w) / std::max(1.0f, prev_w);
        float shape_move = 0.0f;
        for (int i = 0; i < 4; i++)
        {
            shape_move += cv::norm((src_pts[i] - curr_c) - (smooth_src_pts[i] - prev_c));
        }
        shape_move *= 0.25f;

        float curr_top_angle = std::atan2(src_pts[1].y - src_pts[0].y, src_pts[1].x - src_pts[0].x);
        float prev_top_angle = std::atan2(smooth_src_pts[1].y - smooth_src_pts[0].y, smooth_src_pts[1].x - smooth_src_pts[0].x);
        float angle_delta = std::fabs(curr_top_angle - prev_top_angle) * 57.29578f;
        if (angle_delta > 180.0f) angle_delta = 360.0f - angle_delta;

        float center_score = center_move / std::max(1.5f, red_height * 0.16f);
        float shape_score = std::max(shape_move / std::max(1.5f, red_height * 0.22f),
                                     std::max(scale_change_h, scale_change_w) / 0.08f);
        shape_score = std::max(shape_score, angle_delta / 7.0f);

        float alpha_center = std::clamp(0.10f + 0.80f * center_score, 0.10f, 0.90f);
        float alpha_shape = std::clamp(0.08f + 0.78f * shape_score, 0.08f, 0.88f);
        if (center_move > std::max(red_height * 0.85f, 12.0f))
        {
            alpha_center = 0.96f;
        }
        if (shape_move > std::max(red_height * 0.70f, 10.0f) || angle_delta > 16.0f)
        {
            alpha_shape = 0.92f;
        }

        cv::Point2f blend_c = prev_c * (1.0f - alpha_center) + curr_c * alpha_center;
        for (int i = 0; i < 4; i++)
        {
            cv::Point2f prev_rel = smooth_src_pts[i] - prev_c;
            cv::Point2f curr_rel = src_pts[i] - curr_c;
            cv::Point2f blend_rel = prev_rel * (1.0f - alpha_shape) + curr_rel * alpha_shape;
            src_pts[i] = blend_c + blend_rel;
        }
    }
    for (int i = 0; i < 4; i++) smooth_src_pts[i] = src_pts[i];
    smooth_src_valid = true;

#if USE_PERSPECTIVE_CORRECT
    // ---- 透视矫正路径 ----
    float dst_width  = std::max(cv::norm(src_pts[1] - src_pts[0]), cv::norm(src_pts[2] - src_pts[3]));
    float dst_height = cv::max(cv::norm(src_pts[0] - src_pts[3]), cv::norm(src_pts[1] - src_pts[2]));
    dst_width  = std::min(dst_width,  200.0f);
    dst_height = std::min(dst_height, 300.0f);
    if (dst_width < 10.0f || dst_height < 10.0f) return false;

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

    int pad = 5 + static_cast<int>(std::lround(6.0f * angle_ratio + 5.0f * far_ratio));
    int crop_x = std::max(0, static_cast<int>(min_x) - pad);
    int crop_y = std::max(0, static_cast<int>(min_y) - pad);
    int crop_w = std::min(src_bgr.cols - crop_x, static_cast<int>(max_x - min_x) + pad * 2);
    int crop_h = std::min(src_bgr.rows - crop_y, static_cast<int>(max_y - min_y) + pad * 2);
    if (crop_w <= 0 || crop_h <= 0) return false;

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
                        cv::INTER_LINEAR, cv::BORDER_CONSTANT, cv::Scalar(0, 0, 0));

    // ---- 截取顶部图案区 → 48×48 分类输入 ----
    float symbol_ratio = std::clamp(0.68f + 0.04f * far_ratio + 0.03f * angle_ratio, 0.68f, 0.79f);
    int symbol_h = (int)(ih * symbol_ratio);
    if (symbol_h < 4) return false;
    cv::Mat symbol_roi = roi_img(cv::Range(0, symbol_h), cv::Range::all()).clone();
    cv::resize(symbol_roi, roi_img, cv::Size(MODEL_INOUT_SIZE, MODEL_INOUT_SIZE), 0, 0, cv::INTER_LINEAR);

    // 将实际送入分类器的顶部符号区反投影回原图，并输出其外接矩形。
    cv::Point2f cls_warped[4] = {
        {0.0f, 0.0f}, {(float)iw - 1, 0.0f},
        {(float)iw - 1, (float)symbol_h - 1}, {0.0f, (float)symbol_h - 1}};
    cv::Mat inv_M;
    if (cv::invert(perspective_mat, inv_M) <= 0.0)
    {
        roi_img.release();
        return false;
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
        return false;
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
#else
    // ---- 轴对齐裁剪路径 ----
    cv::Rect red_bb = Red.rotated_box.boundingRect();
    int ext_px = (int)(red_bb.height * 1.65f);
    int cy = std::max(0, red_bb.y - ext_px);
    int ch = std::min(src_bgr.rows - cy, red_bb.height + ext_px + red_bb.y - cy);
    int cx = std::max(0, red_bb.x - 10);
    int cw = std::min(src_bgr.cols - cx, red_bb.width + 20);
    if (cw <= 0 || ch <= 0) return false;
    roi_img = src_bgr(cv::Rect(cx, cy, cw, ch)).clone();

    // ---- 截取顶部图案区 → 48×48 分类输入 ----
    int symbol_h = (int)(ch * 0.55f);
    if (symbol_h < 4) return false;
    cv::Mat symbol_roi = roi_img(cv::Range(0, symbol_h), cv::Range::all()).clone();
    cv::resize(symbol_roi, roi_img, cv::Size(MODEL_INOUT_SIZE, MODEL_INOUT_SIZE), 0, 0, cv::INTER_LINEAR);
    roi_rect = cv::Rect(cx, cy, cw, symbol_h);

    // ---- 分类区在原图对应矩形 → 画绿框 ----
    if (draw_result)
    {
        cv::rectangle(src_bgr, roi_rect, cv::Scalar(0, 255, 0), 2);
        cv::putText(src_bgr, "ROI 48x48",
            cv::Point(cx, std::max(10, cy - 5)),
            cv::FONT_HERSHEY_SIMPLEX, 0.4, cv::Scalar(0, 255, 0), 1);
    }
#endif

    if (roi_img.empty()) return false;
    if (roi_img.rows * roi_img.cols <= ROI_MIN_AREA) return false;

    return true;
}

/****************************** model_roi ******************************/

/****************************** debug ******************************/
/**
 * @brief 调试日志回调函数
 * @param s 调试日志字符串
 * @return void
 * @note 打印调试日志，用于调试和查看模型运行状态
 * @author 毛线
 */
void debug_log_printf_callback(const char* s)
{
    if(s == NULL)
    {
        return;
    }
    printf("%s", s);
}
/****************************** debug ******************************/

/****************************** tensorflow ******************************/

/**
 * @brief 初始化TFLite相机分类器
 * @param void
 * @return void
 * @note 初始化TFLite相机分类器，加载模型并配置解释器
 * @author 毛线
 */
TFLiteCameraClassifier::TFLiteCameraClassifier()
    : uvc_ptr_(nullptr),
      model_(nullptr),
      resolver_(),
      interpreter_(nullptr),          // 初始化为空指针
      roi_rect_(),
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
    if(majority_filter_)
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
    if(uvc_ptr_ == nullptr)
    {
        return false;
    }
    RegisterDebugLogCallback(debug_log_printf_callback);
    tflite::InitializeTarget();
    model_ = tflite::GetModel(loong_cnn_model_simple_tflite);
    if(model_->version() != TFLITE_SCHEMA_VERSION)
    {
        printf("TFLITE: 模型版本不匹配！\n");
        return false;
    }
    majority_filter_ = majority_vote_init(MAJORITY_FILTER_SIZE, TFLITE_OUTPUT_CLASS_NUM);
    if(!majority_filter_)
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
    if(interpreter_ == nullptr)
    {
        printf("TFLITE: 解释器创建失败！\n");
        return false;
    }
    if(interpreter_->AllocateTensors() != kTfLiteOk)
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
    if(uvc_ptr_ == nullptr)
    {
        roi_img_.release();
        roi_rect_ = cv::Rect();
        return false;
    }

    if(rgb_image == nullptr)
    {
        roi_img_.release();
        roi_rect_ = cv::Rect();
        return false;
    }

    roi_img_.release();
    roi_rect_ = cv::Rect();

    cv::Mat rgb565_img(UVC_HEIGHT, UVC_WIDTH, CV_8UC2, rgb_image);
    cv::cvtColor(rgb565_img, src_img_, cv::COLOR_BGR5652BGR);
    if(src_img_.empty())
    {
        printf("TFLITE第%d帧:图像为空\n", frame_count_ + 1);
        roi_img_.release();
        roi_rect_ = cv::Rect();
        return false;
    }
    // 提取ROI区域
    if (!get_model_roi(src_img_, roi_img_, roi_rect_))
    {
        roi_img_.release();
        roi_rect_ = cv::Rect();
        return false;
    }
    frame_count_++;
    return true;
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
    if(!float_img_.isContinuous())
    {
        float_img_ = float_img_.clone();
    }
    if(ENABLE_FIRST_FRAME_DEBUG && !first_frame_logged_ && frame_count_ == 1)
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
    if(!interpreter_ || src_img_.empty() || roi_img_.empty())
    {
        return false;
    }
    if(!preprocessImage())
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
        printf("[TFLITE第%d帧] %s (%.4f) | 耗时 %lld us\n",frame_count_, class_labels[max_index_], max_confidence_, last_inference_time_us_);
        printf("ROI 矩形:x=%d, y=%d, w=%d, h=%d\n", roi_rect_.x, roi_rect_.y, roi_rect_.width, roi_rect_.height);
        printf("红色块: 左下(%d,%d) 长：%d 宽：%d\n", bottom_left_x, bottom_left_y, red_block_w, red_block_h);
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
    for(int16_t i = 1; i < TFLITE_OUTPUT_CLASS_NUM; ++i)
    {
        if(output[i] > current_confidence)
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
/****************************** tensorflow ******************************/

/****************************** NCNN ******************************/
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
      majority_filter_(nullptr),
      roi_rect_(),
      frame_count_(0),
      first_frame_logged_(false),
      last_inference_time_us_(0),
      max_index_(-1),
      max_confidence_(0.0f)
{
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
 * @note 释放多数投票滤波器资源（NCNN网络自动管理）
 * @author 毛线
 */
NCNNCameraClassifier::~NCNNCameraClassifier()
{
    if(majority_filter_)
    {
        majority_vote_free(majority_filter_);
        majority_filter_ = nullptr;
    }
}

/**
 * @brief 初始化NCNN模型
 * @param void
 * @return bool 是否初始化成功
 * @note 配置NCNN选项，加载模型参数和权重文件，初始化多数投票滤波器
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
    net_.opt.lightmode = true;            // 减少 workspace 内存分配
    net_.opt.use_packing_layout = false;  // 64x64 输入太小，packing 收益为负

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
    majority_filter_ = majority_vote_init(MAJORITY_FILTER_SIZE, NCNN_OUTPUT_CLASS_NUM);
    if(!majority_filter_)
    {
        printf("NCNN: 多数投票滤波器初始化失败\n");
        return false;
    }
    printf("===== NCNN模型初始化成功 =====\n");
    return true;
}

/**
 * @brief 捕获一帧图像
 * @param void
 * @return bool 是否捕获成功
 * @note 从全局rgb_image获取摄像头帧，转换为BGR后调用get_model_roi提取ROI
 * @author 毛线
 */
bool NCNNCameraClassifier::captureFrame()
{
    if (!initialized_)
    {
        printf("NCNN: 模型未初始化，请先调用 init()\n");
        roi_img_.release();
        roi_rect_ = cv::Rect();
        return false;
    }

    if (rgb_image == nullptr)
    {
        roi_img_.release();
        roi_rect_ = cv::Rect();
        return false;
    }

    roi_img_.release();
    roi_rect_ = cv::Rect();

    cv::Mat rgb565_img(UVC_HEIGHT, UVC_WIDTH, CV_8UC2, rgb_image);
    cv::cvtColor(rgb565_img, src_img_, cv::COLOR_BGR5652BGR);
    if (src_img_.empty())
    {
        printf("NCNN: 第%d帧:图像为空\n", frame_count_ + 1);
        roi_img_.release();
        roi_rect_ = cv::Rect();
        return false;
    }

    // 提取ROI区域
    if (!get_model_roi(src_img_, roi_img_, roi_rect_))
    {
        roi_img_.release();
        roi_rect_ = cv::Rect();
        return false;
    }
    frame_count_++;
    return true;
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
    // 保持宽高比缩放 + 居中补零（对齐训练端 KeepAspectResizePad）
    int max_side = std::max(roi_img_.cols, roi_img_.rows);
    float scale = (float)input_width_ / max_side;
    int new_w = (int)std::round(roi_img_.cols * scale);
    int new_h = (int)std::round(roi_img_.rows * scale);
    cv::Mat tmp;
    cv::resize(roi_img_, tmp, cv::Size(new_w, new_h), 0, 0, cv::INTER_LINEAR);
    resized_img_ = cv::Mat(input_height_, input_width_, CV_8UC3, cv::Scalar(0, 0, 0));
    tmp.copyTo(resized_img_(cv::Rect((input_width_ - new_w) / 2, (input_height_ - new_h) / 2, new_w, new_h)));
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

    if(ENABLE_FIRST_FRAME_DEBUG && !first_frame_logged_ && frame_count_ == 1)
    {
        printf("\n===== NCNN第1帧预处理日志 =====\n");
        printf("原始尺寸：%d x %d\n", src_img_.cols, src_img_.rows);
        printf("原始图像数据类型：%s\n", src_img_.type() == CV_8UC3 ? "CV_8UC3 (8位BGR)" : "未知类型");
        printf("ROI 矩形:x=%d, y=%d, w=%d, h=%d\n", roi_rect_.x, roi_rect_.y, roi_rect_.width, roi_rect_.height);
        printf("ROI 图像尺寸：%d x %d\n", roi_img_.cols, roi_img_.rows);
        printf("ROI 图像数据类型：%s\n", roi_img_.type() == CV_8UC3 ? "CV_8UC3 (8位BGR)" : "未知类型");
        printf("缩放后尺寸：%d x %d (keep-aspect, scale=%.3f)\n",
               resized_img_.cols, resized_img_.rows, scale);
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
        printf("[NCNN第%d帧] %s (%.4f) | 耗时 %lld us\n",
               frame_count_, getPredictionLabel(), max_confidence_, last_inference_time_us_);
        printf("ROI 矩形:x=%d, y=%d, w=%d, h=%d\n", roi_rect_.x, roi_rect_.y, roi_rect_.width, roi_rect_.height);
        printf("红色块: 左下(%d,%d) 长：%d 宽：%d\n", bottom_left_x, bottom_left_y, red_block_w, red_block_h);
    }
    return true;
}

/**
 * @brief 解析推理输出
 * @param logits NCNN输出矩阵
 * @return void
 * @note 从输出logits中提取类别索引和置信度，经多数投票滤波后存入成员变量
 * @author 毛线
 */
void NCNNCameraClassifier::parseOutput(const ncnn::Mat& logits)
{
    // Softmax: 将logits转为概率分布
    float softmax[NCNN_OUTPUT_CLASS_NUM];
    float exp_sum = 0.0f;
    for (int i = 0; i < logits.w && i < NCNN_OUTPUT_CLASS_NUM; ++i)
    {
        softmax[i] = exp(logits[i]);
        exp_sum += softmax[i];
    }
    for (int i = 0; i < logits.w && i < NCNN_OUTPUT_CLASS_NUM; ++i)
    {
        softmax[i] /= exp_sum;
    }

    // 获取最大概率类别
    int class_id = 0;
    float best_prob = softmax[0];
    for (int i = 1; i < logits.w && i < NCNN_OUTPUT_CLASS_NUM; ++i)
    {
        if (softmax[i] > best_prob)
        {
            best_prob = softmax[i];
            class_id = i;
        }
    }

    // 多数投票滤波
    int16_t filtered_class = majority_vote_update(majority_filter_, class_id);

    max_index_ = filtered_class;
    max_confidence_ = (filtered_class >= 0 && filtered_class < static_cast<int>(logits.w))
                      ? softmax[filtered_class] : best_prob;
}

/**
 * @brief 重置多数投票滤波器
 * @param void
 * @return void
 * @note 清除窗口内的计数、历史和指针，避免跨周期误判
 * @author 毛线
 */
void NCNNCameraClassifier::resetMajorityFilter()
{
    if (majority_filter_)
    {
        memset(majority_filter_->counts, 0, majority_filter_->max_classes * sizeof(int16_t));
        memset(majority_filter_->history, 0, majority_filter_->window_size * sizeof(int16_t));
        majority_filter_->head = 0;
        majority_filter_->filled = 0;
    }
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
/****************************** NCNN ******************************/
