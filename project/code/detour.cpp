#include "zf_common_headfile.hpp"
#include "detour.h"

DetourCtrl detour;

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
            // L1 自适应窗:有历史时以上一帧 target_col 为中心 ±HALF;首帧退回固定偏置起点(防扫障碍内部黑块)
            uint8_t start_col, stop_col;
            if (detour.target_col > 0.0f)
            {
                float c = detour.target_col;
                start_col = (uint8_t)limit_value(c + DETOUR_SCAN_HALF, (float)(START_MIDDLE_COLUMN), (float)(LEFT_BOUNDARY_COLUMN + 1));
                stop_col  = (uint8_t)limit_value(c - DETOUR_SCAN_HALF, (float)(START_MIDDLE_COLUMN), (float)(LEFT_BOUNDARY_COLUMN + 1));
            }
            else
            {
                start_col = (START_MIDDLE_COLUMN > DETOUR_SCAN_START_BIAS)
                            ? (START_MIDDLE_COLUMN - DETOUR_SCAN_START_BIAS) : (LEFT_BOUNDARY_COLUMN + 1);
                stop_col  = LEFT_BOUNDARY_COLUMN + 1;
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
            if (detour.target_col > 0.0f)
            {
                float c = detour.target_col;
                start_col = (uint8_t)limit_value(c - DETOUR_SCAN_HALF, (float)(RIGHT_BOUNDARY_COLUMN - 1), (float)(START_MIDDLE_COLUMN));
                stop_col  = (uint8_t)limit_value(c + DETOUR_SCAN_HALF, (float)(RIGHT_BOUNDARY_COLUMN - 1), (float)(START_MIDDLE_COLUMN));
            }
            else
            {
                start_col = START_MIDDLE_COLUMN + DETOUR_SCAN_START_BIAS;
                if (start_col >= RIGHT_BOUNDARY_COLUMN) start_col = RIGHT_BOUNDARY_COLUMN - 1;
                stop_col  = RIGHT_BOUNDARY_COLUMN - 1;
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
        // L2:真丢线(L1 自适应窗仍扫不到)。方向不再冻结/外推,按里程段位决定去向。
        if (detour.lost_count < 255) detour.lost_count++;
        // 贴边方向的预期目标位置(左绕偏左/列小,右绕偏右/列大)
        float expect = (detour.dir == 1)
                       ? (float)(LEFT_BOUNDARY_COLUMN + DETOUR_MARGIN)
                       : (float)(RIGHT_BOUNDARY_COLUMN - DETOUR_MARGIN);
        if (detour.target_col == 0.0f)
        {
            // 切出段首帧就丢线:用预期位置播种,保证一定有打角方向,不直冲居中障碍
            detour.target_col = expect;
        }
        else if (detour.encoder_dist >= DETOUR_D_BACK)
        {
            // 切回段确实丢线:朝参考中线 ref_mid_col 缓漂(而不是冻结在外侧、更不往外推)
            // L3 关闭时 ref_mid_col 已退化为 START_MIDDLE_COLUMN(见 detour_dead_reckon_update)
            float ref = (detour.ref_mid_col > 0.0f) ? detour.ref_mid_col : (float)START_MIDDLE_COLUMN;
            float diff = ref - detour.target_col;
            if (diff >  DETOUR_LOST_DRIFT) detour.target_col += DETOUR_LOST_DRIFT;
            else if (diff < -DETOUR_LOST_DRIFT) detour.target_col -= DETOUR_LOST_DRIFT;
            else detour.target_col = ref;
        }
        // 切出/保持段(d < D_BACK)短暂丢线:障碍仍在旁,保持上一帧 target_col 贴边,不乱动
    }

    if (detour.target_col == 0.0f)
        return 0.0f;

    // 里程分段:margin 切出渐增 → 保持 → 切回渐减
    float margin;
    int32_t d = detour.encoder_dist;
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
        if (stop.detect_RGB_red)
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
            stop.misjudge_flag = true;           // 绕行期间屏蔽出赛道误判停车
            // —— L3 入口快照:航向积分清零 + 拟合入口中线斜率(列/行)——
            detour.dr_heading = 0.0f;
            detour.ref_mid_col = (float)START_MIDDLE_COLUMN;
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
            // 直行:不减速,直接恢复原速通过(misjudge 抑制 + 1s 后由 main 复位)
            last_model_type = model_type;
            stop.misjudge_flag = true;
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
        // 强制退出兜底:里程远超退出值仍未恢复,无条件退出,防卡死
        bool force_exit = (detour.encoder_dist >= DETOUR_D_FORCE_EXIT);
        if (normal_exit || relaxed_exit)
            detour.recover_count++;
        else
            detour.recover_count = 0;
        if (force_exit || detour.recover_count >= DETOUR_RECOVER_FRAMES)
        {
            detour.state = DETOUR_NORMAL;
            detour.dir = 0;
            detour.target_col = 0;
            detour.lost_count = 0;
            detour.recover_count = 0;
            model_type = 0;
            last_model_type = 0;
        }
        break;
    }
    }
}

// 绕行里程累加(DETOURING 时),由 speed_control 在 5ms 节拍调用,与 encoder 刷新同步
void detour_accumulate_distance(void)
{
    if (detour.state == DETOUR_DETOURING)
        detour.encoder_dist += (int32_t)encoder.left + (int32_t)encoder.right;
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
    detour.ref_mid_col = (float)START_MIDDLE_COLUMN; // 关闭航位推算:参考中线退化为中心列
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
            printf("[DETOUR] dir=%d dist=%d edge=%d valid=%d lost=%d tgt=%.1f ref=%.1f hdg=%.1f differ=%.1f\n",
                   detour.dir, detour.encoder_dist, detour.edge_col, detour.edge_valid,
                   detour.lost_count, detour.target_col, detour.ref_mid_col, detour.dr_heading, angle_line.differ_far);
        }
    }
#endif
}
