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
    DETOUR_PRE_AIM,         // 弯道绕行前预瞄转向
    DETOUR_DETOURING        // 咬单侧边线绕行
};

enum DetourScene
{
    DETOUR_SCENE_STRAIGHT = 0,      // 直道: 红块走廊中心闭环
    DETOUR_SCENE_INNER_CURVE,       // 内弯: 走廊目标与赛道参考混合
    DETOUR_SCENE_OUTER_CURVE,       // 外弯: 赛道参考主导, 小幅避障
    DETOUR_SCENE_HAIRPIN_OUTER,     // 发卡外弯: 单主通道急弯,限制白域外投影
    DETOUR_SCENE_CROSS_OUTER        // 十字外弯: 多白域分支,防止投到邻道
};

//=================================================== 标定宏 =================================================
// —— 里程——
#define DETOUR_D_OUT                (2240)  // 切出段终点(里程,脉冲) ~10cm
#define DETOUR_D_BACK               (4480)  // 切回段起点(里程,脉冲) ~20cm
#define DETOUR_D_GUARD_BACK         (5600)  // 红块禁区仍有效时延后切回,避免车尾擦障碍
#define DETOUR_D_EXIT               (6720)  // 退出里程(脉冲) ~30cm
#define DETOUR_D_FORCE_EXIT         (10528) // 强制退出里程:超此里程无条件退出,防双边线恢复不了卡死 ~47cm
#define DETOUR_D_YAW_FORCE_EXIT     (14500) // 弯道/回压绕行延后强制退出,避免模板过早耗尽
// —— 横向 ——
#define DETOUR_RUN_BRIDGE           (2)     // 白行程内允许桥接的最大黑像素数(椒盐容错)
#define DETOUR_RUN_MIN_LEN          (4)     // 合格白行程最小长度(列),过滤碎段
#define DETOUR_RUN_SIDE_PENALTY     (30.0f) // 错误侧白行程的评分惩罚
#define DETOUR_RUN_WIDTH_GAIN       (0.2f)  // 白行程宽度评分增益,偏好更宽走廊
#define DETOUR_TRACK_OVERLAP_MARGIN (8)     // 主赛道连续白段逐行重叠/邻近容差
#define DETOUR_TRACK_ANCHOR_ROWS    (6)     // 近端主赛道锚定行数
#define DETOUR_CORRIDOR_CLEARANCE   (11)    // 红块左右禁区外扩列数,按车身宽度留安全距离
#define DETOUR_CORRIDOR_MIN_WIDTH   (8)     // 合格避障侧白色走廊最小宽度
#define DETOUR_CORRIDOR_MIN_ROWS    (3)     // 走廊目标最少有效行数
#define DETOUR_CORRIDOR_FRONT_ROWS  (5)     // 红块上沿向远端扩展扫描行
#define DETOUR_CORRIDOR_BACK_ROWS   (18)    // 红块下沿向近端扩展扫描行
#define DETOUR_RETURN_DRIFT         (2.0f)  // 红块消失/切回时目标回参考中线速度(列/帧)
#define DETOUR_RETURN_SEARCH_DRIFT  (6.0f)  // RETURN 丢线找回赛道时的目标回收速度(列/帧)
#define DETOUR_TARGET_OUT_CUT_LIMIT    (16.0f) // 切出段目标外偏上限,防外弯一进绕行冲出赛道
#define DETOUR_TARGET_OUT_HOLD_LIMIT   (18.0f) // 保持段目标外偏上限
#define DETOUR_TARGET_OUT_RETURN_LIMIT (8.0f)  // 切回段目标外偏收缩到该上限
#define DETOUR_CURVE_SAFE_OFFSET       (8.0f)  // 弯道绕行基础避障偏移
#define DETOUR_OUTER_SAFE_OFFSET       (5.0f)  // 外弯小幅避障偏移,防甩出视野
#define DETOUR_INNER_BLEND             (0.45f) // 内弯: 走廊目标权重
#define DETOUR_OUTER_BLEND             (0.15f) // 外弯: 走廊目标权重
#define DETOUR_CURVE_TARGET_LIMIT      (14.0f) // 弯道目标相对赛道参考最大偏移
#define DETOUR_RETURN_INWARD_BIAS      (12.0f) // RETURN 丢走廊时朝原赛道内侧主动搜索的偏移
#define DETOUR_RED_FALLBACK_HALF_WIDTH (8)     // 红框失效时,用红块中心估计的半宽
#define DETOUR_RED_GUARD_CLEARANCE     (14)    // 红块禁入区额外安全边界
#define DETOUR_HAIRPIN_RED_CLEARANCE   (16)    // 发卡外弯红块安全边界,避免贴障碍过近
#define DETOUR_CROSS_RED_CLEARANCE     (16)    // 十字外弯红块安全边界,减少撞图
#define DETOUR_RED_GUARD_LOST_FRAMES   (40)    // 红框短时丢检后继续锁存的帧数
#define DETOUR_RED_GUARD_CURVE_GAIN    (0.4f)  // 外弯越陡,禁入区越保守
#define DETOUR_RED_GUARD_CURVE_MAX     (8)     // 弯道禁入区最大额外扩张列数
#define DETOUR_GUARD_WHITE_SCAN_ROWS   (14)    // 禁入目标白域验证近端扫描行数
#define DETOUR_GUARD_WHITE_MIN_ROWS    (3)     // 禁入目标至少需要多少行白域支撑
#define DETOUR_GUARD_WHITE_MARGIN      (2)     // 目标离白域边界的最小余量
#define DETOUR_GUARD_WHITE_BLEND       (0.65f) // 禁入目标向白域投影点的融合权重
#define DETOUR_HAIRPIN_WHITE_BLEND     (0.20f) // 发卡外弯弱化白域外投影
#define DETOUR_CROSS_WHITE_BLEND       (0.00f) // 十字外弯禁用跨分支白域投影
#define DETOUR_OUTER_GUARD_LIMIT       (14.0f) // 外弯禁入/白域投影目标相对稳定中线的最大外偏
#define DETOUR_HAIRPIN_OUTER_LIMIT     (22.0f) // 发卡外弯允许更大绕行幅度,避免擦障碍
#define DETOUR_CROSS_OUTER_LIMIT       (13.0f) // 十字外弯防窜邻道的外偏上限
#define DETOUR_CROSS_RETURN_OUT_LIMIT  (8.0f)  // 十字切回后限制外偏,防止回压过头窜入邻道
#define DETOUR_CROSS_GUARD_RELEASE_DIST (4480) // 十字外弯到切回段释放红块横向禁入,优先回赛道
#define DETOUR_STRONG_OUTER_SCORE      (12.0f) // 超过该弯道分数认为外弯很陡
#define DETOUR_STRONG_OUTER_PRE_DIFF   (10.0f) // 强外弯预瞄误差,兼顾起绕与外甩
#define DETOUR_STRONG_OUTER_PRE_YAW    (5.0f)  // 强外弯预瞄角度,兼顾起绕与外甩
#define DETOUR_PRE_AIM_DIFF            (12.0f) // 预瞄转向目标图像误差绝对值
#define DETOUR_PRE_AIM_RATE            (2.0f)  // 预瞄误差目标变化速率(列/帧)
#define DETOUR_PRE_AIM_YAW             (6.0f)  // 预瞄阶段累计转角退出阈值(度)
#define DETOUR_PRE_AIM_MAX_DIST        (2400)  // 预瞄阶段最大里程
// —— 可信度/退出 ——
#define DETOUR_SCAN_ROWS            (8)     // 边缘扫描行数(从近往远)
#define DETOUR_MIN_ROWS             (5)     // 多行命中下限
#define DETOUR_MIN_STREAK           (3)     // 连续命中行数下限
#define DETOUR_LOST_MAX             (20)    // 连续丢线帧数 → 里程前馈兜底
#define DETOUR_RECOVER_FRAMES       (8)     // 双边线恢复稳定帧数(退出确认)
#define DETOUR_RECOVER_DEVIATION    (10.0f) // 退出确认:中线偏差阈值(列)
#define DETOUR_REARM_FRAMES         (120)   // 退出后冷却帧数(5ms*120=600ms),屏蔽同一红块二次触发
#define SLOWDOWN_TIMEOUT_FRAMES     (400)   // SLOW_DOWN 超时兜底帧数(5ms*400=2s)
// —— 误差平滑 ——
#define DETOUR_FILTER_ALPHA         (0.5f)  // 目标列低通新值权重
#define DETOUR_MAX_DELTA            (8.0f)  // 目标列单帧最大跳变(列)
// —— L2 丢线兜底缓漂 ——
#define DETOUR_RECOVER_LOST_TRIGGER (2)     // 连续丢线到该帧数后,提前进入切回搜索/兜底
#define DETOUR_RECOVER_CENTER_BAND  (12.0f) // 目标已接近中线时,提前进入切回搜索/兜底
#define DETOUR_ENTRY_SEED_ROWS       (6)     // 入口播种时,在 far 行附近取多少行均值
#define DETOUR_ENTRY_HALF_WIDTH      (28.0f) // 入口侧边线缺失时,用中线估一个默认半赛道宽
#define DETOUR_CURVE_THRESHOLD      (4.0f)  // 综合弯道分数超过该值认为弯道
#define DETOUR_OUTER_WEAK_THRESHOLD (2.5f)  // 弱外弯阈值,用于发卡弯提前分流
#define DETOUR_WHITE_SCORE_GAIN     (0.35f) // 主白域中心偏移参与弯道分数的权重
#define DETOUR_BRANCH_ROWS_CROSS    (9)     // 多白域分支行数达到该值认为十字/岔路
#define DETOUR_BRANCH_SCORE_CROSS   (12)    // 多白域分支总分达到该值认为十字/岔路
#define DETOUR_CROSS_STRONG_SCORE   (8.0f)  // 分支存在且外弯很强时按十字处理
#define DETOUR_BRANCH_ROWS_CURVE    (5)     // 弱外弯进入发卡/十字分支所需的最少白域分支行
#define DETOUR_BRANCH_SCORE_CURVE   (5)     // 弱外弯进入发卡/十字分支所需的最少白域分支分
#define DETOUR_CROSS_RETURN_ROWS    (18)    // 十字切回时下半区搜索行数
#define DETOUR_CROSS_RETURN_MIN_ROWS (3)    // 十字切回局部赛道最少命中行数
#define DETOUR_CROSS_RETURN_STEP    (10.0f) // 十字切回目标单帧最大步进
#define DETOUR_CROSS_LONG_WHITE_ROWS (30)   // 十字切回丢线时,下半区最长白列搜索高度
#define DETOUR_CROSS_LONG_WHITE_MIN_LEN (9) // 最长白列最小连续白长度,过滤孤立信标
#define DETOUR_CROSS_LONG_WHITE_BOTTOM_ROWS (7) // 需要连接到近端的行数范围
#define DETOUR_CROSS_LONG_WHITE_BOTTOM_MIN (2)  // 近端命中下限,防圆形信标被当赛道
#define DETOUR_CROSS_LONG_WHITE_MARGIN (4)  // 最长白列搜索左右边界余量
#define DETOUR_CROSS_LONG_WHITE_BRANCH_ROWS (5) // 最长白列兜底必须有分支证据,防直道误触发
#define DETOUR_CROSS_LONG_WHITE_LATCH_FRAMES (12) // 最长白列短时丢失后锁存帧数
#define DETOUR_HAIRPIN_BRANCH_AREA_MIN (250.0f) // 大红块+分支白域时按发卡处理,防误归直道
#define DETOUR_NEAR_RED_BOTTOM_ROW    (64)    // 红块已到近端时跳过预瞄,避免车头先碰障碍
#define DETOUR_CROSS_RETURN_TARGET_LIMIT (16.0f) // 十字最长白列/局部回归相对入口中线最大切回幅度
#define DETOUR_CURVE_REF_LIMIT        (8.0f)  // 发卡/十字绕行参考中线相对入口的最大漂移
#define DETOUR_CURVE_REF_ACCEPT_BAND  (12.0f) // 发卡/十字只接受接近入口的可见中线
#define DETOUR_CROSS_GUARD_RELEASE_LOST_FRAMES (16) // 十字红块禁区释放需更长丢检确认
#define DETOUR_YAW_RETURN_RATIO      (0.80f) // 外弯切回前,反向压回绕出角度的比例
#define DETOUR_YAW_RETURN_MIN        (5.0f)  // 反向压角最小目标角度
#define DETOUR_YAW_RETURN_MAX        (30.0f) // 反向压角最大目标角度
#define DETOUR_YAW_RETURN_DIFF       (18.0f) // 反向压角期间固定图像误差
#define DETOUR_YAW_RETURN_MAX_DIST   (5200)  // 反向压角最大里程,防止长时间盲压
#define DETOUR_YAW_RETURN_HEADING_TRIGGER (12.0f) // 误判直道但航向已外偏到该角度时,强制反向压角
#define DETOUR_YAW_RETURN_DONE_HEADING (10.0f) // 当前外偏航向回到该角度内才优先结束回压
#define DETOUR_YAW_RETURN_EARLY_HEADING (24.0f) // 外偏航向过大时提前进入回压,避免继续向邻道甩出
#define DETOUR_YAW_GUARD_RELEASE_LOST_FRAMES (12) // 回压完成后红块丢失到该帧数才释放禁区
#define DETOUR_GUARD_RETURN_CENTER_LIMIT (8.0f) // 回压后红块仍锁存时,目标最多回到中心附近该范围
#define DETOUR_GUARD_RETURN_MIN_CLEARANCE (4) // 回压后保守回中时仍保留的红块最小间隙
// —— L3 弯道航位推算(盲区参考中线)——
#define DETOUR_DR_ENABLE            (0)     // 1=开启航位推算参考中线, 0=参考中线退化为 START_MIDDLE_COLUMN
#define DETOUR_DR_COL_PER_DEG       (1.0f)  // yaw 每度转角 → 图像列偏移换算(实车标定)
#define DETOUR_REF_DRIFT            (1.5f)  // DR 关闭时,RETURN 段参考中线每帧最大缓漂列数
#define DETOUR_REF_LIMIT            (20.0f) // 绕行参考中线相对入口中线的最大漂移,防十字弯假中线污染
#define DETOUR_REF_ACCEPT_BAND      (26.0f) // 可见中线接近入口中线到该范围内才允许更新参考中线
#define DETOUR_REF_WHITE_WEIGHT     (0.35f) // 主白域中心参与动态参考中线的权重
#define DETOUR_CENTER_EXIT_SCALE    (2.5f)  // 中心列退出判据相对 DETOUR_RECOVER_DEVIATION 的放宽倍数
#define DETOUR_EXIT_RED_LOST_FRAMES (4)     // 红块禁入区清掉若干帧后才允许正常退出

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
    float    ref_mid_col;           // 推算的参考中线列(盲区缓漂目标 + 退出辅助)
    DetourScene scene;              // 入口锁存的直道/弯道场景
    float    entry_curve_score;     // 入口综合弯道分数
    float    entry_white_center;    // 入口主白域中心
    uint8_t  entry_branch_rows;     // 入口多白域分支行数
    uint8_t  entry_branch_score;    // 入口多白域分支总分
    float    pre_aim_target_diff;   // 预瞄目标图像误差
    float    pre_aim_yaw_target;    // 预瞄阶段累计转角目标
    float    pre_aim_cmd_diff;      // 预瞄当前输出误差
    float    pre_aim_yaw;           // 预瞄阶段 yaw 积分
    uint8_t  pre_aim_exit_reason;   // 1=yaw 2=dist 3=straight/disabled
    float    out_yaw_peak;          // 外弯绕出阶段累计航向峰值(带符号)
    float    yaw_return_start;      // 反向压角开始时的累计航向
    float    yaw_return_target;     // 本次反向压角目标角度
    int32_t  yaw_return_start_dist; // 反向压角开始里程
    bool     yaw_return_active;     // 外弯 RETURN 前反向压角子阶段
    bool     yaw_return_done;       // 本次绕行反向压角是否已完成
    bool     red_guard_valid;       // 绕行中锁存的红块禁入区是否有效
    int16_t  red_guard_left;        // 锁存红块左边界(半分辨率列)
    int16_t  red_guard_right;       // 锁存红块右边界(半分辨率列)
    uint8_t  red_guard_lost;        // 红框连续丢检帧数
    bool     red_guard_clamped;     // 本帧目标是否被红块禁入区裁剪
    float    red_guard_before;      // 裁剪前目标列,用于日志
    bool     red_guard_white_ok;    // 禁入目标是否有白域支撑
    uint8_t  red_guard_white_rows;  // 禁入目标白域支撑行数
    float    red_guard_white_target;// 白域投影目标
    bool     red_guard_outer_limited;// 外弯硬边界是否介入
    float    red_guard_outer_before; // 外弯硬边界裁剪前目标
    bool     red_guard_conflict;    // 红块安全侧与外弯硬边界是否冲突
    bool     red_guard_released;    // 十字切回段是否释放红块横向禁入
    bool     cross_return_used;     // 十字切回局部赛道搜索是否生效
    float    cross_return_target;   // 十字切回局部赛道搜索目标
    bool     cross_long_white_used; // 十字切回丢线时最长白列兜底是否生效
    uint8_t  cross_long_white_col;  // 最长白列列号
    uint8_t  cross_long_white_len;  // 最长白列长度
    float    cross_long_white_target; // 最长白列锁存目标
    uint8_t  cross_long_white_lost; // 最长白列连续丢失帧数

    DetourCtrl()
        : state(DETOUR_NORMAL), dir(0), encoder_dist(0), slowdown_frames(0),
          target_col(0), edge_col(0), edge_valid(false), lost_count(0), recover_count(0), locked_once(false), wait_red_clear(false), rearm_frames(0),
          dr_heading(0), entry_mid_col(0), ref_mid_col(0),
          scene(DETOUR_SCENE_STRAIGHT), entry_curve_score(0), entry_white_center(0),
          entry_branch_rows(0), entry_branch_score(0),
          pre_aim_target_diff(0), pre_aim_yaw_target(0), pre_aim_cmd_diff(0), pre_aim_yaw(0), pre_aim_exit_reason(0),
          out_yaw_peak(0), yaw_return_start(0), yaw_return_target(0), yaw_return_start_dist(0),
          yaw_return_active(false), yaw_return_done(false),
          red_guard_valid(false), red_guard_left(0), red_guard_right(0), red_guard_lost(0),
          red_guard_clamped(false), red_guard_before(0),
          red_guard_white_ok(false), red_guard_white_rows(0), red_guard_white_target(0),
          red_guard_outer_limited(false), red_guard_outer_before(0), red_guard_conflict(false),
          red_guard_released(false),
          cross_return_used(false), cross_return_target(0),
          cross_long_white_used(false), cross_long_white_col(0), cross_long_white_len(0),
          cross_long_white_target(0), cross_long_white_lost(DETOUR_CROSS_LONG_WHITE_LATCH_FRAMES) {}
};
extern DetourCtrl detour;

//=================================================== 对外接口 =================================================
uint8_t detour_edge_scan(uint8_t dir);   // 扫贴边侧边缘外缘,返回列号;edge_valid 经 detour.edge_valid 输出
bool    detour_is_active(void);          // PRE_AIM/DETOURING 均视为绕行控制激活
void    detour_state_update(void);       // 速度线程推进状态机
float   detour_differ(void);             // 按里程分段算误差(喂给外环PID),返回 differ
void    detour_accumulate_distance(void);// 速度线程里累加里程(DETOURING 时)
void    detour_dead_reckon_update(void); // 速度线程里积分航向、算参考中线列(L3)
void    detour_debug_print(void);        // 统一调试输出(节流+事件)

#endif
