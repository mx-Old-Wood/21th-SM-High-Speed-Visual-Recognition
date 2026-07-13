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

enum DetourSubPhase
{
    DETOUR_SUB_CUT_OUT_FAST = 0,    // 快速切出到障碍外侧
    DETOUR_SUB_FRONT_CLEAR_HOLD,    // 车头清障后压住外甩,但不允许回到障碍前方
    DETOUR_SUB_SIDE_PARALLEL,       // 车身清障后短暂平行稳定
    DETOUR_SUB_YAW_RETURN,          // 回收前先按绕出峰值比例回压姿态
    DETOUR_SUB_RETURN_HOME          // 障碍通过后回收
};

enum DetourTargetSource
{
    DETOUR_TARGET_NONE = 0,
    DETOUR_TARGET_EDGE,
    DETOUR_TARGET_CORRIDOR,
    DETOUR_TARGET_RECOVER
};

//=================================================== 标定宏 =================================================
// —— 里程——
#define DETOUR_D_OUT                (2240)  // 切出段终点(里程,脉冲) ~10cm
#define DETOUR_D_BACK               (4480)  // 切回段起点(里程,脉冲) ~20cm
#define DETOUR_D_GUARD_BACK         (5600)  // 红块禁区仍有效时延后切回,避免车尾擦障碍
#define DETOUR_D_EXIT               (6720)  // 退出里程(脉冲) ~30cm
#define DETOUR_D_FORCE_EXIT         (10528) // 强制退出里程:超此里程无条件退出,防双边线恢复不了卡死 ~47cm
#define DETOUR_D_YAW_FORCE_EXIT     (14500) // 回压绕行延后强制退出,避免模板过早耗尽
#define DETOUR_D_RETURN_FORCE_EXIT  (18000) // 回收中姿态未回正时继续给回收距离,避免刚回拉就强退
// —— 横向 ——
#define DETOUR_RUN_BRIDGE           (2)     // 白行程内允许桥接的最大黑像素数(椒盐容错)
#define DETOUR_RUN_MIN_LEN          (4)     // 合格白行程最小长度(列),过滤碎段
#define DETOUR_RUN_SIDE_PENALTY     (30.0f) // 错误侧白行程的评分惩罚
#define DETOUR_RUN_WIDTH_GAIN       (0.2f)  // 白行程宽度评分增益,偏好更宽走廊
#define DETOUR_TRACK_OVERLAP_MARGIN (8)     // 主赛道连续白段逐行重叠/邻近容差
#define DETOUR_TRACK_ANCHOR_ROWS    (6)     // 近端主赛道锚定行数
#define DETOUR_TRACK_CENTER_MIN_ROWS (5)    // 主赛道连通链中心至少需要的有效行数
#define DETOUR_EDGE_OUTWARD_OFFSET  (2.0f)  // 咬线目标向绕行外侧扩展量(半分辨率列,2列约等于原图4像素)
#define DETOUR_CORRIDOR_CLEARANCE   (11)    // 远端期望白域余量(半分辨率列)
#define DETOUR_CORRIDOR_MIN_WIDTH   (8)     // 合格避障侧白色走廊最小宽度
#define DETOUR_CORRIDOR_MIN_ROWS    (3)     // 走廊目标最少有效行数
#define DETOUR_CORRIDOR_FRONT_ROWS  (5)     // 红块上沿向远端扩展扫描行
#define DETOUR_CORRIDOR_BACK_ROWS   (18)    // 红块下沿向近端扩展扫描行
#define DETOUR_RETURN_DRIFT         (2.0f)  // 红块消失/切回时目标回参考中线速度(列/帧)
#define DETOUR_RETURN_SEARCH_DRIFT  (2.0f)  // RETURN 丢线找回赛道时的目标回收速度(列/帧)
#define DETOUR_TARGET_OUT_CUT_LIMIT    (10.0f) // 切出段目标外偏上限,防早期 yaw 过冲
#define DETOUR_TARGET_OUT_CUT_MIN      (6.0f)  // 高速自适应后切出外偏下限
#define DETOUR_TARGET_OUT_HOLD_LIMIT   (18.0f) // 保持段目标外偏上限
#define DETOUR_TARGET_OUT_HOLD_MIN     (12.0f) // 高速自适应后保持段外偏下限
#define DETOUR_TARGET_OUT_RETURN_LIMIT (8.0f)  // 切回段目标外偏收缩到该上限
#define DETOUR_TARGET_OUT_RETURN_MIN   (6.0f)  // 高速自适应后切回外偏下限
#define DETOUR_BODY_RETURN_LIMIT       (14.0f) // 车身清障后回收目标最大跨中线幅度,防反打窜邻道
#define DETOUR_RETURN_INWARD_BIAS      (6.0f)  // RETURN 丢线时朝原赛道内侧主动搜索的偏移
#define DETOUR_RETURN_INWARD_MAX       (10.0f) // 高速 RETURN 丢线最大回收偏移
#define DETOUR_RED_FALLBACK_HALF_WIDTH (8)     // 红框失效时,用红块中心估计的半宽
#define DETOUR_RED_GUARD_CLEARANCE     (14)    // 远端硬碰撞余量,包含车身宽度(半分辨率列)
#define DETOUR_RED_GUARD_LOST_FRAMES   (40)    // 红框短时丢检后继续锁存的帧数
#define DETOUR_FRONT_CLEAR_MIN_DIST    (1800)  // 车头清障最小里程,此前只允许继续切出
#define DETOUR_FRONT_CLEAR_LOST_FRAMES (2)     // 红块短丢且里程足够时认为车头已绕过前沿
#define DETOUR_FRONT_CLEAR_HEADING     (18.0f) // 外偏到该航向且里程足够时进入车头清障保持
#define DETOUR_FRONT_CLEAR_LOST_HEADING (10.0f) // 红块短丢时仍需建立最低外偏航向,防低yaw提前回绕
#define DETOUR_RED_PASS_LOST_FRAMES    (16)    // 红块持续丢失约240ms后才允许确认车身通过
#define DETOUR_RED_PASS_MIN_DIST       (5600)  // 至少到该里程后才允许判定障碍已通过
#define DETOUR_RED_PASS_FORCE_DIST     (11200) // 长距离仍未稳定丢红时,结合姿态允许兜底判通过
#define DETOUR_BODY_CLEAR_HEADING_MAX  (38.0f) // 航向过大时不确认车身清障,避免过早大回收
#define DETOUR_BODY_CLEAR_FORCE_DIST   (6800)  // 车身清障最小里程,防短时丢红触发提前回绕
#define DETOUR_GUARD_WHITE_SCAN_ROWS   (14)    // 禁入目标白域验证近端扫描行数
#define DETOUR_GUARD_WHITE_MIN_ROWS    (3)     // 禁入目标至少需要多少行白域支撑
#define DETOUR_GUARD_WHITE_MARGIN      (2)     // 目标离白域边界的最小余量
#define DETOUR_OUTWARD_GUARD_LIMIT     (14.0f) // 红框/白域目标相对入口中线的最大外偏
// —— 可信度/退出 ——
#define DETOUR_SCAN_ROWS            (8)     // 边缘扫描行数(从近往远)
#define DETOUR_MIN_ROWS             (5)     // 多行命中下限
#define DETOUR_MIN_STREAK           (3)     // 连续命中行数下限
#define DETOUR_LOST_MAX             (20)    // 连续丢线帧数 → 里程前馈兜底
#define DETOUR_RECOVER_FRAMES       (8)     // 双边线恢复稳定帧数(退出确认)
#define DETOUR_RECOVER_DEVIATION    (10.0f) // 退出确认:中线偏差阈值(列)
#define DETOUR_REARM_FRAMES         (120)   // 退出后冷却帧数(5ms*120=600ms),屏蔽同一红块二次触发
#define SLOWDOWN_TIMEOUT_FRAMES     (400)   // SLOW_DOWN 超时兜底帧数(5ms*400=2s)
#define DETOUR_SLOW_RED_LOST_EXIT_FRAMES (20) // SLOW_DOWN 红块消失且模型无结论时提前退出
// —— 误差平滑 ——
#define DETOUR_FILTER_ALPHA         (0.5f)  // 目标列低通新值权重
#define DETOUR_MAX_DELTA            (8.0f)  // 目标列单帧最大跳变(列)
#define DETOUR_PRE_BODY_EDGE_STEP   (4.0f)  // 车身未清障前,边线目标单帧步进,避免切出角度突变
#define DETOUR_PRE_BODY_EDGE_STEP_SPEED_GAIN (0.5f) // 高速下边线目标步进增益
#define DETOUR_PRE_BODY_EDGE_STEP_MAX (7.0f) // 车身未清障前边线目标最大步进
#define DETOUR_CUT_OUT_EDGE_STEP    (6.5f)  // CUT_OUT车头未清障时目标逼近步进,只加快切出速度不改最终目标
#define DETOUR_CUT_OUT_STEP_SPEED_GAIN (0.8f) // 高速下CUT_OUT步进增益
#define DETOUR_CUT_OUT_EDGE_STEP_MAX (10.0f) // CUT_OUT目标逼近最大步进
#define DETOUR_CUT_URGENT_BOTTOM_ROW (56)    // 入口红块底边达到该行视为紧急切出
#define DETOUR_CUT_URGENT_AREA      (70.0f)  // 入口红块面积达到该值视为紧急切出
#define DETOUR_PRE_BODY_OUT_START   (8.0f)  // 车身未清障前起始允许外偏,防入口目标一步打满
#define DETOUR_PRE_BODY_OUT_RAMP    (10.0f) // 车身未清障前随里程逐步放开的外偏增量
#define DETOUR_PRE_BODY_OUT_RAMP_DIST (3600) // 外偏包络放开到最大所需里程
#define DETOUR_PRE_BODY_OUT_MAX     (18.0f) // 车身未清障前最终允许外偏上限
#define DETOUR_PRE_BODY_HEADING_LIMIT (18.0f) // 车身未清障前超过该外偏航向后收紧外偏包络
#define DETOUR_PRE_BODY_HEADING_OUT (7.0f)  // 航向过大时保留的最大外偏
#define DETOUR_PRE_BODY_HEADING_FREEZE (18.0f) // 车身未清障时达到该航向后冻结继续外偏
#define DETOUR_PRE_BODY_HEADING_RETURN (26.0f) // 车身未清障时达到该航向后允许回正
#define DETOUR_PRE_BODY_HEADING_CRITICAL (40.0f) // 未清障航向极大时强制压到有限切出,防继续外甩
#define DETOUR_PRE_BODY_CRITICAL_MARGIN (4.0f) // 极限航向下保留的入口外侧余量
#define DETOUR_PRE_BODY_HEADING_RETURN_STEP (9.0f) // 未清障航向过大时每帧回正步进
#define DETOUR_PRE_BODY_HEADING_RETURN_STEP_MAX (16.0f) // 高速未清障回正最大步进
#define DETOUR_PRE_BODY_RETURN_MARGIN  (7.0f) // 未清障回正时距离入口中线的最小外侧余量
#define DETOUR_FRONT_CLEAR_BODY_MARGIN (12.0f) // 车身未清障前FRONT_CLEAR仍保留的外侧间隙,防车头贴障碍
#define DETOUR_FRONT_CLEAR_NEAR_BODY_MARGIN (14.0f) // 近端红块车身未清障外侧间隙
#define DETOUR_FRONT_CUT_MIN_DIFF      (10.0f) // 车头未清障前最低切出指令,避免目标被收回到近直行
#define DETOUR_FRONT_CUT_NEAR_MIN_DIFF (14.0f) // 近端红块最低切出指令
#define DETOUR_FRONT_CUT_SPEED_GAIN    (1.0f)  // 高速下最低切出指令增益
#define DETOUR_FRONT_CUT_MAX_DIFF      (17.0f) // 最低切出指令上限,避免恢复直角切出
#define DETOUR_FRONT_CUT_CRITICAL_DIFF (10.0f) // 航向临界后仍保留的图像切出指令
#define DETOUR_FRONT_CUT_MAX_OUT       (24.0f) // 最低切出允许突破的入口外偏上限
#define DETOUR_RETURN_HEADING_LIMIT    (36.0f) // 回收阶段航向大于该值时限制跨中线大回收
#define DETOUR_RETURN_HEADING_BAND     (8.0f)  // 大航向回收初始目标限制在入口附近该范围
#define DETOUR_RETURN_HEADING_BAND_GAIN (8.0f) // 大航向回收每段距离释放的入口范围
#define DETOUR_RETURN_HEADING_BAND_DIST (1000) // 大航向回收范围释放距离
#define DETOUR_RETURN_HEADING_BAND_MAX (30.0f) // 大航向回收目标最大入口范围
#define DETOUR_RETURN_GYRO_GRACE_DIST  (1000)  // RETURN 初期给航向回减的惯性缓冲里程
#define DETOUR_RETURN_GYRO_DROP_MIN    (8.0f)  // RETURN 后至少需要从外甩峰值回减的角度
#define DETOUR_RETURN_GYRO_DROP_RATIO  (0.25f) // RETURN 后至少回减外甩峰值的比例
#define DETOUR_RETURN_GYRO_PEAK_MARGIN (3.0f)  // RETURN 航向超过峰值该余量即判定仍在外甩
#define DETOUR_NEAR_PRE_BODY_OUT_START (15.0f) // 近障碍入场时起始外偏,避免车头正撞
#define DETOUR_NEAR_PRE_BODY_OUT_RAMP  (8.0f)  // 近障碍入场时外偏放开增量
#define DETOUR_NEAR_PRE_BODY_OUT_RAMP_DIST (1800) // 近障碍外偏快速放开里程
#define DETOUR_NEAR_PRE_BODY_OUT_MAX   (24.0f) // 近障碍入场时车身未清障最大外偏
#define DETOUR_NEAR_PRE_BODY_HEADING_OUT (15.0f) // 近障碍航向偏大时仍保留的外偏
#define DETOUR_NEAR_PRE_BODY_RETURN_MARGIN (9.0f) // 近障碍未清障回正时保留的最小外侧余量
#define DETOUR_PRE_BODY_YAW_GUARD_HEADING (28.0f) // 未清障外甩保护触发角,限制继续向邻道外甩
#define DETOUR_PRE_BODY_YAW_GUARD_STRONG_HEADING (36.0f) // 未清障强外甩保护触发角
#define DETOUR_PRE_BODY_YAW_GUARD_MARGIN (10.0f) // 未清障外甩保护保留的入口外侧余量
#define DETOUR_NEAR_PRE_BODY_YAW_GUARD_MARGIN (12.0f) // 近障碍外甩保护保留的入口外侧余量
#define DETOUR_PRE_BODY_YAW_GUARD_STRONG_MARGIN (7.0f) // 强外甩时允许更靠近入口中线,防窜道
#define DETOUR_NEAR_PRE_BODY_YAW_GUARD_STRONG_MARGIN (9.0f) // 近障碍强外甩仍保留余量,防擦障碍
#define DETOUR_PRE_BODY_YAW_GUARD_SPEED_FACTOR (0.20f) // 未清障强外甩时继续压速,避免yaw冲到60~70度
#define DETOUR_PRE_BODY_YAW_RATE_LIMIT_HEADING (28.0f) // 未清障开始限制继续外向差速的yaw
// —— L2 丢线兜底缓漂 ——
#define DETOUR_RECOVER_LOST_TRIGGER (2)     // 连续丢线到该帧数后,提前进入切回搜索/兜底
#define DETOUR_RECOVER_CENTER_BAND  (12.0f) // 目标已接近中线时,提前进入切回搜索/兜底
#define DETOUR_ENTRY_SEED_ROWS       (6)     // 入口播种时,在 far 行附近取多少行均值
#define DETOUR_ENTRY_HALF_WIDTH      (28.0f) // 入口侧边线缺失时,用中线估一个默认半赛道宽
#define DETOUR_NEAR_RED_BOTTOM_ROW    (60)    // 红块已到近端时加强切出保护
#define DETOUR_NEAR_RED_CLEAR_DIST    (5600)  // 近障碍入场时,该里程前优先保证切出间隙
#define DETOUR_NEAR_RED_EXTRA_CLEARANCE (8)   // 近端相对远端增加的最大车身余量
#define DETOUR_CLEARANCE_FAR_BOTTOM_ROW (50)  // 红框底边处于该行及更远时使用远端余量
#define DETOUR_CLEARANCE_NEAR_BOTTOM_ROW (60) // 红框底边到近障碍阈值时余量增长到最大值
#define DETOUR_RED_GUARD_RELEASE_STEP (1.0f)  // 车头清障后安全边界每图像帧向内释放列数
#define DETOUR_NEAR_RED_SPEED_FACTOR  (0.32f) // 近障碍切出速度系数上限
#define DETOUR_CUT_OUT_EARLY_SPEED_FACTOR (0.24f) // CUT_OUT初段yaw未建立前速度系数上限,降低正面撞风险
#define DETOUR_CUT_OUT_EARLY_YAW      (10.0f) // CUT_OUT初段认为横向转角已建立的外向yaw阈值
#define DETOUR_CUT_OUT_LAG_DIST       (1500)  // 已前进到该里程但yaw仍不足时开始限制外轮
#define DETOUR_CUT_OUT_LAG_YAW        (8.0f)  // CUT_OUT外轮限速的yaw滞后阈值
#define DETOUR_YAW_RETURN_RATIO      (0.75f) // 绕行回压比例,先收姿态再回位置
#define DETOUR_YAW_RETURN_MIN        (5.0f)  // 反向压角最小目标角度
#define DETOUR_YAW_RETURN_MAX        (30.0f) // 反向压角最大目标角度
#define DETOUR_YAW_RETURN_MAX_DIST   (5200)  // 反向压角最大里程,防止长时间盲压
#define DETOUR_YAW_RETURN_INWARD_STEP (8.0f) // 回压激活时每帧至少给出的内侧回收目标步长
#define DETOUR_YAW_RETURN_HEADING_TRIGGER (12.0f) // 航向已外偏到该角度时,强制反向压角
#define DETOUR_YAW_RETURN_DONE_HEADING (10.0f) // 当前外偏航向回到该角度内才优先结束回压
#define DETOUR_YAW_RETURN_EARLY_HEADING (24.0f) // 外偏航向过大时提前进入回压,避免继续向邻道甩出
#define DETOUR_HEADING_GUARD_TRIGGER (10.0f) // 外偏航向超过该值,提前限制继续外甩
#define DETOUR_HEADING_GUARD_MIN     (6.0f)  // 高速自适应后航向保护最小触发角
#define DETOUR_HEADING_GUARD_STEP    (16.0f) // 航向保护每帧向入口中线回收步长
#define DETOUR_HEADING_GUARD_STEP_MAX (24.0f) // 高速自适应后最大回收步长
#define DETOUR_HOLD_YAW_ZERO_LOST_TRIGGER (1) // HOLD 丢线到该帧数后,启用航向回零辅助
#define DETOUR_HOLD_YAW_ZERO_HEADING (10.0f)  // HOLD 丢线时外偏航向超过该角度才回零
#define DETOUR_HOLD_YAW_ZERO_HEADING_MIN (7.0f) // 高速自适应后 HOLD 回零最小触发角
#define DETOUR_HOLD_YAW_ZERO_STEP    (6.0f)   // HOLD 丢线回零时每帧目标向入口中线回收步长
#define DETOUR_HOLD_YAW_ZERO_STEP_MAX (10.0f) // 高速自适应后 HOLD 回零最大步长
#define DETOUR_YAW_GUARD_RELEASE_LOST_FRAMES (12) // 回压完成后红块丢失到该帧数才释放禁区
#define DETOUR_YAW_RETURN_TIMEOUT_HEADING_MAX (14.0f) // 回压超时后仍大于该外偏角,不允许置完成
#define DETOUR_EXIT_HEADING_MAX      (12.0f) // 姿态未回正到该角度内,不允许正常交还循迹
#define DETOUR_FORCE_RETURN_LOST_TRIGGER (4) // 丢线达到该帧数且航向外偏时进入强制回收
#define DETOUR_FORCE_RETURN_HEADING  (14.0f) // 强制回收外偏航向触发角
#define DETOUR_FORCE_RETURN_HEADING_MIN (9.0f) // 高速自适应后强制回收最小触发角
#define DETOUR_FORCE_RETURN_BIAS     (12.0f) // 强制回收目标相对入口中线的内侧偏移
#define DETOUR_FORCE_RETURN_BIAS_MAX (24.0f) // 强制回收内侧偏移上限
#define DETOUR_FORCE_RETURN_STEP     (8.0f)  // 强制回收目标单帧步进
#define DETOUR_FORCE_RETURN_STEP_MAX (16.0f) // 强制回收目标单帧步进上限
#define DETOUR_COUNTER_YAW_DONE_HEADING  (10.0f) // 外偏航向回到该角度内,反打完成
#define DETOUR_COUNTER_YAW_DONE_HEADING_MIN (7.0f) // 高速自适应后最小完成角
#define DETOUR_COUNTER_YAW_MIN_DIST      (900)    // 反打最短持续里程,避免刚触发就退出
#define DETOUR_COUNTER_YAW_MAX_DIST      (4200)   // 反打最长持续里程
#define DETOUR_COUNTER_YAW_BIAS          (14.0f)  // 反打目标相对入口中线的内侧偏移
#define DETOUR_COUNTER_YAW_BIAS_MAX      (30.0f)  // 高速/大航向反打最大内侧偏移
#define DETOUR_COUNTER_YAW_STEP          (14.0f)  // 反打目标单帧最大步进
#define DETOUR_COUNTER_YAW_STEP_MAX      (30.0f)  // 高速反打最大步进
#define DETOUR_CLEAR_COUNTER_STEP        (8.0f)   // 车身未清障时目标单帧变化步进
#define DETOUR_CLEAR_COUNTER_STEP_MAX    (14.0f)  // 高速清障反打最大步进
#define DETOUR_PARALLEL_HOLD_DIST        (1600)   // 反打完成后平行保持里程
#define DETOUR_PARALLEL_HOLD_BIAS        (6.0f)   // 平行保持相对入口中线的小内侧偏移
#define DETOUR_PARALLEL_HOLD_BIAS_MAX    (12.0f)  // 高速平行保持最大内侧偏移
#define DETOUR_COUNTER_YAW_SPEED_FACTOR  (0.35f)  // 反打阶段速度系数上限
// —— 高速自适应 ——
#define DETOUR_SPEED_ADAPT_BASE      (120.0f) // 120 以下保持原参数,超过后按档位自动收紧
#define DETOUR_SPEED_ADAPT_STEP      (20.0f)  // 每提升约 20 速度视为一个自适应档
#define DETOUR_SPEED_ADAPT_MAX_LEVEL (4.0f)   // 自适应最大档位,覆盖 200 左右速度
#define DETOUR_CUT_LIMIT_SPEED_GAIN  (1.5f) // 每档收紧切出外偏
#define DETOUR_HOLD_LIMIT_SPEED_GAIN (2.0f) // 每档收紧保持外偏
#define DETOUR_RETURN_LIMIT_SPEED_GAIN (0.5f) // 每档收紧切回外偏
#define DETOUR_HEADING_SPEED_GAIN    (1.5f) // 每档提前航向保护触发角
#define DETOUR_HEADING_STEP_SPEED_GAIN (2.0f) // 每档增加航向回收步长
#define DETOUR_HOLD_YAW_ZERO_SPEED_GAIN (1.0f) // 每档提前 HOLD 丢线回零触发角
#define DETOUR_HOLD_YAW_ZERO_STEP_SPEED_GAIN (1.0f) // 每档增加 HOLD 丢线回零步长
#define DETOUR_RETURN_INWARD_SPEED_GAIN (1.0f) // 每档增加 RETURN 丢线内侧搜索偏移
#define DETOUR_RETURN_SEARCH_SPEED_GAIN (0.8f) // 每档增加 RETURN 丢线目标回收速度
#define DETOUR_RETURN_SEARCH_DRIFT_MAX  (5.0f) // 高速 RETURN 丢线目标回收速度上限
#define DETOUR_FORCE_RETURN_HEADING_SPEED_GAIN (1.0f) // 每档提前强制回收触发角
#define DETOUR_FORCE_RETURN_BIAS_SPEED_GAIN (2.0f) // 每档增加强制回收内侧偏移
#define DETOUR_FORCE_RETURN_BIAS_HEADING_GAIN (0.35f) // 外偏每度增加的强制回收偏移
#define DETOUR_FORCE_RETURN_BIAS_LOST_GAIN (0.25f) // 丢线每帧增加的强制回收偏移
#define DETOUR_FORCE_RETURN_STEP_SPEED_GAIN (2.0f) // 每档增加强制回收步进
#define DETOUR_COUNTER_YAW_DONE_SPEED_GAIN (0.8f) // 每档降低反打完成角
#define DETOUR_COUNTER_YAW_BIAS_SPEED_GAIN (2.0f) // 每档增加反打内侧偏移
#define DETOUR_COUNTER_YAW_BIAS_HEADING_GAIN (0.35f) // 外偏每度增加反打内侧偏移
#define DETOUR_COUNTER_YAW_STEP_SPEED_GAIN (3.0f) // 每档增加反打步进
#define DETOUR_PARALLEL_HOLD_BIAS_SPEED_GAIN (1.0f) // 每档增加平行保持内侧偏移
#define DETOUR_HEADING_RISK_SPEED_FACTOR (0.52f) // 航向风险时绕行速度系数上限
#define DETOUR_CRITICAL_SPEED_FACTOR (0.45f) // 红块/外甩冲突时绕行速度系数上限
#define DETOUR_FORCE_RETURN_SPEED_FACTOR (0.38f) // 强制回收阶段速度系数上限
// —— L3 航位推算(盲区参考中线)——
#define DETOUR_DR_ENABLE            (0)     // 1=开启航位推算参考中线, 0=参考中线退化为 START_MIDDLE_COLUMN
#define DETOUR_DR_COL_PER_DEG       (1.0f)  // yaw 每度转角 → 图像列偏移换算(实车标定)
#define DETOUR_REF_DRIFT            (1.5f)  // DR 关闭时,RETURN 段参考中线每帧最大缓漂列数
#define DETOUR_REF_LIMIT            (20.0f) // 绕行参考中线相对入口中线的最大漂移,防错误中线污染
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
    uint8_t  slow_red_lost_frames;  // SLOW_DOWN 红块丢失计帧,用于提前退出

    float    target_col;            // 跟踪目标列(低通+限幅后)
    uint8_t  edge_col;              // 本帧扫到的边缘列
    bool     edge_valid;            // 本帧边缘是否可信
    uint8_t  raw_edge_col;          // 红框/白域校验前的边线候选
    uint8_t  edge_reject_reason;    // 边线拒绝原因:0=通过 1=红框 2=白域
    uint8_t  target_source;         // 本帧主目标来源,仅用于调试定位控制权
    float    debug_base_target;     // 辅助/保护介入前的基础目标
    float    debug_planned_target;  // 辅助/阶段目标介入后的目标
    float    debug_filtered_target; // 滤波/步进后的目标
    float    debug_limited_target;  // 红块禁区/硬限幅后的目标
    uint8_t  lost_count;            // 连续丢线帧数 → 里程前馈兜底
    uint8_t  recover_count;         // 双边线恢复稳定帧计数(退出确认)
    bool     locked_once;           // 绕行期间是否至少真实咬住过一次目标边线
    bool     wait_red_clear;        // 直行通过后等待当前红块彻底消失,避免同一目标重复触发
    volatile uint16_t rearm_frames; // 退出后冷却计帧,屏蔽同一红块二次触发

    // —— L3 航位推算(进入 DETOURING 时初始化)——
    float    dr_heading;            // 绕行内航向积分(°),进入时清零
    float    entry_mid_col;         // 首次见红时 far 附近5行中线快照,作为本次绕行基准
    float    ref_mid_col;           // 推算的参考中线列(盲区缓漂目标 + 退出辅助)
    DetourSubPhase sub_phase;       // 绕行内部子阶段:切出/反打/平行/回收
    int32_t  sub_phase_start_dist;  // 当前子阶段开始里程
    float    parallel_target_col;   // 平行保持阶段锁存目标
    bool     entry_near_red;        // 入口红块是否近端/紧急,统一启用切出保护
    bool     entry_cut_urgent;      // 入口是否需要紧急切出响应(不改变最终目标,只加快逼近)
    int16_t  entry_red_bottom;      // 入口红块底部行快照
    float    out_yaw_peak;          // 绕出阶段累计航向峰值(带符号)
    float    yaw_return_start;      // 反向压角开始时的累计航向
    float    yaw_return_target;     // 本次反向压角目标角度
    int32_t  yaw_return_start_dist; // 反向压角开始里程
    bool     yaw_return_active;     // RETURN 前反向压角子阶段
    bool     yaw_return_done;       // 本次绕行反向压角是否已完成
    bool     heading_guard_active;  // 绕行航向外甩保护是否介入
    bool     hold_yaw_zero_active;  // HOLD 丢线时航向回零辅助是否介入
    bool     force_return_active;   // 丢线/外偏风险下强制向原赛道回收
    bool     pre_body_yaw_guard_active; // 车身未清障外甩保护是否介入
    bool     front_cut_min_active;  // 车头未清障最低切出指令是否介入
    float    front_cut_min_target;  // 最低切出指令对应目标列
    float    front_cut_min_diff;    // 最低切出指令幅度
    bool     red_guard_valid;       // 绕行中锁存的红块禁入区是否有效
    bool     front_clear;           // 车头是否已绕过障碍前沿,允许轻量反打压航向
    bool     body_clear;            // 障碍是否已确认通过,用于切换安全侧/回收阶段
    int16_t  red_guard_left;        // 锁存红块左边界(半分辨率列)
    int16_t  red_guard_right;       // 锁存红块右边界(半分辨率列)
    int16_t  red_guard_top;         // 锁存红块上边界(半分辨率行)
    int16_t  red_guard_bottom;      // 锁存红块下边界(半分辨率行)
    float    red_safe_boundary;     // 结合透视余量并单向缓释后的绕行侧安全边界
    bool     red_safe_boundary_valid; // 安全边界是否已初始化
    uint8_t  red_guard_lost;        // 红框连续丢检帧数
    bool     red_guard_risk;        // 当前目标是否越过红块安全边界,仅触发降速
    bool     red_guard_outer_limited;// 外向硬边界是否介入
    float    red_guard_outer_before; // 外向硬边界裁剪前目标
    bool     red_guard_conflict;    // 当前目标触碰红块禁区,仅用于风险降速

    DetourCtrl()
        : state(DETOUR_NORMAL), dir(0), encoder_dist(0), slowdown_frames(0), slow_red_lost_frames(0),
          target_col(0), edge_col(0), edge_valid(false), raw_edge_col(0), edge_reject_reason(0),
          target_source(DETOUR_TARGET_NONE), debug_base_target(0), debug_planned_target(0),
          debug_filtered_target(0), debug_limited_target(0),
          lost_count(0), recover_count(0), locked_once(false), wait_red_clear(false), rearm_frames(0),
          dr_heading(0), entry_mid_col(0), ref_mid_col(0),
          sub_phase(DETOUR_SUB_CUT_OUT_FAST), sub_phase_start_dist(0), parallel_target_col(0),
          entry_near_red(false), entry_cut_urgent(false), entry_red_bottom(0),
          out_yaw_peak(0), yaw_return_start(0), yaw_return_target(0), yaw_return_start_dist(0),
          yaw_return_active(false), yaw_return_done(false), heading_guard_active(false), hold_yaw_zero_active(false), force_return_active(false),
          pre_body_yaw_guard_active(false),
          front_cut_min_active(false), front_cut_min_target(0), front_cut_min_diff(0),
          red_guard_valid(false), front_clear(false), body_clear(false),
          red_guard_left(0), red_guard_right(0), red_guard_top(0), red_guard_bottom(0),
          red_safe_boundary(0), red_safe_boundary_valid(false), red_guard_lost(0),
          red_guard_risk(false), red_guard_outer_limited(false), red_guard_outer_before(0),
          red_guard_conflict(false) {}
};
extern DetourCtrl detour;

//=================================================== 对外接口 =================================================
uint8_t detour_edge_scan(uint8_t dir);   // 扫贴边侧边缘外缘,返回列号;edge_valid 经 detour.edge_valid 输出
bool    detour_is_active(void);          // DETOURING 时绕行控制激活
void    detour_state_update(void);       // 速度线程推进状态机
float   detour_differ(void);             // 按里程分段算误差(喂给外环PID),返回 differ
void    detour_accumulate_distance(void);// 速度线程里累加里程(DETOURING 时)
void    detour_dead_reckon_update(void); // 速度线程里积分航向、算参考中线列(L3)
void    detour_debug_print(void);        // 统一调试输出(节流+事件)
float   detour_speed_factor(float base_factor); // 绕行速度系数,按航向/红块风险自适应压速
bool    detour_cut_out_early_active(void); // CUT_OUT初段yaw未建立的低速强转向窗口
bool    detour_cut_out_yaw_lag_active(void); // CUT_OUT已前进但yaw未建立,需限制外轮前冲
float   detour_apply_yaw_safety_differ(float differ_out, float set_speed); // 未清障yaw过大时限制/反打差速

#endif
