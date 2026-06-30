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
        if (dir == 1) // 左绕:从中间偏左起点向左扫,白→黑(白在右/内,黑在左/外)
        {
            uint8_t start_col = (START_MIDDLE_COLUMN > DETOUR_SCAN_START_BIAS)
                                ? (START_MIDDLE_COLUMN - DETOUR_SCAN_START_BIAS) : (LEFT_BOUNDARY_COLUMN + 1);
            for (uint8_t col = start_col; col > (LEFT_BOUNDARY_COLUMN); col--)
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
            }
        }
        else // 右绕:从中间偏右起点向右扫,白→黑(白在左/内,黑在右/外)
        {
            uint8_t start_col = START_MIDDLE_COLUMN + DETOUR_SCAN_START_BIAS;
            if (start_col >= RIGHT_BOUNDARY_COLUMN) start_col = RIGHT_BOUNDARY_COLUMN - 1;
            for (uint8_t col = start_col; col < RIGHT_BOUNDARY_COLUMN; col++)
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
        else if (detour.lost_count > DETOUR_LOST_MAX)
        {
            // 连续丢线过多:里程前馈兜底 —— 目标列向预期位置每帧挪 0.5 列
            float s = (detour.target_col < expect) ? 1.0f : -1.0f;
            detour.target_col += s * 0.5f;
        }
        // 否则保持上一帧 target_col 不动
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
        bool normal_exit = (detour.encoder_dist >= DETOUR_D_EXIT && both_edge_valid && deviation < DETOUR_RECOVER_DEVIATION);
        // 强制退出兜底:里程远超退出值仍未恢复双边线,无条件退出,防卡死
        bool force_exit = (detour.encoder_dist >= DETOUR_D_FORCE_EXIT);
        if (normal_exit)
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
            printf("[DETOUR] dir=%d dist=%d edge=%d valid=%d lost=%d tgt=%.1f differ=%.1f\n",
                   detour.dir, detour.encoder_dist, detour.edge_col, detour.edge_valid,
                   detour.lost_count, detour.target_col, angle_line.differ_far);
        }
    }
#endif
}
