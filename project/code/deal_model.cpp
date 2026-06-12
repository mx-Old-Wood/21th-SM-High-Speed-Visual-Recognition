#include "deal_model.h"

// model
uint8_t model_type = 0; // Weapon(left):1;Supplies(right):2;Vehicle:3
uint8_t last_model_type = 0;
uint8_t model_coord_flag = 0; // 0:未获取坐标 1:已获取坐标
float red_block_area = 0.0f; // 红色色块面积
float model_area = 0.0f; // 模型面积
int16_t bottom_left_x = 0, bottom_left_y = 0, red_block_w = 0, red_block_h = 0;
int8_t model_output[5] = {-1, -1, -1, -1, -1}; // 模型输出缓冲区（根据实际模型输出调整）
const char* class_labels[] = {"Supplies", "Vehicle", "Weapon"}; // 需要与train.py提示顺序一致
FindBlockResult Red;
/****************************** model ******************************/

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
        model_coord_flag = 0;
        Red.found = false;
        Red.angle = 0.0f;
        Red.area = 0.0f;
        Red.rotated_box = cv::RotatedRect();
        Red.bounding_box = cv::Rect();
        Red.quad_valid = false;
        for (int i = 0; i < 4; i++) Red.quad[i] = cv::Point2f();
        smooth_rr = cv::RotatedRect();
        smooth_valid = false;
        prev_area_smooth = 0.0f;
        for (int i = 0; i < 4; i++) smooth_quad[i] = cv::Point2f();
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
    int16_t row_min = std::min(min_row, max_row);
    int16_t row_max = std::max(min_row, max_row);
    int16_t col_min = std::min(min_col, max_col);
    int16_t col_max = std::max(min_col, max_col);
    row_min = std::max(static_cast<int16_t>(0), row_min);
    row_max = std::min(static_cast<int16_t>(UVC_HEIGHT), row_max);
    col_min = std::max(static_cast<int16_t>(0), col_min);
    col_max = std::min(static_cast<int16_t>(UVC_WIDTH), col_max);
    if(row_max <= row_min || col_max <= col_min)
    {
        reset_red_detection_state();
        return false;
    }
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
    static cv::Mat hsv;
    cv::cvtColor(roi_bgr, hsv, cv::COLOR_BGR2HSV);
    // 红色 HSV 检测
    static cv::Mat mask1, mask2, mask3, mask4, red_mask;
    // 低红
    cv::inRange(hsv, cv::Scalar(0, 125, 143), cv::Scalar(62, 255, 255), mask1);
    cv::inRange(hsv, cv::Scalar(144, 136, 109), cv::Scalar(179, 255, 255), mask2);
    // 高红
    cv::inRange(hsv, cv::Scalar(0, 114, 138), cv::Scalar(62, 255, 255), mask3);
    cv::inRange(hsv, cv::Scalar(163, 46, 94), cv::Scalar(179, 255, 189), mask4);
    red_mask = mask1 | mask2 | mask3 | mask4;
    // 无红色像素直接返回
    if(cv::countNonZero(red_mask) == 0)
    {
        reset_red_detection_state();
        return false;
    }
    // 用左右边界生成 mask, 裁剪到赛道内
    static cv::Mat boundary_mask(red_mask.rows, red_mask.cols, CV_8UC1, cv::Scalar(0));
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
    // 红色 mask AND 边界 mask = 只保留赛道内的红色区域
    static cv::Mat final_mask;
    static cv::Mat final_mask_raw;
    cv::bitwise_and(red_mask, boundary_mask, final_mask);
    final_mask.copyTo(final_mask_raw);
    // 形态学操作
    static cv::Mat kernel;
    if(kernel.empty())
    {
        kernel = cv::getStructuringElement(cv::MORPH_RECT, cv::Size(3, 3));
    }
    cv::morphologyEx(final_mask, final_mask, cv::MORPH_OPEN, kernel, cv::Point(-1, -1), 1);
    cv::morphologyEx(final_mask, final_mask, cv::MORPH_CLOSE, kernel, cv::Point(-1, -1), 1);
    // 连通域分析
    static std::vector<std::vector<cv::Point>> contours;
    static std::vector<cv::Vec4i> hierarchy;
    contours.clear();
    hierarchy.clear();
    cv::findContours(final_mask, contours, hierarchy, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
    // 将旋转矩形统一整理为左上、右上、右下、左下，供后续透视 ROI 直接使用。
    auto order_rect_quad = [&](const cv::RotatedRect& rr, cv::Point2f ordered[4])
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
    };
    // 按参考旋转框的上下/左右方向，从点集中挑出稳定的四边形顶点。
    auto build_quad_from_points =
        [&](const std::vector<cv::Point2f>& pts_in, const cv::RotatedRect& ref_rr, cv::Point2f ordered[4]) -> bool
    {
        if (pts_in.size() < 4) return false;

        cv::Point2f ref_quad[4];
        order_rect_quad(ref_rr, ref_quad);
        cv::Point2f upper_mid = (ref_quad[0] + ref_quad[1]) * 0.5f;
        cv::Point2f lower_mid = (ref_quad[3] + ref_quad[2]) * 0.5f;
        cv::Point2f up_axis = upper_mid - lower_mid;
        float up_norm = cv::norm(up_axis);
        if (up_norm < 1.0f) return false;
        up_axis /= up_norm;

        cv::Point2f side_axis = ref_quad[1] - ref_quad[0];
        float side_norm = cv::norm(side_axis);
        if (side_norm < 1.0f) return false;
        side_axis /= side_norm;

        float best_tl = -FLT_MAX, best_tr = -FLT_MAX, best_br = -FLT_MAX, best_bl = -FLT_MAX;
        cv::Point2f tl, tr, br, bl;
        for (const auto& p : pts_in)
        {
            cv::Point2f rel = p - ref_rr.center;
            float u = rel.dot(up_axis);
            float s = rel.dot(side_axis);

            float score_tl = u - s;
            float score_tr = u + s;
            float score_br = -u + s;
            float score_bl = -u - s;

            if (score_tl > best_tl) { best_tl = score_tl; tl = p; }
            if (score_tr > best_tr) { best_tr = score_tr; tr = p; }
            if (score_br > best_br) { best_br = score_br; br = p; }
            if (score_bl > best_bl) { best_bl = score_bl; bl = p; }
        }

        if (cv::norm(tl - tr) < 1.0f || cv::norm(tr - br) < 1.0f ||
            cv::norm(br - bl) < 1.0f || cv::norm(bl - tl) < 1.0f)
        {
            order_rect_quad(ref_rr, ordered);
            return false;
        }

        ordered[0] = tl;
        ordered[1] = tr;
        ordered[2] = br;
        ordered[3] = bl;
        return true;
    };
    // 优先从真实轮廓拟合四边形；若近似失败，再退回到凸包极值点方案。
    auto fit_quad_from_contour =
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
    // 在未做形态学平滑的红色原始 mask 上局部精修，尽量保留梯形边界。
    auto refine_rotated_box_from_raw_mask =
        [&](const cv::Rect& candidate_rect, const cv::RotatedRect& coarse_rr,
            cv::RotatedRect& refined_rr, cv::Point2f refined_quad[4]) -> bool
    {
        if (red_mask.empty() || candidate_rect.width <= 0 || candidate_rect.height <= 0) return false;

        const int expand_px = 3;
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

        std::vector<std::vector<cv::Point>> raw_contours;
        cv::findContours(local_raw, raw_contours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
        if (raw_contours.empty()) return false;

        float best_score = -1e9f;
        std::vector<cv::Point2f> best_pts;
        const cv::Point2f coarse_center = coarse_rr.center;
        cv::Rect coarse_bound = coarse_rr.boundingRect();
        coarse_bound &= cv::Rect(0, 0, red_mask.cols, red_mask.rows);
        for (const auto& contour : raw_contours)
        {
            float area = static_cast<float>(cv::contourArea(contour));
            if (area < std::max(12.0f, static_cast<float>(MIN_AREA) * 0.18f)) continue;

            cv::RotatedRect local_rr = cv::minAreaRect(contour);
            cv::Point2f global_center(local_rr.center.x + expanded.x, local_rr.center.y + expanded.y);
            float center_dist = cv::norm(global_center - coarse_center);
            cv::Rect local_bound = local_rr.boundingRect();
            local_bound.x += expanded.x;
            local_bound.y += expanded.y;
            float rr_area = std::max(1.0f, local_rr.size.width * local_rr.size.height);
            float fill_ratio = std::clamp(area / rr_area, 0.0f, 1.2f);
            float rr_w = std::max(local_rr.size.width, local_rr.size.height);
            float rr_h = std::max(1.0f, std::min(local_rr.size.width, local_rr.size.height));
            float rr_aspect = rr_w / rr_h;
            float bottom_y = static_cast<float>(local_bound.y + local_bound.height);
            float bottom_offset = std::max(0.0f, static_cast<float>(coarse_bound.y + coarse_bound.height - (local_bound.y + local_bound.height)));
            float flat_bonus = std::clamp((rr_aspect - 1.15f) * 12.0f, 0.0f, 24.0f);
            float width_bonus = std::min(rr_w, static_cast<float>(coarse_bound.width) * 1.25f) * 0.55f;
            float band_score = compute_bottom_band_score(local_raw, contour);

            float expand_left   = std::max(0, coarse_bound.x - local_bound.x);
            float expand_right  = std::max(0, (local_bound.x + local_bound.width) - (coarse_bound.x + coarse_bound.width));
            float expand_top    = std::max(0, coarse_bound.y - local_bound.y);
            float expand_bottom = std::max(0, (local_bound.y + local_bound.height) - (coarse_bound.y + coarse_bound.height));
            float max_side_expand = std::max(3.0f, std::max(coarse_bound.width, coarse_bound.height) * 0.32f);
            if (expand_left > max_side_expand || expand_right > max_side_expand) continue;

            float side_imbalance = std::fabs(expand_left - expand_right);
            float vertical_expand = expand_top + expand_bottom;
            float score = area
                        - center_dist * 6.0f
                        - side_imbalance * 8.0f
                        - vertical_expand * 2.0f
                        + fill_ratio * 30.0f
                        + bottom_y * 0.9f
                        + width_bonus
                        + flat_bonus
                        + band_score
                        - bottom_offset * 4.5f;
            if (score <= best_score) continue;

            std::vector<cv::Point2f> contour_f;
            contour_f.reserve(contour.size());
            for (const auto& pt : contour)
                contour_f.emplace_back(pt.x + expanded.x, pt.y + expanded.y);

            best_score = score;
            best_pts = std::move(contour_f);
        }

        if (best_pts.size() < 4) return false;
        refined_rr = cv::minAreaRect(best_pts);
        if (!fit_quad_from_contour(best_pts, refined_rr, refined_quad))
        {
            order_rect_quad(refined_rr, refined_quad);
        }
        return true;
    };
    float best_outer_score = -1e9f;
    cv::Rect best_rect;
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
            float box_w = static_cast<float>(std::max(1, current_rect.width));
            float box_h = static_cast<float>(std::max(1, current_rect.height));
            float aspect = std::max(box_w, box_h) / std::min(box_w, box_h);
            float flat_bonus = std::clamp((aspect - 1.15f) * 16.0f, 0.0f, 30.0f);
            float width_bonus = std::min(box_w, static_cast<float>(roi_w) * 0.5f) * 0.7f;
            float bottom_y = static_cast<float>(current_rect.y + current_rect.height);
            float center_offset = static_cast<float>(std::fabs(cx - (col_min + col_max) * 0.5));
            float center_penalty = center_offset * 1.6f;
            float top_penalty = static_cast<float>(current_rect.y) * 0.55f;
            float band_score = compute_bottom_band_score(final_mask, contours[i]);
            float outer_score = static_cast<float>(red_block_area)
                              + bottom_y * 2.4f
                              + width_bonus
                              + flat_bonus
                              + band_score
                              - center_penalty
                              - top_penalty;
            if(outer_score > best_outer_score)
            {
                best_outer_score = outer_score;
                best_rect = current_rect;
                cv::RotatedRect coarse_rr = cv::minAreaRect(contours[i]);  // ROI局部坐标
                cv::RotatedRect refined_rr;
                cv::Point2f raw_quad[4];
                bool refined_ok = refine_rotated_box_from_raw_mask(current_rect, coarse_rr, refined_rr, raw_quad);
                Red.rotated_box = refined_ok ? refined_rr : coarse_rr;
                if (!refined_ok) order_rect_quad(Red.rotated_box, raw_quad);
                best_rect = Red.rotated_box.boundingRect();
                best_rect &= cv::Rect(0, 0, roi_w, roi_h);
                Red.area = red_block_area;
                Red.bounding_box = best_rect;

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
        model_area = red_block_w * red_block_h;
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
        // 获取角点，根据边长区分上下边（长边）和侧边（短边）
        cv::Point2f pts[4];
        Red.rotated_box.points(pts);

        // 计算4条边的长度和中点
        float edge_len[4];
        cv::Point2f edge_mid[4];
        for (int i = 0; i < 4; i++)
        {
            int j = (i + 1) % 4;
            edge_len[i] = cv::norm(pts[j] - pts[i]);
            edge_mid[i] = (pts[i] + pts[j]) * 0.5f;
        }

        // 旋转矩形的对边等长，先找到一条最长边，再直接取其对边。
        int long_a = 0;
        for (int i = 1; i < 4; i++)
        {
            if (edge_len[i] > edge_len[long_a])
            {
                long_a = i;
            }
        }
        int long_b = (long_a + 2) % 4;

        // 长边中 y 中值较小的为"上边"（图案方向）
        int top_edge  = (edge_mid[long_a].y <= edge_mid[long_b].y) ? long_a : long_b;
        int bot_edge  = (top_edge == long_a) ? long_b : long_a;

        int ti0 = top_edge, ti1 = (top_edge + 1) % 4;
        upper_left  = (pts[ti0].x <= pts[ti1].x) ? pts[ti0] : pts[ti1];
        upper_right = (pts[ti0].x <= pts[ti1].x) ? pts[ti1] : pts[ti0];

        int bi0 = bot_edge, bi1 = (bot_edge + 1) % 4;
        lower_left  = (pts[bi0].x <= pts[bi1].x) ? pts[bi0] : pts[bi1];
        lower_right = (pts[bi0].x <= pts[bi1].x) ? pts[bi1] : pts[bi0];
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
    roi_rect = cv::Rect(crop_x, crop_y, crop_w, crop_h);

    // ---- 截取顶部图案区 → 48×48 分类输入 ----
    float symbol_ratio = std::clamp(0.68f + 0.04f * far_ratio + 0.03f * angle_ratio, 0.68f, 0.79f);
    int symbol_h = (int)(ih * symbol_ratio);
    if (symbol_h < 4) return false;
    cv::Mat symbol_roi = roi_img(cv::Range(0, symbol_h), cv::Range::all());
    cv::resize(symbol_roi, roi_img, cv::Size(MODEL_INOUT_SIZE, MODEL_INOUT_SIZE), 0, 0, cv::INTER_LINEAR);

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

        cv::Point2f cls_warped[4] = {
            {0.0f, 0.0f}, {(float)iw - 1, 0.0f},
            {(float)iw - 1, (float)symbol_h - 1}, {0.0f, (float)symbol_h - 1}};
        cv::Mat inv_M;
        cv::invert(perspective_mat, inv_M);
        std::vector<cv::Point2f> cls_warped_vec(cls_warped, cls_warped + 4);
        std::vector<cv::Point2f> cls_crop_vec;
        cv::perspectiveTransform(cls_warped_vec, cls_crop_vec, inv_M);
        cv::Point pts_int[4];
        for (int i = 0; i < 4; i++)
            pts_int[i] = cv::Point((int)(cls_crop_vec[i].x + crop_x),
                                   (int)(cls_crop_vec[i].y + crop_y));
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
    roi_rect = cv::Rect(cx, cy, cw, ch);

    // ---- 截取顶部图案区 → 48×48 分类输入 ----
    int symbol_h = (int)(ch * 0.55f);
    if (symbol_h < 4) return false;
    cv::Mat symbol_roi = roi_img(cv::Range(0, symbol_h), cv::Range::all());
    cv::resize(symbol_roi, roi_img, cv::Size(MODEL_INOUT_SIZE, MODEL_INOUT_SIZE), 0, 0, cv::INTER_LINEAR);

    // ---- 分类区在原图对应矩形 → 画绿框 ----
    if (draw_result)
    {
        cv::Rect cls_rect(cx, cy, cw, symbol_h);
        cv::rectangle(src_bgr, cls_rect, cv::Scalar(0, 255, 0), 2);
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
        return false;
    }

    if(rgb_image == nullptr)
    {
        return false;
    }

    cv::Mat rgb565_img(UVC_HEIGHT, UVC_WIDTH, CV_8UC2, rgb_image);
    cv::cvtColor(rgb565_img, src_img_, cv::COLOR_BGR5652BGR);
    if(src_img_.empty())
    {
        printf("TFLITE第%d帧:图像为空\n", frame_count_ + 1);
        return false;
    }
    // 提取ROI区域
    if (!get_model_roi(src_img_, roi_img_, roi_rect_))
    {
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
        return false;
    }

    if (rgb_image == nullptr)
    {
        return false;
    }

    cv::Mat rgb565_img(UVC_HEIGHT, UVC_WIDTH, CV_8UC2, rgb_image);
    cv::cvtColor(rgb565_img, src_img_, cv::COLOR_BGR5652BGR);
    if (src_img_.empty())
    {
        printf("NCNN: 第%d帧:图像为空\n", frame_count_ + 1);
        return false;
    }

    // 提取ROI区域
    if (!get_model_roi(src_img_, roi_img_, roi_rect_))
    {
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
