#ifndef __DETOUR_H__
#define __DETOUR_H__

#include "zf_common_headfile.hpp"

//=================================================== 调试开关 =================================================
#define DETOUR_DEBUG                (1)     // 1=开启绕行调试输出, 0=编译期关闭

//=================================================== 绕行状态机 =================================================
enum DetourState
{
    DETOUR_NORMAL = 0,      // 正常双边线循迹
    DETOUR_SLOW_DOWN,       // 见红块,减速等模型结果(轻量)
    DETOUR_DETOURING        // 咬单侧边线绕行
};

//=================================================== 标定宏 =================================================
// —— 里程(脉冲;障碍物长17cm;工程旧经验值 100~190 脉冲/cm 不一致,必须重标)——
#define ENC_PULSE_PER_CM            (224)   // 脉冲/cm,实测标定
#define DETOUR_D_OUT                (2240)  // 切出段终点(里程,脉冲) ~10cm
#define DETOUR_D_BACK               (4480)  // 切回段起点(里程,脉冲) ~20cm
#define DETOUR_D_EXIT               (6720)  // 退出里程(脉冲) ~30cm
// —— 横向 ——
#define DETOUR_MARGIN               (12)    // 内侧余量列数(想压线改小)
#define DETOUR_SCAN_START_BIAS      (16)    // 扫描起点偏置(从中间向贴边侧偏多少列起扫,防扫障碍内部黑块)
#define DETOUR_BLACK_CONFIRM        (3)     // 白→黑跳变后外侧需连续黑的像素数
// —— 可信度/退出 ——
#define DETOUR_SCAN_ROWS            (8)     // 边缘扫描行数(从近往远)
#define DETOUR_MIN_ROWS             (5)     // 多行命中下限
#define DETOUR_MIN_STREAK           (3)     // 连续命中行数下限
#define DETOUR_LOST_MAX             (20)    // 连续丢线帧数 → 里程前馈兜底
#define DETOUR_RECOVER_FRAMES       (8)     // 双边线恢复稳定帧数(退出确认)
#define DETOUR_RECOVER_DEVIATION    (10.0f) // 退出确认:中线偏差阈值(列)
#define DETOUR_D_FORCE_EXIT         (10528) // 强制退出里程:超此里程无条件退出,防双边线恢复不了卡死 ~47cm
#define DETOUR_REARM_FRAMES         (120)   // 退出后冷却帧数(5ms*120=600ms),屏蔽同一红块二次触发
#define SLOWDOWN_TIMEOUT_FRAMES     (400)   // SLOW_DOWN 超时兜底帧数(5ms*400=2s)
// —— 误差平滑 ——
#define DETOUR_FILTER_ALPHA         (0.5f)  // 目标列低通新值权重
#define DETOUR_MAX_DELTA            (8.0f)  // 目标列单帧最大跳变(列)
// —— L1 自适应扫描窗 ——
#define DETOUR_SCAN_HALF            (36)    // 自适应扫描窗半宽(以上一帧 target_col 为中心)
#define DETOUR_PRELOCK_SCAN_CROSS   (24)    // PRELOCK 允许扫描窗跨过中线的列数,防外边界场景未锁边就漏扫
// —— L2 丢线兜底缓漂 ——
#define DETOUR_LOST_DRIFT           (0.5f)  // 切回段确实丢线时,target 朝参考中线每帧缓漂列数
#define DETOUR_RETURN_OVERSHOOT     (10.0f) // 切回丢线时,目标朝原赛道内侧多给一点超调,防过早回中
#define DETOUR_RECOVER_LOST_TRIGGER (2)     // 连续丢线到该帧数后,提前进入切回搜索/兜底
#define DETOUR_RECOVER_CENTER_BAND  (12.0f) // 目标已接近中线时,提前进入切回搜索/兜底
#define DETOUR_RECOVER_SCAN_CROSS   (20)    // 切回搜索窗允许跨过中线的列数
#define DETOUR_ENTRY_SEED_ROWS       (6)     // 入口播种时,在 far 行附近取多少行均值
#define DETOUR_ENTRY_HALF_WIDTH      (28.0f) // 入口侧边线缺失时,用中线估一个默认半赛道宽
// —— L3 弯道航位推算(盲区参考中线)——
#define DETOUR_DR_ENABLE            (0)     // 1=开启航位推算参考中线, 0=参考中线退化为 START_MIDDLE_COLUMN
#define DETOUR_DR_FIT_ROWS          (6)     // 入口中线斜率拟合行数(从 far 行向近端取)
#define DETOUR_DR_COL_PER_DEG       (1.0f)  // yaw 每度转角 → 图像列偏移换算(实车标定)

//=================================================== 绕行控制结构体 =================================================
struct DetourCtrl
{
    volatile DetourState state;     // 状态机当前态(速度线程写,模型线程读)
    uint8_t  dir;                   // 1=左绕(咬左线) 2=右绕(咬右线)

    int32_t  encoder_dist;          // 绕行里程累加(脉冲,左+右);进入 DETOURING 清零
    int16_t  slowdown_frames;       // SLOW_DOWN 计帧,超时兜底

    float    target_col;            // 跟踪目标列(低通+限幅后)
    uint8_t  edge_col;              // 本帧扫到的边缘列
    bool     edge_valid;            // 本帧边缘是否可信
    uint8_t  lost_count;            // 连续丢线帧数 → 里程前馈兜底
    uint8_t  recover_count;         // 双边线恢复稳定帧计数(退出确认)
    bool     locked_once;           // 绕行期间是否至少真实咬住过一次目标边线
    bool     wait_red_clear;        // 直行通过后等待当前红块彻底消失,避免同一目标重复触发
    volatile uint16_t rearm_frames; // 退出后冷却计帧,屏蔽同一红块二次触发

    // —— L3 航位推算(进入 DETOURING 时初始化)——
    float    dr_heading;            // 绕行内航向积分(°),进入时清零
    float    entry_mid_col;         // 进入绕行时 far 行中线列,供切回参考
    float    entry_mid_slope;       // 入口中线斜率(列/行),代表入口弯向
    float    ref_mid_col;           // 推算的参考中线列(盲区缓漂目标 + 退出辅助)

    DetourCtrl()
        : state(DETOUR_NORMAL), dir(0), encoder_dist(0), slowdown_frames(0),
          target_col(0), edge_col(0), edge_valid(false), lost_count(0), recover_count(0), locked_once(false), wait_red_clear(false), rearm_frames(0),
          dr_heading(0), entry_mid_col(0), entry_mid_slope(0), ref_mid_col(0) {}
};
extern DetourCtrl detour;

//=================================================== 对外接口 =================================================
uint8_t detour_edge_scan(uint8_t dir);   // 扫贴边侧边缘外缘,返回列号;edge_valid 经 detour.edge_valid 输出
void    detour_state_update(void);       // 速度线程推进状态机
float   detour_differ(void);             // 按里程分段算误差(喂给外环PID),返回 differ
void    detour_accumulate_distance(void);// 速度线程里累加里程(DETOURING 时)
void    detour_dead_reckon_update(void); // 速度线程里积分航向、算参考中线列(L3)
void    detour_debug_print(void);        // 统一调试输出(节流+事件)

#endif
