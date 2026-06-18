#ifndef __GET_IMAGE_H__
#define __GET_IMAGE_H__

#include "zf_common_headfile.hpp"
#include "camera.h"

//=================================================== 原始图像 =================================================
#define ROW                         CAMERA_HEIGHT/2     // 行数
#define COL                         CAMERA_WIDTH/2      // 列数
#define WHITE                       (255)               // 白色
#define GRAY                        (100)               // 灰色
#define BLACK                       (0)                 // 黑色

extern uint8_t image_buffer[ROW][COL];      // 图像缓冲区
extern float adaption_threshold;            // OTSU算法自适应阈值调整量，正值降低阈值，负值提高阈值

void display_image(void); // 显示图像
//=================================================== 原始图像 =================================================

//=================================================== 识别色块区域 =================================================
#define DETECT_MIN_ROW              (100)               // 色块检测最小行
#define DETECT_MAX_ROW              (180)               // 色块检测最大行   
#define DETECT_MIN_COLUMN           (60)                // 色块检测最小列
#define DETECT_MAX_COLUMN           (260)               // 色块检测最大列
//=================================================== 识别色块区域 =================================================

//=================================================== 图像处理 =================================================
#define MAX_DELTA_COLUMN            (3)                 // 连续边界最大变化列
#define LEFT_BOUNDARY_COLUMN        (32)                // 左边界列
#define RIGHT_BOUNDARY_COLUMN       (128)               // 右边界列
#define WANT_START_ROW              (90)                // 起始行
#define WANT_END_ROW                (40)                // 结束行
#define CHANGE_COLUMN               (3)                 // 变化列
#define CBH_THRESHOLD               (6)                 // CBH阈值
#define LONGEST_END_ROW             (ROW/2)             // 最长白列的结束行
#define START_MIDDLE_COLUMN         (COL/2)             // 中间列
#define MAX_OFFSET_ROW              (40)                // 中线达到最大偏移列需要的丢线行
#define MAX_OFFSET_COLUMN           (20)                // 中线最大偏移列

struct boundary_element // 边界元素
{
    uint8_t row;        // 行
    uint8_t column;     // 列
    uint8_t flag;       // 标志位
};
struct boundary // 边界
{
    struct boundary_element left[ROW];              // 边界
    struct boundary_element right[ROW];
    struct boundary_element left_inflection;        // 拐点
    struct boundary_element right_inflection;
    struct boundary_element left_first_point;       // 开始
    struct boundary_element right_first_point;
    struct boundary_element left_last_point;        // 结束
    struct boundary_element right_last_point;
    struct boundary_element left_lose_line;         // 丢线
    struct boundary_element right_lose_line;
};
extern struct boundary verge;
struct white_column // 最长白列
{
    uint8_t row;        // 行
    uint8_t column;     // 列
    int16_t IMAGE_CBH;  // 图像CBH
    struct boundary_element down[COL];
    struct boundary_element last_down[COL];
    struct boundary_element llast_down[COL];
};
extern struct white_column longest_white_column;    // 最长白列
extern uint8_t longest_white_column1;               // 左边最长白列
extern uint8_t longest_white_row1;                  // 左边最长白行
extern uint8_t longest_white_column2;               // 右边最长白列
extern uint8_t longest_white_row2;                  // 右边最长白行
struct middle_line // 中线
{
    uint8_t middle_end_row;                         // 中线结束行
    struct boundary_element middle[ROW];            // 中线元素
};
extern struct middle_line center;

void search_left_edge(uint8_t row, uint8_t start_column, uint8_t end_column); // 搜索左边界
void search_right_edge(uint8_t row, uint8_t start_column, uint8_t end_column); // 搜索右边界
void search_left_inflection(uint8_t start_row, uint8_t end_row); // 搜索左拐点
void search_right_inflection(uint8_t start_row, uint8_t end_row); // 搜索右拐点
void search_longest_row(uint8_t start_row, uint8_t end_row, uint8_t column); // 搜索最长白行
int16_t calc_diff(int16_t x, int16_t y); // 计算差值
void obtain_middle_line(void); // 获取中线
void smooth_middle_line(void); // 平滑中线
//=================================================== 图像处理 =================================================

//=================================================== 偏差处理 =================================================
#define FAR_DIFFER_MAX              (40.0)               // 60.0 远端偏差最大
#define MODEL_FAR_DIFFER_MAX        (100.0)              // 60.0 模型远端偏差最大
#define NEAR_DIFFER_MAX             (20.0)               // 20.0 近端偏差最大
#define BLDC_DIFFER_MAX             (40.0)               // 20.0 BLDC偏差最大
#define AMPLIFICATION_DIFFER        (30.0)               // 30.0 放大偏差标准值,二次项增大基准值
#define DIFFER_BIAS                 (60.0)               // 60.0 基础转向偏差阈值（绕行时中线偏移量，控制转弯强度）
#define IMAGE_DIFFER_MAX            (240.0)              // 180.0 图像偏差最大
#define MODEL_IMAGE_DIFFER_MAX      (300.0)              // 260.0 模型图像偏差最大
#define PID_DIFFER_MAX              (600.0)              // 500.0 PID图像偏差最大
#define RAMP_MAX_DIFFER             (20.0)               // 坡道偏差最大值

struct image_differ // 图像偏差
{
    uint8_t far;                // 远端偏差行
    uint8_t near;               // 近端偏差行
    uint8_t BLDC;               // BLDC偏差行
    float differ_far;           // 远端偏差
    float differ_near;          // 近端偏差
    float differ_BLDC;          // BLDC偏差
    float differ_decision;      // 决策偏差
    float last_differ_far;      // 上一次远端偏差
    float last_differ_near;     // 上一次近端偏差
    float last_differ_BLDC;     // 上一次BLDC偏差
};
extern struct image_differ angle_line;

void deal_image_differ(void); // 处理图像偏差
void calculate_far_differ(uint8_t far_angle_line); // 计算远端偏差
void calculate_near_differ(uint8_t near_angle_line); // 计算近端偏差
void calculate_BLDC_differ(uint8_t BLDC_angle_line); // 计算BLDC偏差
//=================================================== 偏差处理 =================================================

//=================================================== 辅助函数 =================================================
int16_t add_line(int16_t x, float k, float b); // 添加边线
void linear_function_draw_line(uint8_t image_buffer[][COL], uint8_t start_row, uint8_t end_row, float k, float b, uint8_t type); // 绘制边线
uint8_t search_black_white_transition(uint8_t image_buffer[][COL], uint8_t start_row, uint8_t end_row, uint8_t target_column, uint8_t type); // 搜索黑白过渡
int16_t find_max(int16_t a, int16_t b); // 查找最大值
int16_t find_min(int16_t a, int16_t b); // 查找最小值
float limit_value(float value, float max_value, float min_value); // 限制值
//=================================================== 辅助函数 =================================================

#endif
