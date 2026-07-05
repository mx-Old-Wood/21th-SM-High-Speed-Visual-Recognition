#ifndef __DEAL_IMAGE_H__
#define __DEAL_IMAGE_H__

#include "zf_common_headfile.hpp"

//=================================================== 基础循迹 =================================================
#define RANGE_COLUMN                (4)         // 寻找预测列的阈值
#define LOSE_THRESHOLD              (2)         // 丢线阈值
#define FAR_SEARCH_ROW              (70)
#define NEAR_SEARCH_ROW             (50)

extern uint8_t want_start_row;
extern uint8_t want_end_row;
struct cooldown_t // 元素冷却
{
    uint8_t roadblock_cooldown;
    uint8_t ramp_cooldown;
    uint8_t island_cooldown;

    cooldown_t() : roadblock_cooldown(0), ramp_cooldown(0), island_cooldown(0) {}
};
extern cooldown_t cooldown;
enum error_type_t
{
    TRACE = 0,
    ELEMENT = 1
};
extern error_type_t error_type;

void search_edge_init(void); // 初始化搜索边界
void search_image_edge(void); // 搜索边界
void search_line_error(error_type_t error_type); // 搜索线错误
//=================================================== 基础循迹 =================================================

//=================================================== 十字 =================================================
#define CROSS_THRESHOLD             (3)         // 判断十字白色像素个数
#define CROSS_START_ROW             (70)        // 起点最小行
#define CROSS_LEFT_INFLECTION       (52)        // 左拐点最小行
#define CROSS_RIGHT_INFLECTION      (52)        // 右拐点最小行
#define CROSS_INFLECTION_ROW        (32)        // 拐点行差异
#define CROSS_INFLECTION_COLUMN     (24)        // 拐点列差异
#define CROSS_DIFFER_INFLECTION     (20)        // 结束列和拐点列差异
#define SEARCH_HEIGHT               (16)        // 寻找尖点高度
#define CROSS_RANG_ROW              (5)         // 十字调整行
#define CROSS_RANG_COL              (10)        // 十字调整列

struct crossroad_t // 十字路口
{
    bool cross_flag;
    bool cross_left_flag;
    bool cross_right_flag;
    int16_t left_blank_height;
    int16_t right_blank_height;

    crossroad_t() : cross_flag(false), cross_left_flag(false), cross_right_flag(false), left_blank_height(0), right_blank_height(0) {}
};
extern crossroad_t crossroad;

void search_cross_road(void); // 搜索十字路口
//=================================================== 十字 =================================================

//=================================================== 斑马线 =================================================
#define ZEBRA_START_ROW             (70)        // 斑马线的起始行
#define ZEBRA_END_ROW               (68)        // 斑马线的结束行
#define ZEBRA_MAX_CURSOR            (20)        // 黑色色块最大列
#define ZEBRA_MIN_CURSOR            (3)         // 黑色色块最小列
#define ZEBRA_MISJUDGE_CRUSOR       (40)        // 黑色色块误判列
#define ZEBRA_MAX_TIMES             (9)         // 判断斑马线最大个数
#define ZEBRA_MIN_TIMES             (4)         // 判断斑马线最小个数

struct zebra_line_t // 斑马线
{
    uint8_t flag;

    zebra_line_t() : flag(0) {}
};
extern zebra_line_t zebra_line;

void search_zebra_line(void); // 搜索斑马线
//=================================================== 斑马线 =================================================

//=================================================== 避障 =================================================
#define OBSTACLE_START_ROW          (75)        // 避障的起点行
#define OBSTACLE_LOSE_LINE_ROW      (52)        // 避障的丢线行
#define OBSTACLE_DIFFER             (10)        // 避障的误差阈值
#define OBSTACLE_THRESHOLD          (3)         // 避障黑色像素阈值
#define OBSTACLE_RED_PIXEL          (240)       // 避障红色色块面积阈值
#define OBSTACLE_END_ROW            (40)        // 避障结束行
#define OBSTACLE_DISTANCE           (3800)      // 计算退出避障的距离 20cm

struct roadblock_t // 避障
{
    bool left_roadblock_flag;
    bool right_roadblock_flag;
    uint8_t left_line;
    uint8_t right_line;
    int32_t encoder_count;

    roadblock_t() : left_roadblock_flag(false), right_roadblock_flag(false), left_line(0), right_line(0), encoder_count(0) {}
};
extern roadblock_t roadblock;

void search_roadblock(void); // 搜索避障
//=================================================== 避障 =================================================

//=================================================== 坡道 =================================================
#define RAMP_FIRST_POINT            (80)        // 坡道起点位置
#define RAMP_LAST_POINT_ROW         (50)        // 坡道终点位置
#define RAMP_INFLECTION_ROW         (50)        // 坡道拐点位置
#define RAMP_STANDER_WIDTH          (26)        // 单边边线的标准阈值
#define RAMP_JUDGE_START_ROW        (70)        // 判断坡道的起始行
#define RAMP_JUDGE_END_ROW          (50)        // 判断坡道的结束行
#define RAMP_JUDGE_WIDTH            (6)         // (赛道宽度 - 直道宽度)的阈值
#define RAMP_JUDGE_TIMES            (10)        // 判断坡道的次数
#define RAMP_DIFFER_ROW             (75)        // 坡道计算误差行
#define RAMP_DISTANCE               (8000)      // 计算退出坡道的距离

struct ramp_t // 坡道
{
    bool flag;              // 坡道标志位
    int32_t encoder_count;  // 编码器计数积分
    uint8_t road_differ[120]; // 赛道宽度查找表

    ramp_t() : flag(false), encoder_count(0) {}
};
extern ramp_t ramp;

void search_ramp(void); // 搜索坡道
void ramp_init(void);   // 初始化坡道
//=================================================== 坡道 =================================================

//=================================================== 环岛 =================================================
#define ISLAND_FIRST_ROW            (75)        // 起点行
#define ISLAND_LOSE_LINE            (48)        // 丢线行
#define ISLAND_LAST_ROW             (48)        // 结束行
#define ISLAND_INFLECTION_ROW       (52)        // 拐点行
#define ISLAND_THRESHOLD            (2)         // 环岛白色像素阈值
#define ISLAND_WHITE_COUNT          (8)         // 判断环岛的白色像素数
#define ISLAND_BLACK_COUNT          (4)         // 判断环岛的黑色像素数
#define ISLAND_WANT_START_ROW       (75)        // 环岛起点行
#define ISLAND_WANT_END_ROW         (45)        // 环岛结束行
#define ISLAND_BREAK_START_ROW      (75)        // 退出环岛开始行
#define ISLAND_BREAK_END_ROW        (55)        // 退出环岛结束行

struct island_sort_t // 环岛状态
{
    uint8_t island_type;
    bool type1_flag;
    bool type2_flag;
    float type2_k;
    float type2_b;
    float type4_k;
    float type4_b;
};
struct island_t // 环岛
{
    uint8_t range_row;
    uint8_t range_column;
    bool in_island_flag;
    bool out_island_flag;
    island_sort_t left;
    island_sort_t right;
};
extern island_t island;

void search_left_island(void); // 搜索左环岛
void search_right_island(void); // 搜索右环岛
//=================================================== 环岛 =================================================

//=================================================== 调试 =================================================
#define BEEP_PATH                  ZF_GPIO_BEEP     // 蜂鸣器引脚

extern zf_driver_gpio beep; // 蜂鸣器
extern uint8_t element_debug; // 菜单元素测试标志（跳过发车条件限制）

void judge_element(void); // 判断元素
void element_reminder(void); // 元素提醒
//=================================================== 调试 =================================================

#endif 
