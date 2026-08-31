#ifndef __MENU_H_
#define __MENU_H_

#include "zf_common_headfile.hpp"

//=================================================== 屏幕 =================================================
#define SCREEN_WIDTH           (240)            // 屏幕宽度
#define SCREEN_HEIGHT          (320)            // 屏幕高度
#define SCREEN_FONT_SIZE       (18)             // 屏幕字体大小 显示为18，实际为16，防止菜单界面过于紧凑

extern zf_device_ips200 ips200;
//=================================================== 屏幕 =================================================

//=================================================== 菜单 =================================================
#define MENU_MAX_SIZE          (64)             // 最大菜单数量
#define STEP_LENGTH            (7)              // 设置步进值数量
#define STEP_DEFAULT_NUMBER    (3)              // 设置步进值基础值
#define USE_UI_MENU            (0)              // 是否使用UI菜单系统
#define  RED_DEBUG_STAGE_COUNT (12)             // 红色色块调试阶段数量

enum menu_type // 菜单节点类型
{
    menu_folder = 0,
    int8_data,                  // int8_t
    int16_data,                 // int16_t
    int32_data,                 // int32_t
    uint8_data,                 // uint8_t
    uint16_data,                // uint16_t
    uint32_data,                // uint32_t
    float_data,                 // float
    bool_data,                  // bool
};
class UI_menu // 菜单节点
{
public:
    const char *name;           // menu name
    void *data;                 // 指向存放的变量
    menu_type type;             // 记录节点属性
    uint8_t member;             // 记录子节点数量
    uint8_t sequence_number;    // 记录当前是父节点的第几个成员
    bool select;                // 是否被选中
    UI_menu *totalnode;         // 父节点
    UI_menu *subnode;           // 子节点
    UI_menu *nextnode;          // 下一个兄弟节点
    UI_menu *lastnode;          // 上一个兄弟节点

    UI_menu() : name(nullptr), data(nullptr), type(menu_folder), member(0),
                sequence_number(0), select(false), totalnode(nullptr),
                subnode(nullptr), nextnode(nullptr), lastnode(nullptr) {}

    void creat_UI_menu(UI_menu *nownode, const char name[], void *data, menu_type type);
    UI_menu *creat_UI_menu_folder(const char name[]);
    void creat_UI_menu_parameter(const char name[], void *data, menu_type type);
    void link_data_init(void);
};
struct RedDebugContext      //红色色块外引变量
{
    cv::Mat stage_images[RED_DEBUG_STAGE_COUNT];
    cv::Rect stage_rois[RED_DEBUG_STAGE_COUNT];
    cv::RotatedRect coarse_rr;
    cv::Point2f coarse_quad[4] = {};
    bool coarse_valid = false;
    cv::Point2f local_bbox_quad[4] = {};
    bool local_bbox_valid = false;
    cv::Point2f fallback_quad[4] = {};
    bool fallback_valid = false;
    cv::Point2f chosen_quad[4] = {};
    bool chosen_valid = false;
    cv::RotatedRect refined_rr;
    cv::Point2f refined_quad[4] = {};
    bool refined_valid = false;
    const char* strategy_name = "None";
    const char* candidate_name = "None";
};
extern const char* menu_action_name; // 菜单动作名称
extern RedDebugContext g_red_debug;
extern const char* red_debug_stage_names[RED_DEBUG_STAGE_COUNT];

#define red_debug_stage_images     (g_red_debug.stage_images)
#define red_debug_stage_rois       (g_red_debug.stage_rois)
#define red_debug_coarse_rr        (g_red_debug.coarse_rr)
#define red_debug_coarse_quad      (g_red_debug.coarse_quad)
#define red_debug_coarse_valid     (g_red_debug.coarse_valid)
#define red_debug_local_bbox_quad  (g_red_debug.local_bbox_quad)
#define red_debug_local_bbox_valid (g_red_debug.local_bbox_valid)
#define red_debug_fallback_quad    (g_red_debug.fallback_quad)
#define red_debug_fallback_valid   (g_red_debug.fallback_valid)
#define red_debug_chosen_quad      (g_red_debug.chosen_quad)
#define red_debug_chosen_valid     (g_red_debug.chosen_valid)
#define red_debug_refined_rr       (g_red_debug.refined_rr)
#define red_debug_refined_quad     (g_red_debug.refined_quad)
#define red_debug_refined_valid    (g_red_debug.refined_valid)
#define red_debug_strategy_name    (g_red_debug.strategy_name)
#define red_debug_candidate_name   (g_red_debug.candidate_name)

void UI_menu_init(void); // 初始化菜单系统
void UI_menu_display(void); // 显示菜单系统
void display_title(void); // 显示菜单标题
void display_menu(void); // 显示菜单
void arrow_scan(void); // 扫描方向键
bool should_capture_red_debug_images(void);
const char* red_roi_strategy_to_name(uint8_t strategy);
const char* red_quad_source_to_name(uint8_t source_kind);
//=================================================== 菜单 =================================================

//=================================================== 按键 =================================================
#define KEY_1_PATH             ZF_GPIO_KEY_4    // 上键
#define KEY_2_PATH             ZF_GPIO_KEY_2    // 下键
#define KEY_3_PATH             ZF_GPIO_KEY_5    // 确认键
#define KEY_4_PATH             ZF_GPIO_KEY_3    // 进入键
#define KEY_5_PATH             ZF_GPIO_KEY_1    // 退出键
#define KEY_WAIT_MS            (10)             // 按键扫描等待时间
#define KEY_MAX_NUMBER         (5)              // 按键数量

extern uint8_t key_num; // 按键数量
extern zf_driver_gpio key_1, key_2, key_3, key_4, key_5; // 按键引脚

void key_select(void); // 扫描自锁键
void key_increase(void); // 数据增加
void key_decrease(void); // 数据减少
uint8_t key_scan(void); // 扫描按键
//=================================================== 按键 =================================================

#endif
