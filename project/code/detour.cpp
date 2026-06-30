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

// 按里程分段算误差(实现见 Task 4)
float detour_differ(void)
{
    return 0.0f;
}

// 速度线程推进状态机(实现见 Task 5)
void detour_state_update(void)
{
}

// 里程累加(实现见 Task 6)
void detour_accumulate_distance(void)
{
}

// 统一调试输出(实现见 Task 9)
void detour_debug_print(void)
{
}
