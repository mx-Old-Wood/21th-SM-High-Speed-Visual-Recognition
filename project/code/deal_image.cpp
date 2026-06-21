#include "deal_image.h"

// 基础循迹
uint8_t want_start_row = WANT_START_ROW;
uint8_t want_end_row   = WANT_END_ROW;
uint8_t longest_white_column1;
uint8_t longest_white_row1;
uint8_t longest_white_column2;
uint8_t longest_white_row2;
// 元素
struct cooldown   element_cooldown = {0};
struct crossroad  judge_crossroad  = {0};
struct zebra_line judge_zebra_line = {0};
struct roadblock  judge_roadblock  = {0};
struct ramp       judge_ramp       = {0};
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
};
// 直道
struct straight judge_straight = {0};
// 元素状态变量，用于跟踪上一次的状态
zf_driver_gpio  beep(BEEP_PATH, O_RDWR);
static bool     last_cross_flag;
static bool     last_cross_left_flag;
static bool     last_cross_right_flag;
static uint8_t  last_left_island_type;
static uint8_t  last_right_island_type;
static uint8_t  last_zebra_line_flag;
static bool     last_left_roadblock_flag;
static bool     last_right_roadblock_flag;
static bool     last_ramp_flag;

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
    // 起点 / 终点
    verge.left_first_point  = (struct boundary_element){WANT_START_ROW, LEFT_BOUNDARY_COLUMN,  0};
    verge.right_first_point = (struct boundary_element){WANT_START_ROW, RIGHT_BOUNDARY_COLUMN, 0};
    verge.left_last_point   = (struct boundary_element){WANT_START_ROW, LEFT_BOUNDARY_COLUMN,  0};
    verge.right_last_point  = (struct boundary_element){WANT_START_ROW, RIGHT_BOUNDARY_COLUMN, 0};
    // 中线终点
    center.middle_end_row = WANT_START_ROW;
    // 拐点 / 丢线
    verge.left_inflection  = (struct boundary_element){WANT_END_ROW, LEFT_BOUNDARY_COLUMN,  0};
    verge.right_inflection = (struct boundary_element){WANT_END_ROW, RIGHT_BOUNDARY_COLUMN, 0};
    verge.left_lose_line   = (struct boundary_element){WANT_END_ROW, LEFT_BOUNDARY_COLUMN,  0};
    verge.right_lose_line  = (struct boundary_element){WANT_END_ROW, RIGHT_BOUNDARY_COLUMN, 0};
    // 最长白列
    longest_white_column.column = START_MIDDLE_COLUMN;
    longest_white_column.row    = WANT_START_ROW;
    longest_white_column1 = longest_white_column2 = START_MIDDLE_COLUMN;
    longest_white_row1    = longest_white_row2    = WANT_START_ROW;
    // 初始化边界数组
    for (uint8_t row = WANT_START_ROW; row >= WANT_END_ROW; row--)
    {
        verge.left[row]   = (struct boundary_element){row, LEFT_BOUNDARY_COLUMN,  0};
        verge.right[row]  = (struct boundary_element){row, RIGHT_BOUNDARY_COLUMN, 0};
        center.middle[row] = (struct boundary_element){row, START_MIDDLE_COLUMN,  0};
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
    uint8_t boundary_column = (type == 1) ? LEFT_BOUNDARY_COLUMN : RIGHT_BOUNDARY_COLUMN;
    search_edge_t search_edge = (type == 1) ? search_left_edge : search_right_edge;
    int8_t dir_sign = (type == 1) ? 1 : -1;
    uint8_t row;
    uint8_t point_count = 0, lose_count = 0;
    uint8_t forecast_column;
    // 搜索起始行
    search_edge(want_start_row, first_point->column, boundary_column);
    // 从下往上扫描，找到连续 7 个有效行作为 first_point
    for (row = (want_start_row - 1); row >= want_end_row; row--)
    {
        search_edge(row, first_point->column, boundary_column);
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
        search_edge(row, forecast_column + dir_sign * RANGE_COLUMN, forecast_column - dir_sign * RANGE_COLUMN);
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
            lose_line->flag = 1;
            break;
        }
    }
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

/**
 * @brief 单侧最长白列搜索
 * @param start_column 起始列
 * @param end_column 结束列
 * @param best_col 输出最佳列
 * @param best_row 输出最佳行
 * @return void
 * @note 从 start_column 扫描到 end_column，找到最短有效白列
 * @author YuYu
 */
static void find_longest_white_side(uint8_t start_column, uint8_t end_column, uint8_t *best_col, uint8_t *best_row)
{
    for (uint8_t col = start_column; col + 5 < end_column; col += 5)
    {
        search_longest_row(WANT_START_ROW, WANT_END_ROW, col);
        if (longest_white_column.down[col].row < *best_row && longest_white_column.down[col].row >= WANT_END_ROW)
        {
            *best_col = col;
            *best_row = longest_white_column.down[col].row;
        }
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
    search_edge_init();
    // 设置起始搜索列
    verge.left_first_point.column  = START_MIDDLE_COLUMN - 20;
    verge.right_first_point.column = START_MIDDLE_COLUMN + 20;
    // 寻找起点
    search_left_edge (WANT_START_ROW, verge.left_first_point.column,  LEFT_BOUNDARY_COLUMN);
    search_right_edge(WANT_START_ROW, verge.right_first_point.column, RIGHT_BOUNDARY_COLUMN);
    // 限制寻找最长白列的范围
    uint16_t track_center = verge.right[WANT_START_ROW].column + verge.left[WANT_START_ROW].column;
    uint8_t right_search_start = (verge.left[WANT_START_ROW].column < LEFT_BOUNDARY_COLUMN + 8) ? LEFT_BOUNDARY_COLUMN : (uint8_t)(track_center / 4);
    uint8_t left_search_end = (verge.right[WANT_START_ROW].column > RIGHT_BOUNDARY_COLUMN - 8) ? RIGHT_BOUNDARY_COLUMN : (uint8_t)(track_center * 3 / 4);
    // 寻找最长白列（左右各扫一侧，取白列最短者）
    find_longest_white_side(verge.left[WANT_START_ROW].column,  left_search_end,   &longest_white_column1, &longest_white_row1);
    find_longest_white_side(right_search_start, verge.right[WANT_START_ROW].column, &longest_white_column2, &longest_white_row2);
    longest_white_column.column = (uint8_t)((longest_white_column1 + longest_white_column2) / 2.0f + 0.5f);
    longest_white_column.row    = (uint8_t)find_min(longest_white_row1, longest_white_row2);
    // 只在找到有效白列时才更新结束行
    if (longest_white_column.column >= LEFT_BOUNDARY_COLUMN && longest_white_column.column <= RIGHT_BOUNDARY_COLUMN
        && longest_white_column.row <= WANT_START_ROW && longest_white_column.row >= WANT_END_ROW)
    {
        want_end_row = (uint8_t)limit_value(longest_white_column.row, LONGEST_END_ROW, WANT_END_ROW);
        verge.left_first_point.column = verge.right_first_point.column = longest_white_column.column;
    }
    /**************************************** find left & right edge ****************************************/
    search_single_edge(1);
    search_single_edge(2);
    /**************************************** search line error ****************************************/
    search_line_error();
    /**************************************** find inflection ****************************************/
    search_left_inflection (verge.left_first_point.row,  verge.left_last_point.row);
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
    // 左/右边界偏离中线过远则清除
    for (uint8_t lrow = verge.left_first_point.row; lrow >= want_end_row; lrow--)
        if (verge.left[lrow].flag == 1 && verge.left[lrow].column > longest_white_column.column + 20)
            verge.left[lrow] = (struct boundary_element){lrow, LEFT_BOUNDARY_COLUMN, 0};
    for (uint8_t rrow = verge.right_first_point.row; rrow >= want_end_row; rrow--)
        if (verge.right[rrow].flag == 1 && verge.right[rrow].column < longest_white_column.column - 20)
            verge.right[rrow] = (struct boundary_element){rrow, RIGHT_BOUNDARY_COLUMN, 0};
    // 左右边界互斥校验：同一行内左列 ≥ 右列则清除越界侧
    for (uint8_t row = WANT_START_ROW; row >= want_end_row; row--)
    {
        if (verge.left[row].flag == 1 && verge.right[row].flag == 1 && verge.left[row].column >= verge.right[row].column)
        {
            if (verge.left[row].column > longest_white_column.column)
                verge.left[row]  = (struct boundary_element){row, LEFT_BOUNDARY_COLUMN,  0};
            if (verge.right[row].column < longest_white_column.column)
                verge.right[row] = (struct boundary_element){row, RIGHT_BOUNDARY_COLUMN, 0};
        }
    }
}
//=================================================== 基础循迹 =================================================

//=================================================== 十字 =================================================
/**
 * @brief 水平方向像素扫描（内部实现）
 * @param row 当前行
 * @param start_col 起始列
 * @param end_col 结束列
 * @param step 扫描步进方向（-1:左, +1:右）
 * @param color 目标像素颜色
 * @param threshold 阈值
 * @return 目标像素数量
 * @note 从 start_col 向 end_col 扫描，目标像素达到阈值立即返回
 * @author YuYu
 */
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

/**
 * @brief 左拐点上方白像素扫描
 * @param row 当前行
 * @param start_col 起始列
 * @param end_col 结束列
 * @param threshold 白像素阈值
 * @return 白像素数量
 * @note 从 start_col 向左扫到 end_col，白像素达到阈值立即返回
 * @author YuYu
 */
static inline uint8_t check_left_white(uint8_t row, uint8_t start_col, uint8_t end_col, uint8_t threshold)
{
    return check_horizontal_pixel(row, start_col, end_col, -1, WHITE, threshold);
}

/**
 * @brief 右拐点上方白像素扫描
 * @param row 当前行
 * @param start_col 起始列
 * @param end_col 结束列
 * @param threshold 白像素阈值
 * @return 白像素数量
 * @note 从 start_col 向右扫到 end_col，白像素达到阈值立即返回
 * @author YuYu
 */
static inline uint8_t check_right_white(uint8_t row, uint8_t start_col, uint8_t end_col, uint8_t threshold)
{
    return check_horizontal_pixel(row, start_col, end_col, +1, WHITE, threshold);
}

/**
 * @brief 十字拐点上方白像素3级检测（内部实现）
 * @param inflection_row 拐点行
 * @param inflection_col 拐点列
 * @param dir_sign 检测方向（-1:左, +1:右）
 * @return true 满足阈值, false 不满足
 * @note 在拐点上方3个层级检测白像素是否达到递增阈值
 * @author YuYu
 */
static inline bool crossroad_check_white_side(int16_t inflection_row, int16_t inflection_col, int8_t dir_sign)
{
    uint8_t col = (uint8_t)inflection_col;
    uint8_t end_col = (uint8_t)limit_value(col + dir_sign * 10, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
    return check_horizontal_pixel(inflection_row - 2, col, end_col, dir_sign, WHITE, CROSS_THRESHOLD) >= CROSS_THRESHOLD
        && check_horizontal_pixel(inflection_row - 3, col, end_col, dir_sign, WHITE, CROSS_THRESHOLD + 1) >= (CROSS_THRESHOLD + 1)
        && check_horizontal_pixel(inflection_row - 5, col, end_col, dir_sign, WHITE, CROSS_THRESHOLD + 2) >= (CROSS_THRESHOLD + 2);
}

/**
 * @brief 左拐点上方3级白像素阈值检测
 * @param inflection_row 拐点行
 * @param inflection_col 拐点列
 * @return true 满足阈值, false 不满足
 * @note 在拐点上方3个层级检测左方白像素是否达到递增阈值
 * @author YuYu
 */
static inline bool crossroad_check_left_white(int16_t inflection_row, int16_t inflection_col)
{
    return crossroad_check_white_side(inflection_row, inflection_col, -1);
}

/**
 * @brief 右拐点上方3级白像素阈值检测
 * @param inflection_row 拐点行
 * @param inflection_col 拐点列
 * @return true 满足阈值, false 不满足
 * @note 在拐点上方3个层级检测右方白像素是否达到递增阈值
 * @author YuYu
 */
static inline bool crossroad_check_right_white(int16_t inflection_row, int16_t inflection_col)
{
    return crossroad_check_white_side(inflection_row, inflection_col, +1);
}

/**
 * @brief 左尖点模式检测
 * @param row 当前行
 * @param col 当前列
 * @return true 匹配, false 不匹配
 * @note 检测3×3窗口内左尖点特征模式
 * @author YuYu
 */
static inline bool find_left_sharp_point_row(int16_t row, int16_t col)
{
    return image_buffer[row - 2][col - 2] == BLACK && image_buffer[row - 1][col + 2] == WHITE
        && image_buffer[row][col] == BLACK && image_buffer[row][col + 2] == WHITE
        && image_buffer[row + 1][col - 2] == WHITE && image_buffer[row + 1][col] == WHITE && image_buffer[row + 1][col + 2] == WHITE;
}

/**
 * @brief 右尖点模式检测
 * @param row 当前行
 * @param col 当前列
 * @return true 匹配, false 不匹配
 * @note 检测3×3窗口内右尖点特征模式
 * @author YuYu
 */
static inline bool find_right_sharp_point(int16_t row, int16_t col)
{
    return image_buffer[row - 1][col - 2] == WHITE && image_buffer[row - 2][col + 2] == BLACK
        && image_buffer[row][col - 2] == WHITE && image_buffer[row][col] == BLACK
        && image_buffer[row + 1][col - 2] == WHITE && image_buffer[row + 1][col] == WHITE && image_buffer[row + 1][col + 2] == WHITE;
}

/**
 * @brief 搜索十字尖点
 * @param detect 尖点模式检测函数指针
 * @param max_row/min_row/col_min/col_max 搜索范围
 * @param out_row/out_col 输出尖点坐标
 * @return true 找到, false 未找到
 * @note 从 col_max 向左扫到 col_min，逐行查找尖点模式
 * @author YuYu
 */
typedef bool (*sharp_detect_fn)(int16_t, int16_t);
static inline bool crossroad_search_sharp_point(sharp_detect_fn detect, int16_t max_row, int16_t min_row, int16_t col_min, int16_t col_max, int16_t *out_row, int16_t *out_col)
{
    for (int16_t r = max_row; r >= min_row; r--)
        for (int16_t c = col_max; c >= col_min; c--)
            if (detect(r, c)) { *out_row = r; *out_col = c; return true; }
    return false;
}

/**
 * @brief 寻找左尖点
 * @param max_row 搜索起始行
 * @param min_row 搜索结束行
 * @param col_min 搜索最小列
 * @param col_max 搜索最大列
 * @param out_row 输出尖点行
 * @param out_col 输出尖点列
 * @return true 找到, false 未找到
 * @note 从 col_max 向左扫到 col_min，逐行查找左尖点模式
 * @author YuYu
 */
static inline bool crossroad_search_left_point(int16_t max_row, int16_t min_row, int16_t col_min, int16_t col_max, int16_t *out_row, int16_t *out_col)
{
    return crossroad_search_sharp_point(find_left_sharp_point_row, max_row, min_row, col_min, col_max, out_row, out_col);
}

/**
 * @brief 寻找右尖点
 * @param max_row 搜索起始行
 * @param min_row 搜索结束行
 * @param col_min 搜索最小列
 * @param col_max 搜索最大列
 * @param out_row 输出尖点行
 * @param out_col 输出尖点列
 * @return true 找到, false 未找到
 * @note 从 col_max 向左扫到 col_min，逐行查找右尖点模式
 * @author YuYu
 */
static inline bool crossroad_search_right_point(int16_t max_row, int16_t min_row, int16_t col_min, int16_t col_max, int16_t *out_row, int16_t *out_col)
{
    return crossroad_search_sharp_point(find_right_sharp_point, max_row, min_row, col_min, col_max, out_row, out_col);
}

/**
 * @brief 寻找十字空白高度
 * @param max_row 搜索起始行
 * @param col 搜索列
 * @param inflection_row 拐点行
 * @return 空白高度
 * @note 从 max_row 往上扫到 min_row，找到第一个黑色像素后计算高度
 * @author YuYu
 */
static inline int16_t crossroad_find_blank_height(int16_t max_row, int16_t col, int16_t inflection_row)
{
    int16_t min_row = (WANT_END_ROW + CROSS_RANG_ROW);
    for (int16_t r = max_row; r >= min_row; r--)
        if (image_buffer[r][(uint8_t)col] == BLACK)
            return inflection_row - r;
    return inflection_row;
}

/**
 * @brief 十字补线
 * @param edge 边界数组
 * @param inflection_row 拐点行
 * @param inflection_column 拐点列
 * @param first_row 首个有效行
 * @param sharp_found 是否找到尖点
 * @param sharp_row 尖点行
 * @param sharp_column 尖点列
 * @param deep_threshold 深层阈值
 * @param fallback_offset 回退偏移
 * @param side 边界类型(1:左, 2:右)
 * @return void
 * @note 根据是否找到尖点选择锚点并线性补线
 * @author YuYu
 */
static inline void crossroad_draw_side(struct boundary_element *edge, int16_t inflection_row, int16_t inflection_column, int16_t first_row, bool sharp_found, int16_t sharp_row, int16_t sharp_column, int16_t deep_threshold, int16_t fallback_offset, uint8_t side)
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
    linear_function_draw_line(image_buffer, start_row, (WANT_END_ROW + CROSS_RANG_ROW), k, b, side);
}

/**
 * @brief 更新十字边界终点
 * @param last 边界终点指针
 * @param edge 边界数组指针
 * @return void
 * @note 将边界终点更新为已补线的十字末端位置
 * @author YuYu
 */
static inline void crossroad_update_verge(struct boundary_element *last, struct boundary_element *edge)
{
    last->row = (WANT_END_ROW + CROSS_RANG_ROW);
    last->column = (uint8_t)limit_value(edge[(WANT_END_ROW + CROSS_RANG_ROW)].column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
    last->flag = 1;
}

/**
 * @brief 搜索十字路口
 * @param void
 * @return void
 * @note 搜索十字路口，用于判断是否有十字路口
 * @author YuYu
 */
void search_cross_road(void)
{
    // 正入十字：两侧都恢复才清除
    if (judge_crossroad.cross_flag
        && verge.left_first_point.flag == 1 && verge.right_first_point.flag == 1
        && verge.left_first_point.row > (WANT_START_ROW - 16) && verge.right_first_point.row > (WANT_START_ROW - 16)
        && verge.left_first_point.row != WANT_START_ROW && verge.right_first_point.row != WANT_START_ROW)
        judge_crossroad.cross_flag = false;
    // 左斜入十字：左边恢复即可清除
    if (judge_crossroad.cross_left_flag && verge.left_first_point.flag == 1
        && verge.left_first_point.row > (WANT_START_ROW - 16) && verge.left_first_point.row != WANT_START_ROW)
        judge_crossroad.cross_left_flag = false;
    // 右斜入十字：右边恢复即可清除
    if (judge_crossroad.cross_right_flag && verge.right_first_point.flag == 1
        && verge.right_first_point.row > (WANT_START_ROW - 16) && verge.right_first_point.row != WANT_START_ROW)
        judge_crossroad.cross_right_flag = false;
    // 正入十字
    if ((verge.left_first_point.flag == 1 && verge.right_first_point.flag == 1
        && verge.left_first_point.row > CROSS_START_ROW && verge.right_first_point.row > CROSS_START_ROW
        && verge.left_inflection.row > CROSS_LEFT_INFLECTION && verge.right_inflection.row > CROSS_RIGHT_INFLECTION
        && verge.left_inflection.row <= (WANT_START_ROW - 5) && verge.right_inflection.row <= (WANT_START_ROW - 5)
        && verge.left_inflection.column < (START_MIDDLE_COLUMN + 5) && verge.right_inflection.column > (START_MIDDLE_COLUMN - 5)
        && abs(verge.left_inflection.row - verge.right_inflection.row) < CROSS_INFLECTION_ROW
        && abs(verge.left_inflection.column - verge.right_inflection.column) > CROSS_INFLECTION_COLUMN)
        || judge_crossroad.cross_flag)
    {
        if(((check_left_white((verge.left_inflection.row - 2), verge.left_inflection.column, (uint8_t)limit_value(verge.left_inflection.column - 10, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN), CROSS_THRESHOLD) >= CROSS_THRESHOLD
        && check_left_white((verge.left_inflection.row - 3), verge.left_inflection.column, (uint8_t)limit_value(verge.left_inflection.column - 10, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN), (CROSS_THRESHOLD + 1)) >= (CROSS_THRESHOLD + 1)
        && check_left_white((verge.left_inflection.row - 5), verge.left_inflection.column, (uint8_t)limit_value(verge.left_inflection.column - 10, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN), (CROSS_THRESHOLD + 2)) >= (CROSS_THRESHOLD + 2))
        || (abs(verge.left[(verge.left_first_point.row - 2)].column - verge.left_inflection.column) <= 5 && verge.left_first_point.row > verge.left_inflection.row))
        && ((check_right_white((verge.right_inflection.row - 2), verge.right_inflection.column, (uint8_t)limit_value(verge.right_inflection.column + 10, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN), CROSS_THRESHOLD) >= CROSS_THRESHOLD
        && check_right_white((verge.right_inflection.row - 3), verge.right_inflection.column, (uint8_t)limit_value(verge.right_inflection.column + 10, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN), (CROSS_THRESHOLD + 1)) >= (CROSS_THRESHOLD + 1)
        && check_right_white((verge.right_inflection.row - 5), verge.right_inflection.column, (uint8_t)limit_value(verge.right_inflection.column + 10, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN), (CROSS_THRESHOLD + 2)) >= (CROSS_THRESHOLD + 2))
        || (abs(verge.right[(verge.right_first_point.row - 2)].column - verge.right_inflection.column) <= 5 && verge.right_first_point.row > verge.right_inflection.row)))
            judge_crossroad.cross_flag = true;
        // 寻找十字高度
        int16_t left_max_row = (int16_t)limit_value((verge.left_inflection.row - 5), (WANT_START_ROW - CROSS_RANG_ROW), (WANT_END_ROW + CROSS_RANG_ROW));
        int16_t right_max_row = (int16_t)limit_value((verge.right_inflection.row - 5), (WANT_START_ROW - CROSS_RANG_ROW), (WANT_END_ROW + CROSS_RANG_ROW));
        judge_crossroad.left_blank_height = crossroad_find_blank_height(left_max_row, verge.left_inflection.column, verge.left_inflection.row);
        judge_crossroad.right_blank_height = crossroad_find_blank_height(right_max_row, verge.right_inflection.column, verge.right_inflection.row);
        // 寻找左右尖点
        int16_t left_sharp_point_row = 0, left_sharp_point_column = 0;
        int16_t right_sharp_point_row = 0, right_sharp_point_column = 0;
        // 尖点行上限：从黑色行(拐点-bh)+16搜；若全白到底则兜底用拐点+5，避免搜索窗被压死
        int16_t left_black_row = verge.left_inflection.row - judge_crossroad.left_blank_height;
        int16_t right_black_row = verge.right_inflection.row - judge_crossroad.right_blank_height;
        int16_t find_min_row = (WANT_END_ROW + CROSS_RANG_ROW);
        int16_t find_left_max_row = (int16_t)limit_value((left_black_row + SEARCH_HEIGHT),  (WANT_START_ROW - CROSS_RANG_ROW), (WANT_END_ROW + CROSS_RANG_ROW));
        int16_t find_right_max_row = (int16_t)limit_value((right_black_row + SEARCH_HEIGHT), (WANT_START_ROW - CROSS_RANG_ROW), (WANT_END_ROW + CROSS_RANG_ROW));
        if (find_left_max_row <= find_min_row)  
            find_left_max_row  = (int16_t)limit_value((verge.left_inflection.row + CROSS_RANG_ROW), (WANT_START_ROW - CROSS_RANG_ROW), (WANT_END_ROW + CROSS_RANG_ROW));
        if (find_right_max_row <= find_min_row) 
            find_right_max_row = (int16_t)limit_value((verge.right_inflection.row + CROSS_RANG_ROW), (WANT_START_ROW - CROSS_RANG_ROW), (WANT_END_ROW + CROSS_RANG_ROW));
        // 左尖点
        int16_t find_left_min_col = (int16_t)limit_value((verge.left[(verge.left_first_point.row - 2)].column - 5), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        int16_t find_left_max_col = verge.right[(verge.right_first_point.row - 2)].column - 10;
        // 右尖点
        int16_t find_right_min_col = verge.left[(verge.left_first_point.row - 2)].column + 10;
        int16_t find_right_max_col = (int16_t)limit_value((verge.right[(verge.right_first_point.row - 2)].column + 15), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        bool find_left_sharp = crossroad_search_left_point(find_left_max_row, find_min_row, find_left_min_col, find_left_max_col, &left_sharp_point_row, &left_sharp_point_column);
        bool find_right_sharp = crossroad_search_right_point(find_right_max_row, find_min_row, find_right_min_col, find_right_max_col, &right_sharp_point_row, &right_sharp_point_column);
        crossroad_draw_side(verge.left, verge.left_inflection.row, verge.left_inflection.column, verge.left_first_point.row, find_left_sharp, left_sharp_point_row, left_sharp_point_column, CROSS_LEFT_INFLECTION + 25, +8, 1);
        crossroad_draw_side(verge.right, verge.right_inflection.row, verge.right_inflection.column, verge.right_first_point.row, find_right_sharp, right_sharp_point_row, right_sharp_point_column, CROSS_RIGHT_INFLECTION + 25, -8, 2);
        // 更新边界终点
        crossroad_update_verge(&verge.left_last_point, verge.left);
        crossroad_update_verge(&verge.right_last_point, verge.right);
    }
    // 左斜入十字
    else if ((verge.left_first_point.flag == 1 && (verge.right_first_point.row < CROSS_START_ROW || verge.right_first_point.row == WANT_START_ROW)
        && verge.left_inflection.row > CROSS_LEFT_INFLECTION && verge.left_inflection.column < (START_MIDDLE_COLUMN + 20)
        && verge.left_inflection.column > (LEFT_BOUNDARY_COLUMN + 8)
        && abs(verge.right_last_point.column - verge.right_inflection.column) < CROSS_DIFFER_INFLECTION
        && verge.left[verge.left_last_point.row].column < (verge.left_inflection.column + 6))
        || judge_crossroad.cross_left_flag)
    {
        if (crossroad_check_left_white(verge.left_inflection.row, verge.left_inflection.column))
            judge_crossroad.cross_left_flag = true;
        // 寻找左尖点
        int16_t left_sharp_point_row = 0, left_sharp_point_column = 0;
        int16_t find_max_row = (int16_t)limit_value((verge.left_inflection.row - CROSS_RANG_ROW), (WANT_START_ROW - CROSS_RANG_ROW), (WANT_END_ROW + CROSS_RANG_ROW));
        int16_t find_max_col = verge.right[(verge.right_first_point.row - 2)].column;
        int16_t find_min_col = LEFT_BOUNDARY_COLUMN;
        bool find_left_sharp = crossroad_search_left_point(find_max_row, (WANT_END_ROW + CROSS_RANG_ROW), find_min_col, find_max_col, &left_sharp_point_row, &left_sharp_point_column);
        // 左十字补线
        crossroad_draw_side(verge.left, verge.left_inflection.row, verge.left_inflection.column, verge.left_first_point.row, find_left_sharp, left_sharp_point_row, left_sharp_point_column, CROSS_LEFT_INFLECTION + 25, +8, 1);
        // 更新边界终点
        crossroad_update_verge(&verge.left_last_point, verge.left);
    }
    // 右斜入十字
    else if ((verge.right_first_point.flag == 1 && (verge.left_first_point.row < CROSS_START_ROW || verge.left_first_point.row == WANT_START_ROW)
        && verge.right_inflection.row > CROSS_RIGHT_INFLECTION && verge.right_inflection.column > (START_MIDDLE_COLUMN - 20)
        && verge.right_inflection.column < (RIGHT_BOUNDARY_COLUMN - 8)
        && abs(verge.left_last_point.column - verge.left_inflection.column) < CROSS_DIFFER_INFLECTION
        && verge.right[verge.right_last_point.row].column > (verge.right_inflection.column - 6))
        || judge_crossroad.cross_right_flag)
    {
        if (crossroad_check_right_white(verge.right_inflection.row, verge.right_inflection.column))
            judge_crossroad.cross_right_flag = true;
        // 寻找右尖点：从右边界向左扫到左fp-2列
        int16_t right_sharp_point_row = 0, right_sharp_point_column = 0;
        int16_t find_max_row = (int16_t)limit_value((verge.right_inflection.row - CROSS_RANG_ROW), (WANT_START_ROW - CROSS_RANG_ROW), (WANT_END_ROW + CROSS_RANG_ROW));
        int16_t find_min_col = verge.left[(verge.left_first_point.row - 2)].column;
        int16_t find_max_col = RIGHT_BOUNDARY_COLUMN;
        bool find_right_sharp = crossroad_search_right_point(find_max_row, (WANT_END_ROW + CROSS_RANG_ROW), find_min_col, find_max_col, &right_sharp_point_row, &right_sharp_point_column);
        // 右十字补线
        crossroad_draw_side(verge.right, verge.right_inflection.row, verge.right_inflection.column, verge.right_first_point.row, find_right_sharp, right_sharp_point_row, right_sharp_point_column, CROSS_RIGHT_INFLECTION + 25, -8, 2);
        // 更新边界终点
        crossroad_update_verge(&verge.right_last_point, verge.right);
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
    if (judge_zebra_line.flag != 1)
        return;
    uint8_t i, j;
    uint8_t block_times = 0;
    for (i = ZEBRA_START_ROW; i >= ZEBRA_END_ROW; i--)
    {
        uint8_t black_blocks = 0;
        uint8_t cursor = 0;
        // 左边界到右边界之间寻找黑方块
        for (j = verge.left[i].column + 1; j < verge.right[i].column - 1; j++)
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
        judge_zebra_line.flag = 2;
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
 * @author YuYu
 */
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

/**
 * @brief 左拐点上方黑像素扫描（包装）
 * @note 从 start_col 向右扫到 end_col，黑像素达到阈值立即返回
 */
static inline uint8_t check_left_black(uint8_t row, uint8_t start_col, uint8_t end_col, uint8_t threshold)
{
    return check_horizontal_pixel(row, start_col, end_col, +1, BLACK, threshold);
}

/**
 * @brief 右拐点上方黑像素扫描（包装）
 * @note 从 start_col 向左扫到 end_col，黑像素达到阈值立即返回
 */
static inline uint8_t check_right_black(uint8_t row, uint8_t start_col, uint8_t end_col, uint8_t threshold)
{
    return check_horizontal_pixel(row, start_col, end_col, -1, BLACK, threshold);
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
    if (!judge_roadblock.left_roadblock_flag && !judge_roadblock.right_roadblock_flag)
    {
        // 检测起点
        bool first_point_flag = (verge.left[verge.left_first_point.row].flag == 1 && verge.right[verge.right_first_point.row].flag == 1
            && verge.left_first_point.row > OBSTACLE_START_ROW && verge.right_first_point.row > OBSTACLE_START_ROW);
        // 检测丢线
        bool lose_line_flag = ((judge_roadblock.left_line > OBSTACLE_LOSE_LINE_ROW && verge.left[judge_roadblock.left_line].column < (START_MIDDLE_COLUMN + 5))
            || (judge_roadblock.right_line > OBSTACLE_LOSE_LINE_ROW && verge.right[judge_roadblock.right_line].column > (START_MIDDLE_COLUMN - 5)));
        // 检测终点
        bool last_point_flag = ((verge.left[verge.left_last_point.row].column < (START_MIDDLE_COLUMN + 5) && verge.right[verge.right_last_point.row].column > (START_MIDDLE_COLUMN + 5))
            || (verge.left[verge.left_last_point.row].column < (START_MIDDLE_COLUMN - 5) && verge.right[verge.right_last_point.row].column > (START_MIDDLE_COLUMN - 5)));
        // printf("first_point_flag = %d, lose_line_flag = %d, last_point_flag = %d\n", first_point_flag, lose_line_flag, last_point_flag);
        if (first_point_flag && lose_line_flag && last_point_flag)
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
    else if (judge_roadblock.left_roadblock_flag)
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
            linear_function_draw_line(image_buffer, WANT_START_ROW, verge.right_last_point.row, type2_k, type2_b, 1);
        // 更新边界终点
        verge.left_last_point.row = verge.right_last_point.row;
        verge.left_last_point.column = (uint8_t)limit_value(verge.left[verge.right_last_point.row].column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        verge.left_last_point.flag = 1;
    }
    else if (judge_roadblock.right_roadblock_flag)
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
            linear_function_draw_line(image_buffer, WANT_START_ROW, verge.left_last_point.row, type2_k, type2_b, 2);
        // 更新边界终点
        verge.right_last_point.row = verge.left_last_point.row;
        verge.right_last_point.column = (uint8_t)limit_value(verge.right[verge.left_last_point.row].column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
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
            return;
        // 计算起点到终点宽度
        bool ramp_width_condition = false;
        judge_ramp.left_width = abs(verge.left[(verge.left_last_point.row + 2)].column - verge.left[(verge.left_first_point.row - 2)].column);
        judge_ramp.right_width = abs(verge.right[(verge.right_last_point.row + 2)].column - verge.right[(verge.right_first_point.row - 2)].column);
        if (judge_ramp.left_width < RAMP_STANDER_WIDTH && judge_ramp.right_width < RAMP_STANDER_WIDTH)
            ramp_width_condition = true;
        // 判断起点、终点
        bool ramp_point = (verge.left_first_point.row > RAMP_FIRST_POINT) && (verge.right_first_point.row > RAMP_FIRST_POINT)
                        && (verge.left_last_point.row < RAMP_LAST_POINT) && (verge.right_last_point.row < RAMP_LAST_POINT);
        bool ramp_center = (verge.left[verge.left_last_point.row].column < RAMP_MIDDLE_COLUMN)
                        && (verge.right[verge.right_last_point.row].column > RAMP_MIDDLE_COLUMN);
        if (ramp_times_condition && ramp_width_condition && ramp_point && ramp_center)
            judge_ramp.flag = true;
        // printf("judge_ramp.left_width = %d, judge_ramp.right_width = %d\n", judge_ramp.left_width, judge_ramp.right_width);
        // printf("judge_times = %d\n", judge_times);
        // printf("ramp_times_condition = %d, ramp_width_condition = %d\n", ramp_times_condition, ramp_width_condition);
        // printf("judge_ramp.flag = %d\n", judge_ramp.flag);
    }
    else if (judge_ramp.flag) // 退出坡道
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
 * @brief 搜索环岛尖点
 * @param detect 尖点模式检测函数指针
 * @param col_step 列扫描步进方向（-1:左递减, +1:右递增）
 * @note 逐行逐列扫描，匹配即返回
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

/**
 * @brief 搜索环岛左侧尖点
 * @param max_row/min_row/max_column/min_column 搜索范围
 * @param out_row/out_column 输出尖点坐标
 * @return true 找到, false 未找到
 * @note 从左向右递减搜索左尖点模式
 * @author YuYu
 */
static inline bool island_search_left_point(int16_t max_row, int16_t min_row, int16_t max_column, int16_t min_column, uint8_t *out_row, uint8_t *out_column)
{
    return island_search_sharp_point(find_left_sharp_point_row, max_row, min_row, max_column, min_column, -1, out_row, out_column);
}

/**
 * @brief 搜索环岛右侧尖点
 * @param max_row/min_row/max_column/min_column 搜索范围
 * @param out_row/out_column 输出尖点坐标
 * @return true 找到, false 未找到
 * @note 从右向左递增搜索右尖点模式
 * @author YuYu
 */
static inline bool island_search_right_point(int16_t max_row, int16_t min_row, int16_t max_column, int16_t min_column, uint8_t *out_row, uint8_t *out_column)
{
    return island_search_sharp_point(find_right_sharp_point, max_row, min_row, min_column, max_column, +1, out_row, out_column);
}

/**
 * @brief 更新环岛边界终点
 * @param last 终点指针
 * @param edge 边界数组
 * @param row 行号
 * @note 将 last_point 更新为指定行的边界值
 * @author YuYu
 */
static inline void island_update_verge(struct boundary_element *last, struct boundary_element *edge, uint8_t row)
{
    last->row = row;
    last->column = (uint8_t)limit_value(edge[row].column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
    last->flag = 1;
}

/**
 * @brief 清除单侧边界
 * @param edge 边界数组
 * @param boundary_col 边界默认列
 * @note 将 WANT_START_ROW ~ WANT_END_ROW 的边界全部归零
 * @author YuYu
 */
static inline void island_clear_edge(struct boundary_element *edge, uint8_t boundary_col)
{
    for (uint8_t row = WANT_START_ROW; row >= WANT_END_ROW; row--)
        edge[row] = (struct boundary_element){row, boundary_col, 1};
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
        // 起点、丢线、结束、拐点
        bool first_point_flag = (verge.left_first_point.flag == 1 && verge.right_first_point.flag == 1
            && verge.left_first_point.row > ISLAND_FIRST_ROW && verge.right_first_point.row > ISLAND_FIRST_ROW);
        bool lose_line_flag = (verge.left_lose_line.flag == 1 && verge.right_lose_line.flag == 0
            && verge.left_lose_line.row > ISLAND_LOSE_LINE && verge.right_lose_line.row < ISLAND_LOSE_LINE);
        bool last_point_flag = (verge.left_last_point.row > ISLAND_LAST_ROW && verge.right_last_point.row < ISLAND_LAST_ROW
            && verge.left[verge.left_last_point.row].column < (START_MIDDLE_COLUMN - 5) && verge.right[verge.right_last_point.row].column > (START_MIDDLE_COLUMN - 5));
        uint8_t scan_start_col = verge.left_inflection.column;
        uint8_t scan_end_col = (uint8_t)limit_value((scan_start_col - 6), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        bool inflection_flag = (verge.left_inflection.row > ISLAND_INFLECTION_ROW && verge.right_inflection.row < ISLAND_INFLECTION_ROW
            && (check_left_white((verge.left_inflection.row - 2), scan_start_col, scan_end_col, ISLAND_THRESHOLD) >= ISLAND_THRESHOLD)
            && (check_left_white((verge.left_inflection.row - 3), scan_start_col, scan_end_col, (ISLAND_THRESHOLD + 1)) >= (ISLAND_THRESHOLD + 1))
            && (check_left_white((verge.left_inflection.row - 5), scan_start_col, scan_end_col, (ISLAND_THRESHOLD + 2)) >= (ISLAND_THRESHOLD + 2)));
        // printf("first_point_flag = %d, lose_line_flag = %d, last_point_flag = %d, inflection_flag = %d\n", first_point_flag, lose_line_flag, last_point_flag, inflection_flag);
        if (first_point_flag && last_point_flag && lose_line_flag && inflection_flag)
        {
            uint8_t judge_island_column = (verge.left[verge.left_last_point.row].column - 6) < LEFT_BOUNDARY_COLUMN ? LEFT_BOUNDARY_COLUMN: (verge.left[verge.left_last_point.row].column - 6);
            uint8_t white_count = search_black_white_transition(image_buffer, verge.left_last_point.row, WANT_END_ROW, judge_island_column, 1);
            uint8_t black_count = search_black_white_transition(image_buffer, verge.left_last_point.row, WANT_END_ROW, judge_island_column, 2);
            // printf("white_count = %d, black_count = %d\n", white_count, black_count);
            if (white_count >= ISLAND_WHITE_COUNT && black_count >= ISLAND_BLACK_COUNT)
                judge_island.left_island_type = 1;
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
            k = (verge.left_inflection.column - verge.left[(verge.left_first_point.row - 2)].column) * 1.0f/(verge.left_inflection.row - (verge.left_first_point.row - 2));
            b = verge.left_inflection.column - k * verge.left_inflection.row;
            linear_function_draw_line(image_buffer, (verge.left_inflection.row + 2), ISLAND_WANT_END_ROW, k, b, 1);
            if (verge.left_inflection.row > (ISLAND_INFLECTION_ROW + 20) && verge.left[(verge.left_first_point.row - 2)].column < (LEFT_BOUNDARY_COLUMN + 18))
                judge_island.left_type1_flag = true;
        }
        // 更新边界终点
        island_update_verge(&verge.left_last_point, verge.left, ISLAND_WANT_END_ROW);
    }
    // 进入环岛
    if (judge_island.left_island_type == 2)
    {
        static uint8_t lefth2_shangjiandian_row = 0;
        static uint8_t lefth2_shangjiandian_column = 0;
        static bool lefth2_shangjiandian_flag = false;
        // 寻找尖点
        if (lefth2_shangjiandian_flag)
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
        if (lefth2_shangjiandian_flag)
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
            linear_function_draw_line(image_buffer, WANT_START_ROW, ISLAND_WANT_END_ROW, judge_island.left_type2_k, judge_island.left_type2_b, 2);
        // 更新边界终点
        island_update_verge(&verge.right_last_point, verge.right, ISLAND_WANT_END_ROW);
        if (verge.left_inflection.row < (WANT_END_ROW + 20)) // 防止过早入环
            island_clear_edge(verge.left, LEFT_BOUNDARY_COLUMN); // 清除左边界, 切换为单边扫线入环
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
        island_clear_edge(verge.left, (LEFT_BOUNDARY_COLUMN + 8)); // 清除左边界, 切换为单边扫线
        if ((verge.right_inflection.row > (WANT_END_ROW + 20) && verge.right_inflection.column > (START_MIDDLE_COLUMN - 20)
            && image_buffer[verge.right_inflection.row - 2][verge.right_inflection.column] == WHITE
            && image_buffer[verge.right_inflection.row - 3][verge.right_inflection.column] == WHITE
            && fabsf(gyro_element.island) > 120.0f))
            judge_island.left_island_type = 4;
    }
    // 出环岛
    if (judge_island.left_island_type == 4)
    {
        static int16_t max_row = 0;
        static int16_t min_row = 0;
        if (!judge_island.out_island_flag)
        {
            k = ((verge.right_inflection.column - 6) - RIGHT_BOUNDARY_COLUMN) * 1.0f/(verge.right_inflection.row - WANT_START_ROW);
            b = verge.right_inflection.column - k * verge.right_inflection.row;
            judge_island.left_type4_k = k;
            judge_island.left_type4_b = b; 
            max_row = (verge.right_inflection.row + judge_island.range_row) > WANT_START_ROW ? WANT_START_ROW : (verge.right_inflection.row + judge_island.range_row);
            min_row = ISLAND_WANT_END_ROW;
            linear_function_draw_line(image_buffer, max_row, min_row, k, b, 2);
            if (abs(verge.right_first_point.row - verge.right_inflection.row) < 20)
                judge_island.out_island_flag = true;
        }
        else
            linear_function_draw_line(image_buffer, WANT_START_ROW, ISLAND_WANT_END_ROW, judge_island.left_type4_k, judge_island.left_type4_b, 2);
        if (!judge_island.out_island_flag) // 寻找尖点
        {
            static uint8_t lefth4_shangjiandian_row = 0;
            static uint8_t lefth4_shangjiandian_column = 0;
            static bool lefth4_shangjiandian_flag = false;
            // 寻找尖点
            if (lefth4_shangjiandian_flag)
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
            if (judge_island.out_island_flag && verge.right_first_point.row >= ISLAND_WANT_START_ROW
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
        island_update_verge(&verge.right_last_point, verge.right, ISLAND_WANT_END_ROW);
        island_clear_edge(verge.left, LEFT_BOUNDARY_COLUMN); // 清除左边界, 切换为单边扫线
        if ((judge_island.out_island_flag && verge.right_inflection.row < (WANT_END_ROW + 20) 
            && verge.right_inflection.column > (LEFT_BOUNDARY_COLUMN + 8) && verge.right_inflection.column < (START_MIDDLE_COLUMN - 30)
            && abs(verge.left_inflection.column - verge.right_inflection.column) > 8))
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
        if (lefth5_shangjiandian_flag)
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
        if (lefth5_shangjiandian_flag)
        {
            k = (LEFT_BOUNDARY_COLUMN - lefth5_shangjiandian_column) * 1.0f/(WANT_START_ROW - (lefth5_shangjiandian_row));
            b = LEFT_BOUNDARY_COLUMN - k * WANT_START_ROW;
            linear_function_draw_line(image_buffer, WANT_START_ROW, (lefth5_shangjiandian_row - 1), k, b, 1);
            // 更新边界终点
            island_update_verge(&verge.left_last_point, verge.left, lefth5_shangjiandian_row - 1);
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
        // 起点、丢线、结束、拐点
        bool first_point_flag = (verge.left_first_point.flag == 1 && verge.right_first_point.flag == 1
            && verge.left_first_point.row > ISLAND_FIRST_ROW && verge.right_first_point.row > ISLAND_FIRST_ROW);
        bool lose_line_flag = (verge.left_lose_line.flag == 0 && verge.right_lose_line.flag == 1
            && verge.left_lose_line.row < ISLAND_LOSE_LINE && verge.right_lose_line.row > ISLAND_LOSE_LINE);
        bool last_point_flag = (verge.left_last_point.row < ISLAND_LAST_ROW && verge.right_last_point.row > ISLAND_LAST_ROW
            && verge.left[verge.left_last_point.row].column < (START_MIDDLE_COLUMN + 5) && verge.right[verge.right_last_point.row].column > (START_MIDDLE_COLUMN + 5));
        uint8_t scan_start_col = verge.right_inflection.column;
        uint8_t scan_end_col = (uint8_t)limit_value((scan_start_col + 6), RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        bool inflection_flag = (verge.left_inflection.row < ISLAND_INFLECTION_ROW && verge.right_inflection.row > ISLAND_INFLECTION_ROW
            && (check_right_white((verge.right_inflection.row - 2), scan_start_col, scan_end_col, ISLAND_THRESHOLD) >= ISLAND_THRESHOLD)
            && (check_right_white((verge.right_inflection.row - 3), scan_start_col, scan_end_col, (ISLAND_THRESHOLD + 1)) >= (ISLAND_THRESHOLD + 1))
            && (check_right_white((verge.right_inflection.row - 5), scan_start_col, scan_end_col, (ISLAND_THRESHOLD + 2)) >= (ISLAND_THRESHOLD + 2)));
        // printf("first_point_flag = %d, lose_line_flag = %d, last_point_flag = %d, inflection_flag = %d\n", first_point_flag, lose_line_flag, last_point_flag, inflection_flag);
        if (first_point_flag && lose_line_flag && last_point_flag && inflection_flag)
        {
            uint8_t judge_island_column = (verge.right[verge.right_last_point.row].column + 6) > RIGHT_BOUNDARY_COLUMN ? RIGHT_BOUNDARY_COLUMN : (verge.right[verge.right_last_point.row].column + 6);
            uint8_t white_count = search_black_white_transition(image_buffer, verge.right_last_point.row, WANT_END_ROW, judge_island_column, 1);
            uint8_t black_count = search_black_white_transition(image_buffer, verge.right_last_point.row, WANT_END_ROW, judge_island_column, 2);
            // printf("white_count = %d, black_count = %d\n", white_count, black_count);
            if (white_count >= ISLAND_WHITE_COUNT && black_count >= ISLAND_BLACK_COUNT)
                judge_island.right_island_type = 1;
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
            k = (verge.right_inflection.column - verge.right[(verge.right_first_point.row - 2)].column) * 1.0f/(verge.right_inflection.row - (verge.right_first_point.row - 2));
            b = verge.right_inflection.column - k * verge.right_inflection.row;
            linear_function_draw_line(image_buffer, (verge.right_inflection.row + 2), ISLAND_WANT_END_ROW, k, b, 2);
            if (verge.right_inflection.row > (ISLAND_INFLECTION_ROW + 20) && verge.right[verge.right_first_point.row - 2].column > (RIGHT_BOUNDARY_COLUMN - 18))
                judge_island.right_type1_flag = true;
        }
        // 更新边界终点
        island_update_verge(&verge.right_last_point, verge.right, ISLAND_WANT_END_ROW);
    }
    // 进入环岛
    if (judge_island.right_island_type == 2)
    {
        static uint8_t righth2_shangjiandian_row = 0;
        static uint8_t righth2_shangjiandian_column = 0;
        static bool righth2_shangjiandian_flag = false;
        // 寻找尖点
        if (righth2_shangjiandian_flag )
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
        if (righth2_shangjiandian_flag)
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
            linear_function_draw_line(image_buffer, WANT_START_ROW, ISLAND_WANT_END_ROW, judge_island.right_type2_k, judge_island.right_type2_b, 1);
        // 更新边界终点
        island_update_verge(&verge.left_last_point, verge.left, ISLAND_WANT_END_ROW);
        if (verge.left_inflection.row < (WANT_END_ROW + 20))
            island_clear_edge(verge.right, RIGHT_BOUNDARY_COLUMN); // 清除右边界, 切换为单边扫线入环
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
        island_clear_edge(verge.right, (RIGHT_BOUNDARY_COLUMN - 8)); // 清除右边界, 切换为单边扫线
        if ((verge.left_inflection.row > (WANT_END_ROW + 20) && verge.left_inflection.column < (START_MIDDLE_COLUMN + 20)
            && image_buffer[verge.left_inflection.row - 2][verge.left_inflection.column] == WHITE
            && image_buffer[verge.left_inflection.row - 3][verge.left_inflection.column] == WHITE
            && fabsf(gyro_element.island) > 120.0f))
            judge_island.right_island_type = 4;
    }
    // 出环岛
    if (judge_island.right_island_type == 4)
    {
        static int16_t max_row = 0;
        static int16_t min_row = 0;
        if (!judge_island.out_island_flag)
        {
            k = (verge.left_inflection.column - LEFT_BOUNDARY_COLUMN) * 1.0f/(verge.left_inflection.row - WANT_START_ROW);
            b = verge.left_inflection.column - k * verge.left_inflection.row;
            judge_island.right_type4_k = k;
            judge_island.right_type4_b = b;
            max_row = (verge.left_inflection.row + judge_island.range_row) > WANT_START_ROW ? WANT_START_ROW : (verge.left_inflection.row + judge_island.range_row);
            min_row = ISLAND_WANT_END_ROW;
            linear_function_draw_line(image_buffer, max_row, min_row, k, b, 1);
            if (abs(verge.left_first_point.row - verge.left_inflection.row) < 20)
                judge_island.out_island_flag = true;
        }
        else
            linear_function_draw_line(image_buffer, WANT_START_ROW, ISLAND_WANT_END_ROW, judge_island.right_type4_k, judge_island.right_type4_b, 1);
        if (!judge_island.out_island_flag) // 寻找尖点
        {
            static uint8_t righth4_shangjiandian_row = 0;
            static uint8_t righth4_shangjiandian_column = 0;
            static bool righth4_shangjiandian_flag = false;
            // 寻找尖点
            if (righth4_shangjiandian_flag)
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
            if (judge_island.out_island_flag && verge.left_first_point.row >= ISLAND_WANT_START_ROW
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
        island_update_verge(&verge.left_last_point, verge.left, ISLAND_WANT_END_ROW);
        island_clear_edge(verge.right, (RIGHT_BOUNDARY_COLUMN - 8)); // 清除右边界, 切换为单边扫线
        if (judge_island.out_island_flag && verge.left_inflection.row < (WANT_END_ROW + 20)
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
        if (righth5_shangjiandian_flag )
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
        if (righth5_shangjiandian_flag)
        {
            k = (RIGHT_BOUNDARY_COLUMN - righth5_shangjiandian_column) * 1.0f/(WANT_START_ROW - (righth5_shangjiandian_row));
            b = RIGHT_BOUNDARY_COLUMN - k * WANT_START_ROW;
            linear_function_draw_line(image_buffer, WANT_START_ROW, (righth5_shangjiandian_row - 1), k, b, 2);
            // 更新边界终点
            island_update_verge(&verge.right_last_point, verge.right, righth5_shangjiandian_row - 1);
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
/**
 * @brief 直道检测
 * @param sample_rows 采样行数组
 * @param n_samples 采样行数量
 * @param boundary_row 边界检查行（LONG_STRAIGHT_ROW / SHORT_STRAIGHT_ROW）
 * @param check_first_point 是否检查起点有效
 * @return true 判定为直道, false 不满足条件
 * @note 依次检查边界有效性、多点宽度收缩率、中线偏移、起点、终点
 * @author YuYu
 */
static bool check_straight_verge(uint8_t sample_rows[], int16_t n_samples, uint8_t boundary_row, bool check_first_point)
{
    // 边界有效性检查
    if (verge.left[boundary_row].flag == 0 || verge.left[STRAIGHT_ROW].flag == 0
        || verge.right[boundary_row].flag == 0 || verge.right[STRAIGHT_ROW].flag == 0)
        return false;
    // 多点宽度收缩率一致性检查
    float rate_min = 999.0f, rate_max = 0.0f;
    for (int16_t i = 0; i < n_samples; i++)
    {
        if (verge.left[sample_rows[i]].flag == 0 || verge.right[sample_rows[i]].flag == 0)
            return false;
        if (i < n_samples - 1)
        {
            int16_t w1 = verge.right[sample_rows[i]].column - verge.left[sample_rows[i]].column;
            int16_t w2 = verge.right[sample_rows[i + 1]].column - verge.left[sample_rows[i + 1]].column;
            int16_t dr = sample_rows[i] - sample_rows[i + 1];
            float rate = (float)(w1 - w2) / (float)dr;
            if (rate < rate_min) rate_min = rate;
            if (rate > rate_max) rate_max = rate;
        }
    }
    if (rate_max - rate_min > STRAIGHT_RATE_DELTA)
        return false;
    // 中线偏移检查
    int16_t middle_offset = (verge.left[STRAIGHT_ROW].column + verge.right[STRAIGHT_ROW].column) / 2;
    if (abs(middle_offset - START_MIDDLE_COLUMN) > STRAIGHT_COLUMN_OFFSET)
        return false;
    // 起点
    if (check_first_point)
        if (!(verge.left_first_point.row >= STRAIGHT_ROW && verge.right_first_point.row >= STRAIGHT_ROW))
            return false;
    // 终点
    return (verge.left_last_point.row <= boundary_row && verge.right_last_point.row <= boundary_row);
}

/**
 * @brief 搜索直道
 * @param void
 * @return void
 * @note 通过多点宽度收缩率和中线偏移判断长直道和短直道
 * @author YuYu
 */
void search_straight_way(void)
{
    // 清除长直道
    if (judge_straight.long_straight_flag && (verge.left_last_point.row > LONG_STRAIGHT_ROW || verge.right_last_point.row > LONG_STRAIGHT_ROW))
        judge_straight.long_straight_flag = false;
    // 清除短直道
    if (judge_straight.short_straight_flag && (verge.left_last_point.row > SHORT_STRAIGHT_ROW || verge.right_last_point.row > SHORT_STRAIGHT_ROW))
        judge_straight.short_straight_flag = false;
    // 长直道判断
    uint8_t long_samples[] = {STRAIGHT_ROW, STRAIGHT_ROW - 10, STRAIGHT_ROW - 20, LONG_STRAIGHT_ROW};
    if (check_straight_verge(long_samples, 4, LONG_STRAIGHT_ROW, true))
    {
        judge_straight.long_straight_flag = true;
        judge_straight.short_straight_flag = false;
        return;
    }
    judge_straight.long_straight_flag = false;
    // 短直道判断
    judge_straight.long_straight_flag = false;
    uint8_t short_samples[] = {STRAIGHT_ROW, STRAIGHT_ROW - 8, STRAIGHT_ROW - 16, SHORT_STRAIGHT_ROW};
    judge_straight.short_straight_flag = check_straight_verge(short_samples, 4, SHORT_STRAIGHT_ROW, false);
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
        // 预计算公共条件
        bool detour_state = model_control.turn_flag || model_control.return_flag;
        bool no_zebra     = judge_zebra_line.flag != 2;
        bool no_cross     = !judge_crossroad.cross_flag && !judge_crossroad.cross_left_flag && !judge_crossroad.cross_right_flag;
        bool no_ramp      = !judge_ramp.flag;
        bool no_roadblock = !judge_roadblock.left_roadblock_flag && !judge_roadblock.right_roadblock_flag;
        bool no_island    = judge_island.left_island_type == 0 && judge_island.right_island_type == 0;
        // 斑马线（需十字/坡道/避障/环岛均未触发且非绕行）
        if (no_cross && no_ramp && no_roadblock && no_island && !detour_state)
            search_zebra_line();
        // 十字路口（需斑马线未确认、坡道/避障/环岛未触发且非绕行）
        if (no_zebra && no_ramp && no_roadblock && no_island && !detour_state)
            search_cross_road();
        // 坡道（需斑马线未确认、十字/避障/环岛未触发且非绕行）
        // if (no_zebra && no_cross && no_roadblock && no_island && !detour_state)
        //     search_ramp();
        // 避障（需斑马线未确认、十字/坡道/环岛未触发且非绕行）
        if (no_zebra && no_cross && no_ramp && no_island && !detour_state)
            search_roadblock();
        // 左环岛（需斑马线未确认、十字/坡道/避障/右环岛未触发）
        if (no_zebra && no_cross && no_ramp && no_roadblock && judge_island.right_island_type == 0)
            search_left_island();
        // 右环岛（需斑马线未确认、十字/坡道/避障/左环岛未触发）
        if (no_zebra && no_cross && no_ramp && no_roadblock && judge_island.left_island_type == 0)
            search_right_island();
        // 直道（需斑马线未确认、坡道/避障/环岛未触发）
        // if (no_zebra && no_ramp && no_roadblock && no_island)
        //     search_straight_way();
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
    // 元素当前状态
    bool    cur_cross       = judge_crossroad.cross_flag;
    bool    cur_cross_left  = judge_crossroad.cross_left_flag;
    bool    cur_cross_right = judge_crossroad.cross_right_flag;
    uint8_t cur_island_l    = judge_island.left_island_type;
    uint8_t cur_island_r    = judge_island.right_island_type;
    bool    cur_zebra       = (judge_zebra_line.flag == 2);
    bool    cur_roadblock_l = judge_roadblock.left_roadblock_flag;
    bool    cur_roadblock_r = judge_roadblock.right_roadblock_flag;
    bool    cur_ramp        = judge_ramp.flag;
    // 识别元素
    if (cur_cross && !last_cross_flag)
    {
        printf("\033[1;34m[ELEMENT] CROSS ROAD.\033[0m\r\n");
        beep.set_level(1);
        last_cross_flag = true;
    }
    else if (cur_cross_left && !last_cross_left_flag)
    {
        printf("\033[1;34m[ELEMENT] LEFT_CROSS_ROAD.\033[0m\r\n");
        beep.set_level(1);
        last_cross_left_flag = true;
    }
    else if (cur_cross_right && !last_cross_right_flag)
    {
        printf("\033[1;34m[ELEMENT] RIGHT_CROSS_ROAD.\033[0m\r\n");
        beep.set_level(1);
        last_cross_right_flag = true;
    }
    else if (cur_island_l && cur_island_l != last_left_island_type)
    {
        printf("\033[1;34m[ELEMENT] LEFT_ISLAND_TYPE = %d.\033[0m\r\n", cur_island_l);
        beep.set_level(1);
        last_left_island_type = cur_island_l;
    }
    else if (cur_island_r && cur_island_r != last_right_island_type)
    {
        printf("\033[1;34m[ELEMENT] RIGHT_ISLAND_TYPE = %d.\033[0m\r\n", cur_island_r);
        beep.set_level(1);
        last_right_island_type = cur_island_r;
    }
    else if (cur_zebra && !last_zebra_line_flag)
    {
        printf("\033[1;34m[ELEMENT] ZEBRA_LINE.\033[0m\r\n");
        printf("\033[1;34m[MANBA] 你问我为什么? What can I say? 周润 out!\033[0m\r\n");
        last_zebra_line_flag = judge_zebra_line.flag;
    }
    else if (cur_roadblock_l && !last_left_roadblock_flag)
    {
        printf("\033[1;34m[ELEMENT] LEFT_ROADBLOCK.\033[0m\r\n");
        beep.set_level(1);
        last_left_roadblock_flag = true;
    }
    else if (cur_roadblock_r && !last_right_roadblock_flag)
    {
        printf("\033[1;34m[ELEMENT] RIGHT_ROADBLOCK.\033[0m\r\n");
        beep.set_level(1);
        last_right_roadblock_flag = true;
    }
    else if (cur_ramp && !last_ramp_flag)
    {
        printf("\033[1;34m[ELEMENT] RAMP.\033[0m\r\n");
        beep.set_level(1);
        last_ramp_flag = true;
    }
    // 所有元素均不存在时重置状态并关闭蜂鸣器
    if (!cur_cross && !cur_cross_left && !cur_cross_right
        && !cur_island_l && !cur_island_r && !cur_zebra
        && !cur_roadblock_l && !cur_roadblock_r && !cur_ramp)
    {
        last_cross_flag           = false;
        last_cross_left_flag      = false;
        last_cross_right_flag     = false;
        last_left_island_type     = 0;
        last_right_island_type    = 0;
        last_zebra_line_flag      = 0;
        last_left_roadblock_flag  = false;
        last_right_roadblock_flag = false;
        last_ramp_flag            = false;
        beep.set_level(0);
    }
}
//=================================================== 调试 =================================================
