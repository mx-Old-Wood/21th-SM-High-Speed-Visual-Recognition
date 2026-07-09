#include "deal_image.h"

// 基础循迹
uint8_t want_start_row = WANT_START_ROW;
uint8_t want_end_row   = WANT_END_ROW;
uint8_t longest_white_column1;
uint8_t longest_white_row1;
uint8_t longest_white_column2;
uint8_t longest_white_row2;
// 元素
cooldown_t cooldown;
crossroad_t crossroad;
zebra_line_t zebra_line;
roadblock_t roadblock;
ramp_t ramp;
uint8_t road_differ[120] =
{
/*   0 ~ 9   */     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
/*  10 ~ 19  */     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
/*  20 ~ 29  */     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
/*  30 ~ 39  */     0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
/*  40 ~ 49  */    10,  11,  12,  14,  16,  17,  18,  20,  21,  22,
/*  50 ~ 59  */    24,  25,  27,  28,  29,  31,  32,  33,  35,  37,
/*  60 ~ 69  */    38,  40,  41,  43,  45,  46,  47,  49,  50,  51,
/*  70 ~ 79  */    53,  54,  55,  57,  58,  59,  61,  62,  64,  65,
/*  80 ~ 89  */    66,  68,  69,  70,  72,  73,  74,  76,  90,  96, 
/*  90 ~ 99  */    0,    0,   0,   0,   0,   0,   0,   0,   0,   0,
/* 100 ~ 109 */    0,    0,   0,   0,   0,   0,   0,   0,   0,   0,
/* 110 ~ 119 */    0,    0,   0,   0,   0,   0,   0,   0,   0,   0
};
// 环岛
island_t island =
{
    .range_row = 6,
    .range_column = 12,
};
zf_driver_gpio  beep(BEEP_PATH, O_RDWR);
uint8_t element_debug = 0; // 菜单元素测试标志
element_reminder_t element_reminder_state;
struct detour_element_snapshot
{
    cooldown_t         cooldown_state;
    crossroad_t        crossroad_state;
    zebra_line_t       zebra_state;
    roadblock_t        roadblock_state;
    ramp_t             ramp_state;
    island_t           island_state;
    gyro_deal_element_t  gyro_state;
    element_reminder_t element_reminder_state;
    bool valid;

    detour_element_snapshot() : valid(false) {}
};
static detour_element_snapshot detour_snapshot;

static bool element_state_active(void)
{
    return crossroad.cross_type() || crossroad.left_type() || crossroad.right_type()
           || zebra_line.detecte_type()
           || roadblock.left_mode() || roadblock.right_mode()
           || ramp.active()
           || island.left.active() || island.right.active();
}

static void clear_element_state_for_detour(void)
{
    crossroad.reset_state();
    crossroad.left_blank_height = 0;
    crossroad.right_blank_height = 0;

    zebra_line.reset_state();

    roadblock.reset_state();

    ramp.reset_state();

    island.out_island_flag = false;
    island.left.reset_state();
    island.left.type1_flag = false;
    island.left.type2_k = 0.0f;
    island.left.type2_b = 0.0f;
    island.left.type4_k = 0.0f;
    island.left.type4_b = 0.0f;
    island.right.reset_state();
    island.right.type1_flag = false;
    island.right.type2_k = 0.0f;
    island.right.type2_b = 0.0f;
    island.right.type4_k = 0.0f;
    island.right.type4_b = 0.0f;

    gyro_element.island = 0;

    element_reminder_state.reset_state();
    beep.set_level(0);
}

//=================================================== 基础循迹 =================================================
void search_edge_init(void)
{
    // 起点、终点、拐点、丢线
    boundary.left_first_point = (verge_t){WANT_START_ROW, LEFT_BOUNDARY_COLUMN, 0};
    boundary.right_first_point = (verge_t){WANT_START_ROW, RIGHT_BOUNDARY_COLUMN, 0};
    boundary.left_last_point = (verge_t){WANT_START_ROW, LEFT_BOUNDARY_COLUMN, 0};
    boundary.right_last_point = (verge_t){WANT_START_ROW, RIGHT_BOUNDARY_COLUMN, 0};
    boundary.left_inflection = (verge_t){WANT_END_ROW, LEFT_BOUNDARY_COLUMN, 0};
    boundary.right_inflection = (verge_t){WANT_END_ROW, RIGHT_BOUNDARY_COLUMN, 0};
    boundary.left_lose_line = (verge_t){WANT_END_ROW, LEFT_BOUNDARY_COLUMN, 0};
    boundary.right_lose_line = (verge_t){WANT_END_ROW, RIGHT_BOUNDARY_COLUMN, 0};
    // 中线终点
    middle_line.middle_end_row = WANT_START_ROW;
    // 最长白列
    longest_white_column.column = START_MIDDLE_COLUMN;
    longest_white_column.row = WANT_START_ROW;
    longest_white_column1 = longest_white_column2 = START_MIDDLE_COLUMN;
    longest_white_row1 = longest_white_row2 = WANT_START_ROW;
    // 初始化边界
    for (uint8_t row = WANT_START_ROW; row >= WANT_END_ROW; row--)
    {
        boundary.left[row] = (verge_t){row, LEFT_BOUNDARY_COLUMN, 0};
        boundary.right[row] = (verge_t){row, RIGHT_BOUNDARY_COLUMN, 0};
        middle_line.middle[row] = (verge_t){row, START_MIDDLE_COLUMN, 0};
    }
}

static void search_single_edge(uint8_t type)
{
    verge_t *edge = (type == 1) ? boundary.left : boundary.right;
    verge_t *first_point = (type == 1) ? &boundary.left_first_point  : &boundary.right_first_point;
    verge_t *last_point = (type == 1) ? &boundary.left_last_point : &boundary.right_last_point;
    verge_t *lose_line = (type == 1) ? &boundary.left_lose_line : &boundary.right_lose_line;
    uint8_t boundary_column = (type == 1) ? LEFT_BOUNDARY_COLUMN : RIGHT_BOUNDARY_COLUMN;
    int8_t dir_sign = (type == 1) ? 1 : -1;
    uint8_t row;
    uint8_t point_count = 0, lose_count = 0;
    uint8_t forecast_column;
    // 搜索起始行
    boundary.search_edge_point(type, want_start_row, first_point->column, boundary_column);
    // 从下往上扫描，找到连续 7 个有效行作为 first_point
    for (row = (want_start_row - 1); row >= want_end_row; row--)
    {
        boundary.search_edge_point(type, row, first_point->column, boundary_column);
        if (edge[row].flag == 1)
            point_count++;
        else
            point_count = 0;
        if (abs((int16_t)edge[row + 1].column - (int16_t)edge[row].column) >= 6)
            point_count = 0;
        if (point_count >= 7)
        {
            first_point->flag = 1;
            first_point->row = row + 3;
            break;
        }
    }
    // 未找到有效起点
    if (!first_point->flag)
    {
        last_point->row = want_start_row;
        return;
    }
    // 从 first_point 向上用预测列搜索
    last_point->row = want_end_row;
    for (row = (first_point->row - 3); row >= want_end_row; row--)
    {
        // 基于 row+1 和 row+3 的趋势外推预测当前行边界列
        forecast_column = (int16_t)edge[row + 1].column + ((int16_t)edge[row + 1].column - (int16_t)edge[row + 3].column) / 2;
        forecast_column = limit_value(forecast_column, (RIGHT_BOUNDARY_COLUMN - RANGE_COLUMN), (LEFT_BOUNDARY_COLUMN + RANGE_COLUMN));
        boundary.search_edge_point(type, row, forecast_column + dir_sign * RANGE_COLUMN, forecast_column - dir_sign * RANGE_COLUMN);
        if (edge[row].flag == 0) // 未找到 → 丢线预测填充
        {
            lose_count++;
            edge[row].column = (uint8_t)limit_value(forecast_column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
            edge[row].flag = 1;
        }
        else if (lose_count > 0) // 可能恢复，校验候选点是否贴近趋势线
        {
            if (abs((int16_t)edge[row].column - (int16_t)forecast_column) > 6)
            {
                // 偏离趋势太远，判定为噪声像素，用预测值覆盖
                lose_count++;
                edge[row].column = (uint8_t)limit_value(forecast_column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
                edge[row].flag = 1;
            }
            else // 与趋势一致，真实恢复
                lose_count = 0;
        }
        else
            lose_count = 0;
        // 丢线阈值
        uint8_t lose_threshold = LOSE_THRESHOLD + (row > FAR_SEARCH_ROW ? 2 : row > NEAR_SEARCH_ROW ? 1 : 0);
        // 丢线
        if (lose_count >= lose_threshold)
        {
            for (uint8_t i = 0; i < lose_threshold; i++)
            {
                edge[row + i].flag = 0;
                edge[row + i].column = boundary_column;
            }
            lose_line->row = row + lose_threshold;
            last_point->row = row + lose_threshold;
            last_point->column = edge[last_point->row + 1].column; // 丢线前最后一个有效行的列
            lose_line->flag = 1;
            break;
        }
    }
    // 无丢线时更新 last_point 的列（丢线路径已在 break 前设置）
    if (last_point->column == boundary_column)
        last_point->column = edge[last_point->row].column;
    // WANT_START_ROW 到 first_point 未扫到的行用线性补线
    if (first_point->row < (want_start_row - 3))
    {
        int16_t x0 = want_start_row;
        int16_t y0 = boundary_column;
        int16_t x1 = first_point->row;
        int16_t y1 = edge[x1].column;
        float k = (float)(1.0 * (y1 - y0) / (x1 - x0));
        float b = (float)(y1 - k * x1);
        for (uint8_t fill_row = (first_point->row + 3); fill_row <= want_start_row; fill_row++)
        {
            int16_t col = add_line(fill_row, k, b);
            edge[fill_row].column = (uint8_t)limit_value(col, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
            edge[fill_row].flag = 1;
        }
    }
}

void search_image_edge(void)
{
    search_edge_init();
    uint8_t lcolumn, rcolumn;
    uint8_t longest_left_column, longest_right_column;
    // 左起点：从右往左扫，找白→黑的边界过渡，内缩20列作为起点
    for (lcolumn = RIGHT_BOUNDARY_COLUMN - 8; lcolumn > START_MIDDLE_COLUMN - 10; lcolumn--)
    {
        if (image_buffer[want_start_row][lcolumn] == WHITE && image_buffer[want_start_row][lcolumn - 1] == BLACK
            && image_buffer[want_start_row][lcolumn - 2] == BLACK && image_buffer[want_start_row][lcolumn - 3] == BLACK
            && image_buffer[want_start_row][lcolumn - 20] == BLACK && image_buffer[want_start_row][lcolumn - 30] == BLACK
            && image_buffer[(want_start_row - 5)][lcolumn - 2] == BLACK)
        {
            boundary.left_first_point.column = lcolumn + 20;
            boundary.left_first_point.column = limit_value(boundary.left_first_point.column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
            break;
        }
    }
    // 右起点：从左往右扫，找白→黑的边界过渡，内缩20列作为起点
    for (rcolumn = LEFT_BOUNDARY_COLUMN + 8; rcolumn < START_MIDDLE_COLUMN + 10; rcolumn++)
    {
        if (image_buffer[want_start_row][rcolumn] == WHITE && image_buffer[want_start_row][rcolumn + 1] == BLACK
            && image_buffer[want_start_row][rcolumn + 2] == BLACK && image_buffer[want_start_row][rcolumn + 3] == BLACK
            && image_buffer[want_start_row][rcolumn + 20] == BLACK && image_buffer[want_start_row][rcolumn + 30] == BLACK
            && image_buffer[(want_start_row - 5)][rcolumn + 2] == BLACK)
        {
            boundary.right_first_point.column = rcolumn - 20;
            boundary.right_first_point.column = limit_value(boundary.right_first_point.column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
            break;
        }
    }
    // 未找到过渡点则回退到中间偏左/偏右
    if (boundary.left_first_point.column == LEFT_BOUNDARY_COLUMN)
    {
        boundary.left_first_point.column = START_MIDDLE_COLUMN - 25;
        boundary.left_first_point.column = limit_value(boundary.left_first_point.column, START_MIDDLE_COLUMN, LEFT_BOUNDARY_COLUMN);
    }
    if (boundary.right_first_point.column == RIGHT_BOUNDARY_COLUMN)
    {
        boundary.right_first_point.column = START_MIDDLE_COLUMN + 25;
        boundary.right_first_point.column = limit_value(boundary.right_first_point.column, RIGHT_BOUNDARY_COLUMN, START_MIDDLE_COLUMN);
    }
    // 搜索 WANT_START_ROW 的左右边界
    boundary.search_left_edge(WANT_START_ROW, boundary.left_first_point.column, LEFT_BOUNDARY_COLUMN);
    boundary.search_right_edge(WANT_START_ROW, boundary.right_first_point.column, RIGHT_BOUNDARY_COLUMN);
    // 限制寻找最长白列的范围
    if (boundary.left[WANT_START_ROW].column < (LEFT_BOUNDARY_COLUMN + 8))
    {
        longest_right_column = LEFT_BOUNDARY_COLUMN;
    }
    else
    {
        longest_right_column = ((boundary.right[WANT_START_ROW].column + boundary.left[WANT_START_ROW].column) / 4 * 1);
    }
    if (boundary.right[WANT_START_ROW].column > (RIGHT_BOUNDARY_COLUMN - 8))
    {
        longest_left_column = RIGHT_BOUNDARY_COLUMN;
    }
    else
    {
        longest_left_column = ((boundary.right[WANT_START_ROW].column + boundary.left[WANT_START_ROW].column) / 4 * 3);
    }
    // 寻找最长白列（左侧）
    for (lcolumn = boundary.left[WANT_START_ROW].column; lcolumn + 5 < longest_left_column; lcolumn += 5)
    {
        longest_white_column.search_longest_row(WANT_START_ROW, WANT_END_ROW, lcolumn);
        if (longest_white_column.down[lcolumn].row < longest_white_row1 && longest_white_column.down[lcolumn].row >= WANT_END_ROW)
        {
            longest_white_column1 = lcolumn;
            longest_white_row1 = longest_white_column.down[lcolumn].row;
        }
    }
    // 寻找最长白列（右侧）
    for (rcolumn = longest_right_column; rcolumn + 5 < boundary.right[WANT_START_ROW].column; rcolumn += 5)
    {
        longest_white_column.search_longest_row(WANT_START_ROW, WANT_END_ROW, rcolumn);
        if (longest_white_column.down[rcolumn].row < longest_white_row2 && longest_white_column.down[rcolumn].row >= WANT_END_ROW)
        {
            longest_white_column2 = rcolumn;
            longest_white_row2 = longest_white_column.down[rcolumn].row;
        }
    }
    longest_white_column.column = (uint8_t)(((longest_white_column1 + longest_white_column2) / 2.0f) + 0.5f);
    longest_white_column.row    = (uint8_t)find_min(longest_white_row1, longest_white_row2);
    // 只在找到有效白列时才更新结束行
    if (longest_white_column.column >= LEFT_BOUNDARY_COLUMN && longest_white_column.column <= RIGHT_BOUNDARY_COLUMN
        && longest_white_column.row <= WANT_START_ROW && longest_white_column.row >= WANT_END_ROW)
    {
        want_end_row = longest_white_column.row;
        boundary.left_first_point.column = longest_white_column.column;
        boundary.right_first_point.column = longest_white_column.column;
        if (want_end_row < WANT_END_ROW)
            want_end_row = WANT_END_ROW;
        if (want_end_row > LONGEST_END_ROW)
            want_end_row = LONGEST_END_ROW;
    }
    // 寻找边界、计算误差、寻找拐点
    search_single_edge(1);
    search_single_edge(2);
    // search_line_error();
    boundary.search_left_inflection(boundary.left_first_point.row, boundary.left_last_point.row);
    boundary.search_right_inflection(boundary.right_first_point.row, boundary.right_last_point.row);
    // 元素判断
    judge_element();
}

void search_line_error(void)
{
    // 左/右边界偏离中线过远则清除
    for (uint8_t lrow = boundary.left_first_point.row; lrow >= want_end_row; lrow--)
        if (boundary.left[lrow].flag == 1 && boundary.left[lrow].column > longest_white_column.column + 20)
            boundary.left[lrow] = (verge_t){lrow, LEFT_BOUNDARY_COLUMN, 0};
    for (uint8_t rrow = boundary.right_first_point.row; rrow >= want_end_row; rrow--)
        if (boundary.right[rrow].flag == 1 && boundary.right[rrow].column < longest_white_column.column - 20)
            boundary.right[rrow] = (verge_t){rrow, RIGHT_BOUNDARY_COLUMN, 0};
    // 左右边界互斥校验：同一行内左列 ≥ 右列则清除越界侧
    for (uint8_t row = WANT_START_ROW; row >= want_end_row; row--)
    {
        if (boundary.left[row].flag == 1 && boundary.right[row].flag == 1 && boundary.left[row].column >= boundary.right[row].column)
        {
            if (boundary.left[row].column > longest_white_column.column)
                boundary.left[row]  = (verge_t){row, LEFT_BOUNDARY_COLUMN, 0};
            if (boundary.right[row].column < longest_white_column.column)
                boundary.right[row] = (verge_t){row, RIGHT_BOUNDARY_COLUMN, 0};
        }
    }
}
//=================================================== 基础循迹 =================================================

//=================================================== 十字 =================================================
static inline uint8_t check_horizontal_pixel(uint8_t row, int16_t start_col, int16_t end_col, int8_t step, uint8_t color, uint8_t threshold)
{
    uint8_t count = 0;
    for (int16_t c = start_col; (step > 0 ? c <= end_col : c >= end_col); c += step)
        if (image_buffer[row][(uint8_t)c] == color)
        {
            if (++count >= threshold)
                return count;
        }
    return count;
}

static inline uint8_t check_left_white(uint8_t row, uint8_t start_col, uint8_t end_col, uint8_t threshold)
{
    return check_horizontal_pixel(row, start_col, end_col, -1, WHITE, threshold);
}

static inline uint8_t check_right_white(uint8_t row, uint8_t start_col, uint8_t end_col, uint8_t threshold)
{
    return check_horizontal_pixel(row, start_col, end_col, +1, WHITE, threshold);
}

static inline bool crossroad_check_white_side(int16_t inflection_row, int16_t inflection_col, int8_t dir_sign)
{
    uint8_t col = (uint8_t)inflection_col;
    uint8_t end_col = (uint8_t)limit_value(col + dir_sign * 10, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
    return check_horizontal_pixel(inflection_row - 2, col, end_col, dir_sign, WHITE, CROSS_THRESHOLD) >= CROSS_THRESHOLD
        && check_horizontal_pixel(inflection_row - 3, col, end_col, dir_sign, WHITE, CROSS_THRESHOLD + 1) >= (CROSS_THRESHOLD + 1)
        && check_horizontal_pixel(inflection_row - 5, col, end_col, dir_sign, WHITE, CROSS_THRESHOLD + 2) >= (CROSS_THRESHOLD + 2);
}

static inline bool crossroad_check_left_white(int16_t inflection_row, int16_t inflection_col)
{
    return crossroad_check_white_side(inflection_row, inflection_col, -1);
}

static inline bool crossroad_check_right_white(int16_t inflection_row, int16_t inflection_col)
{
    return crossroad_check_white_side(inflection_row, inflection_col, +1);
}

static inline bool find_left_sharp_point_row(int16_t row, int16_t col)
{
    return image_buffer[row - 1][col - 1] == BLACK && image_buffer[row - 1][col + 2] == WHITE
        && image_buffer[row][col] == BLACK && image_buffer[row][col + 2] == WHITE
        && image_buffer[row + 1][col] == WHITE && image_buffer[row + 1][col + 2] == WHITE;
}

static inline bool find_right_sharp_point(int16_t row, int16_t col)
{
    return image_buffer[row - 1][col - 2] == WHITE && image_buffer[row - 1][col + 1] == BLACK
        && image_buffer[row][col - 2] == WHITE && image_buffer[row][col] == BLACK
        && image_buffer[row + 1][col - 2] == WHITE && image_buffer[row + 1][col] == WHITE;
}

typedef bool (*sharp_detect_fn)(int16_t, int16_t);
static inline bool crossroad_search_sharp_point(sharp_detect_fn detect, int16_t max_row, int16_t min_row, int16_t col_min, int16_t col_max, int16_t *out_row, int16_t *out_col)
{
    for (int16_t r = max_row; r >= min_row; r--)
        for (int16_t c = col_max; c >= col_min; c--)
            if (detect(r, c)) { *out_row = r; *out_col = c; return true; }
    return false;
}

static inline bool crossroad_search_left_point(int16_t max_row, int16_t min_row, int16_t col_min, int16_t col_max, int16_t *out_row, int16_t *out_col)
{
    return crossroad_search_sharp_point(find_left_sharp_point_row, max_row, min_row, col_min, col_max, out_row, out_col);
}

static inline bool crossroad_search_right_point(int16_t max_row, int16_t min_row, int16_t col_min, int16_t col_max, int16_t *out_row, int16_t *out_col)
{
    return crossroad_search_sharp_point(find_right_sharp_point, max_row, min_row, col_min, col_max, out_row, out_col);
}

static inline int16_t crossroad_find_blank_height(int16_t max_row, int16_t col, int16_t inflection_row)
{
    int16_t min_row = (WANT_END_ROW + CROSS_RANG_ROW);
    for (int16_t r = max_row; r >= min_row; r--)
        if (image_buffer[r][(uint8_t)col] == BLACK)
            return inflection_row - r;
    return inflection_row;
}

static inline void crossroad_draw_side(verge_t *edge, int16_t inflection_row, int16_t inflection_column, int16_t first_row, bool sharp_found, int16_t sharp_row, int16_t sharp_column, int16_t deep_threshold, int16_t fallback_offset, uint8_t side)
{
    int16_t ref_row = first_row - 2;
    // 选择锚点（非 deep 情况）
    int16_t x0 = inflection_row, y0 = inflection_column;
    int16_t x1, y1;
    int16_t start_row = inflection_row + 2;
    if (sharp_found) { x1 = sharp_row; y1 = sharp_column; }
    else             { x1 = ref_row;  y1 = edge[ref_row].column; }
    // inflection 过深时统一用 ref_row 处边界值作为锚点
    if (inflection_row > deep_threshold)
    {
        x0 = ref_row; y0 = edge[ref_row].column; start_row = ref_row;
        if (!sharp_found) { x1 = ref_row - 8; y1 = edge[ref_row].column + fallback_offset; }
    }
    float k = (y0 - y1) * 1.0f / (x0 - x1);
    float b = y0 - k * x0;
    boundary.linear_function_draw_line(start_row, (WANT_END_ROW + CROSS_RANG_ROW), k, b, side);
}

static inline void crossroad_update_verge(verge_t *last, verge_t *edge)
{
    last->row = (WANT_END_ROW + CROSS_RANG_ROW);
    last->column = (uint8_t)limit_value(edge[(WANT_END_ROW + CROSS_RANG_ROW)].column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
    last->flag = 1;
}

void search_cross_road(void)
{
    // 正入十字：两侧都恢复才清除
    if (crossroad.cross_type()
        && boundary.left_first_point.flag == 1 && boundary.right_first_point.flag == 1
        && boundary.left_first_point.row > (WANT_START_ROW - 16) && boundary.right_first_point.row > (WANT_START_ROW - 16)
        && boundary.left_first_point.row != WANT_START_ROW && boundary.right_first_point.row != WANT_START_ROW)
        crossroad.reset_state();
    // 左斜入十字：左边恢复即可清除
    if (crossroad.left_type() && boundary.left_first_point.flag == 1
        && boundary.left_first_point.row > (WANT_START_ROW - 16) && boundary.left_first_point.row != WANT_START_ROW)
        crossroad.reset_state();
    // 右斜入十字：右边恢复即可清除
    if (crossroad.right_type() && boundary.right_first_point.flag == 1
        && boundary.right_first_point.row > (WANT_START_ROW - 16) && boundary.right_first_point.row != WANT_START_ROW)
        crossroad.reset_state();
    // 正入十字
    if ((boundary.left_first_point.flag == 1 && boundary.right_first_point.flag == 1
        && boundary.left_first_point.row > CROSS_START_ROW && boundary.right_first_point.row > CROSS_START_ROW
        && boundary.left_inflection.row > CROSS_LEFT_INFLECTION && boundary.right_inflection.row > CROSS_RIGHT_INFLECTION
        && boundary.left_inflection.row <= (WANT_START_ROW - 5) && boundary.right_inflection.row <= (WANT_START_ROW - 5)
        && boundary.left_inflection.column < (START_MIDDLE_COLUMN + 15) && boundary.right_inflection.column > (START_MIDDLE_COLUMN - 15)
        && abs(boundary.left_inflection.row - boundary.right_inflection.row) < CROSS_INFLECTION_ROW
        && abs(boundary.left_inflection.column - boundary.right_inflection.column) > CROSS_INFLECTION_COLUMN)
        || crossroad.cross_type())
    {
        if(((check_left_white((boundary.left_inflection.row - 2), boundary.left_inflection.column, (uint8_t)limit_value(boundary.left_inflection.column - 10, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN), CROSS_THRESHOLD) >= CROSS_THRESHOLD
        && check_left_white((boundary.left_inflection.row - 3), boundary.left_inflection.column, (uint8_t)limit_value(boundary.left_inflection.column - 10, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN), (CROSS_THRESHOLD + 1)) >= (CROSS_THRESHOLD + 1)
        && check_left_white((boundary.left_inflection.row - 5), boundary.left_inflection.column, (uint8_t)limit_value(boundary.left_inflection.column - 10, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN), (CROSS_THRESHOLD + 2)) >= (CROSS_THRESHOLD + 2))
        || (abs(boundary.left[(boundary.left_first_point.row - 2)].column - boundary.left_inflection.column) <= 5 && boundary.left_first_point.row > boundary.left_inflection.row))
        && ((check_right_white((boundary.right_inflection.row - 2), boundary.right_inflection.column, (uint8_t)limit_value(boundary.right_inflection.column + 10, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN), CROSS_THRESHOLD) >= CROSS_THRESHOLD
        && check_right_white((boundary.right_inflection.row - 3), boundary.right_inflection.column, (uint8_t)limit_value(boundary.right_inflection.column + 10, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN), (CROSS_THRESHOLD + 1)) >= (CROSS_THRESHOLD + 1)
        && check_right_white((boundary.right_inflection.row - 5), boundary.right_inflection.column, (uint8_t)limit_value(boundary.right_inflection.column + 10, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN), (CROSS_THRESHOLD + 2)) >= (CROSS_THRESHOLD + 2))
        || (abs(boundary.right[(boundary.right_first_point.row - 2)].column - boundary.right_inflection.column) <= 5 && boundary.right_first_point.row > boundary.right_inflection.row)))
            crossroad.start_cross();
        // 寻找十字高度
        int16_t left_max_row = (int16_t)limit_value((boundary.left_inflection.row - 5), (WANT_START_ROW - CROSS_RANG_ROW), (WANT_END_ROW + CROSS_RANG_ROW));
        int16_t right_max_row = (int16_t)limit_value((boundary.right_inflection.row - 5), (WANT_START_ROW - CROSS_RANG_ROW), (WANT_END_ROW + CROSS_RANG_ROW));
        crossroad.left_blank_height = crossroad_find_blank_height(left_max_row, boundary.left_inflection.column, boundary.left_inflection.row);
        crossroad.right_blank_height = crossroad_find_blank_height(right_max_row, boundary.right_inflection.column, boundary.right_inflection.row);
        // 寻找左右尖点
        int16_t left_sharp_point_row = 0, left_sharp_point_column = 0;
        int16_t right_sharp_point_row = 0, right_sharp_point_column = 0;
        // 尖点行上限：从黑色行(拐点-bh)+16搜；若全白到底则兜底用拐点+5，避免搜索窗被压死
        int16_t left_black_row = boundary.left_inflection.row - crossroad.left_blank_height;
        int16_t right_black_row = boundary.right_inflection.row - crossroad.right_blank_height;
        int16_t find_min_row = (WANT_END_ROW + CROSS_RANG_ROW);
        int16_t find_left_max_row = (int16_t)limit_value((left_black_row + SEARCH_HEIGHT),  (WANT_START_ROW - CROSS_RANG_ROW), (WANT_END_ROW + CROSS_RANG_ROW));
        int16_t find_right_max_row = (int16_t)limit_value((right_black_row + SEARCH_HEIGHT), (WANT_START_ROW - CROSS_RANG_ROW), (WANT_END_ROW + CROSS_RANG_ROW));
        if (find_left_max_row <= find_min_row)  
            find_left_max_row  = (int16_t)limit_value((boundary.left_inflection.row + CROSS_RANG_ROW), (WANT_START_ROW - CROSS_RANG_ROW), (WANT_END_ROW + CROSS_RANG_ROW));
        if (find_right_max_row <= find_min_row) 
            find_right_max_row = (int16_t)limit_value((boundary.right_inflection.row + CROSS_RANG_ROW), (WANT_START_ROW - CROSS_RANG_ROW), (WANT_END_ROW + CROSS_RANG_ROW));
        // 左尖点
        int16_t find_left_min_col = (int16_t)limit_value((boundary.left[(boundary.left_inflection.row + 1)].column - 5), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        int16_t find_left_max_col = find_max(boundary.left[(boundary.left_inflection.row + 1)].column + 20, boundary.right[(boundary.right_inflection.row + 1)].column - 10);
        // 右尖点
        int16_t find_right_min_col = find_min(boundary.left[(boundary.left_inflection.row + 1)].column + 10, boundary.right[(boundary.right_inflection.row + 1)].column - 20);
        int16_t find_right_max_col = (int16_t)limit_value((boundary.right[(boundary.right_inflection.row + 1)].column + 5), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        bool find_left_sharp = crossroad_search_left_point(find_left_max_row, find_min_row, find_left_min_col, find_left_max_col, &left_sharp_point_row, &left_sharp_point_column);
        bool find_right_sharp = crossroad_search_right_point(find_right_max_row, find_min_row, find_right_min_col, find_right_max_col, &right_sharp_point_row, &right_sharp_point_column);
        crossroad_draw_side(boundary.left, boundary.left_inflection.row, boundary.left_inflection.column, boundary.left_first_point.row, find_left_sharp, left_sharp_point_row, left_sharp_point_column, CROSS_LEFT_INFLECTION + 25, +8, 1);
        crossroad_draw_side(boundary.right, boundary.right_inflection.row, boundary.right_inflection.column, boundary.right_first_point.row, find_right_sharp, right_sharp_point_row, right_sharp_point_column, CROSS_RIGHT_INFLECTION + 25, -8, 2);
        // 更新边界终点
        crossroad_update_verge(&boundary.left_last_point, boundary.left);
        crossroad_update_verge(&boundary.right_last_point, boundary.right);
    }
    // 左斜入十字
    else if ((boundary.left_first_point.flag == 1 && (boundary.right_first_point.row < (CROSS_START_ROW - 5) || boundary.right_first_point.row == WANT_START_ROW)
        && boundary.left_inflection.row > (CROSS_LEFT_INFLECTION - 2) && boundary.left_inflection.column < (START_MIDDLE_COLUMN + 20)
        && boundary.left_inflection.column > (LEFT_BOUNDARY_COLUMN + 8)
        && abs(boundary.right_last_point.column - boundary.right_inflection.column) < CROSS_DIFFER_INFLECTION
        && boundary.left[boundary.left_last_point.row].column < (boundary.left_inflection.column + 6))
        || crossroad.left_type())
    {
        if (crossroad_check_left_white(boundary.left_inflection.row, boundary.left_inflection.column))
            crossroad.start_left();
        // 寻找左尖点
        int16_t left_sharp_point_row = 0, left_sharp_point_column = 0;
        int16_t find_min_row = (int16_t)limit_value(find_min((boundary.left_inflection.row - 25), (WANT_END_ROW + CROSS_RANG_ROW)), WANT_START_ROW, WANT_END_ROW);
        int16_t find_max_row = (int16_t)limit_value((boundary.left_inflection.row - CROSS_RANG_ROW), WANT_START_ROW, WANT_END_ROW);
        int16_t find_min_col = (int16_t)limit_value(boundary.left_inflection.column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        int16_t find_max_col = (int16_t)limit_value((boundary.left_inflection.column + 30), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        bool find_left_sharp = crossroad_search_left_point(find_max_row, find_min_row, find_min_col, find_max_col, &left_sharp_point_row, &left_sharp_point_column);
        // 左十字补线
        crossroad_draw_side(boundary.left, boundary.left_inflection.row, boundary.left_inflection.column, boundary.left_first_point.row, find_left_sharp, left_sharp_point_row, left_sharp_point_column, CROSS_LEFT_INFLECTION + 25, +8, 1);
        // 更新边界终点
        crossroad_update_verge(&boundary.left_last_point, boundary.left);
    }
    // 右斜入十字
    else if ((boundary.right_first_point.flag == 1 && (boundary.left_first_point.row < (CROSS_START_ROW - 5) || boundary.left_first_point.row == WANT_START_ROW)
        && boundary.right_inflection.row > (CROSS_RIGHT_INFLECTION - 2) && boundary.right_inflection.column > (START_MIDDLE_COLUMN - 20)
        && boundary.right_inflection.column < (RIGHT_BOUNDARY_COLUMN - 8)
        && abs(boundary.left_last_point.column - boundary.left_inflection.column) < CROSS_DIFFER_INFLECTION
        && boundary.right[boundary.right_last_point.row].column > (boundary.right_inflection.column - 6))
        || crossroad.right_type())
    {
        if (crossroad_check_right_white(boundary.right_inflection.row, boundary.right_inflection.column))
            crossroad.start_right();
        // 寻找右尖点：从右边界向左扫到左fp-2列
        int16_t right_sharp_point_row = 0, right_sharp_point_column = 0;
        int16_t find_min_row = (int16_t)limit_value(find_min((boundary.right_inflection.row - 25), (WANT_END_ROW + CROSS_RANG_ROW)), WANT_START_ROW, WANT_END_ROW);
        int16_t find_max_row = (int16_t)limit_value((boundary.right_inflection.row - CROSS_RANG_ROW), WANT_START_ROW, WANT_END_ROW);
        int16_t find_min_col = (int16_t)limit_value((boundary.right_inflection.column - 30), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        int16_t find_max_col = (int16_t)limit_value(boundary.right_inflection.column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        bool find_right_sharp = crossroad_search_right_point(find_max_row, find_min_row, find_min_col, find_max_col, &right_sharp_point_row, &right_sharp_point_column);
        // 右十字补线
        crossroad_draw_side(boundary.right, boundary.right_inflection.row, boundary.right_inflection.column, boundary.right_first_point.row, find_right_sharp, right_sharp_point_row, right_sharp_point_column, CROSS_RIGHT_INFLECTION + 25, -8, 2);
        // 更新边界终点
        crossroad_update_verge(&boundary.right_last_point, boundary.right);
    }
}
//=================================================== 十字 =================================================

//=================================================== 斑马线 =================================================
void search_zebra_line(void)
{
    if (!zebra_line.search_type())
        return;
    uint8_t i, j;
    uint8_t block_times = 0;
    for (i = ZEBRA_START_ROW; i >= ZEBRA_END_ROW; i--)
    {
        uint8_t black_blocks = 0;
        uint8_t cursor = 0;
        // 左边界到右边界之间寻找黑方块
        for (j = boundary.left[i].column + 1; j < boundary.right[i].column - 1; j++)
            if (image_buffer[i][j] == BLACK)
                cursor++;
            else
            {
                if (cursor >= ZEBRA_MIN_CURSOR && cursor <= ZEBRA_MAX_CURSOR)
                    black_blocks++;
                else if (cursor > ZEBRA_MISJUDGE_CRUSOR)
                    break;
                cursor = 0;
            }
        if (black_blocks >= ZEBRA_MIN_TIMES && black_blocks <= ZEBRA_MAX_TIMES)
            block_times++;
        else if (black_blocks < ZEBRA_MIN_TIMES)
            break;
    }
    if (block_times >= 2)
        zebra_line.set_detecte();
}
//=================================================== 斑马线 =================================================

//=================================================== 避障 =================================================
static int16_t roadblock_red_count(int16_t min_row, int16_t max_row, int16_t min_col, int16_t max_col)
{
    if (rgb_image_ptr == NULL)
        return 0;
    // 边界保护
    min_row = (int16_t)limit_value(min_row, UVC_HEIGHT - 1, 0);
    max_row = (int16_t)limit_value(max_row, UVC_HEIGHT - 1, 0);
    min_col = (int16_t)limit_value(min_col, UVC_WIDTH  - 1, 0);
    max_col = (int16_t)limit_value(max_col, UVC_WIDTH  - 1, 0);
    if (min_row >= max_row || min_col >= max_col) 
        return 0;
    int16_t red_count = 0;
    for (int16_t r = min_row; r <= max_row; r++)
    {
        for (int16_t c = min_col; c <= max_col; c++)
        {
            uint16_t pixel = rgb_image_ptr[r * UVC_WIDTH + c];
            uint8_t R = (pixel >> 11) & 0x1F;  // 5-bit
            uint8_t G = (pixel >> 5)  & 0x3F;  // 6-bit
            uint8_t B =  pixel        & 0x1F;  // 5-bit
            // 砖红色: R明显大于G, G大于B, 且R足够高
            if (R > 18 && R > G && G > B)
                red_count++;
        }
    }
    return red_count;
}

static inline uint8_t check_left_black(uint8_t row, uint8_t start_col, uint8_t end_col, uint8_t threshold)
{
    return check_horizontal_pixel(row, start_col, end_col, +1, BLACK, threshold);
}

static inline uint8_t check_right_black(uint8_t row, uint8_t start_col, uint8_t end_col, uint8_t threshold)
{
    return check_horizontal_pixel(row, start_col, end_col, -1, BLACK, threshold);
}

void search_roadblock(void)
{
    if (cooldown.roadblock_active())
    {
        cooldown.tick_roadblock();
        return; // 冷却中，不检测避障
    }
    roadblock.left_line = boundary.left_lose_line.row;
    roadblock.right_line = boundary.right_lose_line.row;
    if (!roadblock.active())
    {
        // 检测起点
        bool first_point_flag = (boundary.left[boundary.left_first_point.row].flag == 1 && boundary.right[boundary.right_first_point.row].flag == 1
            && boundary.left_first_point.row > OBSTACLE_START_ROW && boundary.right_first_point.row > OBSTACLE_START_ROW);
        // 检测丢线
        bool lose_line_flag = ((roadblock.left_line > OBSTACLE_LOSE_LINE_ROW && boundary.left[roadblock.left_line].column < (START_MIDDLE_COLUMN + 5))
            || (roadblock.right_line > OBSTACLE_LOSE_LINE_ROW && boundary.right[roadblock.right_line].column > (START_MIDDLE_COLUMN - 5)));
        // 检测终点
        bool last_point_flag = ((boundary.left[boundary.left_last_point.row].column < (START_MIDDLE_COLUMN + 5) && boundary.right[boundary.right_last_point.row].column > (START_MIDDLE_COLUMN + 5))
            || (boundary.left[boundary.left_last_point.row].column < (START_MIDDLE_COLUMN - 5) && boundary.right[boundary.right_last_point.row].column > (START_MIDDLE_COLUMN - 5)));
        // printf("first_point_flag = %d, lose_line_flag = %d, last_point_flag = %d\n", first_point_flag, lose_line_flag, last_point_flag);
        if (first_point_flag && lose_line_flag && last_point_flag)
        {
            int16_t lose_line_differ = roadblock.left_line - roadblock.right_line; // 左右丢线行差值
            // printf("lose_line_differ = %d\n", lose_line_differ);
            if (lose_line_differ > OBSTACLE_DIFFER) // 左避障
            {
                bool image_middle_white = image_buffer[roadblock.left_line][(START_MIDDLE_COLUMN + 5)] == WHITE;
                uint8_t column_start = boundary.left[roadblock.left_line].column + 3;
                uint8_t column_end = (uint8_t)limit_value(column_start + 6, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
                bool image_judge = (check_left_black((roadblock.left_line - 2), column_start, column_end, OBSTACLE_THRESHOLD) >= OBSTACLE_THRESHOLD)
                                && (check_left_black((roadblock.left_line - 3), column_start, column_end, OBSTACLE_THRESHOLD) >= OBSTACLE_THRESHOLD)
                                && (check_left_black((roadblock.left_line - 5), column_start, column_end, OBSTACLE_THRESHOLD) >= OBSTACLE_THRESHOLD);
                // 检测砖红色像素
                int16_t red_row_start = (roadblock.left_line * 2) - 30;
                int16_t red_row_end = (roadblock.left_line * 2);
                int16_t red_col_start = (boundary.left[roadblock.left_line].column * 2);
                int16_t red_col_end = (boundary.left[roadblock.left_line].column * 2) + 30;
                int16_t red_pixels = roadblock_red_count(red_row_start, red_row_end, red_col_start, red_col_end);
                // printf("red_pixels = %d\n", red_pixels);
                bool has_brick_red = (red_pixels > OBSTACLE_RED_PIXEL);
                if (image_middle_white && image_judge && has_brick_red)
                {
                    roadblock.start_left();
                    stop.detect_RGB_red = false;
                    model_type = 0;
                    last_model_type = 0;
                    detour.state = DETOUR_NORMAL;
                    detour.dir = 0;
                    detour.slowdown_frames = 0;
                    detour.wait_red_clear = false;
                }
                // printf("image_middle_white = %d, image_judge = %d, has_brick_red = %d\n", image_middle_white, image_judge, has_brick_red);
            }
            else if (lose_line_differ < -OBSTACLE_DIFFER) // 右避障
            {
                bool image_middle_white = image_buffer[roadblock.right_line][(START_MIDDLE_COLUMN - 5)] == WHITE;
                uint8_t column_start = boundary.right[roadblock.right_line].column - 3;
                uint8_t column_end = (uint8_t)limit_value(column_start - 6, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
                bool image_judge = (check_right_black((roadblock.right_line - 2), column_start, column_end, OBSTACLE_THRESHOLD) >= OBSTACLE_THRESHOLD)
                                && (check_right_black((roadblock.right_line - 3), column_start, column_end, OBSTACLE_THRESHOLD) >= OBSTACLE_THRESHOLD)
                                && (check_right_black((roadblock.right_line - 5), column_start, column_end, OBSTACLE_THRESHOLD) >= OBSTACLE_THRESHOLD);
                // 检测砖红色像素
                int16_t red_row_start = (roadblock.right_line * 2) - 30;
                int16_t red_row_end = (roadblock.right_line * 2);
                int16_t red_col_start = (boundary.right[roadblock.right_line].column * 2) - 30;
                int16_t red_col_end = (boundary.right[roadblock.right_line].column * 2);
                int16_t red_pixels = roadblock_red_count(red_row_start, red_row_end, red_col_start, red_col_end);
                // printf("red_pixels = %d\n", red_pixels);
                bool has_brick_red = (red_pixels > OBSTACLE_RED_PIXEL);
                if (image_middle_white && image_judge && has_brick_red)
                {
                    roadblock.start_right();
                    stop.detect_RGB_red = false;
                    model_type = 0;
                    last_model_type = 0;
                    detour.state = DETOUR_NORMAL;
                    detour.dir = 0;
                    detour.slowdown_frames = 0;
                    detour.wait_red_clear = false;
                }
                // printf("image_middle_white = %d, image_judge = %d, has_brick_red = %d\n", image_middle_white, image_judge, has_brick_red);
            }
            // printf("roadblock type = %d\n", roadblock.type);
        }
    }
    else if (roadblock.left_mode())
    {
        static float type2_k = 0.0f;
        static float type2_b = 0.0f;
        if (roadblock.start_type())
        {
            float type1_k = (boundary.left[(boundary.left_first_point.row - 5)].column - boundary.left[roadblock.left_line].column) * 1.0f/((boundary.left_first_point.row - 5) - roadblock.left_line);
            float type1_b = (boundary.left[roadblock.left_line].column + 8) - type1_k * roadblock.left_line;
            boundary.linear_function_draw_line((boundary.left_last_point.row + 3), OBSTACLE_END_ROW, type1_k, type1_b, 1);
            if ((boundary.left_first_point.row - boundary.left_last_point.row) < 25)
            {
                roadblock.start_pass();
                type2_k = type1_k;
                type2_b = type1_b;
            }
        }
        else if (roadblock.pass_type())
            boundary.linear_function_draw_line(WANT_START_ROW, boundary.right_last_point.row, type2_k, type2_b, 1);
        // 更新边界终点
        boundary.left_last_point.row = boundary.right_last_point.row;
        boundary.left_last_point.column = (uint8_t)limit_value(boundary.left[boundary.right_last_point.row].column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        boundary.left_last_point.flag = 1;
    }
    else if (roadblock.right_mode())
    {
        static float type2_k = 0.0f;
        static float type2_b = 0.0f;
        if (roadblock.start_type())
        {
            float type1_k = (boundary.right[(boundary.right_first_point.row - 5)].column - boundary.right[roadblock.right_line].column) * 1.0f / ((boundary.right_first_point.row - 5) - roadblock.right_line);
            float type1_b = (boundary.right[roadblock.right_line].column - 8) - type1_k * roadblock.right_line;
            boundary.linear_function_draw_line((boundary.right_last_point.row + 3), OBSTACLE_END_ROW, type1_k, type1_b, 2);
            if ((boundary.right_first_point.row - boundary.right_last_point.row) < 25)
            {
                roadblock.start_pass();
                type2_k = type1_k;
                type2_b = type1_b;
            }
        }
        else if (roadblock.pass_type())
            boundary.linear_function_draw_line(WANT_START_ROW, boundary.left_last_point.row, type2_k, type2_b, 2);
        // 更新边界终点
        boundary.right_last_point.row = boundary.left_last_point.row;
        boundary.right_last_point.column = (uint8_t)limit_value(boundary.right[boundary.left_last_point.row].column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        boundary.right_last_point.flag = 1;
    }
    if (roadblock.pass_type())
    {
        int16_t left_count = encoder.left;
        int16_t right_count = encoder.right;
        // printf("left_count: %d, right_count: %d\n", left_count, right_count);
        roadblock.encoder_count += (int32_t)(left_count + right_count);
        if (roadblock.encoder_count > OBSTACLE_DISTANCE)
        {
            roadblock.reset_state();
            cooldown.set_roadblock(50); // 完成避障后设置冷却时间
        }
    }
}
//=================================================== 避障 =================================================

//=================================================== 坡道 =================================================
void search_ramp(void)
{
    if (cooldown.ramp_active())
    {
        cooldown.tick_ramp();
        return; // 冷却中，不检测坡道
    }
    if(!ramp.active()) // 进入坡道
    {
        bool first_point_flag = (boundary.left_first_point.flag == 1 && boundary.right_first_point.flag == 1
                                && boundary.left_first_point.row > RAMP_FIRST_POINT && boundary.right_first_point.row > RAMP_FIRST_POINT);
        bool last_point_flag = (boundary.left_last_point.row < RAMP_LAST_POINT_ROW && boundary.right_last_point.row < RAMP_LAST_POINT_ROW)
                                && boundary.left_last_point.column < START_MIDDLE_COLUMN && boundary.right_last_point.column > START_MIDDLE_COLUMN;
        bool inflection_flag = (boundary.left_inflection.row < RAMP_INFLECTION_ROW && boundary.right_inflection.row < RAMP_INFLECTION_ROW)
                                && (boundary.left_inflection.column < START_MIDDLE_COLUMN && boundary.right_inflection.column > START_MIDDLE_COLUMN);
        int16_t left_width_diff = boundary.left_last_point.column - boundary.left[boundary.left_first_point.row + 1].column;
        int16_t right_width_diff = boundary.right_last_point.column - boundary.right[boundary.right_first_point.row + 1].column;
        bool ramp_width_condition = (abs(left_width_diff) < RAMP_STANDER_WIDTH && abs(right_width_diff) < RAMP_STANDER_WIDTH);
        if(first_point_flag && last_point_flag && inflection_flag && ramp_width_condition)
        {
            uint8_t judge_times = 0;
            for (uint8_t i = RAMP_JUDGE_START_ROW; i > RAMP_JUDGE_END_ROW; i--)
            {
                if (boundary.left[i].flag && boundary.right[i].flag)
                {
                    int16_t current_width = boundary.right[i].column - boundary.left[i].column;
                    if (current_width - road_differ[i] > RAMP_JUDGE_WIDTH)
                    {
                        judge_times++;
                        if (judge_times >= RAMP_JUDGE_TIMES)
                        {
                            ramp.start();
                            break;
                        }
                    }
                }
            }
        }
    }
    else if (ramp.active()) // 退出坡道
    {
        int16_t left_count = encoder.left;
        int16_t right_count = encoder.right;
        ramp.encoder_count += (int32_t)left_count + (int32_t)right_count;
        if (ramp.encoder_count < RAMP_DECREASE_DISTANCE)
        {
            ramp.type = RAMP_DECREASE;
        }
        else if (ramp.encoder_count < RAMP_RECOVER_DISTANCE)
        {
            ramp.type = RAMP_RECOVER;
        }
        else
        {
            ramp.reset_state();
            cooldown.set_ramp(100); // 完成坡道后设置冷却时间
        }
        // printf("ramp.encoder_count = %d\n", ramp.encoder_count);
    }
}
//=================================================== 坡道 =================================================

//=================================================== 环岛 =================================================
/**
 * @brief  环岛尖点搜索（内部调用）
 * @param  detect     尖点检测回调函数（find_left_sharp_point_row / find_right_sharp_point）
 * @param  max_row    搜索最大行（远端，行号大）
 * @param  min_row    搜索最小行（近端，行号小）
 * @param  max_column 搜索最大列
 * @param  min_column 搜索最小列
 * @param  col_step   列扫描方向：-1 从右往左扫（用于左尖点），+1 从左往右扫（用于右尖点）
 * @param  out_row    输出尖点行号
 * @param  out_column 输出尖点列号
 * @return true=找到尖点  false=未找到尖点
 * @note   逐行从远端向近端扫描（max_row → min_row），每行内按 col_step 方向逐列检测像素。
 *         一旦 detect 回调返回 true 即立刻返回该点坐标（远端优先）。
 *         该函数为通用模板，通过 col_step 统一左右尖点搜索逻辑，避免代码重复。
 * @author YuYu
 */
typedef bool (*island_sharp_fn)(int16_t, int16_t);
static inline bool island_search_sharp_point(island_sharp_fn detect, int16_t max_row, int16_t min_row, int16_t max_column, int16_t min_column, int8_t col_step, uint8_t *out_row, uint8_t *out_column)
{
    int16_t col_start = (col_step > 0) ? min_column : max_column;
    int16_t col_end   = (col_step > 0) ? max_column : min_column;
    for (int16_t row = max_row; row > min_row; row--)
        for (int16_t column = col_start; (col_step > 0 ? column < col_end : column > col_end); column += col_step)
            if (detect(row, column))
            {
                *out_row = (uint8_t)row;
                *out_column = (uint8_t)column;
                return true;
            }
    return false;
}

static inline bool island_search_left_point(int16_t max_row, int16_t min_row, int16_t max_column, int16_t min_column, uint8_t *out_row, uint8_t *out_column)
{
    return island_search_sharp_point(find_left_sharp_point_row, max_row, min_row, max_column, min_column, -1, out_row, out_column);
}

static inline bool island_search_right_point(int16_t max_row, int16_t min_row, int16_t max_column, int16_t min_column, uint8_t *out_row, uint8_t *out_column)
{
    return island_search_sharp_point(find_right_sharp_point, max_row, min_row, max_column, min_column, +1, out_row, out_column);
}

/**
 * @brief  更新环岛边界终点（内部调用）
 * @param  last 边界终点指针（boundary.left_last_point 或 boundary.right_last_point）
 * @param  edge 边界数组（boundary.left 或 boundary.right）
 * @param  row  目标行号
 * @return void
 * @note   将终点更新到指定行，列值从边界数组中读取并限幅。
 *         环岛各阶段补线完成后调用，确保中线计算使用正确的终点位置。
 * @author YuYu
 */
static inline void island_update_verge(verge_t *last, verge_t *edge, uint8_t row)
{
    last->row = row;
    last->column = (uint8_t)limit_value(edge[row].column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
    last->flag = 1;
}

/**
 * @brief  清除环岛单侧边界，填充为边界列常量（内部调用）
 * @param  edge         边界数组（boundary.left 或 boundary.right）
 * @param  boundary_col 边界常量（LEFT_BOUNDARY_COLUMN 或 RIGHT_BOUNDARY_COLUMN）
 * @return void
 * @note   将 ROI 范围内（WANT_START_ROW → WANT_END_ROW）整条边界重置为常值并标记有效。
 *         环岛中（type3）/ 出环岛（type4）阶段用于清除不存在的内侧边线，
 *         让中线计算退化为单边模式，防止被错误边线干扰。
 * @author YuYu
 */
static inline void island_clear_edge(verge_t *edge, uint8_t boundary_col)
{
    for (uint8_t row = WANT_START_ROW; row >= WANT_END_ROW; row--)
        edge[row] = (verge_t){row, boundary_col, 1};
}

void search_left_island(void)
{
    if (cooldown.island_active())
    {
        cooldown.tick_island();
        return;
    }
    float k, b;
    if (island.left.none_type()) // 判断左环岛
    {
        // 起点、丢线、结束、拐点
        bool first_point_flag = (boundary.left_first_point.flag == 1 && boundary.right_first_point.flag == 1 
                                && boundary.left_first_point.row > ISLAND_FIRST_ROW && boundary.right_first_point.row > ISLAND_FIRST_ROW);
        bool lose_line_flag = (boundary.left_lose_line.flag == 1 && boundary.right_lose_line.flag == 0 
                                && boundary.left_lose_line.row > ISLAND_LOSE_LINE && boundary.right_lose_line.row < ISLAND_LOSE_LINE);
        bool last_point_flag = (boundary.left_last_point.row > ISLAND_LAST_ROW && boundary.right_last_point.row < ISLAND_LAST_ROW
                                && boundary.left[boundary.left_last_point.row].column < (START_MIDDLE_COLUMN - 5) && boundary.right[boundary.right_last_point.row].column > (START_MIDDLE_COLUMN - 5));
        uint8_t scan_start_col = boundary.left_inflection.column;
        uint8_t scan_end_col = (uint8_t)limit_value((scan_start_col - 6), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        bool inflection_flag = (boundary.left_inflection.row > ISLAND_INFLECTION_ROW && boundary.right_inflection.row < ISLAND_INFLECTION_ROW
                                && (check_left_white((boundary.left_inflection.row - 2), scan_start_col, scan_end_col, ISLAND_THRESHOLD) >= ISLAND_THRESHOLD)
                                && (check_left_white((boundary.left_inflection.row - 3), scan_start_col, scan_end_col, (ISLAND_THRESHOLD + 1)) >= (ISLAND_THRESHOLD + 1))
                                && (check_left_white((boundary.left_inflection.row - 5), scan_start_col, scan_end_col, (ISLAND_THRESHOLD + 2)) >= (ISLAND_THRESHOLD + 2)));
        // printf("first_point_flag = %d, lose_line_flag = %d, last_point_flag = %d, inflection_flag = %d\n", first_point_flag, lose_line_flag, last_point_flag, inflection_flag);
        if (first_point_flag && last_point_flag && lose_line_flag && inflection_flag)
        {
            bool misjudge_flag = abs(boundary.right_last_point.column - boundary.right_inflection.column) < 8;
            uint8_t judge_island_column = (boundary.left[boundary.left_last_point.row].column - 6) < LEFT_BOUNDARY_COLUMN ? LEFT_BOUNDARY_COLUMN: (boundary.left[boundary.left_last_point.row].column - 6);
            uint8_t white_count = search_black_white_transition(image_buffer, boundary.left_last_point.row, WANT_END_ROW, judge_island_column, 1);
            uint8_t black_count = search_black_white_transition(image_buffer, boundary.left_last_point.row, WANT_END_ROW, judge_island_column, 2);
            // printf("misjudge_flag = %d, white_count = %d, black_count = %d\n", misjudge_flag, white_count, black_count);
            if (misjudge_flag && white_count >= ISLAND_WHITE_COUNT && black_count >= ISLAND_BLACK_COUNT)
                island.left.start_type1();
        }
    }
    if (island.left.type1()) // 左环岛第一个缺口补线
    {
        if(island.left.type1_flag)
        {
            k = -(boundary.right[boundary.right_first_point.row - 2].column - boundary.right[boundary.right_last_point.row + 2].column) * 1.0f/((boundary.right_first_point.row - 2) - (boundary.right_last_point.row + 2));
            b = (LEFT_BOUNDARY_COLUMN + 12) - k * ISLAND_WANT_START_ROW;
            boundary.linear_function_draw_line(WANT_START_ROW, ISLAND_WANT_END_ROW, k, b, 1);
            // 退出环岛一阶段
            if (boundary.left_first_point.row > (ISLAND_WANT_START_ROW - 5)
                && boundary.left_inflection.row > (ISLAND_INFLECTION_ROW + 8) && boundary.left_inflection.row <= (ISLAND_INFLECTION_ROW + 25)
                && boundary.left_inflection.column < (LEFT_BOUNDARY_COLUMN + 28) && abs(boundary.left_inflection.row - boundary.left_first_point.row) <= 24)
            {
                // printf("[L12→L21] rfp_r = %d rfp_c = %d inf_r = %d inf_c = %d abs = %d\n", boundary.left_first_point.row, boundary.left_first_point.column, boundary.left_inflection.row, boundary.left_inflection.column, abs(boundary.left_inflection.row - boundary.left_first_point.row));
                island.left.start_type2();
                island.left.type1_flag = false;
            }
        }
        else
        {
            k = (boundary.left_inflection.column - boundary.left[(boundary.left_first_point.row - 2)].column) * 1.0f/(boundary.left_inflection.row - (boundary.left_first_point.row - 2));
            b = boundary.left_inflection.column - k * boundary.left_inflection.row;
            boundary.linear_function_draw_line((boundary.left_inflection.row + 2), ISLAND_WANT_END_ROW, k, b, 1);
            if (boundary.left_inflection.row > (ISLAND_INFLECTION_ROW + 25) && boundary.left[(boundary.left_first_point.row - 2)].column < (LEFT_BOUNDARY_COLUMN + 33))
            {
                // printf("[L11→L12] inf_r = %d inf_c = %d rfp_l = %d\n", boundary.left_inflection.row, boundary.left_inflection.column, boundary.left[boundary.left_first_point.row - 2].column);
                island.left.type1_flag = true;
            }
        }
        // 更新边界终点
        island_update_verge(&boundary.left_last_point, boundary.left, ISLAND_WANT_END_ROW);
    }
    if (island.left.type2()) // 进入环岛
    {
        static uint8_t lefth2_shangjiandian_row = 0;
        static uint8_t lefth2_shangjiandian_column = 0;
        static bool lefth2_shangjiandian_flag = false;
        if (!island.in_island_flag) // 跟踪模式：搜索尖点，更新补线趋势
        {
            if (!lefth2_shangjiandian_flag) // 首次或丢失尖点，用右边界附近作为搜索范围
            {
                int16_t max_row = (int16_t)limit_value((int16_t)find_min((int16_t)(boundary.right_last_point.row + (3 * island.range_row)), (int16_t)(ISLAND_WANT_END_ROW + 25)), WANT_START_ROW, WANT_END_ROW);
                int16_t min_row = (int16_t)limit_value((int16_t)find_min(boundary.right_last_point.row, ISLAND_WANT_END_ROW), WANT_START_ROW, WANT_END_ROW);
                int16_t min_column = limit_value((int16_t)find_min((int16_t)(boundary.right[boundary.right_last_point.row].column - 4 * island.range_column), (int16_t)(LEFT_BOUNDARY_COLUMN + 8)), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
                int16_t max_column = limit_value((int16_t)find_min((int16_t)(START_MIDDLE_COLUMN + 5), boundary.right[boundary.right_last_point.row].column - 5), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
                lefth2_shangjiandian_flag = island_search_left_point(max_row, min_row, max_column, min_column, &lefth2_shangjiandian_row, &lefth2_shangjiandian_column);
            }
            else // 在上一帧尖点位置附近搜索
            {
                int16_t max_row = limit_value((lefth2_shangjiandian_row + island.range_row), WANT_START_ROW, lefth2_shangjiandian_row);
                int16_t min_row = limit_value((lefth2_shangjiandian_row - island.range_row), lefth2_shangjiandian_row, WANT_END_ROW);
                int16_t max_column = limit_value((lefth2_shangjiandian_column + island.range_column), RIGHT_BOUNDARY_COLUMN, lefth2_shangjiandian_column);
                int16_t min_column = limit_value((lefth2_shangjiandian_column - island.range_column), lefth2_shangjiandian_column, LEFT_BOUNDARY_COLUMN);
                lefth2_shangjiandian_flag = island_search_left_point(max_row, min_row, max_column, min_column, &lefth2_shangjiandian_row, &lefth2_shangjiandian_column);
            }
            // printf("lh2 sjd: flag=%d row=%d col=%d in_island=%d\n", lefth2_shangjiandian_flag, lefth2_shangjiandian_row, lefth2_shangjiandian_column, island.in_island_flag);
            if (!island.left.type2_flag) // 首次，用右终点作为初始补线参考点
            {
                uint8_t ref_row = boundary.right_last_point.row;
                uint8_t ref_col = boundary.right_last_point.column - 8;
                if (ref_row >= ISLAND_WANT_END_ROW)
                {
                    ref_col = START_MIDDLE_COLUMN;
                    ref_row = ISLAND_WANT_END_ROW;
                }
                k = (RIGHT_BOUNDARY_COLUMN - ref_col) * 1.0f / (WANT_START_ROW - ref_row);
                b = RIGHT_BOUNDARY_COLUMN - k * WANT_START_ROW;
                island.left.type2_k = k;
                island.left.type2_b = b;
                island.left.type2_flag = true;
                boundary.linear_function_draw_line(WANT_START_ROW, ISLAND_WANT_END_ROW, k, b, 2);
            }
            else if (lefth2_shangjiandian_flag) // 找到尖点，用尖点重新算线并更新趋势
            {
                k = (RIGHT_BOUNDARY_COLUMN - lefth2_shangjiandian_column) * 0.9f/(WANT_START_ROW - lefth2_shangjiandian_row);
                b = RIGHT_BOUNDARY_COLUMN - k * WANT_START_ROW;
                island.left.type2_k = k;
                island.left.type2_b = b;
                boundary.linear_function_draw_line(WANT_START_ROW, ISLAND_WANT_END_ROW, k, b, 2);
            }
            else // 未找到尖点，沿用之前保存的趋势线
            {
                boundary.linear_function_draw_line(WANT_START_ROW, ISLAND_WANT_END_ROW, island.left.type2_k, island.left.type2_b, 2);
            }
            // 尖点越过中线且行号>50，后续不再寻找尖点，直接补线
            if (lefth2_shangjiandian_flag && lefth2_shangjiandian_column > (RIGHT_BOUNDARY_COLUMN - 38) && lefth2_shangjiandian_row > 48)
            {
                printf("[L21→L22] sjd_f = %d sjd_r = %d sjd_c = %d\n", lefth2_shangjiandian_flag, lefth2_shangjiandian_row, lefth2_shangjiandian_column);
                island.in_island_flag = true;
            }
        }
        else // 冻结模式：不再寻找尖点，直接用保存的趋势线
        {
            boundary.linear_function_draw_line(WANT_START_ROW, ISLAND_WANT_END_ROW, island.left.type2_k, island.left.type2_b, 2);
        }
        island_update_verge(&boundary.right_last_point, boundary.right, ISLAND_WANT_END_ROW);
        static bool clear_lock = false;
        if(!clear_lock && island.left.type2_flag && abs(boundary.left_first_point.row - boundary.left_last_point.row) < 12)
        {
            printf("[L21→L22] rfp - rlp = %d\n", boundary.left_first_point.row - boundary.left_last_point.row);
            clear_lock = true;
        }
        else if(clear_lock)
            island_clear_edge(boundary.left, LEFT_BOUNDARY_COLUMN);
        if ((lefth2_shangjiandian_row > ISLAND_WANT_START_ROW && lefth2_shangjiandian_column > (START_MIDDLE_COLUMN + 30) // (75, 110)
            && fabsf(gyro_element.island) > 30.0f)
            || (boundary.right_first_point.row != WANT_START_ROW && boundary.right_first_point.row > ISLAND_WANT_START_ROW
            && fabsf(gyro_element.island) > 45.0f))
        {
            printf("[L22→L3] sjd_f = %d sjd_r = %d sjd_c = %d gyro_element.island = %.3f\n", lefth2_shangjiandian_flag, lefth2_shangjiandian_row, lefth2_shangjiandian_column, gyro_element.island);
            clear_lock = false;
            lefth2_shangjiandian_row = 0;
            lefth2_shangjiandian_column = 0;
            lefth2_shangjiandian_flag = false;
            island.left.type2_flag = false;
            island.left.type2_k = 0.0;
            island.left.type2_b = 0.0;
            island.in_island_flag = false;
            island.left.start_type3();
        }
    }
    if (island.left.type3()) // 环岛中
    {
        island_clear_edge(boundary.left, LEFT_BOUNDARY_COLUMN);
        if ((boundary.right_inflection.row > (WANT_END_ROW + 15) && boundary.right_inflection.column > (START_MIDDLE_COLUMN - 15)
            && image_buffer[boundary.right_inflection.row - 2][boundary.right_inflection.column] == WHITE
            && image_buffer[boundary.right_inflection.row - 3][boundary.right_inflection.column] == WHITE
            && fabsf(gyro_element.island) > 180.0f))
        {
            // printf("[L3→L41] inf_r = %d inf_c = %d gyro_element.island = %.3f\n", boundary.right_inflection.row, boundary.right_inflection.column, gyro_element.island);
            island.left.start_type4();
        }
    }
    if (island.left.type4()) // 出环岛
    {
        static int16_t max_row = 0;
        static int16_t min_row = 0;
        if (!island.out_island_flag)
        {
            k = (boundary.right_inflection.column - RIGHT_BOUNDARY_COLUMN) * 1.6f/(boundary.right_inflection.row - WANT_START_ROW);
            b = boundary.right_inflection.column - k * boundary.right_inflection.row;
            island.left.type4_k = k;
            island.left.type4_b = b; 
            max_row = (boundary.right_inflection.row + island.range_row) > WANT_START_ROW ? WANT_START_ROW : (boundary.right_inflection.row + island.range_row);
            min_row = ISLAND_WANT_END_ROW;
            boundary.linear_function_draw_line(max_row, min_row, k, b, 2);
            if (abs(boundary.right_first_point.row - boundary.right_inflection.row) < 20)
            {
                // printf("[L41→L42] rfp_r = %d rfp_c = %d inf_r = %d inf_c = %d abs = %d\n", boundary.right_first_point.row, boundary.right_first_point.column, boundary.right_inflection.row, boundary.right_inflection.column, abs(boundary.right_first_point.row - boundary.right_inflection.row));
                island.out_island_flag = true;
            }
        }
        else
            boundary.linear_function_draw_line(WANT_START_ROW, ISLAND_WANT_END_ROW, island.left.type4_k, island.left.type4_b, 2);
        if (island.out_island_flag) // 寻找尖点
        {
            static uint8_t lefth4_shangjiandian_row = 0;
            static uint8_t lefth4_shangjiandian_column = 0;
            static bool lefth4_shangjiandian_flag = false;
            if (!lefth4_shangjiandian_flag)
            {
                int16_t max_row = limit_value((WANT_START_ROW - 30), WANT_START_ROW, (ISLAND_WANT_END_ROW - 5));
                int16_t min_row = (ISLAND_WANT_END_ROW - 5);
                int16_t min_column = limit_value((boundary.right[boundary.right_last_point.row + 1].column - 3 * island.range_column), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
                int16_t max_column = limit_value((boundary.right[boundary.right_last_point.row + 1].column - 5), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
                lefth4_shangjiandian_flag = island_search_left_point(max_row, min_row, max_column, min_column, &lefth4_shangjiandian_row, &lefth4_shangjiandian_column);
            }
            else
            {
                int16_t max_row = limit_value((lefth4_shangjiandian_row + island.range_row), WANT_START_ROW, lefth4_shangjiandian_row);
                int16_t min_row = limit_value((lefth4_shangjiandian_row - island.range_row), lefth4_shangjiandian_row, WANT_END_ROW);
                int16_t max_column = limit_value((lefth4_shangjiandian_column + island.range_column), RIGHT_BOUNDARY_COLUMN, lefth4_shangjiandian_column);
                int16_t min_column = limit_value((lefth4_shangjiandian_column - island.range_column), lefth4_shangjiandian_column, LEFT_BOUNDARY_COLUMN);
                lefth4_shangjiandian_flag = island_search_left_point(max_row, min_row, max_column, min_column, &lefth4_shangjiandian_row, &lefth4_shangjiandian_column);
            }
            if (island.out_island_flag && boundary.right_first_point.row > ISLAND_WANT_START_ROW
                && lefth4_shangjiandian_row > ISLAND_WANT_END_ROW && lefth4_shangjiandian_column > (LEFT_BOUNDARY_COLUMN + 8) // (45, 40)
                && lefth4_shangjiandian_column < (START_MIDDLE_COLUMN - 10))
            {
                // printf("[L42→L5] rfp_r = %d sjd_r = %d sjd_c = %d gyro_element.island = %.3f\n", boundary.right_first_point.row, lefth4_shangjiandian_row, lefth4_shangjiandian_column, gyro_element.island);
                island.out_island_flag = false;
                max_row = 0;
                min_row = 0;
                lefth4_shangjiandian_row = 0;
                lefth4_shangjiandian_column = 0;
                lefth4_shangjiandian_flag = false;
                island.left.type4_k = 0.0;
                island.left.type4_b = 0.0;
                island.left.start_type5();
            }
        }
        island_update_verge(&boundary.right_last_point, boundary.right, ISLAND_WANT_END_ROW);
        island_clear_edge(boundary.left, LEFT_BOUNDARY_COLUMN);
        if ((island.out_island_flag && boundary.right_inflection.row < (WANT_END_ROW + 25)
            && boundary.right_inflection.column > (LEFT_BOUNDARY_COLUMN + 8) && boundary.right_inflection.column < (START_MIDDLE_COLUMN - 8)
            && abs(boundary.left_inflection.column - boundary.right_inflection.column) > 10)
            || fabs(gyro_element.island) > 330.0f)
        {
            // printf("[L42→L5] inf_r = %d inf_c = %d abs = %d gyro_element.island = %.3f\n", boundary.right_inflection.row, boundary.right_inflection.column, abs(boundary.left_inflection.column - boundary.right_inflection.column), gyro_element.island);
            island.out_island_flag = false;
            max_row = 0;
            min_row = 0;
            island.left.type4_k = 0.0;
            island.left.type4_b = 0.0;
            island.left.start_type5();
        }
    }
    if (island.left.type5()) // 防止再次进入环岛
    {
        static uint8_t lefth5_shangjiandian_row = 0;
        static uint8_t lefth5_shangjiandian_column = 0;
        static bool lefth5_shangjiandian_flag = false;
        if (!lefth5_shangjiandian_flag)
        {
            int16_t max_row = limit_value(((boundary.right_last_point.row + 1) + (3 * island.range_row)), WANT_START_ROW, boundary.right_last_point.row + 1);
            int16_t min_row = boundary.right_last_point.row + 1;
            int16_t min_column = limit_value((boundary.right[boundary.right_last_point.row + 1].column - 3 * island.range_column), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
            int16_t max_column = limit_value((boundary.right[boundary.right_last_point.row + 1].column - 5), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
            lefth5_shangjiandian_flag = island_search_left_point(max_row, min_row, max_column, min_column, &lefth5_shangjiandian_row, &lefth5_shangjiandian_column);
        }
        else
        {
            int16_t max_row = limit_value((lefth5_shangjiandian_row + island.range_row), WANT_START_ROW, lefth5_shangjiandian_row);
            int16_t min_row = limit_value((lefth5_shangjiandian_row - island.range_row), lefth5_shangjiandian_row, WANT_END_ROW);
            int16_t max_column = limit_value((lefth5_shangjiandian_column + island.range_column), RIGHT_BOUNDARY_COLUMN, lefth5_shangjiandian_column);
            int16_t min_column = limit_value((lefth5_shangjiandian_column - island.range_column), lefth5_shangjiandian_column, LEFT_BOUNDARY_COLUMN);
            lefth5_shangjiandian_flag = island_search_left_point(max_row, min_row, max_column, min_column, &lefth5_shangjiandian_row, &lefth5_shangjiandian_column);
        }
        if (lefth5_shangjiandian_flag)
        {
            k = (LEFT_BOUNDARY_COLUMN - lefth5_shangjiandian_column) * 1.0f/(WANT_START_ROW - (lefth5_shangjiandian_row));
            b = LEFT_BOUNDARY_COLUMN - k * WANT_START_ROW;
            boundary.linear_function_draw_line(WANT_START_ROW, (lefth5_shangjiandian_row - 1), k, b, 1);
            // 更新边界终点
            island_update_verge(&boundary.left_last_point, boundary.left, lefth5_shangjiandian_row - 1);
        }
        if (boundary.left_first_point.flag == 1 && boundary.right_first_point.flag == 1
            && boundary.left_first_point.row > ISLAND_BREAK_START_ROW && boundary.right_first_point.row > ISLAND_BREAK_START_ROW
            && boundary.left_lose_line.row < ISLAND_BREAK_END_ROW && boundary.right_lose_line.row < ISLAND_BREAK_END_ROW)
        {
            printf("[L5→L0] lfp_r = %d rfp_r = %d lll_r = %d rll_r = %d\n", boundary.left_first_point.row, boundary.right_first_point.row, boundary.left_lose_line.row, boundary.right_lose_line.row);
            gyro_element.island = 0;
            lefth5_shangjiandian_row = 0;
            lefth5_shangjiandian_column = 0;
            lefth5_shangjiandian_flag = false;
            island.left.reset_state();
            cooldown.set_island(50); // 完成左环岛后设置冷却时间
        }
    }
}

void search_right_island(void)
{
    if (cooldown.island_active())
    {
        cooldown.tick_island();
        return;
    }
    float k, b;
    if (island.right.none_type()) // 判断右环岛
    {
        // 起点、丢线、结束、拐点
        bool first_point_flag = (boundary.left_first_point.flag == 1 && boundary.right_first_point.flag == 1
                                && boundary.left_first_point.row > ISLAND_FIRST_ROW && boundary.right_first_point.row > ISLAND_FIRST_ROW);
        bool lose_line_flag = (boundary.left_lose_line.flag == 0 && boundary.right_lose_line.flag == 1
                                && boundary.left_lose_line.row < ISLAND_LOSE_LINE && boundary.right_lose_line.row > ISLAND_LOSE_LINE);
        bool last_point_flag = (boundary.left_last_point.row < ISLAND_LAST_ROW && boundary.right_last_point.row > ISLAND_LAST_ROW
                                && boundary.left[boundary.left_last_point.row].column < (START_MIDDLE_COLUMN + 5) && boundary.right[boundary.right_last_point.row].column > (START_MIDDLE_COLUMN + 5));
        uint8_t scan_start_col = boundary.right_inflection.column;
        uint8_t scan_end_col = (uint8_t)limit_value((scan_start_col + 6), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        bool inflection_flag = (boundary.left_inflection.row < ISLAND_INFLECTION_ROW && boundary.right_inflection.row > ISLAND_INFLECTION_ROW
                                && (check_right_white((boundary.right_inflection.row - 2), scan_start_col, scan_end_col, ISLAND_THRESHOLD) >= ISLAND_THRESHOLD)
                                && (check_right_white((boundary.right_inflection.row - 3), scan_start_col, scan_end_col, (ISLAND_THRESHOLD + 1)) >= (ISLAND_THRESHOLD + 1))
                                && (check_right_white((boundary.right_inflection.row - 5), scan_start_col, scan_end_col, (ISLAND_THRESHOLD + 2)) >= (ISLAND_THRESHOLD + 2)));
        // printf("first_point_flag = %d, lose_line_flag = %d, last_point_flag = %d, inflection_flag = %d\n", first_point_flag, lose_line_flag, last_point_flag, inflection_flag);
        if (first_point_flag && last_point_flag && lose_line_flag && inflection_flag)
        {
            bool misjudge_flag = abs(boundary.left_inflection.column - boundary.left_last_point.column) < 8;
            uint8_t judge_island_column = (boundary.right[boundary.right_last_point.row].column + 6) > RIGHT_BOUNDARY_COLUMN ? RIGHT_BOUNDARY_COLUMN : (boundary.right[boundary.right_last_point.row].column + 6);
            uint8_t white_count = search_black_white_transition(image_buffer, boundary.right_last_point.row, WANT_END_ROW, judge_island_column, 1);
            uint8_t black_count = search_black_white_transition(image_buffer, boundary.right_last_point.row, WANT_END_ROW, judge_island_column, 2);
            // printf("misjudge_flag = %d, white_count = %d, black_count = %d\n", misjudge_flag, white_count, black_count);
            if (misjudge_flag && white_count >= ISLAND_WHITE_COUNT && black_count >= ISLAND_BLACK_COUNT)
                island.right.start_type1();
        }
    }
    if (island.right.type1()) // 右环岛第一个缺口补线
    {
        if (island.right.type1_flag)
        {
            k = -(boundary.left[boundary.left_first_point.row - 2].column - boundary.left[boundary.left_last_point.row + 2].column) * 1.0f/((boundary.left_first_point.row - 2) - (boundary.left_last_point.row + 2));
            b = (RIGHT_BOUNDARY_COLUMN - 12) - k * ISLAND_WANT_START_ROW;
            boundary.linear_function_draw_line(WANT_START_ROW, ISLAND_WANT_END_ROW, k, b, 2);
            // 退出环岛一阶段
            if (boundary.right_first_point.row > (ISLAND_WANT_START_ROW - 5)
                && boundary.right_inflection.row > (ISLAND_INFLECTION_ROW + 8) && boundary.right_inflection.row <= (ISLAND_INFLECTION_ROW + 25)
                && boundary.right_inflection.column > (RIGHT_BOUNDARY_COLUMN - 28) && abs(boundary.right_inflection.row - boundary.right_first_point.row) <= 24)
            {
                // printf("[R12→R21] rfp_r = %d rfp_c = %d inf_r = %d inf_c = %d abs = %d\n", boundary.right_first_point.row, boundary.right_first_point.column, boundary.right_inflection.row, boundary.right_inflection.column, abs(boundary.right_inflection.row - boundary.right_first_point.row));
                island.right.start_type2();
                island.right.type1_flag = false;
            }
        }
        else
        {
            k = (boundary.right_inflection.column - boundary.right[(boundary.right_first_point.row - 2)].column) * 1.0f/(boundary.right_inflection.row - (boundary.right_first_point.row - 2));
            b = boundary.right_inflection.column - k * boundary.right_inflection.row;
            boundary.linear_function_draw_line((boundary.right_inflection.row + 2), ISLAND_WANT_END_ROW, k, b, 2);
            if (boundary.right_inflection.row > (ISLAND_INFLECTION_ROW + 25) && boundary.right[boundary.right_first_point.row - 2].column > (RIGHT_BOUNDARY_COLUMN - 33))
            {
                // printf("[R11→R12] inf_r = %d inf_c = %d rfp_l = %d\n", boundary.right_inflection.row, boundary.right_inflection.column, boundary.right[boundary.right_first_point.row - 2].column);
                island.right.type1_flag = true;
            }
        }
        // 更新边界终点
        island_update_verge(&boundary.right_last_point, boundary.right, ISLAND_WANT_END_ROW);
    }
    if (island.right.type2()) // 进入环岛
    {
        static uint8_t righth2_shangjiandian_row = 0;
        static uint8_t righth2_shangjiandian_column = 0;
        static bool righth2_shangjiandian_flag = false;
        if (!island.in_island_flag) // 跟踪模式：搜索尖点，更新补线趋势
        {
            if (!righth2_shangjiandian_flag) // 首次或丢失尖点，用左边界附近作为搜索范围
            {
                int16_t max_row = (int16_t)limit_value((int16_t)find_min((int16_t)(boundary.left_last_point.row + (3 * island.range_row)), (int16_t)(ISLAND_WANT_END_ROW + 25)), WANT_START_ROW, WANT_END_ROW);
                int16_t min_row = (int16_t)limit_value((int16_t)find_min(boundary.left_last_point.row, ISLAND_WANT_END_ROW), WANT_START_ROW, WANT_END_ROW);
                int16_t max_column = limit_value((int16_t)find_max((int16_t)(boundary.left[boundary.left_last_point.row].column + 4 * island.range_column), (int16_t)(RIGHT_BOUNDARY_COLUMN - 8)), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
                int16_t min_column = limit_value((int16_t)find_max((int16_t)(START_MIDDLE_COLUMN - 5), boundary.left[boundary.left_last_point.row].column + 5), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
                righth2_shangjiandian_flag = island_search_right_point(max_row, min_row, max_column, min_column, &righth2_shangjiandian_row, &righth2_shangjiandian_column);
            }
            else // 在上一帧尖点位置附近搜索
            {
                int16_t max_row = limit_value((righth2_shangjiandian_row + island.range_row), WANT_START_ROW, righth2_shangjiandian_row);
                int16_t min_row = limit_value((righth2_shangjiandian_row - island.range_row), righth2_shangjiandian_row, WANT_END_ROW);
                int16_t max_column = limit_value((righth2_shangjiandian_column + island.range_column), RIGHT_BOUNDARY_COLUMN, righth2_shangjiandian_column);
                int16_t min_column = limit_value((righth2_shangjiandian_column - island.range_column), righth2_shangjiandian_column, LEFT_BOUNDARY_COLUMN);
                righth2_shangjiandian_flag = island_search_right_point(max_row, min_row, max_column, min_column, &righth2_shangjiandian_row, &righth2_shangjiandian_column);
            }
            // printf("rh2 sjd: flag=%d row=%d col=%d in_island=%d\n", righth2_shangjiandian_flag, righth2_shangjiandian_row, righth2_shangjiandian_column, island.in_island_flag);
            if (!island.right.type2_flag) // 首次，用左终点作为初始补线参考点
            {
                uint8_t ref_row = boundary.left_last_point.row;
                uint8_t ref_col = boundary.left_last_point.column + 8;
                if (ref_row >= ISLAND_WANT_END_ROW)
                {
                    ref_col = START_MIDDLE_COLUMN;
                    ref_row = ISLAND_WANT_END_ROW;
                }
                k = (LEFT_BOUNDARY_COLUMN - ref_col) * 1.0f / (WANT_START_ROW - ref_row);
                b = LEFT_BOUNDARY_COLUMN - k * WANT_START_ROW;
                island.right.type2_k = k;
                island.right.type2_b = b;
                island.right.type2_flag = true;
                boundary.linear_function_draw_line(WANT_START_ROW, ISLAND_WANT_END_ROW, k, b, 1);
            }
            else if (righth2_shangjiandian_flag) // 找到尖点，用尖点重新算线并更新趋势
            {
                k = (LEFT_BOUNDARY_COLUMN - righth2_shangjiandian_column) * 0.9f/(WANT_START_ROW - righth2_shangjiandian_row);
                b = LEFT_BOUNDARY_COLUMN - k * WANT_START_ROW;
                island.right.type2_k = k;
                island.right.type2_b = b;
                boundary.linear_function_draw_line(WANT_START_ROW, ISLAND_WANT_END_ROW, k, b, 1);
            }
            else // 未找到尖点，沿用之前保存的趋势线
            {
                boundary.linear_function_draw_line(WANT_START_ROW, ISLAND_WANT_END_ROW, island.right.type2_k, island.right.type2_b, 1);
            }
            // 尖点越过中线且行号>48，后续不再寻找尖点，直接补线
            if (righth2_shangjiandian_flag && righth2_shangjiandian_column < (LEFT_BOUNDARY_COLUMN + 38) && righth2_shangjiandian_row > 48)
            {
                // printf("[R21→R22] sjd_f = %d sjd_r = %d sjd_c = %d\n", righth2_shangjiandian_flag, righth2_shangjiandian_row, righth2_shangjiandian_column);
                island.in_island_flag = true;
            }
        }
        else // 冻结模式：不再寻找尖点，直接用保存的趋势线
        {
            boundary.linear_function_draw_line(WANT_START_ROW, ISLAND_WANT_END_ROW, island.right.type2_k, island.right.type2_b, 1);
        }
        // 更新边界终点
        island_update_verge(&boundary.left_last_point, boundary.left, ISLAND_WANT_END_ROW);
        static bool clear_lock = false;
        if(!clear_lock && island.right.type2_flag && abs(boundary.right_first_point.row - boundary.right_last_point.row) < 12)
        {
            // printf("[R21→R22] rfp - rlp = %d\n", boundary.right_first_point.row - boundary.right_last_point.row);
            clear_lock = true;
        }
        else if(clear_lock)
            island_clear_edge(boundary.right, RIGHT_BOUNDARY_COLUMN);
        if ((righth2_shangjiandian_row > ISLAND_WANT_START_ROW && righth2_shangjiandian_column < (START_MIDDLE_COLUMN - 30) // (75, 50)
            && fabsf(gyro_element.island) > 30.0f)
            || (boundary.left_first_point.row != WANT_START_ROW && boundary.left_first_point.row > ISLAND_WANT_START_ROW
            && fabsf(gyro_element.island) > 45.0f))
        {
            // printf("[R22→R3] sjd_f = %d sjd_r = %d sjd_c = %d gyro_element.island = %.3f\n", righth2_shangjiandian_flag, righth2_shangjiandian_row, righth2_shangjiandian_column, gyro_element.island);
            clear_lock = false;
            righth2_shangjiandian_row = 0;
            righth2_shangjiandian_column = 0;
            righth2_shangjiandian_flag = false;
            island.right.type2_flag = false;
            island.right.type2_k = 0.0;
            island.right.type2_b = 0.0;
            island.in_island_flag = false;
            island.right.start_type3();
        }
    }
    if (island.right.type3()) // 环岛中
    {
        island_clear_edge(boundary.right, RIGHT_BOUNDARY_COLUMN);
        if ((boundary.left_inflection.row > (WANT_END_ROW + 15) && boundary.left_inflection.column < (START_MIDDLE_COLUMN + 15)
            && image_buffer[boundary.left_inflection.row - 2][boundary.left_inflection.column] == WHITE
            && image_buffer[boundary.left_inflection.row - 3][boundary.left_inflection.column] == WHITE
            && fabsf(gyro_element.island) > 180.0f))
        {
            // printf("[R3→R41] inf_r = %d inf_c = %d gyro_element.island = %.3f\n", boundary.left_inflection.row, boundary.left_inflection.column, gyro_element.island);
            island.right.start_type4();
        }
    }
    if (island.right.type4()) // 出环岛
    {
        static int16_t max_row = 0;
        static int16_t min_row = 0;
        if (!island.out_island_flag)
        {
            k = (boundary.left_inflection.column - LEFT_BOUNDARY_COLUMN) * 1.6f/(boundary.left_inflection.row - WANT_START_ROW);
            b = boundary.left_inflection.column - k * boundary.left_inflection.row;
            island.right.type4_k = k;
            island.right.type4_b = b;
            max_row = (boundary.left_inflection.row + island.range_row) > WANT_START_ROW ? WANT_START_ROW : (boundary.left_inflection.row + island.range_row);
            min_row = ISLAND_WANT_END_ROW;
            boundary.linear_function_draw_line(max_row, min_row, k, b, 1);
            if (abs(boundary.left_first_point.row - boundary.left_inflection.row) < 20)
            {
                // printf("[R41→R42] lfp_r = %d lfp_c = %d inf_r = %d inf_c = %d abs = %d gyro_element.island = %.3f\n", boundary.left_first_point.row, boundary.left_first_point.column, boundary.left_inflection.row, boundary.left_inflection.column, abs(boundary.left_first_point.row - boundary.left_inflection.row), gyro_element.island);
                island.out_island_flag = true;
            }
        }
        else
            boundary.linear_function_draw_line(WANT_START_ROW, ISLAND_WANT_END_ROW, island.right.type4_k, island.right.type4_b, 1);
        if (island.out_island_flag) // 寻找尖点
        {
            static uint8_t righth4_shangjiandian_row = 0;
            static uint8_t righth4_shangjiandian_column = 0;
            static bool righth4_shangjiandian_flag = false;
            if (!righth4_shangjiandian_flag)
            {
                int16_t max_row = limit_value((WANT_START_ROW - 30), WANT_START_ROW, (ISLAND_WANT_END_ROW - 5));
                int16_t min_row = (ISLAND_WANT_END_ROW - 5);
                int16_t max_column = limit_value((boundary.left[boundary.left_last_point.row + 1].column + 3 * island.range_column), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
                int16_t min_column = limit_value((boundary.left[boundary.left_last_point.row + 1].column + 5), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
                righth4_shangjiandian_flag = island_search_right_point(max_row, min_row, max_column, min_column, &righth4_shangjiandian_row, &righth4_shangjiandian_column);
            }
            else
            {
                int16_t max_row = limit_value((righth4_shangjiandian_row + island.range_row), WANT_START_ROW, righth4_shangjiandian_row);
                int16_t min_row = limit_value((righth4_shangjiandian_row - island.range_row), righth4_shangjiandian_row, WANT_END_ROW);
                int16_t max_column = limit_value((righth4_shangjiandian_column + island.range_column), RIGHT_BOUNDARY_COLUMN, righth4_shangjiandian_column);
                int16_t min_column = limit_value((righth4_shangjiandian_column - island.range_column), righth4_shangjiandian_column, LEFT_BOUNDARY_COLUMN);
                righth4_shangjiandian_flag = island_search_right_point(max_row, min_row, max_column, min_column, &righth4_shangjiandian_row, &righth4_shangjiandian_column);
            }
            if (island.out_island_flag && boundary.left_first_point.row > ISLAND_WANT_START_ROW
                && righth4_shangjiandian_row > ISLAND_WANT_END_ROW && righth4_shangjiandian_column < (RIGHT_BOUNDARY_COLUMN - 8) // (45, 120)
                && righth4_shangjiandian_column > (START_MIDDLE_COLUMN + 10))
            {
                // printf("[R42→R5] lfp_r = %d sjd_r = %d sjd_c = %d\n", boundary.left_first_point.row, righth4_shangjiandian_row, righth4_shangjiandian_column);
                island.out_island_flag = false;
                max_row = 0;
                min_row = 0;
                righth4_shangjiandian_row = 0;
                righth4_shangjiandian_column = 0;
                righth4_shangjiandian_flag = false;
                island.right.type4_k = 0.0;
                island.right.type4_b = 0.0;
                island.right.start_type5();
            }
        }
        // 更新边界终点
        island_update_verge(&boundary.left_last_point, boundary.left, ISLAND_WANT_END_ROW);
        island_clear_edge(boundary.right, RIGHT_BOUNDARY_COLUMN); // 清除右边界, 切换为单边扫线
        if ((island.out_island_flag && boundary.left_inflection.row < (WANT_END_ROW + 25)
            && boundary.left_inflection.column < (RIGHT_BOUNDARY_COLUMN - 8) && boundary.left_inflection.column > (START_MIDDLE_COLUMN + 8)
            && abs(boundary.left_inflection.column - boundary.right_inflection.column) > 10)
            || fabs(gyro_element.island) > 330.0f)
        {
            // printf("[R42→R5] inf_r = %d inf_c = %d abs = %d gyro_element.island = %.3f\n", boundary.left_inflection.row, boundary.left_inflection.column, abs(boundary.left_inflection.column - boundary.right_inflection.column), gyro_element.island);
            island.out_island_flag = false;
            max_row = 0;
            min_row = 0;
            island.right.type4_k = 0.0;
            island.right.type4_b = 0.0;
            island.right.start_type5();
        }
    }
    if (island.right.type5()) // 防止再次进入环岛
    {
        static uint8_t righth5_shangjiandian_row = 0;
        static uint8_t righth5_shangjiandian_column = 0;
        static bool righth5_shangjiandian_flag = false;
        if (!righth5_shangjiandian_flag)
        {
            int16_t max_row = limit_value(((boundary.left_last_point.row + 1) + (3 * island.range_row)), WANT_START_ROW, boundary.left_last_point.row + 1);
            int16_t min_row = boundary.left_last_point.row + 1;
            int16_t max_column = limit_value((boundary.left[boundary.left_last_point.row + 1].column + 3 * island.range_column), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
            int16_t min_column = limit_value((boundary.left[boundary.left_last_point.row + 1].column + 5), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
            righth5_shangjiandian_flag = island_search_right_point(max_row, min_row, max_column, min_column, &righth5_shangjiandian_row, &righth5_shangjiandian_column);
        }
        else
        {
            int16_t max_row = limit_value((righth5_shangjiandian_row + island.range_row), WANT_START_ROW, righth5_shangjiandian_row);
            int16_t min_row = limit_value((righth5_shangjiandian_row - island.range_row), righth5_shangjiandian_row, WANT_END_ROW);
            int16_t max_column = limit_value((righth5_shangjiandian_column + island.range_column), RIGHT_BOUNDARY_COLUMN, righth5_shangjiandian_column);
            int16_t min_column = limit_value((righth5_shangjiandian_column - island.range_column), righth5_shangjiandian_column, LEFT_BOUNDARY_COLUMN);
            righth5_shangjiandian_flag = island_search_right_point(max_row, min_row, max_column, min_column, &righth5_shangjiandian_row, &righth5_shangjiandian_column);
        }
        if (righth5_shangjiandian_flag)
        {
            k = (RIGHT_BOUNDARY_COLUMN - righth5_shangjiandian_column) * 1.0f/(WANT_START_ROW - (righth5_shangjiandian_row));
            b = RIGHT_BOUNDARY_COLUMN - k * WANT_START_ROW;
            boundary.linear_function_draw_line(WANT_START_ROW, (righth5_shangjiandian_row - 1), k, b, 2);
            // 更新边界终点
            island_update_verge(&boundary.right_last_point, boundary.right, righth5_shangjiandian_row - 1);
        }
        if (boundary.left_first_point.flag == 1 && boundary.right_first_point.flag == 1
            && boundary.left_first_point.row > ISLAND_BREAK_START_ROW && boundary.right_first_point.row > ISLAND_BREAK_START_ROW
            && boundary.left_lose_line.row < ISLAND_BREAK_END_ROW && boundary.right_lose_line.row < ISLAND_BREAK_END_ROW)
        {
            printf("[R5→R0] lfp_r = %d rfp_r = %d lll_r = %d rll_r = %d\n", boundary.left_first_point.row, boundary.right_first_point.row, boundary.left_lose_line.row, boundary.right_lose_line.row);
            gyro_element.island = 0;
            righth5_shangjiandian_row = 0;
            righth5_shangjiandian_column = 0;
            righth5_shangjiandian_flag = false;
            island.right.reset_state();
            cooldown.set_island(50); // 完成右环岛后设置冷却时间
        }
    }
}
//=================================================== 环岛 =================================================

//=================================================== 调试 =================================================
void freeze_element_state_for_detour(void)
{
    detour_snapshot.cooldown_state = cooldown;
    detour_snapshot.crossroad_state = crossroad;
    detour_snapshot.zebra_state = zebra_line;
    detour_snapshot.roadblock_state = roadblock;
    detour_snapshot.ramp_state = ramp;
    detour_snapshot.island_state = island;
    detour_snapshot.gyro_state = gyro_element;
    detour_snapshot.element_reminder_state = element_reminder_state;
    detour_snapshot.valid = true;

    clear_element_state_for_detour();
}

void restore_element_state_after_detour(void)
{
    if (!detour_snapshot.valid)
    {
        clear_element_state_for_detour();
        return;
    }

    cooldown = detour_snapshot.cooldown_state;
    crossroad = detour_snapshot.crossroad_state;
    zebra_line = detour_snapshot.zebra_state;
    roadblock = detour_snapshot.roadblock_state;
    ramp = detour_snapshot.ramp_state;
    island = detour_snapshot.island_state;
    gyro_element = detour_snapshot.gyro_state;
    element_reminder_state = detour_snapshot.element_reminder_state;
    detour_snapshot.valid = false;

    beep.set_level(element_state_active() ? 1 : 0);
}

void judge_element(void)
{
    /************************************************************
     *   元素判断顺序
     *   斑马线 -> 十字路口 -> 坡道 -> 避障 -> 环岛 -> 直道
     *   已有元素判断时不进行其余元素判断，降低元素判断之间的干扰，直道除外(十字补线之后可以当作直道)
     *
     *   绕行期间（detour_is_active()）：
     *   不进行任何元素判断，保留进入绕行前的元素状态（例如环岛3阶段）
     ************************************************************/
    if (integral_limit_flag == 1 || element_debug == 1)
    {
        if (detour_is_active())
        {
            element_reminder();
            return;
        }
        // 坡道冷却期间不判断任何元素
        if (cooldown.ramp_active())
        {
            cooldown.tick_ramp();
            return;
        }
        // 预计算公共条件
        bool no_zebra     = !zebra_line.detecte_type();
        bool no_cross     = !crossroad.active();
        bool no_ramp      = !ramp.active();
        bool no_roadblock = !roadblock.active();
        bool no_island    = island.left.none_type() && island.right.none_type();
        // 斑马线（需十字/坡道/避障/环岛均未触发且非绕行）
        if (no_cross && no_ramp && no_roadblock && no_island)
            search_zebra_line();
        // 十字路口（需斑马线未确认、坡道/避障/环岛未触发且非绕行）
        if (no_zebra && no_ramp && no_roadblock && no_island)
            search_cross_road();
        // 坡道（需斑马线未确认、十字/避障/环岛未触发且非绕行）
        if (no_zebra && no_cross && no_roadblock && no_island)
            search_ramp();
        // 避障（需斑马线未确认、十字/坡道/环岛未触发且非绕行）
        if (no_zebra && no_cross && no_ramp && no_island)
            search_roadblock();
        // 左环岛（需斑马线未确认、十字/坡道/避障/右环岛未触发）
        if (no_zebra && no_cross && no_ramp && no_roadblock && island.right.none_type())
            search_left_island();
        // 右环岛（需斑马线未确认、十字/坡道/避障/左环岛未触发）
        if (no_zebra && no_cross && no_ramp && no_roadblock && island.left.none_type())
            search_right_island();
    }
    element_reminder();
}

void element_reminder(void)
{
    // 元素当前状态
    bool    cur_cross       = crossroad.cross_type();
    bool    cur_cross_left  = crossroad.left_type();
    bool    cur_cross_right = crossroad.right_type();
    uint8_t cur_island_l    = island.left.type;
    uint8_t cur_island_r    = island.right.type;
    bool    cur_zebra       = zebra_line.detecte_type();
    bool    cur_roadblock_l = roadblock.left_mode();
    bool    cur_roadblock_r = roadblock.right_mode();
    bool    cur_ramp        = ramp.active();
    // 识别元素
    if (cur_cross && !element_reminder_state.cross)
    {
        printf("\033[1;34m[ELEMENT] CROSS ROAD.\033[0m\r\n");
        beep.set_level(1);
        element_reminder_state.cross = true;
    }
    else if (cur_cross_left && !element_reminder_state.cross_left)
    {
        printf("\033[1;34m[ELEMENT] LEFT_CROSS_ROAD.\033[0m\r\n");
        beep.set_level(1);
        element_reminder_state.cross_left = true;
    }
    else if (cur_cross_right && !element_reminder_state.cross_right)
    {
        printf("\033[1;34m[ELEMENT] RIGHT_CROSS_ROAD.\033[0m\r\n");
        beep.set_level(1);
        element_reminder_state.cross_right = true;
    }
    else if (cur_island_l && cur_island_l != element_reminder_state.left_island)
    {
        printf("\033[1;34m[ELEMENT] LEFT_ISLAND_TYPE = %d.\033[0m\r\n", cur_island_l);
        beep.set_level(1);
        element_reminder_state.left_island = (island_type_t)cur_island_l;
    }
    else if (cur_island_r && cur_island_r != element_reminder_state.right_island)
    {
        printf("\033[1;34m[ELEMENT] RIGHT_ISLAND_TYPE = %d.\033[0m\r\n", cur_island_r);
        beep.set_level(1);
        element_reminder_state.right_island = (island_type_t)cur_island_r;
    }
    else if (cur_zebra && element_reminder_state.zebra_line != ZEBRA_DETECTED)
    {
        printf("\033[1;34m[ELEMENT] ZEBRA_LINE.\033[0m\r\n");
        printf("\033[1;34m[MANBA] 你问我为什么? What can I say? MAN out!\033[0m\r\n");
        element_reminder_state.zebra_line = zebra_line.type;
    }
    else if (cur_roadblock_l && !element_reminder_state.left_roadblock)
    {
        printf("\033[1;34m[ELEMENT] LEFT_ROADBLOCK.\033[0m\r\n");
        beep.set_level(1);
        element_reminder_state.left_roadblock = true;
    }
    else if (cur_roadblock_r && !element_reminder_state.right_roadblock)
    {
        printf("\033[1;34m[ELEMENT] RIGHT_ROADBLOCK.\033[0m\r\n");
        beep.set_level(1);
        element_reminder_state.right_roadblock = true;
    }
    else if (cur_ramp && !element_reminder_state.ramp)
    {
        printf("\033[1;34m[ELEMENT] RAMP.\033[0m\r\n");
        beep.set_level(1);
        element_reminder_state.ramp = true;
    }
    // 所有元素均不存在时重置状态并关闭蜂鸣器
    if (!cur_cross && !cur_cross_left && !cur_cross_right && !cur_island_l && !cur_island_r
        && !cur_zebra && !cur_roadblock_l && !cur_roadblock_r && !cur_ramp)
    {
        element_reminder_state.reset_state();
        beep.set_level(0);
    }
}
//=================================================== 调试 =================================================
