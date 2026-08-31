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
    bool roadblock_active(void) const { return roadblock_cooldown > 0; }
    bool ramp_active(void) const { return ramp_cooldown > 0; }
    bool island_active(void) const { return island_cooldown > 0; }
    void tick_roadblock(void) { roadblock_cooldown--; }
    void tick_ramp(void) { ramp_cooldown--; }
    void tick_island(void) { island_cooldown--; }
    void set_roadblock(uint8_t count) { roadblock_cooldown = count; }
    void set_ramp(uint8_t count) { ramp_cooldown = count; }
    void set_island(uint8_t count) { island_cooldown = count; }
    void reset_state(void)
    {
        roadblock_cooldown = 0;
        ramp_cooldown = 0;
        island_cooldown = 0;
    }
};
extern cooldown_t cooldown;

void search_edge_init(void); // 初始化搜索边界
void search_image_edge(void); // 搜索边界
void search_line_error(void); // 搜索线错误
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

enum crossroad_type_t : uint8_t
{
    CROSS_NONE = 0,
    CROSS_STRAIGHT = 1,
    CROSS_LEFT = 2,
    CROSS_RIGHT = 3,
};

struct crossroad_t // 十字路口
{
    crossroad_type_t type;
    int16_t left_blank_height;
    int16_t right_blank_height;

    crossroad_t() : type(CROSS_NONE), left_blank_height(0), right_blank_height(0) {}
    bool active(void) const { return type != CROSS_NONE; }
    bool cross_type(void) const { return type == CROSS_STRAIGHT; }
    bool left_type(void) const { return type == CROSS_LEFT; }
    bool right_type(void) const { return type == CROSS_RIGHT; }
    void start_cross(void)
    {
        type = CROSS_STRAIGHT;
    }
    void start_left(void)
    {
        type = CROSS_LEFT;
    }
    void start_right(void)
    {
        type = CROSS_RIGHT;
    }
    void reset_state(void)
    {
        type = CROSS_NONE;
    }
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
#define ZEBRA_SUPPRESS_DISTANCE     (2000)      // 斑马线识别后抑制元素判断的编码器距离

enum zebra_line_type_t : uint8_t
{
    ZEBRA_NONE = 0,
    ZEBRA_SEARCH = 1,
    ZEBRA_DETECTED = 2,
};
struct zebra_line_t // 斑马线
{
    zebra_line_type_t type;
    int32_t encoder_count;

    zebra_line_t() : type(ZEBRA_NONE), encoder_count(0) {}

    bool search_type(void) const { return type == ZEBRA_SEARCH; }
    bool detecte_type(void) const { return type == ZEBRA_DETECTED; }
    bool suppress_elements(void) const { return type == ZEBRA_DETECTED && encoder_count < ZEBRA_SUPPRESS_DISTANCE; }
    void tick_encoder(int16_t left, int16_t right) { encoder_count += (int32_t)(left + right); }
    void start_search(void)
    {
        type = ZEBRA_SEARCH;
    }
    void set_detecte(void)
    {
        type = ZEBRA_DETECTED;
        encoder_count = 0;
    }
    void reset_state(void)
    {
        type = ZEBRA_NONE;
        encoder_count = 0;
    }
};
extern bool blind_box_tast_flag;
extern zebra_line_t zebra_line;

void search_zebra_line(void); // 搜索斑马线
//=================================================== 斑马线 =================================================

//=================================================== 避障 =================================================
#define OBSTACLE_START_ROW          (75)        // 避障的起点行
#define OBSTACLE_LOSE_LINE_ROW      (50)        // 避障的丢线行
#define OBSTACLE_DIFFER             (8)         // 避障的误差阈值
#define OBSTACLE_THRESHOLD          (2)         // 避障黑色像素阈值
#define OBSTACLE_RED_PIXEL          (180)       // 避障红色色块面积阈值
#define OBSTACLE_END_ROW            (40)        // 避障结束行
#define OBSTACLE_DISTANCE           (3800)      // 计算退出避障的距离 20cm

enum roadblock_type_t : uint8_t
{
    ROADBLOCK_NONE = 0,
    ROADBLOCK_LEFT_START = 1,
    ROADBLOCK_LEFT_PASS = 2,
    ROADBLOCK_RIGHT_START = 3,
    ROADBLOCK_RIGHT_PASS = 4,
};
struct roadblock_t // 避障
{
    roadblock_type_t type;
    uint8_t left_line;
    uint8_t right_line;
    int32_t encoder_count;

    roadblock_t() : type(ROADBLOCK_NONE), left_line(0), right_line(0), encoder_count(0) {}
    bool active(void) const { return type != ROADBLOCK_NONE; }
    bool left_mode(void) const { return type == ROADBLOCK_LEFT_START || type == ROADBLOCK_LEFT_PASS; }
    bool right_mode(void) const { return type == ROADBLOCK_RIGHT_START || type == ROADBLOCK_RIGHT_PASS; }
    bool start_type(void) const { return type == ROADBLOCK_LEFT_START || type == ROADBLOCK_RIGHT_START; }
    bool pass_type(void) const { return type == ROADBLOCK_LEFT_PASS || type == ROADBLOCK_RIGHT_PASS; }
    void start_left(void)
    {
        type = ROADBLOCK_LEFT_START;
        encoder_count = 0;
    }
    void start_right(void)
    {
        type = ROADBLOCK_RIGHT_START;
        encoder_count = 0;
    }
    void start_pass(void)
    {
        if (left_mode())
            type = ROADBLOCK_LEFT_PASS;
        else if (right_mode())
            type = ROADBLOCK_RIGHT_PASS;
    }
    void reset_state(void)
    {
        type = ROADBLOCK_NONE;
        encoder_count = 0;
    }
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
#define RAMP_DECREASE_DISTANCE      (7000)      // 计算退出坡道的距离 8000
#define RAMP_RECOVER_DISTANCE       (12000)     // 计算退出坡道的距离 12000
#define RAMP_DECREASE_SPEED_RATIO   (0.6f)      // 坡道退出第一阶段速度系数
#define RAMP_RECOVER_SPEED_RATIO    (0.8f)      // 坡道退出第二阶段速度系数

enum ramp_type_t : uint8_t
{
    RAMP_NONE = 0,
    RAMP_DETECTED = 1,
    RAMP_DECREASE = 2,
    RAMP_RECOVER = 3,
};

struct ramp_t // 坡道
{
    ramp_type_t type;       // 坡道状态
    int32_t encoder_count;  // 编码器计数积分

    ramp_t() : type(RAMP_NONE), encoder_count(0) {}
    bool active(void) const { return type != RAMP_NONE; }
    bool decrease_type(void) const { return type == RAMP_DETECTED || type == RAMP_DECREASE; }
    bool recover_type(void) const { return type == RAMP_RECOVER; }
    void start(void) { type = RAMP_DETECTED; encoder_count = 0; }
    void reset_state(void) { type = RAMP_NONE; encoder_count = 0; }
};
extern ramp_t ramp;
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
#define ISLAND_WANT_START_ROW       (75)        // 环岛起点行
#define ISLAND_WANT_END_ROW         (45)        // 环岛结束行
#define ISLAND_BREAK_START_ROW      (75)        // 退出环岛开始行
#define ISLAND_BREAK_END_ROW        (55)        // 退出环岛结束行

enum island_type_t : uint8_t
{
    ISLAND_NONE = 0,
    ISLAND_TYPE1 = 1,
    ISLAND_TYPE2 = 2,
    ISLAND_TYPE3 = 3,
    ISLAND_TYPE4 = 4,
    ISLAND_TYPE5 = 5,
};
struct island_sort_t // 环岛状态
{
    island_type_t type;
    bool type1_flag;
    bool type2_flag;
    float type2_k;
    float type2_b;
    float type4_k;
    float type4_b;
    
    island_sort_t() : type(ISLAND_NONE), type1_flag(false), type2_flag(false),
                      type2_k(0.0f), type2_b(0.0f), type4_k(0.0f), type4_b(0.0f) {}
    bool active(void) const { return type != ISLAND_NONE; }
    bool none_type(void) const { return type == ISLAND_NONE; }
    bool type1(void) const { return type == ISLAND_TYPE1; }
    bool type2(void) const { return type == ISLAND_TYPE2; }
    bool type3(void) const { return type == ISLAND_TYPE3; }
    bool type4(void) const { return type == ISLAND_TYPE4; }
    bool type5(void) const { return type == ISLAND_TYPE5; }
    void start_type1(void) { type = ISLAND_TYPE1; }
    void start_type2(void) { type = ISLAND_TYPE2; }
    void start_type3(void) { type = ISLAND_TYPE3; }
    void start_type4(void) { type = ISLAND_TYPE4; }
    void start_type5(void) { type = ISLAND_TYPE5; }
    void reset_state(void) { type = ISLAND_NONE; }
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

//=================================================== 发车防误判 =================================================
#define START_MISJUDGE_DISTANCE     (16000)     // 发车防误判里程阈值 1m

struct start_misjudge_t // 发车防误判状态
{
    int32_t encoder_count;

    start_misjudge_t() : encoder_count(0) {}
    bool active(void) const { return encoder_count < START_MISJUDGE_DISTANCE; }
    void accumulate(int16_t left, int16_t right) { encoder_count += (int32_t)(left + right); }
    void reset_state(void) { encoder_count = 0; }
};
extern start_misjudge_t start_misjudge;
//=================================================== 发车防误判 =================================================

//=================================================== 元素提醒 =================================================
struct element_reminder_t // 元素提醒状态
{
    bool cross;
    bool cross_left;
    bool cross_right;
    island_type_t left_island;
    island_type_t right_island;
    zebra_line_type_t zebra_line;
    bool left_roadblock;
    bool right_roadblock;
    bool ramp;
    element_reminder_t() : cross(false), cross_left(false), cross_right(false),
                           left_island(ISLAND_NONE), right_island(ISLAND_NONE),
                           zebra_line(ZEBRA_NONE), left_roadblock(false),
                           right_roadblock(false), ramp(false) {}
    void reset_state(void)
    {
        cross = false;
        cross_left = false;
        cross_right = false;
        left_island = ISLAND_NONE;
        right_island = ISLAND_NONE;
        zebra_line = ZEBRA_NONE;
        left_roadblock = false;
        right_roadblock = false;
        ramp = false;
    }
};
extern element_reminder_t element_reminder_state;
//=================================================== 元素提醒 =================================================

//=================================================== 调试 =================================================
#define BEEP_PATH                  ZF_GPIO_BEEP     // 蜂鸣器引脚

extern zf_driver_gpio beep; // 蜂鸣器
extern uint8_t element_debug; // 菜单元素测试标志（跳过发车条件限制）

void judge_element(void); // 判断元素
void element_reminder(void); // 元素提醒
//=================================================== 调试 =================================================

#endif 
