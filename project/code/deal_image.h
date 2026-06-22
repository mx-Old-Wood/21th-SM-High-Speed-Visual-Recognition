#ifndef __DEAL_IMAGE_H__
#define __DEAL_IMAGE_H__

#include "zf_common_headfile.hpp"

//=================================================== 基础循迹 =================================================
#define RANGE_COLUMN                (4)         // 寻找预测列的阈值
#define LOSE_THRESHOLD              (2)         // 丢线阈值
#define FAR_SEARCH_ROW              (70)
#define NEAR_SEARCH_ROW             (40)

extern uint8_t want_start_row;
extern uint8_t want_end_row;
struct cooldown // 元素冷却
{
    uint8_t roadblock_cooldown;
    uint8_t ramp_cooldown;
    uint8_t island_cooldown;

    cooldown() : roadblock_cooldown(0), ramp_cooldown(0), island_cooldown(0) {}
};
extern cooldown element_cooldown;

void search_edge_init(void); // 初始化搜索边界
void search_image_edge(void); // 搜索边界
void search_line_error(void); // 搜索线错误
//=================================================== 基础循迹 =================================================

//=================================================== 十字 =================================================
#define CROSS_THRESHOLD             (3)         // 判断十字白色像素个数
#define CROSS_START_ROW             (70)        // 起点最小行
#define CROSS_LEFT_INFLECTION       (52)        // 左拐点最小行
#define CROSS_RIGHT_INFLECTION      (52)        // 右拐点最小行
#define CROSS_INFLECTION_ROW        (28)        // 拐点行差异
#define CROSS_INFLECTION_COLUMN     (24)        // 拐点列差异
#define CROSS_DIFFER_INFLECTION     (20)        // 结束列和拐点列差异
#define SEARCH_HEIGHT               (16)        // 寻找尖点高度
#define CROSS_RANG_ROW              (5)         // 十字调整行
#define CROSS_RANG_COL              (10)        // 十字调整列

struct crossroad // 十字路口
{
    bool cross_flag;
    bool cross_left_flag;
    bool cross_right_flag;
    int16_t left_blank_height;
    int16_t right_blank_height;

    crossroad() : cross_flag(false), cross_left_flag(false), cross_right_flag(false),
                  left_blank_height(0), right_blank_height(0) {}
};
extern crossroad judge_crossroad;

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

struct zebra_line // 斑马线
{
    uint8_t flag;

    zebra_line() : flag(0) {}
};
extern zebra_line judge_zebra_line;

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

struct roadblock // 避障
{
    bool left_roadblock_flag;
    bool right_roadblock_flag;
    uint8_t left_line;
    uint8_t right_line;
    int32_t encoder_count;

    roadblock() : left_roadblock_flag(false), right_roadblock_flag(false),
                  left_line(0), right_line(0), encoder_count(0) {}
};
extern roadblock judge_roadblock;

void search_roadblock(void); // 搜索避障
//=================================================== 避障 =================================================

//=================================================== 坡道 =================================================
#define RAMP_JUDGE_START_ROW        (80)        // 判断坡道的起始行
#define RAMP_JUDGE_END_ROW          (50)        // 判断坡道的结束行
#define RAMP_JUDGE_WIDTH            (6)         // (赛道宽度 - 直道宽度)的阈值
#define RAMP_JUDGE_TIMES            ((RAMP_JUDGE_START_ROW - RAMP_JUDGE_END_ROW)/3)     // 判断坡道的次数
#define RAMP_STANDER_WIDTH          (26)         // 单边边线的标准阈值
#define RAMP_FIRST_POINT            (WANT_START_ROW - 5)        // 坡道起点位置
#define RAMP_LAST_POINT             (WANT_END_ROW + 10)         // 坡道终点位置
#define RAMP_MIDDLE_COLUMN          (START_MIDDLE_COLUMN)       // 坡道中间列
#define RAMP_DIFFER_ROW             (75)        // 坡道计算误差行
#define RAMP_DISTANCE               (8000)      // 计算退出坡道的距离 0.8m

struct ramp // 坡道
{
    bool flag;              // 坡道标志位
    uint8_t left_width;     // 左边边界x变化列
    uint8_t right_width;    // 右边边界x变化列
    int32_t encoder_count;  // 编码器计数积分

    ramp() : flag(false), left_width(0), right_width(0), encoder_count(0) {}
};
extern ramp judge_ramp;
extern uint8_t road_differ[120];

void search_ramp(void); // 搜索坡道
//=================================================== 坡道 =================================================

//=================================================== 环岛 =================================================
#define ISLAND_FIRST_ROW            (75)        // 起点行
#define ISLAND_LOSE_LINE            (48)        // 丢线行
#define ISLAND_LAST_ROW             (48)        // 结束行
#define ISLAND_INFLECTION_ROW       (52)        // 拐点行
#define ISLAND_THRESHOLD            (2)         // 环岛白色像素阈值
#define ISLAND_WHITE_COUNT          (8)         // 判断环岛的白色像素数
#define ISLAND_BLACK_COUNT          (4)         // 判断环岛的黑色像素数
#define ISLAND_WANT_START_ROW       (85)        // 环岛起点行
#define ISLAND_WANT_END_ROW         (45)        // 环岛结束行
#define ISLAND_BREAK_START_ROW      (75)        // 退出环岛开始行
#define ISLAND_BREAK_END_ROW        (55)        // 退出环岛结束行

struct island // 环岛
{
    uint8_t range_row;
    uint8_t range_column;
    bool out_island_flag;
    uint8_t left_island_type;
    bool left_type1_flag;
    float left_type2_k;
    float left_type2_b;
    float left_type4_k;
    float left_type4_b;
    uint8_t right_island_type;
    bool right_type1_flag;
    float right_type2_k;
    float right_type2_b;
    float right_type4_k;
    float right_type4_b;
};
extern island judge_island;

void search_left_island(void); // 搜索左环岛
void search_right_island(void); // 搜索右环岛
//=================================================== 环岛 =================================================

//=================================================== 直道 =================================================
#define LONG_STRAIGHT_ROW           (44)        // 长直道 2m
#define SHORT_STRAIGHT_ROW          (56)        // 短直道 1.5m
#define STRAIGHT_WIDTH              (12)        // 多点宽度检测最小宽度阈值
#define STRAIGHT_RATE_DELTA         (0.2f)      // 收缩率最大波动阈值
#define STRAIGHT_ROW                (80)        // 直道判断行
#define STRAIGHT_COLUMN_OFFSET      (12)        // 中线偏移列

struct straight // 直道
{
    bool long_straight_flag;
    bool short_straight_flag;

    straight() : long_straight_flag(false), short_straight_flag(false) {}
};
extern straight judge_straight;

void search_straight_way(void); // 搜索直道
//=================================================== 直道 =================================================

//=================================================== 调试 =================================================
#define BEEP_PATH                  ZF_GPIO_BEEP     // 蜂鸣器引脚

extern zf_driver_gpio beep; // 蜂鸣器

void judge_element(void); // 判断元素
void element_reminder(void); // 元素提醒
//=================================================== 调试 =================================================

#endif 
