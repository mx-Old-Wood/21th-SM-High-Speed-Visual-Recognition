#include "zf_common_headfile.hpp"
#include "detour.h"
#include "deal_image.h"

DetourCtrl detour;

static inline bool detour_in_recover_phase(void)
{
    if (!detour.locked_once)
        return false;
    if (detour.encoder_dist >= DETOUR_D_BACK)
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

static float detour_entry_seed_from_track(uint8_t dir)
{
    float edge_sum = 0.0f;
    float width_sum = 0.0f;
    int edge_count = 0;
    int width_count = 0;
    int row_start = (int)angle_line.far;
    int row_end = row_start + DETOUR_ENTRY_SEED_ROWS;
    if (row_start < WANT_END_ROW) row_start = WANT_END_ROW;
    if (row_end > WANT_START_ROW + 1) row_end = WANT_START_ROW + 1;

    for (int row = row_start; row < row_end; row++)
    {
        if (dir == 1 && verge.left[row].flag == 1)
        {
            edge_sum += (float)verge.left[row].column;
            edge_count++;
        }
        else if (dir == 2 && verge.right[row].flag == 1)
        {
            edge_sum += (float)verge.right[row].column;
            edge_count++;
        }

        if (verge.left[row].flag == 1 && verge.right[row].flag == 1 && verge.right[row].column > verge.left[row].column)
        {
            width_sum += (float)(verge.right[row].column - verge.left[row].column);
            width_count++;
        }
    }

    if (edge_count > 0)
        return edge_sum / (float)edge_count;

    float half_width = (width_count > 0) ? (width_sum / (2.0f * (float)width_count)) : DETOUR_ENTRY_HALF_WIDTH;
    float seed = (dir == 1) ? (detour.entry_mid_col - half_width) : (detour.entry_mid_col + half_width);
    return limit_value(seed, (float)(RIGHT_BOUNDARY_COLUMN - 1), (float)(LEFT_BOUNDARY_COLUMN + 1));
}

static int32_t detour_dist_for_phase(void)
{
    int32_t d = detour.encoder_dist;
    if (d < 0) d = 0;
    if (!detour.locked_once && d >= DETOUR_D_OUT) d = DETOUR_D_OUT - 1;
    if (d > DETOUR_D_FORCE_EXIT) d = DETOUR_D_FORCE_EXIT;
    return d;
}

static float detour_margin_for_log(void)
{
    int32_t d = detour_dist_for_phase();
    if (d < DETOUR_D_OUT)
        return (float)DETOUR_MARGIN * ((float)d / (float)DETOUR_D_OUT);
    if (d < DETOUR_D_BACK)
        return (float)DETOUR_MARGIN;

    float t = (float)(d - DETOUR_D_BACK) / (float)(DETOUR_D_EXIT - DETOUR_D_BACK);
    if (t > 1.0f) t = 1.0f;
    return (float)DETOUR_MARGIN * (1.0f - t);
}

static const char* detour_phase_name(void)
{
    if (!detour.locked_once)
        return "PRELOCK";
    if (detour.encoder_dist < DETOUR_D_OUT)
        return "CUT_OUT";
    if (detour.encoder_dist < DETOUR_D_BACK)
        return "HOLD";
    if (detour.encoder_dist < DETOUR_D_FORCE_EXIT)
        return "RETURN";
    return "OVERRUN";
}

// 扫贴边侧边缘外缘:从中间向贴边侧扫第一个稳定白→黑跳变。
// dir=1 左绕咬左线(向左扫); dir=2 右绕咬右线(向右扫)。
// 命中:detour.edge_valid=true,返回命中行列均值;否则 edge_valid=false 返回0。
uint8_t detour_edge_scan(uint8_t dir)
{
    uint8_t scan_start_row = WANT_START_ROW;                 // 近(底)
    uint8_t scan_end_row   = (WANT_START_ROW >= (WANT_END_ROW + DETOUR_SCAN_ROWS - 1))
                             ? (WANT_START_ROW - (DETOUR_SCAN_ROWS - 1)) : WANT_END_ROW;
    uint8_t valid_count = 0;
    uint16_t col_sum = 0;
    uint8_t valid_rows[DETOUR_SCAN_ROWS];

    for (uint8_t row = scan_start_row; row >= scan_end_row && row < ROW; row--)
    {
        bool hit = false;
        uint8_t hit_col = 0;
        if (dir == 1) // 左绕:咬左线,从窗右界向左扫,白→黑(白在右/内,黑在左/外)
        {
            // PRELOCK 时不围绕播种列小窗搜索,而是从中线右侧放宽后一路扫向左边界,优先先把边线咬住。
            uint8_t start_col, stop_col;
            if (!detour.locked_once)
            {
                start_col = (uint8_t)limit_value((float)(START_MIDDLE_COLUMN + DETOUR_PRELOCK_SCAN_CROSS),
                                                 (float)(RIGHT_BOUNDARY_COLUMN - 1),
                                                 (float)(LEFT_BOUNDARY_COLUMN + 1));
                stop_col = LEFT_BOUNDARY_COLUMN + 1;
            }
            else
            {
                float scan_max = detour_in_recover_phase()
                                 ? (float)(START_MIDDLE_COLUMN + DETOUR_RECOVER_SCAN_CROSS)
                                 : (float)START_MIDDLE_COLUMN;
                if (detour.target_col > 0.0f)
                {
                    float c = detour.target_col;
                    start_col = (uint8_t)limit_value(c + DETOUR_SCAN_HALF, scan_max, (float)(LEFT_BOUNDARY_COLUMN + 1));
                    stop_col  = (uint8_t)limit_value(c - DETOUR_SCAN_HALF, scan_max, (float)(LEFT_BOUNDARY_COLUMN + 1));
                }
                else
                {
                    start_col = (START_MIDDLE_COLUMN > DETOUR_SCAN_START_BIAS)
                                ? (START_MIDDLE_COLUMN - DETOUR_SCAN_START_BIAS) : (LEFT_BOUNDARY_COLUMN + 1);
                    stop_col  = LEFT_BOUNDARY_COLUMN + 1;
                }
            }
            for (uint8_t col = start_col; col >= stop_col; col--)
            {
                if (col < (DETOUR_BLACK_CONFIRM + 1)) break;
                // 跳变点:col 处白,col-1 起连续黑 DETOUR_BLACK_CONFIRM 像素
                if (image_buffer[row][col] == WHITE)
                {
                    bool all_black = true;
                    for (uint8_t k = 1; k <= DETOUR_BLACK_CONFIRM; k++)
                        if (image_buffer[row][col - k] != BLACK) { all_black = false; break; }
                    if (all_black) { hit = true; hit_col = col; break; }
                }
                if (col == 0) break; // uint8_t 下溢保护
            }
        }
        else // 右绕:咬右线,从窗左界向右扫,白→黑(白在左/内,黑在右/外)
        {
            uint8_t start_col, stop_col;
            if (!detour.locked_once)
            {
                start_col = (uint8_t)limit_value((float)(START_MIDDLE_COLUMN - DETOUR_PRELOCK_SCAN_CROSS),
                                                 (float)(RIGHT_BOUNDARY_COLUMN - 1),
                                                 (float)(LEFT_BOUNDARY_COLUMN + 1));
                stop_col = RIGHT_BOUNDARY_COLUMN - 1;
            }
            else
            {
                float scan_min = detour_in_recover_phase()
                                 ? (float)(START_MIDDLE_COLUMN - DETOUR_RECOVER_SCAN_CROSS)
                                 : (float)START_MIDDLE_COLUMN;
                if (detour.target_col > 0.0f)
                {
                    float c = detour.target_col;
                    start_col = (uint8_t)limit_value(c - DETOUR_SCAN_HALF, (float)(RIGHT_BOUNDARY_COLUMN - 1), scan_min);
                    stop_col  = (uint8_t)limit_value(c + DETOUR_SCAN_HALF, (float)(RIGHT_BOUNDARY_COLUMN - 1), scan_min);
                }
                else
                {
                    start_col = START_MIDDLE_COLUMN + DETOUR_SCAN_START_BIAS;
                    if (start_col >= RIGHT_BOUNDARY_COLUMN) start_col = RIGHT_BOUNDARY_COLUMN - 1;
                    stop_col  = RIGHT_BOUNDARY_COLUMN - 1;
                }
            }
            for (uint8_t col = start_col; col <= stop_col; col++)
            {
                if (col + DETOUR_BLACK_CONFIRM >= COL) break;
                if (image_buffer[row][col] == WHITE)
                {
                    bool all_black = true;
                    for (uint8_t k = 1; k <= DETOUR_BLACK_CONFIRM; k++)
                        if (image_buffer[row][col + k] != BLACK) { all_black = false; break; }
                    if (all_black) { hit = true; hit_col = col; break; }
                }
            }
        }
        if (hit)
        {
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

// 按里程分段计算绕行误差(口径同 angle_line.differ_far = START_MIDDLE_COLUMN - 目标列)
float detour_differ(void)
{
    uint8_t found = detour_edge_scan(detour.dir);

    if (detour.edge_valid)
    {
        detour.lost_count = 0;
        detour.locked_once = true;
        float fcol = (float)found;
        if (detour.target_col == 0.0f)
        {
            detour.target_col = fcol; // 首帧直接采用
        }
        else
        {
            float filtered = DETOUR_FILTER_ALPHA * fcol + (1.0f - DETOUR_FILTER_ALPHA) * detour.target_col;
            float delta = filtered - detour.target_col;
            if (delta >  DETOUR_MAX_DELTA) filtered = detour.target_col + DETOUR_MAX_DELTA;
            if (delta < -DETOUR_MAX_DELTA) filtered = detour.target_col - DETOUR_MAX_DELTA;
            detour.target_col = filtered;
        }
        detour.edge_col = (uint8_t)(detour.target_col + 0.5f);
    }
    else
    {
        // L2:真丢线(L1 自适应窗仍扫不到)。未锁边前禁止提前切回,只按当前赛道几何重新播种贴边目标。
        if (detour.lost_count < 255) detour.lost_count++;
        float expect = detour_entry_seed_from_track(detour.dir);
        if (detour.target_col == 0.0f)
        {
            detour.target_col = expect;
        }
        else if (!detour.locked_once)
        {
            float filtered = DETOUR_FILTER_ALPHA * expect + (1.0f - DETOUR_FILTER_ALPHA) * detour.target_col;
            float delta = filtered - detour.target_col;
            if (delta > DETOUR_MAX_DELTA) filtered = detour.target_col + DETOUR_MAX_DELTA;
            if (delta < -DETOUR_MAX_DELTA) filtered = detour.target_col - DETOUR_MAX_DELTA;
            detour.target_col = filtered;
        }
        else if (detour_in_recover_phase())
        {
            float base_ref = (detour.ref_mid_col > 0.0f) ? detour.ref_mid_col : (float)START_MIDDLE_COLUMN;
            float ref = (detour.dir == 1)
                        ? (base_ref + DETOUR_RETURN_OVERSHOOT)
                        : (base_ref - DETOUR_RETURN_OVERSHOOT);
            ref = limit_value(ref, (float)(RIGHT_BOUNDARY_COLUMN - 1), (float)(LEFT_BOUNDARY_COLUMN + 1));
            float diff = ref - detour.target_col;
            if (diff > DETOUR_LOST_DRIFT) detour.target_col += DETOUR_LOST_DRIFT;
            else if (diff < -DETOUR_LOST_DRIFT) detour.target_col -= DETOUR_LOST_DRIFT;
            else detour.target_col = ref;
        }
        // 切出/保持段短暂丢线:障碍仍在旁,保持上一帧 target_col 贴边。
    }

    if (detour.target_col == 0.0f)
        return 0.0f;

    // 里程分段:margin 切出渐增 → 保持 → 切回渐减
    float margin;
    int32_t d = detour.encoder_dist;
    if (d < 0) d = 0;
    if (!detour.locked_once && d >= DETOUR_D_OUT) d = DETOUR_D_OUT - 1;
    if (d > DETOUR_D_FORCE_EXIT) d = DETOUR_D_FORCE_EXIT;
    if (d < DETOUR_D_OUT)
        margin = (float)DETOUR_MARGIN * ((float)d / (float)DETOUR_D_OUT);          // 0 → MARGIN
    else if (d < DETOUR_D_BACK)
        margin = (float)DETOUR_MARGIN;                                              // 保持
    else
    {
        float t = (float)(d - DETOUR_D_BACK) / (float)(DETOUR_D_EXIT - DETOUR_D_BACK);
        if (t > 1.0f) t = 1.0f;
        margin = (float)DETOUR_MARGIN * (1.0f - t);                                 // MARGIN → 0
    }

    // 有效跟踪列 = 边缘列 ± 内侧余量(左绕咬左线:目标在边缘内侧即列+margin;右绕:列-margin)
    float effective_target = (detour.dir == 1)
                             ? (detour.target_col + margin)
                             : (detour.target_col - margin);

    float differ = (float)START_MIDDLE_COLUMN - effective_target;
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
            if (!stop.detect_RGB_red)
            {
                detour.wait_red_clear = false;
                model_type = 0;
                last_model_type = 0;
            }
            break;
        }
        // 退出绕行后的冷却期内,允许继续看红块,但不再因同一目标残留重新触发减速。
        if (stop.detect_RGB_red && detour.rearm_frames == 0)
        {
            detour.state = DETOUR_SLOW_DOWN;
            detour.slowdown_frames = 0;
        }
        break;

    case DETOUR_SLOW_DOWN:
        detour.slowdown_frames++;
        if (model_type == 1 || model_type == 2)
        {
            detour.state = DETOUR_DETOURING;
            detour.dir = model_type;
            last_model_type = model_type;
            detour.encoder_dist = 0;
            detour.target_col = 0;
            detour.lost_count = 0;
            detour.recover_count = 0;
            detour.locked_once = false;
            detour.wait_red_clear = false;
            detour.rearm_frames = 0;
            stop.misjudge_flag = true;            // 绕行期间屏蔽出赛道误判停车
            freeze_element_state_for_detour();    // 冻结绕行前元素状态,绕行期间禁用元素判定
            // —— L3 入口快照:航向积分清零 + 拟合入口中线斜率(列/行)——
            detour.dr_heading = 0.0f;
            detour.entry_mid_col = (center.middle[angle_line.far].flag == 1)
                                   ? (float)center.middle[angle_line.far].column
                                   : (float)START_MIDDLE_COLUMN;
            detour.ref_mid_col = detour.entry_mid_col;
            detour.target_col = detour_entry_seed_from_track(detour.dir);
            detour.edge_col = (uint8_t)(detour.target_col + 0.5f);
            {
                // 用 far 行向近端 DETOUR_DR_FIT_ROWS 行做最小二乘斜率(列对行),代表入口弯向
                int n = 0;
                float sx = 0, sy = 0, sxy = 0, sxx = 0;
                for (int r = (int)angle_line.far; r < (int)angle_line.far + DETOUR_DR_FIT_ROWS && r < ROW; r++)
                {
                    if (center.middle[r].flag != 1) continue;
                    float x = (float)r, y = (float)center.middle[r].column;
                    sx += x; sy += y; sxy += x * y; sxx += x * x; n++;
                }
                detour.entry_mid_slope = (n >= 2 && (n * sxx - sx * sx) != 0.0f)
                                         ? (n * sxy - sx * sy) / (n * sxx - sx * sx) : 0.0f;
            }
        }
        else if (model_type == 3)
        {
            // 直行:直接恢复原速,并锁住当前红块直到它真正消失后才允许再次触发。
            last_model_type = model_type;
            stop.misjudge_flag = true;
            detour.wait_red_clear = true;
            detour.rearm_frames = 0;
            detour.state = DETOUR_NORMAL;
        }
        else if (detour.slowdown_frames > SLOWDOWN_TIMEOUT_FRAMES)
        {
            // 超时:无论红块是否仍被(误)检,都放弃回正常,避免持续减速卡死
            detour.state = DETOUR_NORMAL;
        }
        break;

    case DETOUR_DETOURING:
    {
        bool both_edge_valid = (verge.left[angle_line.far].flag == 1 && verge.right[angle_line.far].flag == 1);
        float deviation = (float)fabs((float)START_MIDDLE_COLUMN - (float)center.middle[angle_line.far].column);
        // 正常退出A:里程到位 且 双边线恢复齐 且 中线偏差小
        bool normal_exit = (detour.encoder_dist >= DETOUR_D_EXIT && both_edge_valid && deviation < DETOUR_RECOVER_DEVIATION);
        // 正常退出B(放宽):里程到位 且 贴边线已被咬住(edge_valid) 且 target 已靠近参考中线
        //   —— 切回段双边线常扫不齐,用「咬住的单边线 + 接近参考中线」作为可退出依据,不必死等双边线
        float ref_dev = (float)fabs(detour.target_col - detour.ref_mid_col);
        bool relaxed_exit = (detour.encoder_dist >= DETOUR_D_EXIT && detour.edge_valid && ref_dev < DETOUR_RECOVER_DEVIATION);
        // 强制退出只作为失败保护:避免掉进隔壁赛道后还把普通循迹交还出去。
        bool force_exit = (detour.encoder_dist >= DETOUR_D_FORCE_EXIT);
        if (normal_exit || relaxed_exit)
            detour.recover_count++;
        else
            detour.recover_count = 0;
        if (detour.recover_count >= DETOUR_RECOVER_FRAMES)
        {
            detour.state = DETOUR_NORMAL;
            detour.dir = 0;
            detour.target_col = 0;
            detour.lost_count = 0;
            detour.recover_count = 0;
            detour.locked_once = false;
            detour.wait_red_clear = false;
            detour.rearm_frames = DETOUR_REARM_FRAMES;
            model_type = 0;
            last_model_type = 0;
            restore_element_state_after_detour();
        }
        else if (force_exit)
        {
            printf("[DETOUR] abort: phase=%s dist=%d target=%.1f ref=%.1f lost=%d lock=%d both=%d dev=%.1f\n",
                   detour_phase_name(), detour.encoder_dist, detour.target_col, detour.ref_mid_col,
                   detour.lost_count, detour.locked_once, both_edge_valid, deviation);
            stop.stop_flag = 2;
            detour.state = DETOUR_NORMAL;
            detour.dir = 0;
            detour.target_col = 0;
            detour.lost_count = 0;
            detour.recover_count = 0;
            detour.locked_once = false;
            detour.wait_red_clear = false;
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
    if (detour.state == DETOUR_DETOURING)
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
    if (detour.state != DETOUR_DETOURING)
        return;
#if DETOUR_DR_ENABLE == 1
    // 航向积分(°):yaw 为 °/s,速度线程周期 5ms = 0.005s(与 THREAD_SPEED_PERIOD_MS 一致)
    detour.dr_heading += gyro.angular_velocity.yaw * 0.005f;
    // 入口中线在 far 行的基准列(斜率外推到 far 行;斜率为列/行)
    float entry_col = (float)START_MIDDLE_COLUMN; // 入口中线列基准(用中心近似;弯向由斜率体现)
    // 参考中线列 = 入口基准 + 车相对入口转角带来的图像列偏移
    //   车朝绕行侧转过 dr_heading 度后,原中线相对车反向移动;符号/幅度以 DETOUR_DR_COL_PER_DEG 实车标定
    //   (entry_mid_slope 已记录入口弯向,供调试核对;当前 ref 主修由航向项承担)
    detour.ref_mid_col = entry_col - detour.dr_heading * DETOUR_DR_COL_PER_DEG;
    detour.ref_mid_col = limit_value(detour.ref_mid_col, (float)RIGHT_BOUNDARY_COLUMN, (float)LEFT_BOUNDARY_COLUMN);
#else
    detour.ref_mid_col = (detour.entry_mid_col > 0.0f) ? detour.entry_mid_col : (float)START_MIDDLE_COLUMN;
#endif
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
    if (detour.state == DETOUR_DETOURING)
    {
        static uint8_t cnt = 0;
        if (++cnt >= 40) // 5ms*40=200ms
        {
            cnt = 0;
            bool both_edge_valid = (verge.left[angle_line.far].flag == 1 && verge.right[angle_line.far].flag == 1);
            float deviation = (float)fabs((float)START_MIDDLE_COLUMN - (float)center.middle[angle_line.far].column);
            float ref_dev = (float)fabs(detour.target_col - detour.ref_mid_col);
            bool normal_exit = (detour.encoder_dist >= DETOUR_D_EXIT && both_edge_valid && deviation < DETOUR_RECOVER_DEVIATION);
            bool relaxed_exit = (detour.encoder_dist >= DETOUR_D_EXIT && detour.edge_valid && ref_dev < DETOUR_RECOVER_DEVIATION);
            bool force_exit = (detour.encoder_dist >= DETOUR_D_FORCE_EXIT);
            float margin = detour_margin_for_log();
            float effective_target = (detour.dir == 1) ? (detour.target_col + margin) : (detour.target_col - margin);
            printf("[DETOUR] phase=%s dir=%d dist=%d edge=%d valid=%d both=%d lost=%d lock=%d rec=%d tgt=%.1f eff=%.1f margin=%.1f ref=%.1f refdev=%.1f entry=%.1f dev=%.1f exit[n=%d r=%d f=%d] rearm=%d hdg=%.1f differ=%.1f\n",
                   detour_phase_name(), detour.dir, detour.encoder_dist, detour.edge_col, detour.edge_valid,
                   both_edge_valid, detour.lost_count, detour.locked_once, detour.recover_count,
                   detour.target_col, effective_target, margin, detour.ref_mid_col, ref_dev, detour.entry_mid_col,
                   deviation, normal_exit, relaxed_exit, force_exit, detour.rearm_frames, detour.dr_heading, angle_line.differ_far);
        }
        printf("[DETOUR] dist=%d\n", detour.encoder_dist);
    }
#endif
}
