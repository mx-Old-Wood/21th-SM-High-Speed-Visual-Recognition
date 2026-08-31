#include "get_image.h"
#include "direction.h"
#include "detour.h"

// 原始图像
uint8_t image_buffer[ROW][COL]; // 图像缓冲区
// 处理基本图像
boundary_t boundary;
white_column_t longest_white_column;
middle_line_t middle_line;
// 远端/BLDC/环岛 前瞻行查表
// ========================= 80 100 120 140 150 160 170 180 190 200 ======================= //
uint8_t far_prospect[]    = {62, 61, 60, 58, 57, 56, 55, 54, 53, 52};
uint8_t island_prospect[] = {60, 59, 58, 56, 55, 54, 53, 52, 51, 50};
uint8_t BLDC_prospect[]   = {46, 46, 46, 46, 46, 46, 46, 46, 46, 46};
// 处理图像偏差
differ_t differ =
{
    .far = 62,      // 远端打角行 40cm
    .BLDC = 50,     // BLDC打角行 160m
    .differ_far = 0.0,
    .differ_BLDC = 0.0,
    .differ_decision = 0.0,
    .last_differ_far = 0.0,
    .last_differ_BLDC = 0.0,
    .raw_delta = 0.0,
    .last_raw_differ = 0.0
};

//=================================================== 原始图像 =================================================
/**
 * @brief 上位机显示图像
 * @param void
 * @return void
 * @note 将边界线、中线、前瞻行等标注到 image_buffer，供上位机发送显示
 * @author YuYu
 */
void upper_display_image(void)
{
    uint8_t row, column;
    // 先清理非 ROI 区域
    for (row = 0; row < ROW; row++)
    {
        if (row > WANT_START_ROW || row < WANT_END_ROW)
        {
            for (column = 0; column < COL; column++)
                image_buffer[row][column] = BLACK;
        }
        else // ROI 行内，清理非 ROI 列
        {
            for (column = 0; column < (LEFT_BOUNDARY_COLUMN - 2); column++)
                image_buffer[row][column] = BLACK;
            for (column = (RIGHT_BOUNDARY_COLUMN + 2); column < COL; column++)
                image_buffer[row][column] = BLACK;
        }
    }
    // 扫描边界线
    for (row = WANT_END_ROW; row <= WANT_START_ROW; row++)
    {
        for (column = 0; column < COL; column++)
        {
            if (boundary.left[row].flag == 1 && column == boundary.left[row].column)
            {
                image_buffer[row][column] = WHITE; // 左边界线
                continue;
            }
            if (boundary.right[row].flag == 1 && column == boundary.right[row].column)
            {
                image_buffer[row][column] = WHITE; // 右边界线
                continue;
            }
            if (row >= middle_line.middle_end_row && column == middle_line.middle[row].column)
            {
                image_buffer[row][column] = WHITE; // 中线
                continue;
            }
            if (image_buffer[row][column] == WHITE)
                image_buffer[row][column] = GRAY; // 处理赛道颜色
        }
    }
    // ROI 区域
    for (uint8_t i = WANT_END_ROW; i <= WANT_START_ROW; i++)
    {
        image_buffer[i][(LEFT_BOUNDARY_COLUMN - 2)] = WHITE; // 显示 LEFT_BOUNDARY_COLUMN
        image_buffer[i][(RIGHT_BOUNDARY_COLUMN + 2)] = WHITE; // 显示 RIGHT_BOUNDARY_COLUMN
    }
    for (uint8_t i = (LEFT_BOUNDARY_COLUMN - 2); i < (RIGHT_BOUNDARY_COLUMN + 2); i++)
    {
        image_buffer[WANT_START_ROW][i] = WHITE; // 显示 WANT_START_ROW
        image_buffer[WANT_END_ROW][i] = WHITE; // 显示 WANT_END_ROW
    }
    // 前瞻
    for (uint8_t i = (LEFT_BOUNDARY_COLUMN + 18); i < (RIGHT_BOUNDARY_COLUMN - 18); i++)
    {
        image_buffer[longest_white_column.row][i] = WHITE; // 显示 want_end_row 行, 即 Longest_White_Row
        image_buffer[differ.BLDC][i] = WHITE; // 显示BLDC前瞻
        image_buffer[differ.far][i] = WHITE; // 显示远端前瞻
    }
    for (uint8_t i = WANT_END_ROW; i <= WANT_START_ROW; i++)
        image_buffer[i][longest_white_column.column] = WHITE; // 显示 longest_white_column.column
    // 色块检测 ROI 区域矩形框
    #if USE_GRAY_DETECT == 1
    int16_t roi_top = DETECT_MIN_ROW/2;
    int16_t roi_bottom = DETECT_MAX_ROW/2;
    int16_t roi_left = DETECT_MIN_COLUMN/2;
    int16_t roi_right = DETECT_MAX_COLUMN/2;
    roi_top = roi_top < 0 ? 0 : (roi_top >= ROW ? ROW - 1 : roi_top);
    roi_bottom = roi_bottom < 0 ? 0 : (roi_bottom >= ROW ? ROW - 1 : roi_bottom);
    roi_left = roi_left < 0 ? 0 : (roi_left >= COL ? COL - 1 : roi_left);
    roi_right = roi_right < 0 ? 0 : (roi_right >= COL ? COL - 1 : roi_right);
    for (int16_t c = roi_left; c <= roi_right; c++)
    {
        image_buffer[roi_top][c] = WHITE;
        image_buffer[roi_bottom][c] = WHITE;
    }
    for (int16_t r = roi_top; r <= roi_bottom; r++)
    {
        image_buffer[r][roi_left] = WHITE;
        image_buffer[r][roi_right] = WHITE;
    }
    // 绘制红色色块矩形框 (灰度坐标)
    if (stop.detect_RGB_red)
    {
        const auto& bb = Red.bounding_box;
        int16_t bx = bb.x / 2;
        int16_t by = (bb.y + bb.height) / 2;
        int16_t bw = bb.width / 2;
        int16_t bh = bb.height / 2;
        int16_t block_top = by - bh;
        int16_t block_bottom = by;
        int16_t block_left = bx;
        int16_t block_right = bx + bw;
        block_top = block_top < 0 ? 0 : (block_top >= ROW ? ROW - 1 : block_top);
        block_bottom = block_bottom < 0 ? 0 : (block_bottom >= ROW ? ROW - 1 : block_bottom);
        block_left = block_left < 0 ? 0 : (block_left >= COL ? COL - 1 : block_left);
        block_right = block_right < 0 ? 0 : (block_right >= COL ? COL - 1 : block_right);
        for (int16_t c = block_left; c <= block_right; c++)
        {
            image_buffer[block_top][c] = WHITE;
            image_buffer[block_bottom][c] = WHITE;
        }
        for (int16_t r = block_top; r <= block_bottom; r++)
        {
            image_buffer[r][block_left] = WHITE;
            image_buffer[r][block_right] = WHITE;
        }
        image_buffer[model_control.block_y][model_control.block_x] = WHITE;
    }
    #endif
}

/**
 * @brief 屏幕显示图像
 * @param void
 * @return void
 * @note 将 image_buffer ROI（LEFT_BOUNDARY_COLUMN ~ RIGHT_BOUNDARY_COLUMN）等比放大到
 *       display_buffer（240列），行按同比例缩放，边线红色、中线蓝色、前瞻行黄色
 * @author YuYu
 */
void display_image(void)
{
    #define DISPLAY_COL     240
    #define SRC_COL_START   LEFT_BOUNDARY_COLUMN
    #define SRC_COL_END     RIGHT_BOUNDARY_COLUMN
    #define SRC_COLS        (SRC_COL_END - SRC_COL_START)                     // 96
    #define SRC_ROW_START   WANT_END_ROW
    #define SRC_ROW_END     WANT_START_ROW
    #define SRC_ROWS        (SRC_ROW_END - SRC_ROW_START)                     // 60
    #define DISPLAY_ROW     (SRC_ROWS * DISPLAY_COL / SRC_COLS)               // 60 * 240 / 96 = 150
    static uint16_t display_buffer[DISPLAY_ROW][DISPLAY_COL];
    uint8_t sr, sc;
    uint16_t x, y, x_end, y_end;
    // fill display_buffer with scaled ROI from image_buffer
    for (sr = SRC_ROW_START; sr < SRC_ROW_END; sr++)
    {
        y = (uint16_t)(sr - SRC_ROW_START) * DISPLAY_ROW / SRC_ROWS;
        y_end = (uint16_t)(sr - SRC_ROW_START + 1) * DISPLAY_ROW / SRC_ROWS;
        for (sc = SRC_COL_START; sc < SRC_COL_END; sc++)
        {
            x = (uint16_t)(sc - SRC_COL_START) * DISPLAY_COL / SRC_COLS;
            x_end = (uint16_t)(sc - SRC_COL_START + 1) * DISPLAY_COL / SRC_COLS;
            uint8_t gray = (image_buffer[sr][sc] == WHITE) ? 80 : image_buffer[sr][sc];
            uint16_t color = (uint16_t)(((gray >> 3) << 11) | ((gray >> 2) << 5) | (gray >> 3));
            for (uint16_t dy = y; dy < y_end; dy++)
                for (uint16_t dx = x; dx < x_end; dx++)
                    display_buffer[dy][dx] = color;
        }
    }
    // show background on screen
    ips200.show_rgb565_image(0, 0, display_buffer[0], DISPLAY_COL, DISPLAY_ROW, DISPLAY_COL, DISPLAY_ROW, 0);
    // draw boundary lines (RED) and middle line (BLUE)
    for (sr = WANT_END_ROW; sr <= WANT_START_ROW; sr++)
    {
        y = (uint16_t)(sr - SRC_ROW_START) * DISPLAY_ROW / SRC_ROWS;

        if (boundary.left[sr].flag == 1)
        {
            x = (uint16_t)(boundary.left[sr].column - SRC_COL_START) * DISPLAY_COL / SRC_COLS;
            ips200.draw_point(x, y, RGB565_WHITE);
        }
        if (boundary.right[sr].flag == 1)
        {
            x = (uint16_t)(boundary.right[sr].column - SRC_COL_START) * DISPLAY_COL / SRC_COLS;
            ips200.draw_point(x, y, RGB565_WHITE);
        }
        if (sr >= middle_line.middle_end_row && middle_line.middle[sr].flag == 1)
        {
            x = (uint16_t)(middle_line.middle[sr].column - SRC_COL_START) * DISPLAY_COL / SRC_COLS;
            ips200.draw_point(x, y, RGB565_WHITE);
        }
    }
    // draw prospect lines and ROI markers (YELLOW)
    // longest_white_column row
    y = (uint16_t)(longest_white_column.row - SRC_ROW_START) * DISPLAY_ROW / SRC_ROWS;
    ips200.draw_line(0, y, DISPLAY_COL - 1, y, RGB565_YELLOW);
    // BLDC prospect row
    y = (uint16_t)(differ.BLDC - SRC_ROW_START) * DISPLAY_ROW / SRC_ROWS;
    ips200.draw_line(0, y, DISPLAY_COL - 1, y, RGB565_YELLOW);
    // far prospect row
    y = (uint16_t)(differ.far - SRC_ROW_START) * DISPLAY_ROW / SRC_ROWS;
    ips200.draw_line(0, y, DISPLAY_COL - 1, y, RGB565_YELLOW);
    // longest_white_column vertical line
    x = (uint16_t)(longest_white_column.column - SRC_COL_START) * DISPLAY_COL / SRC_COLS;
    ips200.draw_line(x, 0, x, DISPLAY_ROW - 1, RGB565_YELLOW);
    #undef DISPLAY_ROW
    #undef DISPLAY_COL
    #undef SRC_ROW_START
    #undef SRC_ROW_END
    #undef SRC_ROWS
    #undef SRC_COL_START
    #undef SRC_COL_END
    #undef SRC_COLS
}
//=================================================== 原始图像 =================================================

//=================================================== 图像处理 =================================================
/**
 * @brief 搜索边界点
 * @param row 行
 * @param column 列
 * @param type 边界类型 (1: 左边界, 2: 右边界)
 * @return bool 是否为有效边界点
 * @note 增强的边界检测，要求白-黑-黑的像素模式
 * @author YuYu
 */
static inline bool search_verge_point(uint8_t row, uint8_t column, uint8_t type)
{
    if (image_buffer[row][column] != WHITE)
        return false;
    if (type == 1) // 左边界：外侧(左)黑，内侧(右)白
        return (column <= LEFT_BOUNDARY_COLUMN ? true : image_buffer[row][column - 1] == BLACK)
            && (column - 1 <= LEFT_BOUNDARY_COLUMN ? true : image_buffer[row][column - 2] == BLACK)
            && (column + 1 >= RIGHT_BOUNDARY_COLUMN ? true : image_buffer[row][column + 1] == WHITE);
    else if(type == 2) // 右边界：外侧(右)黑，内侧(左)白
        return (column >= RIGHT_BOUNDARY_COLUMN ? true : image_buffer[row][column + 1] == BLACK)
            && (column + 1 >= RIGHT_BOUNDARY_COLUMN ? true : image_buffer[row][column + 2] == BLACK)
            && (column <= LEFT_BOUNDARY_COLUMN ? true : image_buffer[row][column - 1] == WHITE);
    return false;
}

/**
 * @brief 验证边界候选点是否合理
 * @param row 当前行
 * @param column 候选列
 * @param type 边界类型 (1: 左边界, 2: 右边界)
 * @return bool 候选点是否合理
 * @note 用 row+1 和 row+2 的趋势线预测当前行位置
 * @author YuYu
 */
static inline bool search_valid_verge(uint8_t row, uint8_t column, verge_t *edge)
{
    int16_t predicte_column;
    // 无参考行
    if (edge[row + 1].flag != 1)
        return true;
    // 计算predicte_column
    if (row + 2 < ROW && edge[row + 2].flag == 1) // 有连续两行参考，用趋势线预测当前行位置
        predicte_column = (int16_t)edge[row + 1].column + ((int16_t)edge[row + 1].column - (int16_t)edge[row + 2].column);
    else // 仅一行参考，退化到静态比较
        predicte_column = edge[row + 1].column;
    int16_t delta = abs((int16_t)column - predicte_column);
    return delta <= MAX_DELTA_COLUMN;
}

/**
 * @brief 搜索单侧边界（内部实现）
 * @param type 边界类型 (1: 左边界, 2: 右边界)
 * @param row 行
 * @param start_column 开始列
 * @param end_column 结束列
 * @return void
 * @note 统一左右边界搜索逻辑，通过 type 选择目标数组、偏移方向和搜索方向
 * @author YuYu
 */
void boundary_t::search_edge_point(uint8_t type, uint8_t row, uint8_t start_column, uint8_t end_column)
{
    verge_t *edge = (type == 1) ? left : right;
    int8_t dir_sign = (type == 1) ? 1 : -1; // 左+1(assist右偏), 右-1(assist左偏)
    uint8_t assist_column;
    // 区分 assist_column 的查找方式
    if (row < (WANT_START_ROW - 1) && row >= WANT_END_ROW && edge[row + 1].flag == 1)
    {
        int16_t base_column = edge[row + 1].column;
        if (row + 2 < ROW && edge[row + 2].flag == 1)
        {
            int16_t diff = 2 * abs(base_column - edge[row + 2].column);
            assist_column = base_column + dir_sign * diff;
        }
        else
            assist_column = base_column;
        assist_column = limit_value(assist_column, (base_column + CHANGE_COLUMN), (base_column - CHANGE_COLUMN));
    }
    else
        assist_column = edge[row + 1].column + dir_sign * CHANGE_COLUMN;
    // 限制查找范围（绕行时外扩 DETOUR_BOUNDARY_EXPAND）
    int expand = (detour.phase == DETOUR_PHASE_TURN || detour.phase == DETOUR_PHASE_KEEP) ? DETOUR_BOUNDARY_EXPAND : 0;
    start_column = limit_value(start_column, RIGHT_BOUNDARY_COLUMN + expand, LEFT_BOUNDARY_COLUMN - expand);
    end_column   = limit_value(end_column,   RIGHT_BOUNDARY_COLUMN + expand, LEFT_BOUNDARY_COLUMN - expand);
    assist_column = limit_value(assist_column, start_column, end_column);
    // 搜索步进方向: 左=-1(递减), 右=+1(递增)
    int8_t step_primary = -dir_sign;
    int8_t step_secondary = dir_sign;
    // 扫描宏: 从 init_col 向 target_col 方向扫描
    #define TRY_FIND(init_col, target_col, step) do { \
        int16_t __col = (int16_t)(init_col); \
        while (__col >= (LEFT_BOUNDARY_COLUMN - expand) && __col <= (RIGHT_BOUNDARY_COLUMN + expand) \
            && ((step) < 0 ? (__col > (target_col)) : (__col < (target_col)))) \
        { \
            if (search_verge_point(row, (uint8_t)__col, type) \
                && search_valid_verge(row, (uint8_t)__col, edge)) \
            { \
                edge[row].column = (uint8_t)__col; \
                edge[row].flag = 1; \
                return; \
            } \
            __col += (step); \
        } \
    } while(0)
    // WANT_START_ROW: 从 start_column 单向扫描
    if (row == WANT_START_ROW)
    {
        TRY_FIND(start_column, end_column, step_primary);
        edge[row].flag = 0;
        return;
    }
    // 检查搜索方向有效性
    if ((step_primary < 0 && start_column <= end_column) || (step_primary > 0 && start_column >= end_column))
    {
        edge[row].flag = 0;
        return;
    }
    // 第一遍: assist → end
    TRY_FIND(assist_column, end_column, step_primary);
    // 第二遍: assist 另一侧 → start
    TRY_FIND((int16_t)assist_column + dir_sign, start_column, step_secondary);
    edge[row].flag = 0;
    #undef TRY_FIND
}

/**
 * @brief 查找左边界
 * @param row 行
 * @param start_column 开始列
 * @param end_column 结束列
 * @return void
 * @note 查找左边界，从 start_column 开始查找，直到 end_column
 * @author YuYu
 */
void boundary_t::search_left_edge(uint8_t row, uint8_t start_column, uint8_t end_column)
{
    search_edge_point(1, row, start_column, end_column);
}

/**
 * @brief 查找右边界
 * @param row 行
 * @param start_column 开始列
 * @param end_column 结束列
 * @return void
 * @note 查找右边界，从 start_column 开始查找，直到 end_column
 * @author YuYu
 */
void boundary_t::search_right_edge(uint8_t row, uint8_t start_column, uint8_t end_column)
{
    search_edge_point(2, row, start_column, end_column);
}

/**
 * @brief 查找边界拐点（内部实现）
 * @param type 边界类型 (1: 左边界找最大列, 2: 右边界找最小列)
 * @param start_row 开始行
 * @param end_row 结束行
 * @return void
 * @note 限制搜索范围后遍历有效行，左边界找列值最大者，右边界找列值最小者
 * @author YuYu
 */
static void search_inflection_point(boundary_t &b, uint8_t type, uint8_t start_row, uint8_t end_row)
{
    uint8_t row;
    verge_t *edge = (type == 1) ? b.left : b.right;
    verge_t *target = (type == 1) ? &b.left_inflection : &b.right_inflection;
    uint8_t best_column = (type == 1) ? LEFT_BOUNDARY_COLUMN : RIGHT_BOUNDARY_COLUMN;
    bool found_valid = false;
    // 限制搜索范围：拐点必须位于 (WANT_START_ROW - 6) 到 (WANT_END_ROW + 5) 之间
    if (start_row > (WANT_START_ROW - 6))
        start_row = WANT_START_ROW - 6;
    if (end_row < (WANT_END_ROW + 5))
        end_row = WANT_END_ROW + 5;
    // 从 start_row 开始查找边界拐点
    for (row = start_row; row >= end_row; row--)
    {
        if (edge[row].flag == 1 && ((type == 1 && edge[row].column >= best_column) || (type == 2 && edge[row].column <= best_column)))
        {
            best_column = edge[row].column;
            target->row = row;
            target->column = edge[row].column;
            found_valid = true;
        }
    }
    target->flag = found_valid ? 1 : 0;
}

/**
 * @brief 查找左边界拐点
 * @param start_row 开始行
 * @param end_row 结束行
 * @return void
 * @note 查找左边界的拐点，即左边界列值最大的点，如果拐点位于结束行，则标记为无效
 * @author YuYu
 */
void boundary_t::search_left_inflection(uint8_t start_row, uint8_t end_row)
{
    search_inflection_point(*this, 1, start_row, end_row);
}

/**
 * @brief 查找右边界拐点
 * @param start_row 开始行
 * @param end_row 结束行
 * @return void
 * @note 查找右边界的拐点，即右边界列值最小的的点，如果拐点位于结束行，则标记为无效
 * @author YuYu
 */
void boundary_t::search_right_inflection(uint8_t start_row, uint8_t end_row)
{
    search_inflection_point(*this, 2, start_row, end_row);
}

/**
 * @brief 绘制直线
 * @param image_buffer 图像缓冲区
 * @param start_row 开始行
 * @param end_row 结束行
 * @param k 斜率
 * @param b 截距
 * @param type 直线类型
 * @return void
 * @note 绘制直线，根据 type 绘制左边界或右边界
 * @author YuYu
 */
void boundary_t::linear_function_draw_line(uint8_t start_row, uint8_t end_row, float k, float b, uint8_t type)
{
    verge_t *edge = (type == 1) ? left : right;
    for (uint8_t i = start_row; i >= end_row; i--)
    {
        int16_t col = add_line(i, k, b);
        col = limit_value(col, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        edge[i].column = (uint8_t)col;
        edge[i].flag = 1;
    }
}

/**
 * @brief 查找最长白行
 * @param start_row 开始行
 * @param end_row 结束行
 * @param column 列
 * @return void
 * @note 查找最长白行，从 start_row 开始查找，直到 end_row
 * @author YuYu
 */
void white_column_t::search_longest_row(uint8_t start_row, uint8_t end_row, uint8_t col)
{
    uint8_t row;
    uint8_t times = 0;
    IMAGE_CBH = 0;
    // 现在查找范围
    start_row = (start_row > WANT_START_ROW) ? WANT_START_ROW : start_row;
    end_row = (end_row < WANT_END_ROW) ? WANT_END_ROW : end_row;
    // 从 start_row 开始查找最长白行
    for (row = start_row; row >= end_row; row--)
    {
        if (row + 1 >= ROW) // 检查是否超出边界
            continue;
        IMAGE_CBH = calc_diff(gray_image_ptr[(row + 1) * COL + col], gray_image_ptr[row * COL + col]);
        // 如果当前行与下一行的灰度值差异小于阈值，说明当前行是白行
        if (IMAGE_CBH < -CBH_THRESHOLD)
        {
            down[col].row = WANT_START_ROW;
            down[col].flag = 0;
            break;
        }
        // 如果当前行与下一行的灰度值差异大于阈值，说明当前行是黑行
        if (IMAGE_CBH > CBH_THRESHOLD)
        {
            if (times != 0)
            {
                llast_down[col].row = last_down[col].row;
                last_down[col].row = down[col].row;
            }
            down[col].row = row;
            down[col].flag = 1;
            if ((abs(last_down[col].row - down[col].row) > 5) && times != 0)
            {
                last_down[col].row = llast_down[col].row;
                down[col].row = WANT_START_ROW;
                down[col].flag = 0;
            }
            times++;
            break;
        }
    }
}

/**
 * @brief 计算灰度值差异
 * @param x 灰度值1
 * @param y 灰度值2
 * @return int16_t 灰度值差异
 * @note 计算灰度值差异，返回差异的 7 位整数表示
 * @author YuYu
 */
int16_t calc_diff(int16_t x, int16_t y) // 约放大128倍
{
    if (x == 0 && y == 0)
        return 0;
    return (((x - y) << 7) / (x + y));
}

/**
 * @brief 获取中线
 * @param void
 * @return void
 * @note 获取当前图像的中线，双边可见时取中点，单边丢线时按丢线行数渐进偏移
 * @author YuYu
 */
void middle_line_t::obtain_middle_line(boundary_t &boundary)
{
    uint8_t row;
    uint8_t middle_column;
    uint8_t left_loss_count = 0, right_loss_count = 0;
    // 相位机推进
    detour.tick_phase();
    middle_end_row = (uint8_t)find_min(boundary.left_last_point.row, boundary.right_last_point.row);
    // 从 WANT_START_ROW 开始向下查找中线，直到 middle_end_row
    for (row = WANT_START_ROW; row >= middle_end_row; row--)
    {
        if (boundary.left[row].flag == 1 && boundary.right[row].flag == 1)
        {
            middle_column = (uint8_t)((boundary.left[row].column + boundary.right[row].column) >> 1);
            left_loss_count = 0;
            right_loss_count = 0;
        }
        else if (boundary.left[row].flag == 1)
        {
            left_loss_count++;
            uint8_t offset = left_loss_count / OFFSET_STEP_ROW;
            middle_column = (uint8_t)((boundary.left[row].column + RIGHT_BOUNDARY_COLUMN) >> 1) + offset;
        }
        else if (boundary.right[row].flag == 1)
        {
            right_loss_count++;
            uint8_t offset = right_loss_count / OFFSET_STEP_ROW;
            middle_column = (uint8_t)((LEFT_BOUNDARY_COLUMN + boundary.right[row].column) >> 1) - offset;
        }
        else
        {
            left_loss_count++;
            right_loss_count++;
            continue;
        }
        middle[row].column = (uint8_t)limit_value(middle_column, RIGHT_BOUNDARY_COLUMN, LEFT_BOUNDARY_COLUMN);
        middle[row].flag = 1;
    }
    smooth_middle_line();
    differ.deal_differ();
}

/**
 * @brief Savitzky-Golay多项式平滑中线
 * @param void
 * @return void
 * @note 使用5点2阶Savitzky-Golay滤波平滑中线，响应速度更快
 * @author YuYu
 */
void middle_line_t::smooth_middle_line(void)
{
    uint8_t row;
    uint8_t original_middle[ROW];
    // 只保存有效范围的中线值
    for (row = WANT_START_ROW; row >= middle_end_row; row--)
        original_middle[row] = middle[row].column;
    // 从 WANT_START_ROW 开始向下平滑中线
    for (row = WANT_START_ROW; row >= middle_end_row; row--)
    {
        if (middle[row].flag != 1)
            continue;
        // 5点2阶Savitzky-Golay系数: [-3, 12, 17, 12, -3] / 35
        if (row - 2 >= middle_end_row && row + 2 <= WANT_START_ROW && middle[row - 2].flag == 1 && middle[row - 1].flag == 1
            && middle[row + 1].flag == 1 && middle[row + 2].flag == 1)
        {
            int16_t sum = -3 * original_middle[row - 2] + 12 * original_middle[row - 1] + 17 * original_middle[row]
                        + 12 * original_middle[row + 1] - 3 * original_middle[row + 2];
            middle[row].column = (uint8_t)((sum + 17) / 35);
        }
        // 边界3点平均平滑
        else if (row - 1 >= middle_end_row && row + 1 <= WANT_START_ROW && middle[row - 1].flag == 1 && middle[row + 1].flag == 1)
        {
            middle[row].column = (uint8_t)((original_middle[row - 1] + original_middle[row] + original_middle[row + 1] + 1) / 3);
        }
    }
}
//=================================================== 图像处理 =================================================

//=================================================== 偏差处理 =================================================
/**
 * @brief 计算图像误差
 * @param void
 * @return void
 * @note 计算图像误差，包括远端误差和 BLDC 误差
 * @author YuYu
 */
void differ_t::deal_differ(void)
{
    // calculate differ far
    calculate_far(); // far
    calculate_BLDC(); // BLDC
    // calculate decision differ
    differ_decision = differ_far;
    // image differ PID
    bool island_type = (island.left.active() || island.right.active());
    float image_differ_err = (island_type ? island_Kp[SET_DIFFER_TYPE] : differ_Kp[SET_DIFFER_TYPE]) * differ_far
                           + (island_type ? island_Kd[SET_DIFFER_TYPE] : differ_Kd[SET_DIFFER_TYPE]) * (differ_far - last_differ_far);
    differ_far = limit_value(image_differ_err, IMAGE_DIFFER_MAX, -IMAGE_DIFFER_MAX);
}

/**
 * @brief 计算远端误差
 * @param void
 * @return void
 * @note 使用 far_prospect 查表获取远端前瞻行，计算中线偏差，经互补滤波和 PID 后限幅输出
 * @author YuYu
 */
void differ_t::calculate_far(void)
{
    uint8_t far_line;
    bool island_type = (island.left.active() || island.right.active());
    uint8_t* prospect_table = island_type ? island_prospect : far_prospect;
    #if 1 == FZ_CONTROL_SPPEED
        int16_t base_line = (int16_t)prospect_table[SET_DIFFER_TYPE];
        int16_t offset = (constant_speed - set_speed) / 5;
        offset = (int16_t)limit_value((float)offset, 4.0f, -8.0f);
        far_line = (uint8_t)limit_value((float)(base_line + offset), (float)WANT_START_ROW, (float)WANT_END_ROW);
    #else
        far_line = prospect_table[SET_DIFFER_TYPE];
    #endif
    int16_t ref_column = START_MIDDLE_COLUMN;
    if (detour.phase == DETOUR_PHASE_TURN || detour.phase == DETOUR_PHASE_KEEP)
    {
        float now_differ = last_raw_differ; // 从原始值起步，边界丢时真正冻结
        int16_t i = 0;
        uint8_t far_count = 0;
        float far_sum_differ = 0.0;
        bool dbg_first = true;
        for (i = DETOUR_ANGLE_LINE; i >= (DETOUR_ANGLE_LINE - 4); i--) // 连续五行计算偏差
        {
            if (detour.type == DETOUR_TURN_LEFT && boundary.left[i].flag == 1)
            {
                far_count++;
                far_sum_differ += (ref_column - boundary.left[i].column);
                if (dbg_first) { printf("  TURN calc"); dbg_first = false; }
                printf(" row=%d col=%d", i, boundary.left[i].column);
            }
            else if (detour.type == DETOUR_TURN_RIGHT && boundary.right[i].flag == 1)
            {
                far_count++;
                far_sum_differ += (ref_column - boundary.right[i].column);
                if (dbg_first) { printf("  TURN calc"); dbg_first = false; }
                printf(" row=%d col=%d", i, boundary.right[i].column);
            }
        }
        if (!dbg_first) printf("\r\n");
        if (far_count >= 3) // 至少3行有效才信任边界均值
            now_differ = far_sum_differ / far_count;
        now_differ = limit_value(now_differ, last_raw_differ + DETOUR_DELTA_DIFFER, last_raw_differ - DETOUR_DELTA_DIFFER);
        now_differ = limit_value(now_differ, DETOUR_TURN_MAX, -DETOUR_TURN_MAX);
        {
            const char* dir = (detour.type == DETOUR_TURN_LEFT) ? "LEFT" : "RIGHT";
            printf("[DETOUR TURN] dir=%s differ=%.1f\r\n", dir, now_differ);
            printf("  \033[35mL_inf(col=%d) R_inf(col=%d)\033[0m\r\n",
                   boundary.left_inflection.column, boundary.right_inflection.column);
            printf("  \033[33mL_end(row=%d,col=%d) R_end(row=%d,col=%d)\033[0m\r\n",
                   boundary.left_last_point.row, boundary.left_last_point.column,
                   boundary.right_last_point.row, boundary.right_last_point.column);
        }
        raw_delta = now_differ - last_raw_differ;
        last_raw_differ = now_differ;
        differ_far = FAR_DIFFER_FILTER * now_differ + (1 - FAR_DIFFER_FILTER) * last_differ_far;
        differ_far = limit_value(differ_far, FAR_DIFFER_MAX, -FAR_DIFFER_MAX);
        last_differ_far = differ_far;
    }
    else if (detour.phase == DETOUR_PHASE_RETURN)
    {
        // 回正阶段: 先用单侧边界(带偏移推回正方向)，边界不足时改用中线兜底(正常循迹逻辑)
        uint8_t boundary_end = (detour.type == DETOUR_TURN_LEFT) ? boundary.left_last_point.row : boundary.right_last_point.row;
        if (boundary_end < WANT_END_ROW) boundary_end = WANT_END_ROW;
        uint8_t prospect_row = (boundary_end < DETOUR_ANGLE_LINE) ? boundary_end : DETOUR_ANGLE_LINE; // 边界提前丢时降行，活着时固定60
        int16_t i = 0;
        uint8_t far_count = 0;
        float far_sum_differ = 0.0;
        for (i = prospect_row; i >= (prospect_row - 4); i--)
        {
            if (i < WANT_END_ROW) break;
            if (detour.type == DETOUR_TURN_LEFT && boundary.left[i].flag == 1)
            {
                far_count++;
                far_sum_differ += (ref_column - (boundary.left[i].column + RETURN_DIFFER));
            }
            else if (detour.type == DETOUR_TURN_RIGHT && boundary.right[i].flag == 1)
            {
                far_count++;
                far_sum_differ += (ref_column - (boundary.right[i].column - RETURN_DIFFER));
            }
        }
        float now_differ;
        if (far_count >= 3)
        {
            now_differ = far_sum_differ / far_count; // 边界充足，信任边界
        }
        else
        {
            // 边界不足时改用正常循迹中线，中线在单边丢线时会用另一边界推算，比盲目推方向更可靠
            uint8_t mid_count = 0;
            float mid_sum = 0.0;
            for (i = DETOUR_ANGLE_LINE; i >= (DETOUR_ANGLE_LINE - 4); i--)
            {
                mid_count++;
                if (i <= middle_line.middle_end_row)
                    mid_sum += (ref_column - middle_line.middle[middle_line.middle_end_row].column);
                else
                    mid_sum += (ref_column - middle_line.middle[i].column);
            }
            now_differ = mid_sum / mid_count;
            // 中线也死了(偏差为0)时，向回正方向每帧加深4
            if (now_differ == 0.0f)
                now_differ = last_raw_differ + ((detour.type == DETOUR_TURN_LEFT) ? -RETURN_DELTA_DIFFER : RETURN_DELTA_DIFFER);
        }
        now_differ = limit_value(now_differ, last_raw_differ + RETURN_DELTA_DIFFER, last_raw_differ - RETURN_DELTA_DIFFER);
        now_differ = limit_value(now_differ, DETOUR_RETURN_MAX, -DETOUR_RETURN_MAX);
        {
            const char* dir = (detour.type == DETOUR_TURN_LEFT) ? "LEFT" : "RIGHT";
            printf("[DETOUR RETURN] dir=%s differ=%.1f\r\n", dir, now_differ);
            printf("  \033[35mL_inf(col=%d) R_inf(col=%d)\033[0m\r\n",
                   boundary.left_inflection.column, boundary.right_inflection.column);
            printf("  \033[33mL_end(row=%d,col=%d) R_end(row=%d,col=%d)\033[0m\r\n",
                   boundary.left_last_point.row, boundary.left_last_point.column,
                   boundary.right_last_point.row, boundary.right_last_point.column);
        }
        raw_delta = now_differ - last_raw_differ;
        last_raw_differ = now_differ;
        differ_far = FAR_DIFFER_FILTER * now_differ + (1 - FAR_DIFFER_FILTER) * last_differ_far;
        differ_far = limit_value(differ_far, FAR_DIFFER_MAX, -FAR_DIFFER_MAX);
        last_differ_far = differ_far;
    }
    else if (ramp.active()) // 坡道
    {
        differ_far = ref_column - middle_line.middle[RAMP_DIFFER_ROW].column;
        differ_far = limit_value(differ_far, RAMP_MAX_DIFFER, -RAMP_MAX_DIFFER);
    }
    else
    {
        int16_t i = 0;
        uint8_t far_count = 0;
        float far_sum_differ = 0.0;
        // 从 far_line 开始查找远端误差(正常循迹)
        for (i = far_line; i >= (far_line - 4); i--) // 连续五行计算偏差
        {
            far_count++;
            if (i <= middle_line.middle_end_row)
                far_sum_differ += (ref_column - middle_line.middle[middle_line.middle_end_row].column);
            else
                far_sum_differ += (ref_column - middle_line.middle[i].column);
        }
        // 计算远端误差
        float now_differ = far_sum_differ/far_count;
        raw_delta = now_differ - last_raw_differ; // 滤波前提取原始差分（微分先行）
        last_raw_differ = now_differ;
        differ_far = FAR_DIFFER_FILTER * now_differ + (1 - FAR_DIFFER_FILTER) * last_differ_far; // 互补滤波
        if (island.left.type2() || island.left.type3() || island.left.type4())
            differ_far = differ_far > ISLAND_MIN_DIFFER ? differ_far : ISLAND_MIN_DIFFER;
        else if (island.right.type2() || island.right.type3() || island.right.type4())
            differ_far = differ_far < -ISLAND_MIN_DIFFER ? differ_far : -ISLAND_MIN_DIFFER;
        differ_far = limit_value(differ_far, FAR_DIFFER_MAX, -FAR_DIFFER_MAX);
        last_differ_far = differ_far;
    }
    // printf("far_line = %d\r\n", far_line);
    // printf("differ_far = %f\r\n", differ_far);
}

/**
 * @brief 计算 BLDC 误差
 * @param void
 * @return void
 * @note 使用 BLDC_prospect 查表获取 BLDC 前瞻行，计算中线偏差，经互补滤波后限幅输出
 * @author YuYu
 */
void differ_t::calculate_BLDC(void)
{
    uint8_t BLDC_line = BLDC_prospect[SET_DIFFER_TYPE];
    int16_t i = 0;
    uint8_t BLDC_count = 0;
    float BLDC_sum_differ = 0.0;
    // 从 BLDC_line 开始查找 BLDC 误差
    for (i = BLDC_line; i >=  (BLDC_line - 2); i--)
    {
        BLDC_count++;
        if (i <= middle_line.middle_end_row)
            BLDC_sum_differ += (START_MIDDLE_COLUMN - middle_line.middle[middle_line.middle_end_row].column);
        else
            BLDC_sum_differ += (START_MIDDLE_COLUMN - middle_line.middle[i].column);
    }
    // 计算 BLDC 误差
    float now_differ = BLDC_sum_differ/BLDC_count;
    differ_BLDC = 0.8 * now_differ + 0.2 * last_differ_BLDC; // 互补滤波
    differ_BLDC = limit_value(differ_BLDC, BLDC_DIFFER_MAX, -BLDC_DIFFER_MAX);
    last_differ_BLDC = differ_BLDC;
}
//=================================================== 偏差处理 =================================================

//=================================================== 辅助函数 =================================================
/**
 * @brief 计算直线
 * @param x 纵坐标
 * @param k 斜率
 * @param b 截距
 * @return 直线方程
 * @note 计算直线方程，返回 y = k * x + b
 * @author YuYu
 */
int16_t add_line(int16_t x, float k, float b)
{
    return (int16_t)(k * x + b);
}

/**
 * @brief 查找黑白过渡
 * @param image_buffer 图像缓冲区
 * @param start_row 开始行
 * @param end_row 结束行
 * @param target_column 目标列
 * @return void
 * @note 查找黑白过渡，统计黑白像素数量
 * @author YuYu
 */
uint8_t search_black_white_transition(uint8_t image_buffer[][COL], uint8_t start_row, uint8_t end_row, uint8_t target_column, uint8_t type)
{
    uint8_t count = 0;
    if (type == 1)
    {
        uint8_t white_count = 0;
        for (uint8_t i = start_row; i > end_row; i--)
        {
            if (image_buffer[i][target_column] == WHITE)
            {
                white_count++;
            }
            if (white_count != 0 && image_buffer[i][target_column] == BLACK && image_buffer[(i - 1)][target_column] == BLACK)
            {
                break;
            }
        }
        count = white_count;
    }
    else if (type == 2)
    {
        uint8_t black_count = 0;
        for (uint8_t i = start_row; i > end_row; i--)
        {
            if (image_buffer[i][target_column] == BLACK)
            {
                black_count++;
            }
            if (black_count != 0 && image_buffer[i][target_column] == WHITE && image_buffer[(i - 1)][target_column] == WHITE)
            {
                break;
            }
        }
        count = black_count;
    }
    return count;
}

/**
 * @brief 查找最大值
 * @param a 数值1
 * @param b 数值2
 * @return int16_t 最大值
 * @note 查找最大值，返回 a 和 b 中较大的那个
 * @author YuYu
 */
int16_t find_max(int16_t a, int16_t b) { return (a > b) ? a : b; }

int16_t find_min(int16_t a, int16_t b) { return (a < b) ? a : b; }

/**
 * @brief 限制值范围
 * @param value 值
 * @param max_value 最大值
 * @param min_value 最小值
 * @return float 限制后的值
 * @note 限制值范围，返回 value 超出范围时的边界值
 * @author YuYu
 */
float limit_value(float value, float max_value, float min_value)
{
    if (value > max_value)
        value = max_value;
    if (value < min_value)
        value = min_value;
    return value;
}
//=================================================== 辅助函数 =================================================
