#include "deal_image.h"

// 基础循迹
uint8_t want_start_row = WANT_START_ROW;
uint8_t want_end_row = WANT_END_ROW;
uint8_t longest_white_column1;
uint8_t longest_white_row1;
uint8_t longest_white_column2;
uint8_t longest_white_row2;
struct cooldown element_cooldown =
{
    .roadblock_cooldown = 0,
    .ramp_cooldown = 0,
    .island_cooldown = 0
};
// 十字路口
struct crossroad judge_crossroad =
{
    .cross_flag = false,
    .cross_left_flag = false,
    .cross_right_flag = false,
    .left_blank_height = 0,
    .right_blank_height = 0
};
// 斑马线
struct zebra_line judge_zebra_line =
{
    .flag = 0
};
// 避障
struct roadblock judge_roadblock =
{
    .left_roadblock_flag = false,
    .right_roadblock_flag = false, 
    .left_line = 0,
    .right_line = 0,
    .encoder_count = 0
};
// 坡道
struct ramp judge_ramp =
{
    .flag = false,
    .left_width = 0,
    .right_width = 0,
    .encoder_count = 0
};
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
struct island judge_island =
{
    .range_row = 6,
    .range_column = 12,
    .out_island_flag = false,
    .left_island_type = 0,
    .left_type1_flag = false,
    .left_type2_k = 0.0,
    .left_type2_b = 0.0,
    .left_type4_k = 0.0,
    .left_type4_b = 0.0,
    .right_island_type = 0,
    .right_type1_flag = false,
    .right_type2_k = 0.0,
    .right_type2_b = 0.0,
    .right_type4_k = 0.0,
    .right_type4_b = 0.0
};
// 直道
struct straight judge_straight =
{
    .long_straight_flag = false,
    .short_straight_flag = false
};
// 元素状态变量，用于跟踪上一次的状态
zf_driver_gpio  beep(BEEP_PATH, O_RDWR);
static bool last_cross_flag = false;
static bool last_cross_left_flag = false;
static bool last_cross_right_flag = false;
static uint8_t last_left_island_type = 0;
static uint8_t last_right_island_type = 0;
static uint8_t last_zebra_line_flag = 0;
static bool last_left_roadblock_flag = false;
static bool last_right_roadblock_flag = false;
static bool last_ramp_flag = false;

//=================================================== 基础循迹 =================================================
typedef void (*search_edge_t)(uint8_t row, uint8_t start_column, uint8_t end_column);

/**
 * @brief 初始化边界搜索
 * @param void
 * @return void
 * @note 初始化边界搜索的参数，包括边界搜索的起始行、结束行、边界搜索的预测列、边界搜索的预测行
 * @author YuYu
 */
void search_edge_init(void)
{
    // find first point
    verge.left_first_point.row = WANT_START_ROW;
    verge.right_first_point.row = WANT_START_ROW;
    verge.left_first_point.column = LEFT_BOUNDARY_COLUMN;
    verge.right_first_point.column = RIGHT_BOUNDARY_COLUMN;
    verge.left_first_point.flag = 0;
    verge.right_first_point.flag = 0;
    // find last point
    verge.left_last_point.row = WANT_START_ROW;
    verge.right_last_point.row = WANT_START_ROW;
    verge.left_last_point.column = LEFT_BOUNDARY_COLUMN;
    verge.right_last_point.column = RIGHT_BOUNDARY_COLUMN;
    verge.left_last_point.flag = 0;
    verge.right_last_point.flag = 0;
    // middle line
    center.middle_end_row = WANT_START_ROW;
    // inflection point
    verge.left_inflection.row = WANT_END_ROW;
    verge.right_inflection.row = WANT_END_ROW;
    verge.left_inflection.column = LEFT_BOUNDARY_COLUMN;
    verge.right_inflection.column = RIGHT_BOUNDARY_COLUMN;
    verge.left_inflection.flag = 0;
    verge.right_inflection.flag = 0;
    // lose line
    verge.left_lose_line.row = WANT_END_ROW;
    verge.right_lose_line.row = WANT_END_ROW;
    verge.left_lose_line.column = LEFT_BOUNDARY_COLUMN;
    verge.right_lose_line.column = RIGHT_BOUNDARY_COLUMN;
    verge.left_lose_line.flag = 0;
    verge.right_lose_line.flag = 0;
    // longest white column
    longest_white_column.column = START_MIDDLE_COLUMN;
    longest_white_column.row = WANT_START_ROW;
    longest_white_column1 = START_MIDDLE_COLUMN;
    longest_white_row1 = WANT_START_ROW;
    longest_white_column2 = START_MIDDLE_COLUMN;
    longest_white_row2 = WANT_START_ROW;
    // clean verge
    for (uint8_t row = WANT_START_ROW; row >= WANT_END_ROW; row--)
    {
        verge.left[row].column = LEFT_BOUNDARY_COLUMN;
        verge.left[row].flag = 0;
        verge.right[row].column = RIGHT_BOUNDARY_COLUMN;
        verge.right[row].flag = 0;
        center.middle[row].column = START_MIDDLE_COLUMN;
        center.middle[row].flag = 0;
    }
}

/**
 * @brief 搜索单侧边界
 * @param type 边界类型 (1: 左边界, 2: 右边界)
 * @return void
 * @note 左右边界的搜索逻辑
 * @author YuYu
 */
static void search_single_edge(uint8_t type)
{
    struct boundary_element *edge = (type == 1) ? verge.left : verge.right;
    struct boundary_element *first_point = (type == 1) ? &verge.left_first_point  : &verge.right_first_point;
    struct boundary_element *last_point = (type == 1) ? &verge.left_last_point : &verge.right_last_point;
    struct boundary_element *lose_line = (type == 1) ? &verge.left_lose_line : &verge.right_lose_line;
    uint8_t  boundary_column = (type == 1) ? LEFT_BOUNDARY_COLUMN : RIGHT_BOUNDARY_COLUMN;
    search_edge_t search_edge = (type == 1) ? search_left_edge : search_right_edge;

    uint8_t row;
    uint8_t point_count = 0;
    uint8_t lose_count = 0;
    uint8_t forecast_column;
    float k, b;
    int16_t x0, y0, x1, y1;
    // 搜索起始行
    search_edge(want_start_row, first_point->column, boundary_column);
    // 从下往上扫描，找到连续 7 个有效行作为 first_point
    for (row = (want_start_row - 1); row >= want_end_row; row--)
    {
        search_edge(row, first_point->column, boundary_column);
        if (edge[row].flag == 1)
        {
            point_count++;
        }
        else
        {
            point_count = 0;
        }
        if (abs((int16_t)edge[row + 1].column - (int16_t)edge[row].column) >= 8)
        {
            point_count = 0;
        }
        if (point_count >= 7)
        {
            first_point->flag = 1;
            first_point->row = row + 3;
            break;
        }
    }
    // 从 first_point 向上用预测列搜索
    if (first_point->flag)
    {
        last_point->row = want_end_row;
        for (row = (first_point->row - 3); row >= want_end_row; row--)
        {
            forecast_column = (int16_t)edge[row + 1].column + ((int16_t)edge[row + 1].column - (int16_t)edge[row + 3].column) / 2;
            forecast_column = limit_value(forecast_column, (RIGHT_BOUNDARY_COLUMN - RANGE_COLUMN), (LEFT_BOUNDARY_COLUMN  + RANGE_COLUMN));
            if (type == 1) // 左边界
            {
                search_edge(row, (forecast_column + RANGE_COLUMN), (forecast_column - RANGE_COLUMN));
            }
            else if(type == 2) // 右边界
            {
                search_edge(row, (forecast_column - RANGE_COLUMN), (forecast_column + RANGE_COLUMN));
            }
            if (edge[row].flag == 0)
            {
                lose_count++;
                edge[row].column = (int16_t)edge[row + 1].column + ((int16_t)edge[row + 1].column - (int16_t)edge[row + 3].column) / 2;
                edge[row].column = limit_value(edge[row].column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
                edge[row].flag = 1;
            }
            else
            {
                lose_count = 0;
            }
            // 丢线阈值
            uint8_t lose_threshold;
            if (row > FAR_SEARCH_ROW)
            {
                lose_threshold = 4;
            }
            else if (row > NEAR_SEARCH_ROW)
            {
                lose_threshold = 3;
            }
            else
            {
                lose_threshold = 2;
            }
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
                lose_line->flag = 1;
                break;
            }
        }
        // WANT_START_ROW 到 first_point 未扫到的行用线性补线
        if (first_point->row < (want_start_row - 3))
        {
            x0 = want_start_row;
            y0 = boundary_column;
            x1 = first_point->row;
            y1 = edge[x1].column;
            k = (float)(1.0 * (y1 - y0) / (x1 - x0));
            b = (float)(y1 - k * x1);
            for (row = (first_point->row + 3); row <= want_start_row; row++)
            {
                edge[row].column = (uint8_t)add_line(row, k, b);
                edge[row].flag = 1;
                edge[row].column = (uint8_t)limit_value(edge[row].column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
            }
        }
    }
    else
    {
        last_point->row = want_start_row;
    }
}

/**
 * @brief 搜索图像边界
 * @param void
 * @return void
 * @note 搜索图像边界，包括搜索最长白列、搜索中线、搜索偏差
 * @author YuYu
 */
void search_image_edge(void)
{
    // init image data
    uint8_t lcolumn;
    uint8_t rcolumn;
    // longest white first column
    uint8_t longest_left_column;
    uint8_t longest_right_column;
    search_edge_init();
    // 设置起始搜索列
    verge.left_first_point.column  = START_MIDDLE_COLUMN - 20; // 在中间偏左
    verge.right_first_point.column = START_MIDDLE_COLUMN + 20; // 在中间偏右
    /**************************************** find longest white line ****************************************/
    search_left_edge(WANT_START_ROW, verge.left_first_point.column, LEFT_BOUNDARY_COLUMN);
    search_right_edge(WANT_START_ROW, verge.right_first_point.column, RIGHT_BOUNDARY_COLUMN);
    // 限制寻找最长白列的范围
    if (verge.left[WANT_START_ROW].column < (LEFT_BOUNDARY_COLUMN + 8)) // MT9V03X_W*5% ( 160 * 5% = 8 )
    {
        longest_right_column = LEFT_BOUNDARY_COLUMN;
    }
    else
    {
        longest_right_column = ((verge.right[WANT_START_ROW].column + verge.left[WANT_START_ROW].column) / 4 * 1);
    }
    if (verge.right[WANT_START_ROW].column > (RIGHT_BOUNDARY_COLUMN - 8)) // MT9V03X_W*5% ( 160 * 5% = 8 )
    {
        longest_left_column = RIGHT_BOUNDARY_COLUMN;
    }
    else
    {
        longest_left_column = ((verge.right[WANT_START_ROW].column + verge.left[WANT_START_ROW].column) / 4 * 3);
    }
    // 寻找最长白列
    for (lcolumn = verge.left[WANT_START_ROW].column; lcolumn + 5 < longest_left_column; lcolumn = lcolumn + 5)
    {
        search_longest_row(WANT_START_ROW, WANT_END_ROW, lcolumn);
        if (longest_white_column.down[lcolumn].row < longest_white_row1 && longest_white_column.down[lcolumn].row >= WANT_END_ROW)
        {
            longest_white_column1 = lcolumn;
            longest_white_row1 = longest_white_column.down[lcolumn].row;
        }
    }
    for (rcolumn = longest_right_column; rcolumn + 5 < verge.right[WANT_START_ROW].column; rcolumn = rcolumn + 5)
    {
        search_longest_row(WANT_START_ROW, WANT_END_ROW, rcolumn);
        if (longest_white_column.down[rcolumn].row < longest_white_row2 && longest_white_column.down[rcolumn].row >= WANT_END_ROW)
        {
            longest_white_column2 = rcolumn;
            longest_white_row2 = longest_white_column.down[rcolumn].row;
        }
    }
    longest_white_column.column = (uint8_t)(((longest_white_column1 + longest_white_column2)/2.0) + 0.5f); // 保证四舍五入之后为正确的最长白列
    longest_white_column.row = (uint8_t)find_min(longest_white_row1, longest_white_row2);
    // 只在找到有效白列时才更新起始行
    if (longest_white_column.column >= LEFT_BOUNDARY_COLUMN && longest_white_column.column <= RIGHT_BOUNDARY_COLUMN 
        && longest_white_column.row <= WANT_START_ROW && longest_white_column.row >= WANT_END_ROW)
    {
        want_end_row = longest_white_column.row;
        verge.left_first_point.column = longest_white_column.column;
        verge.right_first_point.column = longest_white_column.column;
        if (want_end_row < WANT_END_ROW)
        {
            want_end_row = WANT_END_ROW;
        }
        if (want_end_row > LONGEST_END_ROW)
        {
            want_end_row = LONGEST_END_ROW;
        }
    }
    /**************************************** find left & right edge <-- ****************************************/
    search_single_edge(1);
    search_single_edge(2);
    /**************************************** search line error ****************************************/
    search_line_error();
    /**************************************** find inflection ****************************************/
    search_left_inflection(verge.left_first_point.row, verge.left_last_point.row);
    search_right_inflection(verge.right_first_point.row, verge.right_last_point.row);
    /**************************************** judge element ****************************************/
    judge_element();
}

/**
 * @brief 搜索线错误
 * @param void
 * @return void
 * @note 搜索线错误，包括搜索左边界线错误、搜索右边界线错误
 * @author YuYu
 */
void search_line_error(void)
{
    for (uint8_t lrow = verge.left_first_point.row; lrow >= want_end_row; lrow--)
    {
        if (verge.left[lrow].column > (longest_white_column.column + 20))
        {
            verge.left[lrow].column = LEFT_BOUNDARY_COLUMN;
            verge.left[lrow].flag = 0;
        }
    }
    for (uint8_t rrow = verge.right_first_point.row; rrow >= want_end_row; rrow--)
    {
        if (verge.right[rrow].column < (longest_white_column.column - 20))
        {
            verge.right[rrow].column = RIGHT_BOUNDARY_COLUMN;
            verge.right[rrow].flag = 0;
        }
    }
}
//=================================================== 基础循迹 =================================================

//=================================================== 十字 =================================================
/**
 * @brief 搜索十字路口
 * @param void
 * @return void
 * @note 搜索十字路口，用于判断是否有十字路口
 * @author YuYu
 */
// 左拐点上方白像素扫描：从 start_col 向左扫到 end_col，白像素达到阈值立即返回
static inline uint8_t check_left_white(uint8_t row, uint8_t start_col, uint8_t end_col, uint8_t threshold)
{
    uint8_t count = 0;
    for (uint8_t c = start_col; c >= end_col; c--)
    {
        if (image_buffer[row][c] == WHITE)
        {
            count++;
            if (count >= threshold)
            {
                return count;
            }
        }
    }
    return count;
}

// 右拐点上方白像素扫描：从 start_col 向右扫到 end_col，白像素达到阈值立即返回
static inline uint8_t check_right_white(uint8_t row, uint8_t start_col, uint8_t end_col, uint8_t threshold)
{
    uint8_t count = 0;
    for (int16_t c = start_col; c <= end_col; c++)
    {
        if (image_buffer[row][(uint8_t)c] == WHITE)
        {
            count++;
            if (count >= threshold)
            {
                return count;
            }
        }
    }
    return count;
}

void search_cross_road(void)
{
    int16_t row, column;
    float k, b;
    // 正入十字：两侧都恢复才清除
    if (judge_crossroad.cross_flag == true
        && verge.left_first_point.flag == 1 && verge.right_first_point.flag == 1
        && verge.left_first_point.row > (WANT_START_ROW - 16) && verge.right_first_point.row > (WANT_START_ROW - 16)
        && verge.left_first_point.row != WANT_START_ROW && verge.right_first_point.row != WANT_START_ROW)
    {
        judge_crossroad.cross_flag = false;
    }
    // 左斜入十字：左边恢复即可清除
    if (judge_crossroad.cross_left_flag == true && verge.left_first_point.flag == 1
        && verge.left_first_point.row > (WANT_START_ROW - 16) && verge.left_first_point.row != WANT_START_ROW)
    {
        judge_crossroad.cross_left_flag = false;
    }
    // 右斜入十字：右边恢复即可清除
    if (judge_crossroad.cross_right_flag == true && verge.right_first_point.flag == 1
        && verge.right_first_point.row > (WANT_START_ROW - 16) && verge.right_first_point.row != WANT_START_ROW)
    {
        judge_crossroad.cross_right_flag = false;
    }
    // // DEBUG: 打印拐点上方8行的白像素点个数
    // {
    //     uint8_t left_end_col = (uint8_t)limit_value(verge.left[verge.left_inflection.row].column - 10, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
    //     uint8_t right_end_col = (uint8_t)limit_value(verge.right[verge.right_inflection.row].column + 10, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
    //     printf("=== CROSS DEBUG ===\n");
    //     printf("left_inflection: row=%d, col=%d  right_inflection: row=%d, col=%d\n",
    //            verge.left_inflection.row, verge.left[verge.left_inflection.row].column,
    //            verge.right_inflection.row, verge.right[verge.right_inflection.row].column);
    //     printf("CROSS_THRESHOLD=%d\n", CROSS_THRESHOLD);
    //     printf("--- LEFT side (scan leftwards from col %d to %d, full range) ---\n",
    //            verge.left[verge.left_inflection.row].column, left_end_col);
    //     for (int8_t r = 0; r <= 8; r++)
    //     {
    //         uint8_t row = verge.left_inflection.row - r;
    //         uint8_t full_count = check_left_white(row, verge.left[verge.left_inflection.row].column, left_end_col, 255);
    //         printf("  row %d (inflection-%d): total_white=%d  pass_th0=%d pass_th1=%d pass_th2=%d\n",
    //                row, r, full_count,
    //                full_count >= CROSS_THRESHOLD,
    //                full_count >= (CROSS_THRESHOLD + 1),
    //                full_count >= (CROSS_THRESHOLD + 2));
    //     }
    //     printf("--- RIGHT side (scan rightwards from col %d to %d, full range) ---\n",
    //            verge.right[verge.right_inflection.row].column, right_end_col);
    //     for (int8_t r = 0; r <= 8; r++)
    //     {
    //         uint8_t row = verge.right_inflection.row - r;
    //         uint8_t full_count = check_right_white(row, verge.right[verge.right_inflection.row].column, right_end_col, 255);
    //         printf("  row %d (inflection-%d): total_white=%d  pass_th0=%d pass_th1=%d pass_th2=%d\n",
    //                row, r, full_count,
    //                full_count >= CROSS_THRESHOLD,
    //                full_count >= (CROSS_THRESHOLD + 1),
    //                full_count >= (CROSS_THRESHOLD + 2));
    //     }
    //     printf("=== CROSS DEBUG END ===\n");
    // }
    // 正入十字
    if ((verge.left_first_point.flag == 1 && verge.right_first_point.flag == 1
        && verge.left_first_point.row > CROSS_START_ROW && verge.right_first_point.row > CROSS_START_ROW
        && verge.left_inflection.row > CROSS_LEFT_INFLECTION && verge.right_inflection.row > CROSS_RIGHT_INFLECTION
        && verge.left_inflection.row <= (WANT_START_ROW - 5) && verge.right_inflection.row <= (WANT_START_ROW - 5)
        && verge.left[verge.left_inflection.row].column < (START_MIDDLE_COLUMN + 5) && verge.right[verge.right_inflection.row].column > (START_MIDDLE_COLUMN - 5)
        && abs(verge.left_inflection.row - verge.right_inflection.row) < CROSS_INFLECTION_ROW
        && abs(verge.left_inflection.column - verge.right_inflection.column) > CROSS_INFLECTION_COLUMN)
        || judge_crossroad.cross_flag == true)
    {
        if(((check_left_white((verge.left_inflection.row - 2), verge.left[verge.left_inflection.row].column, (uint8_t)limit_value(verge.left[verge.left_inflection.row].column - 10, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN), CROSS_THRESHOLD) >= CROSS_THRESHOLD
        && check_left_white((verge.left_inflection.row - 3), verge.left[verge.left_inflection.row].column, (uint8_t)limit_value(verge.left[verge.left_inflection.row].column - 10, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN), (CROSS_THRESHOLD + 1)) >= (CROSS_THRESHOLD + 1)
        && check_left_white((verge.left_inflection.row - 5), verge.left[verge.left_inflection.row].column, (uint8_t)limit_value(verge.left[verge.left_inflection.row].column - 10, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN), (CROSS_THRESHOLD + 2)) >= (CROSS_THRESHOLD + 2))
        || (abs(verge.left_first_point.column - verge.left_inflection.column) <= 3 && verge.left_first_point.row > verge.left_inflection.row))
        && ((check_right_white((verge.right_inflection.row - 2), verge.right[verge.right_inflection.row].column, (uint8_t)limit_value(verge.right[verge.right_inflection.row].column + 10, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN), CROSS_THRESHOLD) >= CROSS_THRESHOLD
        && check_right_white((verge.right_inflection.row - 3), verge.right[verge.right_inflection.row].column, (uint8_t)limit_value(verge.right[verge.right_inflection.row].column + 10, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN), (CROSS_THRESHOLD + 1)) >= (CROSS_THRESHOLD + 1)
        && check_right_white((verge.right_inflection.row - 5), verge.right[verge.right_inflection.row].column, (uint8_t)limit_value(verge.right[verge.right_inflection.row].column + 10, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN), (CROSS_THRESHOLD + 2)) >= (CROSS_THRESHOLD + 2))
        || (abs(verge.right_first_point.column - verge.right_inflection.column) <= 3 && verge.right_first_point.row > verge.right_inflection.row)))
        {
            judge_crossroad.cross_flag = true;
        }
        // 寻找十字高度
        int16_t left_max_row = (int16_t)limit_value((verge.left_inflection.row - 5), (WANT_START_ROW - CROSS_RANG_ROW), (WANT_END_ROW + CROSS_RANG_ROW));
        int16_t right_max_row = (int16_t)limit_value((verge.right_inflection.row - 5), (WANT_START_ROW - CROSS_RANG_ROW), (WANT_END_ROW + CROSS_RANG_ROW));
        int16_t min_row = (WANT_END_ROW + CROSS_RANG_ROW);
        for (row = left_max_row; row >= min_row; row--)
        {
            if (image_buffer[row][verge.left[verge.left_inflection.row].column] == BLACK)
            {
                judge_crossroad.left_blank_height = verge.left_inflection.row - row;
                break;
            }
            else if (row == min_row)
            {
                judge_crossroad.left_blank_height = verge.left_inflection.row;
            }
        }
        for (row = right_max_row; row >= min_row; row--)
        {
            if (image_buffer[row][verge.right[verge.right_inflection.row].column] == BLACK)
            {
                judge_crossroad.right_blank_height = verge.right_inflection.row - row;
                break;
            }
            else if (row == min_row)
            {
                judge_crossroad.right_blank_height = verge.right_inflection.row;
            }
        }
        // 寻找左右尖点
        int16_t left_shangjiandian_row = 0;
        int16_t left_shangjiandian_column = 0;
        bool left_shangjiandian_flag = false;
        int16_t right_shangjiandian_row = 0;
        int16_t right_shangjiandian_column = 0;
        bool right_shangjiandian_flag = false;
        int16_t find_left_max_row = (int16_t)limit_value((verge.left_inflection.row - judge_crossroad.left_blank_height + SEARCH_HEIGHT), (WANT_START_ROW - CROSS_RANG_ROW), (WANT_END_ROW + CROSS_RANG_ROW));
        int16_t find_right_max_row = (int16_t)limit_value((verge.right_inflection.row - judge_crossroad.right_blank_height + SEARCH_HEIGHT), (WANT_START_ROW - CROSS_RANG_ROW), (WANT_END_ROW + CROSS_RANG_ROW));
        int16_t find_min_row = (WANT_END_ROW + CROSS_RANG_ROW);
        int16_t find_left_max_col = (int16_t)limit_value((verge.right[verge.right_inflection.row].column - 10), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        int16_t find_left_min_col = (int16_t)limit_value((verge.left[verge.left_inflection.row].column - 5), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        int16_t find_right_max_col = (int16_t)limit_value((verge.right[verge.right_inflection.row].column + 5), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        int16_t find_right_min_col = (int16_t)limit_value((verge.left[verge.left_inflection.row].column + 10), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        for (row = find_left_max_row; row >= find_min_row; row--) // 寻找左尖点
        {
            for (column = find_left_min_col; column < find_left_max_col; column++)
            {
                if (image_buffer[row - 2][column - 2] == BLACK && image_buffer[row - 1][column + 2] == WHITE
                        && image_buffer[row][column] == BLACK && image_buffer[row][column + 2] == WHITE
                        && image_buffer[row + 1][column - 2] == WHITE && image_buffer[row + 1][column] == WHITE && image_buffer[row + 1][column + 2] == WHITE
                        )
                {
                    left_shangjiandian_row = row;
                    left_shangjiandian_column = column;
                    left_shangjiandian_flag = true;
                    break;
                }
            }
            if (left_shangjiandian_flag == true)
            {
                break;
            }
        }
        for (row = find_right_max_row; row >= find_min_row; row--) // 寻找右尖点
        {
            for (column = find_right_max_col; column > find_right_min_col; column--)
            {
                if (image_buffer[row - 1][column - 2] == WHITE && image_buffer[row - 2][column + 2] == BLACK
                        && image_buffer[row][column - 2] == WHITE && image_buffer[row][column] == BLACK
                        && image_buffer[row + 1][column - 2] == WHITE && image_buffer[row + 1][column] == WHITE && image_buffer[row + 1][column + 2] == WHITE
                        )
                {
                    right_shangjiandian_row = row;
                    right_shangjiandian_column = column;
                    right_shangjiandian_flag = true;
                    break;
                }
            }
            if (right_shangjiandian_flag == true)
            {
                break;
            }
        }
        // 十字补线
        if (left_shangjiandian_flag == true && right_shangjiandian_flag == true) // 左尖点,右尖点都找到
        {
            k = (verge.left[verge.left_inflection.row].column - left_shangjiandian_column) * 1.0f/(verge.left_inflection.row - left_shangjiandian_row);
            b = verge.left[verge.left_inflection.row].column - k * verge.left_inflection.row;
            linear_function_draw_line(image_buffer, (verge.left_inflection.row + 2), (WANT_END_ROW + CROSS_RANG_ROW), k, b, 1);
            k = (verge.right[verge.right_inflection.row].column - right_shangjiandian_column) * 1.0f/(verge.right_inflection.row - right_shangjiandian_row);
            b = verge.right[verge.right_inflection.row].column - k * verge.right_inflection.row;
            linear_function_draw_line(image_buffer, (verge.right_inflection.row + 2), (WANT_END_ROW + CROSS_RANG_ROW), k, b, 2);
        }
        else if (left_shangjiandian_flag == true && right_shangjiandian_flag == false) // 找到左尖点,没有找到右尖点
        {
            k = (verge.left[verge.left_inflection.row].column - left_shangjiandian_column) * 1.0f/(verge.left_inflection.row - left_shangjiandian_row);
            b = verge.left[verge.left_inflection.row].column - k * verge.left_inflection.row;
            linear_function_draw_line(image_buffer, (verge.left_inflection.row + 2), (WANT_END_ROW + CROSS_RANG_ROW), k, b, 1);
            k = (verge.right[verge.right_inflection.row].column - verge.right[verge.right_first_point.row].column) * 1.0f/(verge.right_inflection.row - verge.right_first_point.row);
            b = verge.right[verge.right_inflection.row].column - k * verge.right_inflection.row;
            linear_function_draw_line(image_buffer, (verge.right_inflection.row + 2), (WANT_END_ROW + CROSS_RANG_ROW), k, b, 2);
        }
        else if (left_shangjiandian_flag == false && right_shangjiandian_flag == true) // 没有找到左尖点,找到右尖点
        {
            k = (verge.left[verge.left_inflection.row].column - verge.left[verge.left_first_point.row].column) * 1.0f/(verge.left_inflection.row - verge.left_first_point.row);
            b = verge.left[verge.left_inflection.row].column - k * verge.left_inflection.row;
            linear_function_draw_line(image_buffer, (verge.left_inflection.row + 2), (WANT_END_ROW + CROSS_RANG_ROW), k, b, 1);
            k = (verge.right[verge.right_inflection.row].column - right_shangjiandian_column) * 1.0f/(verge.right_inflection.row - right_shangjiandian_row);
            b = verge.right[verge.right_inflection.row].column - k * verge.right_inflection.row;
            linear_function_draw_line(image_buffer, (verge.right_inflection.row + 2), (WANT_END_ROW + CROSS_RANG_ROW), k, b, 2);
        }
        else // 没有找到左尖点,也没有找到右尖点
        {
            k = (verge.left[verge.left_inflection.row].column - verge.left[verge.left_first_point.row].column) * 1.0f/(verge.left_inflection.row - verge.left_first_point.row);
            b = verge.left[verge.left_inflection.row].column - k * verge.left_inflection.row;
            linear_function_draw_line(image_buffer, (verge.left_inflection.row + 2), (WANT_END_ROW + CROSS_RANG_ROW), k, b, 1);
            k = (verge.right[verge.right_inflection.row].column - verge.right[verge.right_first_point.row].column) * 1.0f/(verge.right_inflection.row - verge.right_first_point.row);
            b = verge.right[verge.right_inflection.row].column - k * verge.right_inflection.row;
            linear_function_draw_line(image_buffer, (verge.right_inflection.row + 2), (WANT_END_ROW + CROSS_RANG_ROW), k, b, 2);
        }
        // 更新边界终点
        verge.left_last_point.row = (WANT_END_ROW + CROSS_RANG_ROW);
        verge.left_last_point.column = verge.left[(WANT_END_ROW + CROSS_RANG_ROW)].column;
        verge.left_last_point.column = limit_value(verge.left_last_point.column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        verge.left_last_point.flag = 1;
        verge.right_last_point.row = (WANT_END_ROW + CROSS_RANG_ROW);
        verge.right_last_point.column = verge.right[(WANT_END_ROW + CROSS_RANG_ROW)].column;
        verge.right_last_point.column = limit_value(verge.right_last_point.column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        verge.right_last_point.flag = 1;
    }
    // 左斜入十字
    else if ((verge.left_first_point.flag == 1 && (verge.right_first_point.row < CROSS_START_ROW || verge.right_first_point.row == WANT_START_ROW)
        && verge.left_inflection.row > CROSS_LEFT_INFLECTION && verge.left[verge.left_inflection.row].column < (START_MIDDLE_COLUMN + 20) // 下方L点
        && verge.left[verge.left_inflection.row].column > (LEFT_BOUNDARY_COLUMN + 8)
        && verge.left[verge.left_last_point.row].column < (verge.left[verge.left_inflection.row].column + 6)) // 拐点以下左边界不得继续右移，排除右弯误判为左斜入十字
        || judge_crossroad.cross_left_flag == true)
    {
        if(check_left_white((verge.left_inflection.row - 2), verge.left[verge.left_inflection.row].column, (uint8_t)limit_value(verge.left[verge.left_inflection.row].column - 10, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN), CROSS_THRESHOLD) >= CROSS_THRESHOLD
            && check_left_white((verge.left_inflection.row - 3), verge.left[verge.left_inflection.row].column, (uint8_t)limit_value(verge.left[verge.left_inflection.row].column - 10, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN), (CROSS_THRESHOLD + 1)) >= (CROSS_THRESHOLD + 1)
            && check_left_white((verge.left_inflection.row - 5), verge.left[verge.left_inflection.row].column, (uint8_t)limit_value(verge.left[verge.left_inflection.row].column - 10, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN), (CROSS_THRESHOLD + 2)) >= (CROSS_THRESHOLD + 2))
        {
            judge_crossroad.cross_left_flag = true;
        }
        // 寻找左尖点
        int16_t left_shangjiandian_row = 0;
        int16_t left_shangjiandian_column = 0;
        bool left_shangjiandian_flag = false;
        int16_t find_left_max_row = (int16_t)limit_value((verge.left_inflection.row - CROSS_RANG_ROW), (WANT_START_ROW - CROSS_RANG_ROW), (WANT_END_ROW + CROSS_RANG_ROW));
        int16_t find_min_row = (WANT_END_ROW + CROSS_RANG_ROW);
        int16_t find_left_max_col = (int16_t)limit_value((verge.left[verge.left_inflection.row].column + 40), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        int16_t find_left_min_col = (int16_t)limit_value((verge.left[verge.left_inflection.row].column - CROSS_RANG_COL), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        for (row = find_left_max_row; row >= find_min_row; row--) // 寻找左尖点
        {
            for (column = find_left_max_col; column >= find_left_min_col; column--)
            {
                if (image_buffer[row - 2][column - 2] == BLACK && image_buffer[row - 1][column + 2] == WHITE
                        && image_buffer[row][column] == BLACK && image_buffer[row][column + 2] == WHITE
                        && image_buffer[row + 1][column - 2] == WHITE && image_buffer[row + 1][column] == WHITE && image_buffer[row + 1][column + 2] == WHITE
                        )
                {
                    left_shangjiandian_row = row;
                    left_shangjiandian_column = column;
                    left_shangjiandian_flag = true;
                    break;
                }
            }
            if (left_shangjiandian_flag == true)
            {
                break;
            }
        }
        if (left_shangjiandian_flag == true) // 找到尖点
        {
            k = (verge.left[verge.left_inflection.row].column - left_shangjiandian_column) * 1.0f/(verge.left_inflection.row - left_shangjiandian_row);
            b = verge.left[verge.left_inflection.row].column - k * verge.left_inflection.row;
            linear_function_draw_line(image_buffer, (verge.left_inflection.row + 2), (WANT_END_ROW + CROSS_RANG_ROW), k, b, 1);
        }
        else // 没有找到尖点
        {
            k = (verge.left[verge.left_inflection.row].column - verge.left[verge.left_first_point.row].column) * 1.0f/(verge.left_inflection.row - verge.left_first_point.row);
            b = verge.left[verge.left_inflection.row].column - k * verge.left_inflection.row;
            linear_function_draw_line(image_buffer, (verge.left_inflection.row + 2), (WANT_END_ROW + CROSS_RANG_ROW), k, b, 1);
        }
        // 更新边界终点
        verge.left_last_point.row = (WANT_END_ROW + CROSS_RANG_ROW);
        verge.left_last_point.column = verge.left[(WANT_END_ROW + CROSS_RANG_ROW)].column;
        verge.left_last_point.column = limit_value(verge.left_last_point.column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        verge.left_last_point.flag = 1;
    }
    // 右斜入十字
    else if ((verge.right_first_point.flag == 1 && (verge.left_first_point.row < CROSS_START_ROW || verge.left_first_point.row == WANT_START_ROW)
        && verge.right_inflection.row > CROSS_RIGHT_INFLECTION && verge.right[verge.right_inflection.row].column > (START_MIDDLE_COLUMN - 20) // 下方L点
        && verge.right[verge.right_inflection.row].column < (RIGHT_BOUNDARY_COLUMN - 8)
        && verge.right[verge.right_last_point.row].column > (verge.right[verge.right_inflection.row].column - 6)) // 拐点以下右边界不得继续左移，排除左弯误判为右斜入十字
        || judge_crossroad.cross_right_flag == true)
    {
        if(check_right_white((verge.right_inflection.row - 2), verge.right[verge.right_inflection.row].column, (uint8_t)limit_value(verge.right[verge.right_inflection.row].column + 10, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN), CROSS_THRESHOLD) >= CROSS_THRESHOLD
            && check_right_white((verge.right_inflection.row - 3), verge.right[verge.right_inflection.row].column, (uint8_t)limit_value(verge.right[verge.right_inflection.row].column + 10, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN), (CROSS_THRESHOLD + 1)) >= (CROSS_THRESHOLD + 1)
            && check_right_white((verge.right_inflection.row - 5), verge.right[verge.right_inflection.row].column, (uint8_t)limit_value(verge.right[verge.right_inflection.row].column + 10, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN), (CROSS_THRESHOLD + 2)) >= (CROSS_THRESHOLD + 2))
        {
            judge_crossroad.cross_right_flag = true; // 车头朝右入十字标志
        }
        // 寻找右尖点
        int16_t right_shangjiandian_row = 0;
        int16_t right_shangjiandian_column = 0;
        bool right_shangjiandian_flag = false;
        int16_t find_right_max_row = (int16_t)limit_value((verge.right_inflection.row - CROSS_RANG_ROW), (WANT_START_ROW - CROSS_RANG_ROW), (WANT_END_ROW + CROSS_RANG_ROW));
        int16_t find_min_row = (WANT_END_ROW + CROSS_RANG_ROW);
        int16_t find_right_max_col = (int16_t)limit_value((verge.right[verge.right_inflection.row].column + CROSS_RANG_COL), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        int16_t find_right_min_col = (int16_t)limit_value((verge.right[verge.right_inflection.row].column - 40), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        for (row = find_right_max_row; row >= find_min_row; row--) // 寻找右尖点
        {
            for (column = find_right_min_col; column <= find_right_max_col; column++)
            {
                if (image_buffer[row - 1][column - 2] == WHITE && image_buffer[row - 2][column + 2] == BLACK
                        && image_buffer[row][column - 2] == WHITE && image_buffer[row][column] == BLACK
                        && image_buffer[row + 1][column - 2] == WHITE && image_buffer[row + 1][column] == WHITE && image_buffer[row + 1][column + 2] == WHITE
                        )
                {
                    right_shangjiandian_row = row;
                    right_shangjiandian_column = column;
                    right_shangjiandian_flag = true;
                    break;
                }
            }
            if (right_shangjiandian_flag == true)
            {
                break;
            }
        }
        if (right_shangjiandian_flag == true) // 找到尖点
        {
            k = (verge.right[verge.right_inflection.row].column - right_shangjiandian_column) * 1.0f/(verge.right_inflection.row - right_shangjiandian_row);
            b = verge.right[verge.right_inflection.row].column - k * verge.right_inflection.row;
            linear_function_draw_line(image_buffer, (verge.right_inflection.row + 2), (WANT_END_ROW + CROSS_RANG_ROW), k, b, 2);
        }
        else // 没有找到尖点
        {
            k = (verge.right[verge.right_inflection.row].column - verge.right[verge.right_first_point.row].column) * 1.0f/(verge.right_inflection.row - verge.right_first_point.row);
            b = verge.right[verge.right_inflection.row].column - k * verge.right_inflection.row;
            linear_function_draw_line(image_buffer, (verge.right_inflection.row + 2), (WANT_END_ROW + CROSS_RANG_ROW), k, b, 2);
        }
        // 更新边界终点
        verge.right_last_point.row = WANT_END_ROW + CROSS_RANG_ROW;
        verge.right_last_point.column = verge.right[WANT_END_ROW + CROSS_RANG_ROW].column;
        verge.right_last_point.column = limit_value(verge.right_last_point.column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        verge.right_last_point.flag = 1;
    }
}
//=================================================== 十字 =================================================

//=================================================== 斑马线 =================================================
/**
 * @brief 搜索斑马线
 * @param void
 * @return void
 * @note 搜索斑马线，用于判断是否有斑马线
 * @author YuYu
 */
void search_zebra_line(void)
{
    uint8_t i, j;
    uint8_t block_times = 0;
    uint8_t black_blocks = 0;
    uint8_t cursor = 0;
    if (judge_zebra_line.flag == 1)
    {
        for (i = ZEBRA_START_ROW; i >= ZEBRA_END_ROW; i--)
        {
            black_blocks = 0;
            cursor = 0;
            // 左边界到右边界之间寻找黑方块
            for (j = verge.left[i].column + 1; j < verge.right[i].column - 1; j++) 
            {
                if (image_buffer[i][j] == BLACK)
                {
                    cursor++;
                }
                else
                {
                    if (cursor >= ZEBRA_MIN_CURSOR && cursor <= ZEBRA_MAX_CURSOR)
                    {
                        black_blocks++;
                    }
                    else if (cursor > ZEBRA_MISJUDGE_CRUSOR)
                    {
                        break;
                    }
                    cursor = 0;
                }
            }
            if (black_blocks >= ZEBRA_MIN_TIMES && black_blocks <= ZEBRA_MAX_TIMES) // 斑马线黑方块个数大于4个才计数
            {
                block_times++;
            }
            else if (black_blocks < ZEBRA_MIN_TIMES)
            {
                break;
            }
        }
        if (block_times >= 2) // 两次判断斑马线防止误判
        {
            block_times = 0;
            judge_zebra_line.flag = 2;
        }
    }
}
//=================================================== 斑马线 =================================================

//=================================================== 避障 =================================================
/**
 * @brief 检测区域内砖红色像素数量
 * @param min_row 最小行(UVC坐标)
 * @param max_row 最大行(UVC坐标)
 * @param min_col 最小列(UVC坐标)
 * @param max_col 最大列(UVC坐标)
 * @return 砖红色像素个数
 */
static int16_t roadblock_red_count(int16_t min_row, int16_t max_row, int16_t min_col, int16_t max_col)
{
    if (rgb_image_ptr == NULL)
    {
        return 0;
    }
    // 边界保护
    min_row = min_row < 0 ? 0 : min_row;
    max_row = max_row > (int16_t)(UVC_HEIGHT - 1) ? (int16_t)(UVC_HEIGHT - 1) : max_row;
    min_col = min_col < 0 ? 0 : min_col;
    max_col = max_col > (int16_t)(UVC_WIDTH - 1) ? (int16_t)(UVC_WIDTH - 1) : max_col;
    if (min_row >= max_row || min_col >= max_col) 
    {
        return 0;
    }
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
            {
                red_count++;
            }
        }
    }
    return red_count;
}

// 左拐点上方黑像素扫描：从 start_col 向右扫到 end_col，黑像素达到阈值立即返回
static inline uint8_t check_left_black(uint8_t row, uint8_t start_col, uint8_t end_col, uint8_t threshold)
{
    uint8_t count = 0;
    for (uint8_t c = start_col; c <= end_col; c++)
    {
        if (image_buffer[row][c] == BLACK)
        {
            count++;
            if (count >= threshold)
            {
                return count;
            }
        }
    }
    return count;
}

// 右拐点上方黑像素扫描：从 start_col 向左扫到 end_col，黑像素达到阈值立即返回
static inline uint8_t check_right_black(uint8_t row, uint8_t start_col, uint8_t end_col, uint8_t threshold)
{
    uint8_t count = 0;
    for (int16_t c = start_col; c >= end_col; c--)
    {
        if (image_buffer[row][(uint8_t)c] == BLACK)
        {
            count++;
            if (count >= threshold)
            {
                return count;
            }
        }
    }
    return count;
}

/**
 * @brief 搜索避障
 * @param void
 * @return void
 * @note 搜索避障，用于判断是否有避障
 * @author YuYu
 */
void search_roadblock(void)
{
    if (element_cooldown.roadblock_cooldown > 0)
    {
        element_cooldown.roadblock_cooldown--;
        return; // 冷却中，不检测避障
    }
    static uint8_t road_block_type = 0;
    judge_roadblock.left_line = verge.left_lose_line.row;
    judge_roadblock.right_line = verge.right_lose_line.row;
    if (judge_roadblock.left_roadblock_flag == false && judge_roadblock.right_roadblock_flag == false)
    {
        // 检测起点
        bool first_point_flag = false;
        if (verge.left[verge.left_first_point.row].flag == 1 && verge.right[verge.right_first_point.row].flag == 1
            && verge.left_first_point.row > OBSTACLE_START_ROW && verge.right_first_point.row > OBSTACLE_START_ROW)
        {
            first_point_flag = true; // 起点
        }
        // 检测丢线
        bool lose_line_flag = false;
        if ((judge_roadblock.left_line > OBSTACLE_LOSE_LINE_ROW && verge.left[judge_roadblock.left_line].column < (START_MIDDLE_COLUMN + 5)) // 左避障
            ||
            (judge_roadblock.right_line > OBSTACLE_LOSE_LINE_ROW && verge.right[judge_roadblock.right_line].column > (START_MIDDLE_COLUMN - 5))) // 右避障
        {
            lose_line_flag = true;
        }
        // 检测终点
        bool last_point_flag = false;
        if ((verge.left[verge.left_last_point.row].column < (START_MIDDLE_COLUMN + 5) && verge.right[verge.right_last_point.row].column > (START_MIDDLE_COLUMN + 5)) // 左避障
            || 
            (verge.left[verge.left_last_point.row].column < (START_MIDDLE_COLUMN - 5) && verge.right[verge.right_last_point.row].column > (START_MIDDLE_COLUMN - 5))) // 右避障
        {
            last_point_flag = true;
        }
        // printf("first_point_flag = %d, lose_line_flag = %d, last_point_flag = %d\n", first_point_flag, lose_line_flag, last_point_flag);
        if (first_point_flag == true && lose_line_flag == true && last_point_flag == true)
        {
            int16_t lose_line_differ = judge_roadblock.left_line - judge_roadblock.right_line; // 左右丢线行差值
            // printf("lose_line_differ = %d\n", lose_line_differ);
            if (lose_line_differ > OBSTACLE_DIFFER) // 左避障
            {
                bool image_middle_white = image_buffer[judge_roadblock.left_line][(START_MIDDLE_COLUMN + 5)] == WHITE;
                uint8_t column_start = verge.left[judge_roadblock.left_line].column + 3;
                uint8_t column_end = (uint8_t)limit_value(column_start + 6, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
                bool image_judge = (check_left_black((judge_roadblock.left_line - 2), column_start, column_end, OBSTACLE_THRESHOLD) >= OBSTACLE_THRESHOLD)
                                && (check_left_black((judge_roadblock.left_line - 3), column_start, column_end, OBSTACLE_THRESHOLD) >= OBSTACLE_THRESHOLD)
                                && (check_left_black((judge_roadblock.left_line - 5), column_start, column_end, OBSTACLE_THRESHOLD) >= OBSTACLE_THRESHOLD);
                // 检测砖红色像素
                int16_t red_row_start = (judge_roadblock.left_line * 2) - 30;
                int16_t red_row_end = (judge_roadblock.left_line * 2);
                int16_t red_col_start = (verge.left[judge_roadblock.left_line].column * 2);
                int16_t red_col_end = (verge.left[judge_roadblock.left_line].column * 2) + 30;
                int16_t red_pixels = roadblock_red_count(red_row_start, red_row_end, red_col_start, red_col_end);
                // printf("red_pixels = %d\n", red_pixels);
                bool has_brick_red = (red_pixels > OBSTACLE_RED_PIXEL);
                if (image_middle_white && image_judge && has_brick_red)
                {
                    road_block_type = 1;
                    judge_roadblock.left_roadblock_flag = true;
                    judge_roadblock.right_roadblock_flag = false;
                }
                // printf("image_middle_white = %d, image_judge = %d, has_brick_red = %d\n", image_middle_white, image_judge, has_brick_red);
            }
            else if (lose_line_differ < -OBSTACLE_DIFFER) // 右避障
            {
                bool image_middle_white = image_buffer[judge_roadblock.right_line][(START_MIDDLE_COLUMN - 5)] == WHITE;
                uint8_t column_start = verge.right[judge_roadblock.right_line].column - 3;
                uint8_t column_end = (uint8_t)limit_value(column_start - 6, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
                bool image_judge = (check_right_black((judge_roadblock.right_line - 2), column_start, column_end, OBSTACLE_THRESHOLD) >= OBSTACLE_THRESHOLD)
                                && (check_right_black((judge_roadblock.right_line - 3), column_start, column_end, OBSTACLE_THRESHOLD) >= OBSTACLE_THRESHOLD)
                                && (check_right_black((judge_roadblock.right_line - 5), column_start, column_end, OBSTACLE_THRESHOLD) >= OBSTACLE_THRESHOLD);
                // 检测砖红色像素
                int16_t red_row_start = (judge_roadblock.right_line * 2) - 30;
                int16_t red_row_end = (judge_roadblock.right_line * 2);
                int16_t red_col_start = (verge.right[judge_roadblock.right_line].column * 2) - 30;
                int16_t red_col_end = (verge.right[judge_roadblock.right_line].column * 2);
                int16_t red_pixels = roadblock_red_count(red_row_start, red_row_end, red_col_start, red_col_end);
                // printf("red_pixels = %d\n", red_pixels);
                bool has_brick_red = (red_pixels > OBSTACLE_RED_PIXEL);
                if (image_middle_white && image_judge && has_brick_red)
                {
                    road_block_type = 1;
                    judge_roadblock.left_roadblock_flag = false;
                    judge_roadblock.right_roadblock_flag = true;
                }
                // printf("image_middle_white = %d, image_judge = %d, has_brick_red = %d\n", image_middle_white, image_judge, has_brick_red);
            }
            // printf("left_roadblock_flag = %d, right_roadblock_flag = %d\n", judge_roadblock.left_roadblock_flag, judge_roadblock.right_roadblock_flag);
        }
    }
    else if (judge_roadblock.left_roadblock_flag == true)
    {
        static float type2_k = 0.0f;
        static float type2_b = 0.0f;
        if (road_block_type == 1)
        {
            float type1_k = (verge.left[(verge.left_first_point.row - 5)].column - verge.left[judge_roadblock.left_line].column) * 1.0f/((verge.left_first_point.row - 5) - judge_roadblock.left_line);
            float type1_b = (verge.left[judge_roadblock.left_line].column + 8) - type1_k * judge_roadblock.left_line;
            linear_function_draw_line(image_buffer, (verge.left_last_point.row + 3), OBSTACLE_END_ROW, type1_k, type1_b, 1);
            if ((verge.left_first_point.row - verge.left_last_point.row) < 25)
            {
                road_block_type = 2;
                type2_k = type1_k;
                type2_b = type1_b;
            }
        }
        else if (road_block_type == 2)
        {
            linear_function_draw_line(image_buffer, WANT_START_ROW, verge.right_last_point.row, type2_k, type2_b, 1);
        }
        // 更新边界终点
        verge.left_last_point.row = verge.right_last_point.row;
        verge.left_last_point.column = verge.left[verge.right_last_point.row].column;
        verge.left_last_point.column = limit_value(verge.left_last_point.column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        verge.left_last_point.flag = 1;
    }
    else if (judge_roadblock.right_roadblock_flag == true)
    {
        static float type2_k = 0.0f;
        static float type2_b = 0.0f;
        if (road_block_type == 1)
        {
            float type1_k = (verge.right[(verge.right_first_point.row - 5)].column - verge.right[judge_roadblock.right_line].column) * 1.0f / ((verge.right_first_point.row - 5) - judge_roadblock.right_line);
            float type1_b = (verge.right[judge_roadblock.right_line].column - 8) - type1_k * judge_roadblock.right_line;
            linear_function_draw_line(image_buffer, (verge.right_last_point.row + 3), OBSTACLE_END_ROW, type1_k, type1_b, 2);
            if ((verge.right_first_point.row - verge.right_last_point.row) < 25)
            {
                road_block_type = 2;
                type2_k = type1_k;
                type2_b = type1_b;
            }
        }
        else if (road_block_type == 2)
        {
            linear_function_draw_line(image_buffer, WANT_START_ROW, verge.left_last_point.row, type2_k, type2_b, 2);
        }
        // 更新边界终点
        verge.right_last_point.row = verge.left_last_point.row;
        verge.right_last_point.column = verge.right[verge.left_last_point.row].column;
        verge.right_last_point.column = limit_value(verge.right_last_point.column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        verge.right_last_point.flag = 1;
    }
    if (road_block_type == 2)
    {
        int16_t left_count = encoder.left;
        int16_t right_count = encoder.right;
        // printf("left_count: %d, right_count: %d\n", left_count, right_count);
        judge_roadblock.encoder_count += (int32_t)(left_count + right_count);
        if (judge_roadblock.encoder_count > OBSTACLE_DISTANCE)
        {
            judge_roadblock.left_roadblock_flag = false;
            judge_roadblock.right_roadblock_flag = false;
            judge_roadblock.encoder_count = 0;
            road_block_type = 0;
            element_cooldown.roadblock_cooldown = 50; // 完成避障后设置冷却时间
        }
    }
}
//=================================================== 避障 =================================================

//=================================================== 坡道 =================================================
/**
 * @brief 搜索坡道
 * @param void
 * @return void
 * @note 搜索坡道，用于判断是否有坡道
 * @author YuYu
 */
void search_ramp(void)
{
    if (element_cooldown.ramp_cooldown > 0)
    {
        element_cooldown.ramp_cooldown--;
        return; // 冷却中，不检测坡道
    }
    if (!judge_ramp.flag) // 进入坡道
    {
        // 检测宽度
        uint8_t judge_times = 0;
        bool ramp_times_condition = false;
        for (uint8_t i = RAMP_JUDGE_START_ROW; i > RAMP_JUDGE_END_ROW; i--)
        {
            if (verge.left[i].flag && verge.right[i].flag)
            {
                int16_t current_width = verge.right[i].column - verge.left[i].column;
                if (current_width - road_differ[i] > RAMP_JUDGE_WIDTH)
                {
                    judge_times++;
                    if (judge_times >= RAMP_JUDGE_TIMES)
                    {
                        ramp_times_condition = true;
                        break;
                    }
                }
            }
        }
        // printf("ramp_times_condition = %d\n", ramp_times_condition);
        if (judge_times < RAMP_JUDGE_TIMES) 
        {
            return;
        }
        // 计算起点到终点宽度
        bool ramp_width_condition = false;
        judge_ramp.left_width = abs(verge.left[(verge.left_last_point.row + 2)].column - verge.left[(verge.left_first_point.row - 2)].column);
        judge_ramp.right_width = abs(verge.right[(verge.right_last_point.row + 2)].column - verge.right[(verge.right_first_point.row - 2)].column);
        if (judge_ramp.left_width < RAMP_STANDER_WIDTH && judge_ramp.right_width < RAMP_STANDER_WIDTH)
        {
            ramp_width_condition = true;
        }
        // 判断起点、终点
        bool ramp_point = (verge.left_first_point.row > RAMP_FIRST_POINT) && (verge.right_first_point.row > RAMP_FIRST_POINT)
                        && (verge.left_last_point.row < RAMP_LAST_POINT) && (verge.right_last_point.row < RAMP_LAST_POINT);
        bool ramp_center = (verge.left[verge.left_last_point.row].column < RAMP_MIDDLE_COLUMN)
                        && (verge.right[verge.right_last_point.row].column > RAMP_MIDDLE_COLUMN);
        if (ramp_times_condition && ramp_width_condition && ramp_point && ramp_center)
        {
            judge_ramp.flag = true;
        }
        // printf("judge_ramp.left_width = %d, judge_ramp.right_width = %d\n", judge_ramp.left_width, judge_ramp.right_width);
        // printf("judge_times = %d\n", judge_times);
        // printf("ramp_times_condition = %d, ramp_width_condition = %d\n", ramp_times_condition, ramp_width_condition);
        // printf("judge_ramp.flag = %d\n", judge_ramp.flag);
    }
    else if (judge_ramp.flag == true) // 退出坡道
    {
        int16_t left_count = encoder.left;
        int16_t right_count = encoder.right;
        judge_ramp.encoder_count += (int32_t)left_count + (int32_t)right_count;
        if (judge_ramp.encoder_count > RAMP_DISTANCE)
        {
            judge_ramp.flag = false;
            judge_ramp.encoder_count = 0;
            element_cooldown.ramp_cooldown = 100; // 完成坡道后设置冷却时间
        }
        // printf("judge_ramp.encoder_count = %d\n", judge_ramp.encoder_count);
    }
}
//=================================================== 坡道 =================================================

//=================================================== 环岛 =================================================

/**
 * @brief 搜索环岛左侧尖点（列递减搜索）
 * @param max_row, min_row, max_column, min_column 搜索范围
 * @param out_row, out_column 输出尖点坐标
 * @return true 找到, false 未找到
 * @author YuYu
 */
static inline bool island_search_left_point(int16_t max_row, int16_t min_row, int16_t max_column, int16_t min_column, uint8_t *out_row, uint8_t *out_column)
{
    for (int16_t row = max_row; row > min_row; row--)
    {
        for (int16_t column = max_column; column > min_column; column--)
        {
            if (image_buffer[row - 1][column] == BLACK && image_buffer[row - 1][column + 2] == WHITE
                && image_buffer[row][column] == BLACK && image_buffer[row][column + 2] == WHITE
                && image_buffer[row + 1][column - 2] == WHITE && image_buffer[row + 1][column] == WHITE && image_buffer[row + 1][column + 2] == WHITE)
            {
                *out_row = (uint8_t)row;
                *out_column = (uint8_t)column;
                return true;
            }
        }
    }
    return false;
}

/**
 * @brief 搜索环岛右侧尖点（列递增搜索）
 * @param max_row, min_row, max_column, min_column 搜索范围
 * @param out_row, out_column 输出尖点坐标
 * @return true 找到, false 未找到
 * @author YuYu
 */
static inline bool island_search_right_point(int16_t max_row, int16_t min_row, int16_t max_column, int16_t min_column, uint8_t *out_row, uint8_t *out_column)
{
    for (int16_t row = max_row; row > min_row; row--)
    {
        for (int16_t column = min_column; column < max_column; column++)
        {
            if (image_buffer[row - 1][column - 2] == WHITE && image_buffer[row - 1][column] == BLACK
                && image_buffer[row][column - 2] == WHITE && image_buffer[row][column] == BLACK
                && image_buffer[row + 1][column - 2] == WHITE && image_buffer[row + 1][column] == WHITE && image_buffer[row + 1][column + 2] == WHITE)
            {
                *out_row = (uint8_t)row;
                *out_column = (uint8_t)column;
                return true;
            }
        }
    }
    return false;
}

/**
 * @brief 搜索左环岛
 * @param void
 * @return void
 * @note 搜索左环岛，用于判断是否有左环岛
 * @author YuYu
 */
void search_left_island(void)
{
    if (element_cooldown.island_cooldown > 0)
    {
        element_cooldown.island_cooldown--;
        return; // 冷却中，不检测左环岛
    }
    float k, b;
    // 判断左环岛
    if (judge_island.left_island_type == 0)
    {
        bool first_point_flag = false;
        if (verge.left_first_point.flag == 1 && verge.right_first_point.flag == 1 
            && verge.left_first_point.row > ISLAND_FIRST_ROW && verge.right_first_point.row > ISLAND_FIRST_ROW)
        {
            first_point_flag = true; // 起点
        }
        bool lose_line_flag = false;
        if (verge.left_lose_line.flag == 1 && verge.right_lose_line.flag == 0 
            && verge.left_lose_line.row > ISLAND_LOSE_LINE && verge.right_lose_line.row < ISLAND_LOSE_LINE)
        {
            lose_line_flag = true; // 丢线
        }
        bool last_point_flag = false;
        if (verge.left_last_point.row > ISLAND_LAST_ROW && verge.right_last_point.row < ISLAND_LAST_ROW
            && verge.left[verge.left_last_point.row].column < (START_MIDDLE_COLUMN + 5) && verge.right[verge.right_last_point.row].column > (START_MIDDLE_COLUMN - 5))
        {
            last_point_flag = true; // 终点
        }
        bool inflection_flag = false;
        uint8_t scan_start_col = verge.left[verge.left_inflection.row].column;
        uint8_t scan_end_col = (uint8_t)limit_value((scan_start_col - 6), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        if (verge.left_inflection.row > ISLAND_INFLECTION_ROW && verge.right_inflection.row < ISLAND_INFLECTION_ROW
            && (check_left_white((verge.left_inflection.row - 2), scan_start_col, scan_end_col, ISLAND_THRESHOLD) >= ISLAND_THRESHOLD)
            && (check_left_white((verge.left_inflection.row - 3), scan_start_col, scan_end_col, (ISLAND_THRESHOLD + 1)) >= (ISLAND_THRESHOLD + 1))
            && (check_left_white((verge.left_inflection.row - 5), scan_start_col, scan_end_col, (ISLAND_THRESHOLD + 2)) >= (ISLAND_THRESHOLD + 2)))
        {
            inflection_flag = true; // 拐点
        }
        // printf("first_point_flag = %d, lose_line_flag = %d, last_point_flag = %d, inflection_flag = %d\n", first_point_flag, lose_line_flag, last_point_flag, inflection_flag);
        if (first_point_flag && last_point_flag && lose_line_flag && inflection_flag)
        {
            uint8_t judge_island_column = (verge.left[verge.left_last_point.row].column - 6) < LEFT_BOUNDARY_COLUMN ? LEFT_BOUNDARY_COLUMN: (verge.left[verge.left_last_point.row].column - 6);
            uint8_t white_count = search_black_white_transition(image_buffer, verge.left_last_point.row, WANT_END_ROW, judge_island_column, 1);
            uint8_t black_count = search_black_white_transition(image_buffer, verge.left_last_point.row, WANT_END_ROW, judge_island_column, 2);
            // printf("white_count = %d, black_count = %d\n", white_count, black_count);
            if (white_count >= ISLAND_WHITE_COUNT && black_count >= ISLAND_BLACK_COUNT)
            {
                judge_island.left_island_type = 1;
            }
        }
    }
    // 左环岛第一个缺口补线
    if (judge_island.left_island_type == 1)
    {
        if(judge_island.left_type1_flag)
        {
            k = -(verge.right[verge.right_first_point.row - 2].column - verge.right[verge.right_last_point.row + 2].column) * 1.0f/((verge.right_first_point.row - 2) - (verge.right_last_point.row + 2));
            b = (LEFT_BOUNDARY_COLUMN + 8) - k * ISLAND_WANT_START_ROW;
            linear_function_draw_line(image_buffer, WANT_START_ROW, ISLAND_WANT_END_ROW, k, b, 1);
            // 退出环岛一阶段
            if (verge.left_first_point.row >= (ISLAND_WANT_START_ROW - 5)
                && verge.left_inflection.row > (ISLAND_INFLECTION_ROW + 5) && verge.left_inflection.row <= (ISLAND_INFLECTION_ROW + 20)
                && abs(verge.left_inflection.row - verge.left_first_point.row) <= 18)
            {
                
                judge_island.left_island_type = 2;
                judge_island.left_type1_flag = false;
            }
        }
        else
        {
            k = (verge.left[verge.left_inflection.row].column - verge.left[(verge.left_first_point.row - 2)].column) * 1.0f/(verge.left_inflection.row - (verge.left_first_point.row - 2));
            b = verge.left[verge.left_inflection.row].column - k * verge.left_inflection.row;
            linear_function_draw_line(image_buffer, (verge.left_inflection.row + 2), ISLAND_WANT_END_ROW, k, b, 1);
            if (verge.left_inflection.row > (ISLAND_INFLECTION_ROW + 20) && verge.left[(verge.left_first_point.row - 2)].column < (LEFT_BOUNDARY_COLUMN + 18))
            {
                judge_island.left_type1_flag = true;
            }
        }
        // 更新边界终点
        verge.left_last_point.row = ISLAND_WANT_END_ROW;
        verge.left_last_point.column = verge.left[ISLAND_WANT_END_ROW].column;
        verge.left_last_point.column = limit_value(verge.left_last_point.column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        verge.left_last_point.flag = 1;
    }
    // 进入环岛
    if (judge_island.left_island_type == 2)
    {
        static uint8_t lefth2_shangjiandian_row = 0;
        static uint8_t lefth2_shangjiandian_column = 0;
        static bool lefth2_shangjiandian_flag = false;
        // 寻找尖点
        if (lefth2_shangjiandian_flag == false)
        {
            int16_t max_row = limit_value((verge.right_last_point.row + (3 * judge_island.range_row)), WANT_START_ROW, verge.right_last_point.row);
            int16_t min_row = verge.right_last_point.row;
            int16_t min_column = limit_value((verge.right[verge.right_last_point.row].column - 4 * judge_island.range_column), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
            int16_t max_column = limit_value((verge.right[verge.right_last_point.row].column - 5), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
            lefth2_shangjiandian_flag = island_search_left_point(max_row, min_row, max_column, min_column, &lefth2_shangjiandian_row, &lefth2_shangjiandian_column);
        }
        else
        {
            int16_t max_row = limit_value((lefth2_shangjiandian_row + judge_island.range_row), WANT_START_ROW, lefth2_shangjiandian_row);
            int16_t min_row = limit_value((lefth2_shangjiandian_row - judge_island.range_row), lefth2_shangjiandian_row, WANT_END_ROW);
            int16_t max_column = limit_value((lefth2_shangjiandian_column + judge_island.range_column), RIGHT_BOUNDARY_COLUMN, lefth2_shangjiandian_column);
            int16_t min_column = limit_value((lefth2_shangjiandian_column - judge_island.range_column), lefth2_shangjiandian_column, LEFT_BOUNDARY_COLUMN);
            lefth2_shangjiandian_flag = island_search_left_point(max_row, min_row, max_column, min_column, &lefth2_shangjiandian_row, &lefth2_shangjiandian_column);
        }
        if (lefth2_shangjiandian_flag == true)
        {
            k = ((RIGHT_BOUNDARY_COLUMN - 8) - (lefth2_shangjiandian_column + 5)) * 1.0f/(WANT_START_ROW - lefth2_shangjiandian_row);
            b = (RIGHT_BOUNDARY_COLUMN - 8) - k * WANT_START_ROW;
            if (fabs(k) < 1.36)
            {
                judge_island.left_type2_k = 1.36;
                judge_island.left_type2_b = RIGHT_BOUNDARY_COLUMN - judge_island.left_type2_k * WANT_START_ROW;
            }
            else 
            {
                judge_island.left_type2_k = k;
                judge_island.left_type2_b = b;
            }
            linear_function_draw_line(image_buffer, WANT_START_ROW, ISLAND_WANT_END_ROW, k, b, 2);
        }
        else
        {
            linear_function_draw_line(image_buffer, WANT_START_ROW, ISLAND_WANT_END_ROW, judge_island.left_type2_k, judge_island.left_type2_b, 2);
        }
        // 更新边界终点
        verge.right_last_point.row = ISLAND_WANT_END_ROW;
        verge.right_last_point.column = verge.right[ISLAND_WANT_END_ROW].column;
        verge.right_last_point.column = limit_value(verge.right_last_point.column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        verge.right_last_point.flag = 1;
        if (verge.left_inflection.row < (WANT_END_ROW + 20)) // 防止过早入环
        {
            for (uint8_t lrow = WANT_START_ROW; lrow >= WANT_END_ROW; lrow--) // 清除左边界, 切换为单边扫线入环
            {
                verge.left[lrow].column = LEFT_BOUNDARY_COLUMN;
                verge.left[lrow].flag = 0;
            }
        }
        // printf("row = %d, col = %d\n", lefth2_shangjiandian_row, lefth2_shangjiandian_column);
        // printf("gyro_element.island = %f", gyro_element.island);
        if ((lefth2_shangjiandian_row > (WANT_START_ROW - 15) && lefth2_shangjiandian_column > (START_MIDDLE_COLUMN + 25) // (75, 105)
            && verge.right_first_point.row > (WANT_START_ROW - 20) && fabsf(gyro_element.island) > 15.0f)
            || (verge.right_first_point.row > (WANT_START_ROW - 10) && fabsf(gyro_element.island) > 20.0f))
        {
            lefth2_shangjiandian_row = 0;
            lefth2_shangjiandian_column = 0;
            lefth2_shangjiandian_flag = false;
            judge_island.left_type2_k = 0.0;
            judge_island.left_type2_b = 0.0;
            judge_island.left_island_type = 3;
        }
    }
    // 环岛中
    if (judge_island.left_island_type == 3)
    {
        for (uint8_t lrow = WANT_START_ROW; lrow >= WANT_END_ROW; lrow--) // 清除左边界, 切换为单边扫线
        {
            verge.left[lrow].column = LEFT_BOUNDARY_COLUMN;
            verge.left[lrow].flag = 0;
        }
        if ((verge.right_inflection.row > (WANT_END_ROW + 20) && verge.right[verge.right_inflection.row].column > (START_MIDDLE_COLUMN - 20)
            && image_buffer[verge.right_inflection.row - 2][verge.right[verge.right_inflection.row].column] == WHITE
            && image_buffer[verge.right_inflection.row - 3][verge.right[verge.right_inflection.row].column] == WHITE
            && fabsf(gyro_element.island) > 120.0f))
        {
            judge_island.left_island_type = 4;
        }
    }
    // 出环岛
    if (judge_island.left_island_type == 4)
    {
        static int16_t max_row = 0;
        static int16_t min_row = 0;
        if (judge_island.out_island_flag == false)
        {
            k = ((verge.right_inflection.column - 6) - RIGHT_BOUNDARY_COLUMN) * 1.0f/(verge.right_inflection.row - WANT_START_ROW);
            b = verge.right_inflection.column - k * verge.right_inflection.row;
            judge_island.left_type4_k = k;
            judge_island.left_type4_b = b; 
            max_row = (verge.right_inflection.row + judge_island.range_row) > WANT_START_ROW ? WANT_START_ROW : (verge.right_inflection.row + judge_island.range_row);
            min_row = ISLAND_WANT_END_ROW;
            linear_function_draw_line(image_buffer, max_row, min_row, k, b, 2);
            if (abs(verge.right_first_point.row - verge.right_inflection.row) < 20)
            {
                judge_island.out_island_flag = true;
            }
        }
        else
        {
            linear_function_draw_line(image_buffer, WANT_START_ROW, ISLAND_WANT_END_ROW, judge_island.left_type4_k, judge_island.left_type4_b, 2);
        }
        if (judge_island.out_island_flag == true) // 寻找尖点
        {
            static uint8_t lefth4_shangjiandian_row = 0;
            static uint8_t lefth4_shangjiandian_column = 0;
            static bool lefth4_shangjiandian_flag = false;
            // 寻找尖点
            if (lefth4_shangjiandian_flag == false)
            {
                int16_t max_row = limit_value((WANT_START_ROW - 20), WANT_START_ROW, ISLAND_WANT_END_ROW);
                int16_t min_row = ISLAND_WANT_END_ROW;
                int16_t min_column = limit_value((verge.right[verge.right_last_point.row].column - 3 * judge_island.range_column), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
                int16_t max_column = limit_value((verge.right[verge.right_last_point.row].column - 5), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
                lefth4_shangjiandian_flag = island_search_left_point(max_row, min_row, max_column, min_column, &lefth4_shangjiandian_row, &lefth4_shangjiandian_column);
            }
            else
            {
                int16_t max_row = limit_value((lefth4_shangjiandian_row + judge_island.range_row), WANT_START_ROW, lefth4_shangjiandian_row);
                int16_t min_row = limit_value((lefth4_shangjiandian_row - judge_island.range_row), lefth4_shangjiandian_row, WANT_END_ROW);
                int16_t max_column = limit_value((lefth4_shangjiandian_column + judge_island.range_column), RIGHT_BOUNDARY_COLUMN, lefth4_shangjiandian_column);
                int16_t min_column = limit_value((lefth4_shangjiandian_column - judge_island.range_column), lefth4_shangjiandian_column, LEFT_BOUNDARY_COLUMN);
                lefth4_shangjiandian_flag = island_search_left_point(max_row, min_row, max_column, min_column, &lefth4_shangjiandian_row, &lefth4_shangjiandian_column);
            }
            if (judge_island.out_island_flag == true && verge.right_first_point.row >= ISLAND_WANT_START_ROW
                && lefth4_shangjiandian_row > (ISLAND_WANT_END_ROW + 5) && lefth4_shangjiandian_column > (LEFT_BOUNDARY_COLUMN + 8) // (40, 40)
                && lefth4_shangjiandian_column < (START_MIDDLE_COLUMN - 20))
            {
                judge_island.out_island_flag = false;
                max_row = 0;
                min_row = 0;
                lefth4_shangjiandian_row = 0;
                lefth4_shangjiandian_column = 0;
                lefth4_shangjiandian_flag = false;
                judge_island.left_type4_k = 0.0;
                judge_island.left_type4_b = 0.0;
                judge_island.left_island_type = 5;
            }
        }
        // 更新边界终点
        verge.right_last_point.row = ISLAND_WANT_END_ROW;
        verge.right_last_point.column = verge.right[ISLAND_WANT_END_ROW].column;
        verge.right_last_point.column = limit_value(verge.right_last_point.column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        verge.right_last_point.flag = 1;
        for (uint8_t lrow = WANT_START_ROW; lrow >= WANT_END_ROW; lrow--) // 清除左边界, 切换为单边扫线
        {
            verge.left[lrow].column = LEFT_BOUNDARY_COLUMN;
            verge.left[lrow].flag = 0;
        }
        if (judge_island.out_island_flag == true && verge.right_inflection.row < (WANT_END_ROW + 20) 
            && verge.right_inflection.column > (LEFT_BOUNDARY_COLUMN + 8) && verge.right_inflection.column < (START_MIDDLE_COLUMN - 30)
            && abs(verge.left_inflection.column - verge.right_inflection.column) > 8)
        {
            judge_island.out_island_flag = false;
            max_row = 0;
            min_row = 0;
            judge_island.left_type4_k = 0.0;
            judge_island.left_type4_b = 0.0;
            judge_island.left_island_type = 5;
        }
    }
    // 防止再次进入环岛
    if (judge_island.left_island_type == 5)
    {
        static uint8_t lefth5_shangjiandian_row = 0;
        static uint8_t lefth5_shangjiandian_column = 0;
        static bool lefth5_shangjiandian_flag = false;
        // 寻找尖点
        if (lefth5_shangjiandian_flag == false)
        {
            int16_t max_row = limit_value((verge.right_last_point.row + (3 * judge_island.range_row)), WANT_START_ROW, verge.right_last_point.row);
            int16_t min_row = verge.right_last_point.row;
            int16_t max_column = limit_value((verge.right[verge.right_last_point.row].column - 5), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
            int16_t min_column = limit_value((verge.right[verge.right_last_point.row].column - 4 * judge_island.range_column), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
            lefth5_shangjiandian_flag = island_search_left_point(max_row, min_row, max_column, min_column, &lefth5_shangjiandian_row, &lefth5_shangjiandian_column);
        }
        else
        {
            int16_t max_row = limit_value((lefth5_shangjiandian_row + judge_island.range_row), WANT_START_ROW, lefth5_shangjiandian_row);
            int16_t min_row = limit_value((lefth5_shangjiandian_row - judge_island.range_row), lefth5_shangjiandian_row, WANT_END_ROW);
            int16_t max_column = limit_value((lefth5_shangjiandian_column + judge_island.range_column), RIGHT_BOUNDARY_COLUMN, lefth5_shangjiandian_column);
            int16_t min_column = limit_value((lefth5_shangjiandian_column - judge_island.range_column), lefth5_shangjiandian_column, LEFT_BOUNDARY_COLUMN);
            lefth5_shangjiandian_flag = island_search_left_point(max_row, min_row, max_column, min_column, &lefth5_shangjiandian_row, &lefth5_shangjiandian_column);
        }
        if (lefth5_shangjiandian_flag == true)
        {
            k = (LEFT_BOUNDARY_COLUMN - lefth5_shangjiandian_column) * 1.0f/(WANT_START_ROW - (lefth5_shangjiandian_row));
            b = LEFT_BOUNDARY_COLUMN - k * WANT_START_ROW;
            linear_function_draw_line(image_buffer, WANT_START_ROW, (lefth5_shangjiandian_row - 1), k, b, 1);
            // 更新边界终点
            verge.left_last_point.row = lefth5_shangjiandian_row - 1;
            verge.left_last_point.column = verge.left[(lefth5_shangjiandian_row - 1)].column;
            verge.left_last_point.column = limit_value(verge.left_last_point.column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
            verge.left_last_point.flag = 1;
        }
        if (verge.left_first_point.flag == 1 && verge.right_first_point.flag == 1
            && verge.left_first_point.row > ISLAND_BREAK_START_ROW && verge.right_first_point.row > ISLAND_BREAK_START_ROW
            && verge.left_lose_line.row < ISLAND_BREAK_END_ROW && verge.right_lose_line.row < ISLAND_BREAK_END_ROW)
        {
            gyro_element.island = 0;
            lefth5_shangjiandian_row = 0;
            lefth5_shangjiandian_column = 0;
            lefth5_shangjiandian_flag = false;
            judge_island.left_island_type = 0;
            element_cooldown.island_cooldown = 50; // 完成左环岛后设置冷却时间
        }
    }
}

/**
 * @brief 搜索右环岛
 * @param void
 * @return void
 * @note 搜索右环岛，用于判断是否有右环岛
 * @author YuYu
 */
void search_right_island(void)
{
    if (element_cooldown.island_cooldown > 0)
    {
        element_cooldown.island_cooldown--;
        return; // 冷却中，不检测右环岛
    }
    float k, b;
    // 判断右环岛
    if (judge_island.right_island_type == 0)
    {
        bool first_point_flag = false;
        if (verge.left_first_point.flag == 1 && verge.right_first_point.flag == 1 
            && verge.left_first_point.row > ISLAND_FIRST_ROW && verge.right_first_point.row > ISLAND_FIRST_ROW)
        {
            first_point_flag = true; // 起点
        }
        bool lose_line_flag = false;
        if (verge.left_lose_line.flag == 0 && verge.right_lose_line.flag == 1 
            && verge.left_lose_line.row < ISLAND_LOSE_LINE && verge.right_lose_line.row > ISLAND_LOSE_LINE)
        {
            lose_line_flag = true; // 丢线行
        }
        bool last_point_flag = false;
        if (verge.left_last_point.row < ISLAND_LAST_ROW && verge.right_last_point.row > ISLAND_LAST_ROW
            && verge.left[verge.left_last_point.row].column < (START_MIDDLE_COLUMN + 5) && verge.right[verge.right_last_point.row].column > (START_MIDDLE_COLUMN - 5))
        {
            last_point_flag = true; // 终点
        }
        bool inflection_flag = false;
        uint8_t scan_start_col = verge.right[verge.right_inflection.row].column;
        uint8_t scan_end_col = (uint8_t)limit_value((scan_start_col + 6), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        if (verge.left_inflection.row < ISLAND_INFLECTION_ROW && verge.right_inflection.row > ISLAND_INFLECTION_ROW
            && (check_right_white((verge.right_inflection.row - 2), scan_start_col, scan_end_col, ISLAND_THRESHOLD) >= ISLAND_THRESHOLD)
            && (check_right_white((verge.right_inflection.row - 3), scan_start_col, scan_end_col, (ISLAND_THRESHOLD + 1)) >= (ISLAND_THRESHOLD + 1))
            && (check_right_white((verge.right_inflection.row - 5), scan_start_col, scan_end_col, (ISLAND_THRESHOLD + 2)) >= (ISLAND_THRESHOLD + 2)))
        {
            inflection_flag = true;
        }
        // printf("first_point_flag = %d, lose_line_flag = %d, last_point_flag = %d, inflection_flag = %d\n", first_point_flag, lose_line_flag, last_point_flag, inflection_flag);
        if (first_point_flag && lose_line_flag && last_point_flag && inflection_flag)
        {
            uint8_t judge_island_column = (verge.right[verge.right_last_point.row].column + 6) > RIGHT_BOUNDARY_COLUMN ? RIGHT_BOUNDARY_COLUMN: (verge.right[verge.right_last_point.row].column + 6);
            uint8_t white_count = search_black_white_transition(image_buffer, verge.right_last_point.row, WANT_END_ROW, judge_island_column, 1);
            uint8_t black_count = search_black_white_transition(image_buffer, verge.right_last_point.row, WANT_END_ROW, judge_island_column, 2);
            // printf("white_count = %d, black_count = %d\n", white_count, black_count);
            if (white_count >= ISLAND_WHITE_COUNT && black_count >= ISLAND_BLACK_COUNT)
            {
                judge_island.right_island_type = 1;
            }
            // printf("right_island_type = %d", judge_island.right_island_type);
        }
    }
    // 右环岛第一个缺口补线
    if (judge_island.right_island_type == 1)
    {
        if (judge_island.right_type1_flag)
        {
            k = -(verge.left[verge.left_first_point.row - 2].column - verge.left[verge.left_last_point.row + 2].column) * 1.0f/((verge.left_first_point.row - 2) - (verge.left_last_point.row + 2));
            b = (RIGHT_BOUNDARY_COLUMN - 8) - k * ISLAND_WANT_START_ROW;
            linear_function_draw_line(image_buffer, WANT_START_ROW, ISLAND_WANT_END_ROW, k, b, 2);
            // 退出环岛一阶段
            if (verge.right_first_point.row >= (ISLAND_WANT_START_ROW - 5)
                && verge.right_inflection.row > (ISLAND_INFLECTION_ROW + 5) && verge.right_inflection.row <= (ISLAND_INFLECTION_ROW + 20)
                && abs(verge.right_inflection.row - verge.right_first_point.row) <= 18)
            {
                judge_island.right_island_type = 2;
                judge_island.right_type1_flag = false;
            }
        }
        else
        {
            k = (verge.right[verge.right_inflection.row].column - verge.right[(verge.right_first_point.row - 2)].column) * 1.0f/(verge.right_inflection.row - (verge.right_first_point.row - 2));
            b = verge.right[verge.right_inflection.row].column - k * verge.right_inflection.row;
            linear_function_draw_line(image_buffer, (verge.right_inflection.row + 2), ISLAND_WANT_END_ROW, k, b, 2);
            if (verge.right_inflection.row > (ISLAND_INFLECTION_ROW + 20) && verge.right[(verge.right_first_point.row - 2)].column > (RIGHT_BOUNDARY_COLUMN - 18))
            {
                judge_island.right_type1_flag = true;
            }
        }
        // 更新边界终点
        verge.right_last_point.row = ISLAND_WANT_END_ROW;
        verge.right_last_point.column = verge.right[ISLAND_WANT_END_ROW].column;
        verge.right_last_point.column = limit_value(verge.right_last_point.column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        verge.right_last_point.flag = 1;
    }
    // 进入环岛
    if (judge_island.right_island_type == 2)
    {
        static uint8_t righth2_shangjiandian_row = 0;
        static uint8_t righth2_shangjiandian_column = 0;
        static bool righth2_shangjiandian_flag = false;
        // 寻找尖点
        if (righth2_shangjiandian_flag == false)
        {
            int16_t max_row = limit_value((verge.left_last_point.row + (3 * judge_island.range_row)), WANT_START_ROW, verge.left_last_point.row);
            int16_t min_row = verge.left_last_point.row;
            int16_t max_column = limit_value((verge.left[verge.left_last_point.row].column + 4 * judge_island.range_column), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
            int16_t min_column = limit_value((verge.left[verge.left_last_point.row].column + 5), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
            righth2_shangjiandian_flag = island_search_right_point(max_row, min_row, max_column, min_column, &righth2_shangjiandian_row, &righth2_shangjiandian_column);
        }
        else
        {
            int16_t max_row = limit_value((righth2_shangjiandian_row + judge_island.range_row), WANT_START_ROW, righth2_shangjiandian_row);
            int16_t min_row = limit_value((righth2_shangjiandian_row - judge_island.range_row), righth2_shangjiandian_row, WANT_END_ROW);
            int16_t max_column = limit_value((righth2_shangjiandian_column + judge_island.range_column), RIGHT_BOUNDARY_COLUMN, righth2_shangjiandian_column);
            int16_t min_column = limit_value((righth2_shangjiandian_column - judge_island.range_column), righth2_shangjiandian_column, LEFT_BOUNDARY_COLUMN);
            righth2_shangjiandian_flag = island_search_right_point(max_row, min_row, max_column, min_column, &righth2_shangjiandian_row, &righth2_shangjiandian_column);
        }
        if (righth2_shangjiandian_flag == true)
        {
            k = ((LEFT_BOUNDARY_COLUMN + 8) - (righth2_shangjiandian_column - 5)) * 1.0f/(WANT_START_ROW - (righth2_shangjiandian_row));
            b = (LEFT_BOUNDARY_COLUMN + 8) - k * WANT_START_ROW;
            if (fabs(k) < 1.36)
            {
                judge_island.right_type2_k = -1.36;
                judge_island.right_type2_b = (LEFT_BOUNDARY_COLUMN + 8) - judge_island.right_type2_k * WANT_START_ROW;
            }
            else
            {
                judge_island.right_type2_k = k;
                judge_island.right_type2_b = b;
            }
            linear_function_draw_line(image_buffer, WANT_START_ROW, ISLAND_WANT_END_ROW, k, b, 1);
        }
        else
        {
            linear_function_draw_line(image_buffer, WANT_START_ROW, ISLAND_WANT_END_ROW, judge_island.right_type2_k, judge_island.right_type2_b, 1);
        }
        // 更新边界终点
        verge.left_last_point.row = ISLAND_WANT_END_ROW;
        verge.left_last_point.column = verge.left[ISLAND_WANT_END_ROW].column;
        verge.left_last_point.column = limit_value(verge.left_last_point.column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        verge.left_last_point.flag = 1;
        if (verge.left_inflection.row < (WANT_END_ROW + 20))
        {
            for (uint8_t rrow = WANT_START_ROW; rrow >= WANT_END_ROW; rrow--) // 清除右边界, 切换为单边扫线入环
            {
                verge.right[rrow].column = RIGHT_BOUNDARY_COLUMN;
                verge.right[rrow].flag = 0;
            }
        }
        // printf("row = %d, col = %d\n", righth2_shangjiandian_row, righth2_shangjiandian_column);
        // printf("gyro_element.island = %f", gyro_element.island);
        // 退出环岛二阶段
        if ((righth2_shangjiandian_row > (WANT_START_ROW - 15) && righth2_shangjiandian_column < (START_MIDDLE_COLUMN - 25) // (75, 55)
            && verge.left_first_point.row > (WANT_START_ROW - 20) && fabsf(gyro_element.island) > 15.0f)
            || (verge.left_first_point.row > (WANT_START_ROW - 10) && fabsf(gyro_element.island) > 20.0f))
        {
            righth2_shangjiandian_row = 0;
            righth2_shangjiandian_column = 0;
            righth2_shangjiandian_flag = false;
            judge_island.right_type2_k = 0.0;
            judge_island.right_type2_b = 0.0;
            judge_island.right_island_type = 3;
        }
    }
    // 环岛中
    if (judge_island.right_island_type == 3)
    {
        for (uint8_t rrow = WANT_START_ROW; rrow >= WANT_END_ROW; rrow--) // 清除右边界, 切换为单边扫线
        {
            verge.right[rrow].column = RIGHT_BOUNDARY_COLUMN;
            verge.right[rrow].flag = 0;
        }
        if ((verge.left_inflection.row > (WANT_END_ROW + 20) && verge.left[verge.left_inflection.row].column < (START_MIDDLE_COLUMN + 20)
            && image_buffer[verge.left_inflection.row - 2][verge.left[verge.left_inflection.row].column] == WHITE
            && image_buffer[verge.left_inflection.row - 3][verge.left[verge.left_inflection.row].column] == WHITE
            && fabsf(gyro_element.island) > 120.0f))
        {
            judge_island.right_island_type = 4;
        }
    }
    // 出环岛
    if (judge_island.right_island_type == 4)
    {
        static int16_t max_row = 0;
        static int16_t min_row = 0;
        if (judge_island.out_island_flag == false)
        {
            k = ((verge.left_inflection.column + 6) - LEFT_BOUNDARY_COLUMN) * 1.0f/(verge.left_inflection.row - WANT_START_ROW);
            b = verge.left_inflection.column - k * verge.left_inflection.row;
            judge_island.right_type4_k = k;
            judge_island.right_type4_b = b;
            max_row = (verge.left_inflection.row + judge_island.range_row) > WANT_START_ROW ? WANT_START_ROW : (verge.left_inflection.row + judge_island.range_row);
            min_row = ISLAND_WANT_END_ROW;
            linear_function_draw_line(image_buffer, max_row, min_row, k, b, 1);
            if (abs(verge.left_first_point.row - verge.left_inflection.row) < 20)
            {
                judge_island.out_island_flag = true;
            }
        }
        else
        {
            linear_function_draw_line(image_buffer, WANT_START_ROW, ISLAND_WANT_END_ROW, judge_island.right_type4_k, judge_island.right_type4_b, 1);
        }
        if (judge_island.out_island_flag == true) // 寻找尖点
        {
            static uint8_t righth4_shangjiandian_row = 0;
            static uint8_t righth4_shangjiandian_column = 0;
            static bool righth4_shangjiandian_flag = false;
            // 寻找尖点
            if (righth4_shangjiandian_flag == false)
            {
                int16_t max_row = limit_value((WANT_START_ROW - 20), WANT_START_ROW, ISLAND_WANT_END_ROW);
                int16_t min_row = ISLAND_WANT_END_ROW;
                int16_t max_column = limit_value((verge.left[verge.left_last_point.row].column + 3 * judge_island.range_column), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
                int16_t min_column = limit_value((verge.left[verge.left_last_point.row].column + 5), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
                righth4_shangjiandian_flag = island_search_right_point(max_row, min_row, max_column, min_column, &righth4_shangjiandian_row, &righth4_shangjiandian_column);
            }
            else
            {
                int16_t max_row = limit_value((righth4_shangjiandian_row + judge_island.range_row), WANT_START_ROW, righth4_shangjiandian_row);
                int16_t min_row = limit_value((righth4_shangjiandian_row - judge_island.range_row), righth4_shangjiandian_row, WANT_END_ROW);
                int16_t max_column = limit_value((righth4_shangjiandian_column + judge_island.range_column), RIGHT_BOUNDARY_COLUMN, righth4_shangjiandian_column);
                int16_t min_column = limit_value((righth4_shangjiandian_column - judge_island.range_column), righth4_shangjiandian_column, LEFT_BOUNDARY_COLUMN);
                righth4_shangjiandian_flag = island_search_right_point(max_row, min_row, max_column, min_column, &righth4_shangjiandian_row, &righth4_shangjiandian_column);
            }
            if (judge_island.out_island_flag == true && verge.left_first_point.row >= ISLAND_WANT_START_ROW
                && righth4_shangjiandian_row > (ISLAND_WANT_END_ROW + 5) && righth4_shangjiandian_column < (RIGHT_BOUNDARY_COLUMN - 8) // (40, 120)
                && righth4_shangjiandian_column > (START_MIDDLE_COLUMN + 20))
            {
                judge_island.out_island_flag = false;
                max_row = 0;
                min_row = 0;
                righth4_shangjiandian_row = 0;
                righth4_shangjiandian_column = 0;
                righth4_shangjiandian_flag = false;
                judge_island.right_type4_k = 0.0;
                judge_island.right_type4_b = 0.0;
                judge_island.right_island_type = 5;
            }
        }
        // 更新边界终点
        verge.left_last_point.row = ISLAND_WANT_END_ROW;
        verge.left_last_point.column = verge.left[ISLAND_WANT_END_ROW].column;
        verge.left_last_point.column = limit_value(verge.left_last_point.column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        verge.left_last_point.flag = 1;
        for (uint8_t rrow = WANT_START_ROW; rrow >= WANT_END_ROW; rrow--) // 清除右边界, 切换为单边扫线
        {
            verge.right[rrow].column = RIGHT_BOUNDARY_COLUMN;
            verge.right[rrow].flag = 0;
        }
        if (judge_island.out_island_flag == true && verge.left_inflection.row < (WANT_END_ROW + 20) 
            && verge.left_inflection.column < (RIGHT_BOUNDARY_COLUMN - 8) && verge.left_inflection.column > (START_MIDDLE_COLUMN + 30)
            && abs(verge.left_inflection.column - verge.right_inflection.column) > 8)
        {
            judge_island.out_island_flag = false;
            max_row = 0;
            min_row = 0;
            judge_island.right_type4_k = 0.0;
            judge_island.right_type4_b = 0.0;
            judge_island.right_island_type = 5;
        }
    }
    // 防止再次进入环岛
    if (judge_island.right_island_type == 5)
    {
        static uint8_t righth5_shangjiandian_row = 0;
        static uint8_t righth5_shangjiandian_column = 0;
        static bool righth5_shangjiandian_flag = false;
        // 寻找尖点
        if (righth5_shangjiandian_flag == false)
        {
            int16_t max_row = limit_value((verge.left_last_point.row + (3 * judge_island.range_row)), WANT_START_ROW, verge.left_last_point.row);
            int16_t min_row = verge.left_last_point.row;
            int16_t max_column = limit_value((verge.left[verge.left_last_point.row].column + 4 * judge_island.range_column), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
            int16_t min_column = limit_value((verge.left[verge.left_last_point.row].column + 5), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
            righth5_shangjiandian_flag = island_search_right_point(max_row, min_row, max_column, min_column, &righth5_shangjiandian_row, &righth5_shangjiandian_column);
        }
        else
        {
            int16_t max_row = limit_value((righth5_shangjiandian_row + judge_island.range_row), WANT_START_ROW, righth5_shangjiandian_row);
            int16_t min_row = limit_value((righth5_shangjiandian_row - judge_island.range_row), righth5_shangjiandian_row, WANT_END_ROW);
            int16_t max_column = limit_value((righth5_shangjiandian_column + judge_island.range_column), RIGHT_BOUNDARY_COLUMN, righth5_shangjiandian_column);
            int16_t min_column = limit_value((righth5_shangjiandian_column - judge_island.range_column), righth5_shangjiandian_column, LEFT_BOUNDARY_COLUMN);
            righth5_shangjiandian_flag = island_search_right_point(max_row, min_row, max_column, min_column, &righth5_shangjiandian_row, &righth5_shangjiandian_column);
        }
        if (righth5_shangjiandian_flag == true)
        {
            k = (RIGHT_BOUNDARY_COLUMN - righth5_shangjiandian_column) * 1.0f/(WANT_START_ROW - (righth5_shangjiandian_row));
            b = RIGHT_BOUNDARY_COLUMN - k * WANT_START_ROW;
            linear_function_draw_line(image_buffer, WANT_START_ROW, (righth5_shangjiandian_row - 1), k, b, 2);
            // 更新边界终点
            verge.right_last_point.row = (righth5_shangjiandian_row - 1);
            verge.right_last_point.column = verge.right[(righth5_shangjiandian_row - 1)].column;
            verge.right_last_point.column = limit_value(verge.right_last_point.column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
            verge.right_last_point.flag = 1;
        }
        if (verge.left_first_point.flag == 1 && verge.right_first_point.flag == 1
            && verge.left_first_point.row > ISLAND_BREAK_START_ROW && verge.right_first_point.row > ISLAND_BREAK_START_ROW
            && verge.left_lose_line.row < ISLAND_BREAK_END_ROW && verge.right_lose_line.row < ISLAND_BREAK_END_ROW)
        {
            gyro_element.island = 0;
            righth5_shangjiandian_row = 0;
            righth5_shangjiandian_column = 0;
            righth5_shangjiandian_flag = false;
            judge_island.right_island_type = 0;
            element_cooldown.island_cooldown = 50; // 完成右环岛后设置冷却时间
        }
    }
}
//=================================================== 环岛 =================================================

//=================================================== 直道 =================================================
void search_straight_way(void)
{
    // 清除长直道
    if (judge_straight.long_straight_flag == true
        && (verge.left_last_point.row > LONG_STRAIGHT_ROW || verge.right_last_point.row > LONG_STRAIGHT_ROW))
    {
        judge_straight.long_straight_flag = false;
    }
    // 清除短直道
    if (judge_straight.short_straight_flag == true
        && (verge.left_last_point.row > SHORT_STRAIGHT_ROW || verge.right_last_point.row > SHORT_STRAIGHT_ROW))
    {
        judge_straight.short_straight_flag = false;
    }
    //  长直道判断 
    {
        // 边界有效性检查
        if (verge.left[LONG_STRAIGHT_ROW].flag == 0 || verge.left[STRAIGHT_ROW].flag == 0
            || verge.right[LONG_STRAIGHT_ROW].flag == 0 || verge.right[STRAIGHT_ROW].flag == 0)
        {
            judge_straight.long_straight_flag = false;
        }
        else
        {
            // 多点宽度收缩率一致性检查
            uint8_t sample_row[] = {STRAIGHT_ROW, 70, 60, LONG_STRAIGHT_ROW};
            float rate_min = 999.0f, rate_max = 0.0f;
            bool width_valid = true;
            for (int16_t i = 0; i < (int16_t)(sizeof(sample_row) / sizeof(sample_row[0])); i++)
            {
                if (verge.left[sample_row[i]].flag == 0 || verge.right[sample_row[i]].flag == 0)
                {
                    width_valid = false;
                    break;
                }
                if (i < (int16_t)(sizeof(sample_row) / sizeof(sample_row[0])) - 1)
                {
                    int16_t w1 = verge.right[sample_row[i]].column - verge.left[sample_row[i]].column;
                    int16_t w2 = verge.right[sample_row[i + 1]].column - verge.left[sample_row[i + 1]].column;
                    int16_t dr = sample_row[i] - sample_row[i + 1];
                    float rate = (float)(w1 - w2) / (float)dr;
                    if (rate < rate_min) // 寻找最小收缩率
                    {
                        rate_min = rate;
                    }
                    if (rate > rate_max) // 寻找最大收缩率
                    {
                        rate_max = rate;
                    }
                }
            }
            width_valid = width_valid && (rate_max - rate_min <= STRAIGHT_RATE_DELTA);
            // 中线偏移检查
            int16_t straight_middle_offset = (verge.left[STRAIGHT_ROW].column + verge.right[STRAIGHT_ROW].column) / 2;
            bool middle_valid = (abs(straight_middle_offset - START_MIDDLE_COLUMN) <= STRAIGHT_COLUMN_OFFSET);
            // 起点
            bool first_point_valid = (verge.left_first_point.row >= STRAIGHT_ROW) && (verge.right_first_point.row >= STRAIGHT_ROW);
            // 终点
            bool last_point_valid = (verge.left_last_point.row <= LONG_STRAIGHT_ROW) && (verge.right_last_point.row <= LONG_STRAIGHT_ROW);
            if (width_valid && middle_valid && first_point_valid && last_point_valid)
            {
                judge_straight.long_straight_flag = true;
                judge_straight.short_straight_flag = false;
                return;
            }
            else
            {
                judge_straight.long_straight_flag = false;
            }
        }
    }
    // 短直道判断
    {
        judge_straight.long_straight_flag = false;
        // 边界有效性检查
        if (verge.left[SHORT_STRAIGHT_ROW].flag == 0 || verge.left[STRAIGHT_ROW].flag == 0
            || verge.right[SHORT_STRAIGHT_ROW].flag == 0 || verge.right[STRAIGHT_ROW].flag == 0)
        {
            judge_straight.short_straight_flag = false;
        }
        else
        {
            // 多点宽度收缩率一致性检查
            uint8_t sample_row[] = {STRAIGHT_ROW, 72, 64, SHORT_STRAIGHT_ROW};
            float rate_min = 999.0f, rate_max = 0.0f;
            bool width_valid = true;
            for (int16_t i = 0; i < (int16_t)(sizeof(sample_row) / sizeof(sample_row[0])); i++)
            {
                if (verge.left[sample_row[i]].flag == 0 || verge.right[sample_row[i]].flag == 0)
                {
                    width_valid = false;
                    break;
                }
                if (i < (int16_t)(sizeof(sample_row) / sizeof(sample_row[0])) - 1)
                {
                    int16_t w1 = verge.right[sample_row[i]].column - verge.left[sample_row[i]].column;
                    int16_t w2 = verge.right[sample_row[i + 1]].column - verge.left[sample_row[i + 1]].column;
                    int16_t dr = sample_row[i] - sample_row[i + 1];
                    float rate = (float)(w1 - w2) / (float)dr;
                    if (rate < rate_min) // 寻找最小收缩率
                    {
                        rate_min = rate;
                    }
                    if (rate > rate_max) // 寻找最大收缩率
                    {
                        rate_max = rate;
                    }
                }
            }
            width_valid = width_valid && (rate_max - rate_min <= STRAIGHT_RATE_DELTA);
            // 中线偏移检查
            int16_t straight_middle_offset = (verge.left[STRAIGHT_ROW].column + verge.right[STRAIGHT_ROW].column) / 2;
            bool mid_valid = (abs(straight_middle_offset - START_MIDDLE_COLUMN) <= STRAIGHT_COLUMN_OFFSET);
            // 终点
            bool last_point_valid = (verge.left_last_point.row <= SHORT_STRAIGHT_ROW) && (verge.right_last_point.row <= SHORT_STRAIGHT_ROW);
            if (width_valid && mid_valid && last_point_valid)
            {
                judge_straight.short_straight_flag = true;
            }
            else
            {
                judge_straight.short_straight_flag = false;
            }
        }
    }
}
//=================================================== 直道 =================================================

//=================================================== 调试 =================================================
/**
 * @brief 判断元素
 * @param void
 * @return void
 * @note 判断元素，包括斑马线、坡道、避障、环岛、十字路口
 * @author YuYu
 */
void judge_element(void)
{
    /************************************************************
     *   元素判断顺序
     *   斑马线 -> 十字路口 -> 坡道 -> 避障 -> 环岛 -> 直道
     *   已有元素判断时不进行其余元素判断，降低元素判断之间的干扰，直道除外(十字补线之后可以当作直道)
     *
     *   绕行期间（turn_flag / return_flag）：
     *   不判断斑马线、避障、直道、坡道
     ************************************************************/
    if (integral_limit_flag == 1)
    {
        // 绕行状态不判断某些元素防止误判
        bool detour_state = (model_control.turn_flag == true || model_control.return_flag == true);
        // 元素判断
        if (judge_crossroad.cross_flag == false && judge_crossroad.cross_left_flag == false && judge_crossroad.cross_right_flag == false
            && judge_ramp.flag == false
            && judge_roadblock.left_roadblock_flag == false && judge_roadblock.right_roadblock_flag == false
            && judge_island.left_island_type == 0 && judge_island.right_island_type == 0
            && !detour_state
            )
        {
            search_zebra_line(); // 搜索斑马线
        }
        if (judge_zebra_line.flag != 2
            && judge_ramp.flag == false
            && judge_roadblock.left_roadblock_flag == false && judge_roadblock.right_roadblock_flag == false
            && judge_island.left_island_type == 0 && judge_island.right_island_type == 0
            && !detour_state
            )
        {
            search_cross_road(); // 搜索十字路口
        }
        if (judge_zebra_line.flag != 2
            && judge_crossroad.cross_flag == false && judge_crossroad.cross_left_flag == false && judge_crossroad.cross_right_flag == false
            && judge_roadblock.left_roadblock_flag == false && judge_roadblock.right_roadblock_flag == false
            && judge_island.left_island_type == 0 && judge_island.right_island_type == 0
            && !detour_state
            )
        {
            search_ramp(); // 搜索坡道
        }
        if (judge_zebra_line.flag != 2
            && judge_crossroad.cross_flag == false && judge_crossroad.cross_left_flag == false && judge_crossroad.cross_right_flag == false
            && judge_ramp.flag == false
            && judge_island.left_island_type == 0 && judge_island.right_island_type == 0
            && !detour_state
            )
        {
            search_roadblock(); // 搜索避障
        }
        if (judge_zebra_line.flag != 2
            && judge_crossroad.cross_flag == false && judge_crossroad.cross_left_flag == false && judge_crossroad.cross_right_flag == false
            && judge_ramp.flag == false
            && judge_roadblock.left_roadblock_flag == false && judge_roadblock.right_roadblock_flag == false
            && judge_island.right_island_type == 0
            )
        {
            search_left_island(); // 搜索左环岛
        }
        if (judge_zebra_line.flag != 2
            && judge_crossroad.cross_flag == false && judge_crossroad.cross_left_flag == false && judge_crossroad.cross_right_flag == false
            && judge_ramp.flag == false
            && judge_roadblock.left_roadblock_flag == false && judge_roadblock.right_roadblock_flag == false
            && judge_island.left_island_type == 0
            )
        {
            search_right_island(); // 搜索右环岛
        }
        if (judge_zebra_line.flag != 2
            && judge_ramp.flag == false
            && judge_roadblock.left_roadblock_flag == false && judge_roadblock.right_roadblock_flag == false
            && judge_island.left_island_type == 0 && judge_island.right_island_type == 0
            )
        {
            // search_straight_way(); // 判断直道
        }
    }
    element_reminder();
}

/**
 * @brief 元素提醒
 * @param void
 * @return void
 * @note 元素提醒，用于提醒元素
 * @author YuYu
 */
void element_reminder(void)
{
    // 识别元素
    if (judge_crossroad.cross_flag && !last_cross_flag)
    {
        printf("\033[1;34m[ELEMENT] CROSS ROAD.\033[0m\r\n");
        beep.set_level(1);
        last_cross_flag = true;
    }
    else if (judge_crossroad.cross_left_flag && !last_cross_left_flag)
    {
        printf("\033[1;34m[ELEMENT] LEFT_CROSS_ROAD.\033[0m\r\n");
        beep.set_level(1);
        last_cross_left_flag = true;
    }
    else if (judge_crossroad.cross_right_flag && !last_cross_right_flag)
    {
        printf("\033[1;34m[ELEMENT] RIGHT_CROSS_ROAD.\033[0m\r\n");
        beep.set_level(1);  
        last_cross_right_flag = true;
    }
    else if (judge_island.left_island_type != 0 && judge_island.left_island_type != last_left_island_type)
    {
        printf("\033[1;34m[ELEMENT] LEFT_ISLAND_TYPE = %d.\033[0m\r\n", judge_island.left_island_type);
        beep.set_level(1);
        last_left_island_type = judge_island.left_island_type;
    }
    else if (judge_island.right_island_type != 0 && judge_island.right_island_type != last_right_island_type)
    {
        printf("\033[1;34m[ELEMENT] RIGHT_ISLAND_TYPE = %d.\033[0m\r\n", judge_island.right_island_type);
        beep.set_level(1);
        last_right_island_type = judge_island.right_island_type;
    }
    else if (judge_zebra_line.flag == 2 && judge_zebra_line.flag != last_zebra_line_flag)
    {
        printf("\033[1;34m[ELEMENT] ZEBRA_LINE.\033[0m\r\n");
        printf("\033[1;34m[MANBA] 你问我为什么? What can I say? 周润 out!\033[0m\r\n");
        last_zebra_line_flag = judge_zebra_line.flag;
    }
    else if (judge_roadblock.left_roadblock_flag && !last_left_roadblock_flag)
    {
        printf("\033[1;34m[ELEMENT] LEFT_ROADBLOCK.\033[0m\r\n");
        beep.set_level(1);
        last_left_roadblock_flag = true;
    }
    else if (judge_roadblock.right_roadblock_flag && !last_right_roadblock_flag)
    {
        printf("\033[1;34m[ELEMENT] RIGHT_ROADBLOCK.\033[0m\r\n");
        beep.set_level(1);
        last_right_roadblock_flag = true;
    }
    else if (judge_ramp.flag && !last_ramp_flag)
    {
        printf("\033[1;34m[ELEMENT] RAMP.\033[0m\r\n");
        beep.set_level(1);
        last_ramp_flag = true;
    }
    // 状态重置 & 关闭蜂鸣器
    if (!judge_crossroad.cross_flag && !judge_crossroad.cross_left_flag && !judge_crossroad.cross_right_flag
        && judge_island.left_island_type == 0 && judge_island.right_island_type == 0
        && judge_zebra_line.flag != 2 && !judge_roadblock.left_roadblock_flag
        && !judge_roadblock.right_roadblock_flag && !judge_ramp.flag)
    {
        last_cross_flag = false;
        last_cross_left_flag = false;
        last_cross_right_flag = false;
        last_left_island_type = 0;
        last_right_island_type = 0;
        last_zebra_line_flag = 0;
        last_left_roadblock_flag = false;
        last_right_roadblock_flag = false;
        last_ramp_flag = false;
        beep.set_level(0);
    }
}
//=================================================== 调试 =================================================
