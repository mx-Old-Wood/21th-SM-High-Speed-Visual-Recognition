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

enum DetourPhase
{
    DETOUR_PHASE_CUT_OUT = 0,
    DETOUR_PHASE_PASS,
    DETOUR_PHASE_RETURN
};

enum DetourSteerMode
{
    DETOUR_STEER_NONE = 0,
    DETOUR_STEER_EDGE,
    DETOUR_STEER_HEADING
};

//=================================================== 标定宏 =================================================
// —— EDGE观测 ——
#define DETOUR_RUN_BRIDGE           (2)     // 白行程内允许桥接的最大黑像素数(椒盐容错)
#define DETOUR_RUN_MIN_LEN          (4)     // 合格白行程最小长度(列),过滤碎段
#define DETOUR_RUN_SIDE_PENALTY     (30.0f) // 错误侧白行程的评分惩罚
#define DETOUR_RUN_WIDTH_GAIN       (0.2f)  // 白行程宽度评分增益,偏好更宽连通白域
#define DETOUR_EDGE_SIDE_DEADBAND   (6.0f)  // 阶段侧选在图像中心附近的无惩罚带
#define DETOUR_TRACK_OVERLAP_MARGIN (6)     // 主赛道相邻行白段重叠/邻近容差
#define DETOUR_EDGE_OUTWARD_OFFSET  (2.0f)  // 咬线目标向绕行外侧扩展量(半分辨率列,2列约等于原图4像素)
#define DETOUR_EDGE_LINK_MAX_STEP   (6)     // 同一边线相邻扫描行端点最大变化
#define DETOUR_EDGE_ANCHOR_ROWS     (2)     // 只允许从最靠近车辆的两行建立边线链
#define DETOUR_EDGE_ANCHOR_MAX_DELTA (30.0f)// 非车身下方白域与上一目标的最大锚定距离
#define DETOUR_EDGE_MAX_GAP         (1)     // 同一边线链允许跳过的最大行数
#define DETOUR_EDGE_MIN_CHAIN_ROWS  (5)     // 同一连通链最少有效行数
#define DETOUR_EDGE_MIN_STREAK      (4)     // 同一连通链最少连续行数
#define DETOUR_EDGE_MAX_FIT_RMS     (2.5f)  // 端点相对线性拟合的最大均方根残差
#define DETOUR_EDGE_RED_MASK_COLS   (3)     // 仅排除紧邻当前红框的伪边缘
#define DETOUR_EDGE_RED_MASK_ROWS   (1)     // 红框逐行局部排除的纵向余量
#define DETOUR_EDGE_REACQUIRE_FRAMES (3)    // 长丢线后连续确认再交还EDGE
#define DETOUR_EDGE_TARGET_ALPHA     (0.5f)
#define DETOUR_EDGE_TARGET_MAX_STEP  (8.0f)
#define DETOUR_SCAN_ROWS             (8)
#define DETOUR_RED_FALLBACK_HALF_WIDTH (8)     // 红框失效时,用红块中心估计的半宽
#define DETOUR_RED_OBSERVATION_LOST_FRAMES (40) // 红框短时丢检锁存,只用于观测与退出确认

// —— 入口赛道快照 ——
#define DETOUR_ENTRY_STABLE_FRAMES        (3)
#define DETOUR_ENTRY_MID_STABLE_DELTA     (4.0f)
#define DETOUR_ENTRY_WIDTH_STABLE_DELTA   (8.0f)
#define DETOUR_ENTRY_LANE_WIDTH_MIN       (20.0f)
#define DETOUR_ENTRY_LANE_WIDTH_MAX       (90.0f)
// —— RETURN最长白色路径重获 ——
#define DETOUR_WHITE_PATH_MAX_ROW          (66)   // 主导深度带至少延伸到图像远端约2/3处
#define DETOUR_WHITE_PATH_COLUMN_STEP      (2)
#define DETOUR_WHITE_PATH_DEPTH_TOLERANCE  (10)   // 与本白域最深列相差不超过10行视作同一深度带
#define DETOUR_WHITE_PATH_MIN_BAND_WIDTH   (6)
#define DETOUR_WHITE_PATH_SCORE_MARGIN     (6.0f) // 最优与次优深度带分差不足时按十字分支歧义拒绝
#define DETOUR_WHITE_PATH_MAX_COLUMN_STEP  (12)
#define DETOUR_WHITE_PATH_CONFIRM_FRAMES   (3)
#define DETOUR_WHITE_PATH_REVOKE_LOSSES    (2)
#define DETOUR_WHITE_PATH_WIDTH_MIN_RATIO  (0.35f) // 大斜视时近端白域允许明显收窄
#define DETOUR_WHITE_PATH_WIDTH_MAX_RATIO  (1.45f)
#define DETOUR_WHITE_PATH_HEADING_FLOOR    (-22.0f)
#define DETOUR_WHITE_PATH_OUTWARD_HEADING_LIMIT (0.0f)
#define DETOUR_WHITE_PATH_YAW_RATE_MAX     (40.0f)

// —— RETURN车身连通走廊证据 ——
#define DETOUR_CORRIDOR_MIN_ROWS              (5)
#define DETOUR_CORRIDOR_MIN_STREAK            (4)
#define DETOUR_CORRIDOR_NEAR_CENTER_ROWS      (2)
#define DETOUR_CORRIDOR_CENTER_MARGIN         (4)    // 车身中心带半宽，复用入口中线稳定误差
#define DETOUR_CORRIDOR_MAX_BRANCH_ROWS       (1)
#define DETOUR_CORRIDOR_MAX_MIDDLE_STEP       (8.0f)
#define DETOUR_CORRIDOR_MAX_WIDTH_STEP        (18.0f)
#define DETOUR_CORRIDOR_MAX_LOCAL_SLOPE       (5.0f)
#define DETOUR_CORRIDOR_MAX_LOCAL_FIT_RMS     (4.0f)
#define DETOUR_CORRIDOR_WIDTH_MIN_RATIO        (0.55f) // 斜视回归可比入口白域收窄45%
#define DETOUR_CORRIDOR_WIDTH_MAX_RATIO        (1.35f) // 扩宽仍严格限制，拒绝十字支路
#define DETOUR_BEND_CORRIDOR_MAX_RETURN_DIST   (9000)  // 仅在RETURN初段接纳偏离冻结入口列的弯道走廊
#define DETOUR_RETURN_CONFIRM_FRAMES      (3)
#define DETOUR_RETURN_REVOKE_LOSSES       (2)
#define DETOUR_RETURN_EDGE_WIDTH_MIN_RATIO (0.45f) // 返回侧单边候选拒绝过窄碎片
#define DETOUR_RETURN_EDGE_WIDTH_MAX_RATIO (1.35f) // 边线跟踪容许十字开口短时变宽；走廊退出仍有绝对宽度限制
#define DETOUR_RETURN_EDGE_CROSS_MAX_STEP  (12)    // 已确认返回边线跨中心时的最大帧间变化
#define DETOUR_RETURN_SIDE_POSITION_GAIN   (2.0f)  // 合格候选中轻度偏好更靠返回侧的边线

// —— 状态转换与退出 ——
#define DETOUR_RECOVER_FRAMES       (8)     // 连通走廊图像确认后的5ms稳定驻留
#define DETOUR_REARM_FRAMES         (120)   // 退出后冷却帧数(5ms*120=600ms),屏蔽同一红块二次触发
#define SLOWDOWN_TIMEOUT_FRAMES     (400)   // SLOW_DOWN 超时兜底帧数(5ms*400=2s)
#define DETOUR_SLOW_RED_LOST_EXIT_FRAMES (20) // SLOW_DOWN 红块消失且模型无结论时提前退出
#define DETOUR_EXIT_RED_LOST_FRAMES (4)
#define DETOUR_EXIT_HEADING_MAX     (0.0f)  // 正常退出时不得仍有外向航向
#define DETOUR_CORRIDOR_HANDOFF_HEADING (12.0f) // 非十字完整走廊+返回边线确认后的交接上限
#define DETOUR_RETURN_DIAGNOSTIC_DIST (9000) // 只记录RETURN长时未重获,不改变控制模式
#define DETOUR_RETURN_EDGE_ACCEPT_DEVIATION (14.0f) // RETURN只接纳已接近入口参考的EDGE
#define DETOUR_PASS_HANDOFF_TRACK_DEVIATION (12.0f) // PASS末稳定中线可直接交还NORMAL的偏差上限
#define DETOUR_PASS_HANDOFF_TTL_CYCLES (40) // 已确认PASS赛道证据保留200ms，跨越body_clear时序窗口
#define DETOUR_CROSS_SEARCH_EDGE_BAND_RATIO (0.25f) // 二级搜索线索相对入口赛道宽度的容差
#define DETOUR_CROSS_SEARCH_EDGE_BAND_MIN (14.0f)
#define DETOUR_CROSS_SEARCH_EDGE_BAND_MAX (20.0f)
#define DETOUR_STRAIGHT_CROSS_CONFIRM_FRAMES (3) // 本次绕行的十字现场证据需要独立图像帧连续确认
#define DETOUR_POST_OBSTACLE_CROSS_TTL_FRAMES (20) // 障碍后严格十字拐点证据保留约400ms
#define DETOUR_OPEN_REGION_MIN_CENTER_ROWS (5) // 开阔区连通链中覆盖车身中心带的最少行数
#define DETOUR_OPEN_REGION_WIDTH_MIN_RATIO (1.20f) // 当前车身连通白域相对入口赛道的最小扩宽比
#define DETOUR_OPEN_REGION_MAX_RETURN_DIST (12000) // 只接纳RETURN初段的现场开阔证据
#define DETOUR_CROSS_RETURN_LOOKAHEAD_CM (30.0f) // 十字断线区横向回中的航向预瞻
#define DETOUR_CROSS_RETURN_HEADING_MAX (18.0f) // 十字回中航向目标绝对值上限
#define DETOUR_CROSS_SEARCH_INWARD_HEADING (-12.0f) // 无原赛道走廊时保持的最小内向搜索航向
#define DETOUR_CROSS_SECONDARY_INWARD_HEADING (-8.0f) // 有严格远端边线证据后的二级谨慎搜索航向
#define DETOUR_CROSS_SECONDARY_INNER_LIMIT_CM (-8.0f) // 二级搜索的影子内侧硬边界
#define DETOUR_CROSS_SECONDARY_MAX_DIST (9000) // 二级搜索最大双轮和脉冲
#define DETOUR_CROSS_SECONDARY_SPEED_FACTOR (0.28f)
#define DETOUR_CROSS_HANDOFF_LATERAL_CM (8.0f) // 严格障碍后十字交还NORMAL前的横向回中带
#define DETOUR_CROSS_HANDOFF_HEADING_DEG (8.0f)

// —— 唯一转向命令 ——
#define DETOUR_CUT_OUT_FALLBACK_HEADING (26.0f) // EDGE丢失时的受控外向航向，保证近障碍建角
#define DETOUR_NEAR_CLEARANCE_HEADING_FLOOR (28.0f) // 前角已安全后的近障碍保持角
#define DETOUR_NEAR_CLEARANCE_HEADING_HOLD (30.0f) // 前角未安全时锁存的最小切出角
#define DETOUR_NEAR_CLEARANCE_HEADING_EMERGENCY (32.0f) // 截止距离内仍缺间隙时的有界加角
#define DETOUR_NEAR_CLEARANCE_EMERGENCY_REMAIN_CM (18.0f)
#define DETOUR_CUT_OUT_EDGE_ENABLE_HEADING (10.0f) // 先由HEADING建角，再将控制权交给已稳定的EDGE
#define DETOUR_PASS_SAFE_HEADING_STEP   (2.0f) // PASS每5ms最多将车头安全航向下调2deg
#define DETOUR_PASS_SAFE_BAND_WIDTH     (4.0f) // EDGE只在安全下限上方4deg带内控制
#define DETOUR_PASS_MODE_HYSTERESIS     (0.5f)
#define DETOUR_RETURN_HANDOFF_HEADING DETOUR_EXIT_HEADING_MAX // 完整走廊确认后,航向不再外向即可交接
#define DETOUR_RETURN_INWARD_HEADING_TARGET (-18.0f) // 回到入口中线保护带前持续内拉
#define DETOUR_RETURN_NEUTRAL_HEADING_TARGET (0.0f) // 进入保护带后无视觉时不再继续横穿
#define DETOUR_HEADING_KP              (4.0f)
#define DETOUR_HEADING_YAW_RATE_MAX    (80.0f)
#define DETOUR_YAW_RATE_SLEW_STEP      (10.0f) // 普通EDGE调整的10ms角速度设定变化
#define DETOUR_YAW_RATE_SAFETY_SLEW_STEP (30.0f) // 入场/回程安全切换的快速反应斜率
#define DETOUR_NEAR_RED_BOTTOM_ROW  (56)    // 入口红块底边达到该行时延长CUT_OUT降速
#define DETOUR_NEAR_RED_AREA        (70.0f) // 入口红块面积达到该值时延长CUT_OUT降速
#define DETOUR_CUT_OUT_YAW_RATE_MAX (120.0f) // CUT_OUT未清障时允许的最大外向角速度设定
#define DETOUR_CUT_OUT_YAW_TAPER_START (18.0f) // 近障碍需要先建立足够切出角，此后逐步收紧
#define DETOUR_CUT_OUT_YAW_TAPER_END (28.0f) // CUT_OUT/PASS共用的外向航向硬上界
#define DETOUR_PRE_BODY_INWARD_YAW_RATE_MAX (40.0f) // body_clear前限制错误EDGE的大幅内向反打
#define DETOUR_ENTRY_SEED_ROWS       (6)     // 入口播种时,在 far 行附近取多少行均值
#define DETOUR_ENTRY_HALF_WIDTH      (28.0f) // 入口侧边线缺失时,用中线估一个默认半赛道宽
#define DETOUR_NEAR_RED_SPEED_FACTOR  (0.32f) // 近障碍前角清障前的纵向速度上限
#define DETOUR_NEAR_ENTRY_STEER_FACTOR (0.60f) // 近障碍低速建角仍保留足够差速权限
#define DETOUR_APPROACH_BUILD_ANGLE_SPEED_FACTOR (0.05f) // 有效估距/近障碍先低速建角，避免残余轮速前冲
#define DETOUR_APPROACH_HEADING_RELEASE_TOLERANCE (2.0f) // 接近本次30/32deg目标后才释放5%建角速度
#define DETOUR_CUT_OUT_EARLY_SPEED_FACTOR (0.24f) // 建角后至横向安全前的速度系数上限
#define DETOUR_CUT_OUT_EARLY_YAW      (12.0f) // CUT_OUT初段低速窗口保持到外向yaw稳定建立
#define DETOUR_CUT_OUT_SPEED_FACTOR (0.45f)
#define DETOUR_PASS_SPEED_FACTOR    (0.35f)
#define DETOUR_RETURN_SPEED_FACTOR  (0.40f) // body_clear后回程小幅提速；外向航向仍由0.24保护
#define DETOUR_NO_VISUAL_RETURN_SPEED_FACTOR (0.24f)

// —— 物理清障估计：只决定 front_clear/body_clear，不生成目标或转向指令 ——
#define DETOUR_ENCODER_SUM_PULSES_PER_CM (233.7f)
#define DETOUR_CAMERA_TO_FRONT_CM       (6.2f)
#define DETOUR_CAMERA_TO_REAR_CM        (21.7f)
#define DETOUR_VEHICLE_HALF_WIDTH_CM    (9.25f)
#define DETOUR_OBSTACLE_DEPTH_CM        (17.0f)
#define DETOUR_OBSTACLE_HALF_WIDTH_CM   (6.0f)
#define DETOUR_ENTRY_CLEARANCE_MARGIN_CM (4.5f) // 覆盖轮胎滑移、车宽和红框估距误差
#define DETOUR_ENTRY_REQUIRED_MARGIN_CM  (2.0f) // 计算安全后仍需保留的额外实车余量
#define DETOUR_REAR_RELEASE_MARGIN_CM     (2.0f) // body_clear前为后轮/影子航位误差保留额外余量
#define DETOUR_RETURN_GUARD_MARGIN_CM   (2.5f)
#define DETOUR_APPROACH_RESERVE_CM      (1.5f) // 车头危险角到障碍前沿的诊断预留
#define DETOUR_RETURN_INWARD_GUARD_CM   (DETOUR_VEHICLE_HALF_WIDTH_CM + DETOUR_RETURN_GUARD_MARGIN_CM)
#define DETOUR_RETURN_INNER_LIMIT_CM    (-(DETOUR_RETURN_GUARD_MARGIN_CM))
#define DETOUR_LONGITUDINAL_MARGIN_CM   (3.0f)
#define DETOUR_CLEAR_CONFIRM_FRAMES     (8)

//=================================================== 绕行控制结构体 =================================================
struct DetourCtrl
{
    volatile DetourState state;     // 状态机当前态(速度线程写,模型线程读)
    uint8_t  dir;                   // 1=左绕(咬左线) 2=右绕(咬右线)

    int32_t  encoder_dist;          // 绕行里程累加(脉冲,左+右);进入 DETOURING 清零
    int16_t  slowdown_frames;       // SLOW_DOWN 计帧,超时兜底
    uint8_t  slow_red_lost_frames;  // SLOW_DOWN 红块丢失计帧,用于提前退出
    int16_t  raw_encoder_left;      // 本周期未滤波编码器,用于影子航位与瞬态日志
    int16_t  raw_encoder_right;

    float    target_col;            // 跟踪目标列(低通+限幅后)
    uint8_t  edge_col;              // 速度线程消费的最新EDGE观测
    bool     edge_valid;
    uint16_t edge_observation_seq;  // 已消费的图像观测序号
    uint8_t  raw_edge_col;          // 同一连通链拟合后的边线候选
    uint8_t  edge_reject_reason;    // 0=通过 1=无近端锚点 2=连通失败 3=行数不足 4=拟合残差过大 5=返回侧不符 6=返回宽度不符
    float    debug_edge_target_raw;
    float    debug_edge_target_filtered;
    float    debug_yaw_rate_desired; // 唯一模式生成、斜率限制前的最终角速度请求
    float    debug_speed_factor;     // 当前速度包络，供CUT_OUT初段诊断
    float    debug_steer_factor;     // 当前差速权限，供CUT_OUT初段诊断
    float    debug_scan_guide_col;  // 扫线选段使用的引导列
    float    debug_scan_mean_width; // 各命中行所选白段的平均宽度
    uint16_t debug_scan_total_runs; // 扫描行中找到的白段总数
    uint8_t  debug_scan_valid_rows; // 成功选出候选边缘的行数
    uint8_t  debug_scan_max_streak; // 候选边缘最大连续行数
    uint8_t  debug_scan_masked_runs;// 因紧邻当前红框而排除的伪边缘数
    uint8_t  debug_scan_max_step;   // 连通链相邻端点最大变化
    float    debug_scan_slope;      // 连通链端点拟合斜率(列/行)
    float    debug_scan_fit_rms;    // 连通链端点线性拟合残差
    float    debug_return_width_reject_mean; // 评分最高的RETURN宽度失败候选
    float    debug_return_width_reject_ratio;
    float    debug_return_width_reject_near_edge;
    uint8_t  debug_corridor_rows;
    uint8_t  debug_corridor_streak;
    uint8_t  debug_corridor_center_rows;
    uint8_t  debug_corridor_near_center_rows;
    uint8_t  debug_corridor_branch_rows;
    float    debug_corridor_max_middle_step;
    float    debug_corridor_max_width_step;
    float    debug_corridor_width;
    float    debug_corridor_width_error;
    float    debug_corridor_local_slope;
    float    debug_corridor_local_fit_rms;
    uint16_t debug_corridor_fail_mask; // bit0..11:phase/seed/rows/streak/near/branch/midstep/widthstep/range/ratio/local/entry
    float    debug_open_width_ratio; // 当前车身连通白域/入口赛道宽度
    uint8_t  lost_count;            // 连续无可用EDGE帧数；RETURN含远离入口的候选
    uint8_t  edge_confirm_count;    // 新图像中连续可信EDGE帧数
    uint8_t  recover_count;         // 双边线恢复稳定帧计数(退出确认)
    bool     wait_red_clear;        // 直行通过后等待当前红块彻底消失,避免同一目标重复触发
    volatile uint16_t rearm_frames; // 退出后冷却计帧,屏蔽同一红块二次触发

    // —— 速度线程独占的阶段和转向命令 ——
    float    dr_heading;            // 绕行内航向积分(°),进入时清零
    float    entry_mid_col;         // NORMAL稳定历史中线快照,绕行中冻结
    float    entry_lane_width;      // NORMAL近端双边界平均赛道宽度
    bool     entry_lane_width_valid;
    DetourPhase phase;
    int32_t  phase_start_dist;
    DetourSteerMode steer_mode;
    float    heading_target;        // 归一化航向:外向为正,内向为负
    float    pass_hold_heading;     // PASS安全航向带中心，EDGE越界/丢失时回到该航向
    float    pass_safe_heading;     // PASS保证车头不回扫障碍的最小非负航向
    float    debug_pass_front_margin; // PASS安全航向下车头内角超出横向限制的余量
    int32_t  return_start_dist;
    bool     return_lateral_guard_reached;
    bool     return_timeout_logged;
    uint16_t white_observation_seq;
    uint8_t  return_white_col;
    uint8_t  return_white_row;
    bool     return_white_candidate;
    uint8_t  return_white_confirm_count;
    uint8_t  return_white_loss_count;
    bool     return_white_confirmed;
    bool     return_white_control_active;
    float    debug_white_path_width;
    uint8_t  debug_white_band_left;
    uint8_t  debug_white_band_right;
    float    debug_white_best_score;
    float    debug_white_second_score;
    uint16_t debug_white_reject_mask; // bit0宽度 bit1无白域 bit2深度 bit3带宽 bit4歧义 bit5返回侧 bit6阶段门控
    bool     return_single_candidate;
    uint8_t  return_single_confirm_count;
    uint8_t  return_single_loss_count;
    bool     return_single_confirmed; // PASS/RETURN已确认的同一条返回边线
    uint8_t  return_single_edge_col;  // 已确认返回边线的连续性参考
    uint8_t  pass_track_handoff_ttl;  // PASS稳定赛道交接证据的剩余5ms周期
    bool     return_corridor_candidate;
    bool     return_bend_corridor_candidate; // 仅ENTRY_BAND失败的车身连通弯道走廊
    uint8_t  return_corridor_confirm_count;
    uint8_t  return_corridor_loss_count;
    bool     return_corridor_confirmed;
    bool     straight_cross_candidate;  // 当前图像的严格正入十字候选
    bool     open_region_candidate;     // 当前图像的车身连通开阔区候选
    uint8_t  post_obstacle_cross_ttl;   // 障碍清除后严格十字证据的剩余图像帧
    uint8_t  straight_cross_confirm_count;
    bool     straight_cross_confirmed;  // 本次绕行锁存，只授权回中和NORMAL交接
    uint8_t  straight_cross_confirm_source; // 0=无 1=障碍后严格拐点+连通开阔区
    int32_t  cross_secondary_start_dist; // -1=未进入十字二级搜索
    bool     entry_near_red;        // 入口红块是否近端,只用于CUT_OUT降速
    int16_t  entry_red_bottom;      // 入口红块底部行快照
    float    out_yaw_peak;          // 外向航向峰值，仅用于控制诊断
    bool     red_observation_valid; // 红框短时丢失时保留的观测是否有效
    bool     front_clear;           // 物理估计确认车头已离开障碍包络
    bool     body_clear;            // 物理估计确认车尾已离开障碍包络
    int16_t  red_observation_left;
    int16_t  red_observation_right;
    int16_t  red_observation_top;
    int16_t  red_observation_bottom;
    uint8_t  red_observation_lost;
    bool     shadow_distance_valid; // 入口红框底边是否可由标定表保守估距
    float    shadow_entry_z_cm;     // 入场时镜头到障碍前沿距离
    float    shadow_forward_cm;     // 镜头相对入场坐标的前向位移
    float    shadow_lateral_cm;     // 镜头相对入场坐标的绕行侧位移
    float    shadow_front_inner_cm; // 车头内侧角相对障碍中心的横向位置
    float    shadow_rear_inner_cm;  // 车尾内侧角相对障碍中心的横向位置
    float    shadow_front_forward_cm; // 车头外侧角前向位置,用于整段车头越过障碍远端
    float    shadow_rear_forward_cm;  // 车尾外侧角前向位置,用于整车越过障碍远端
    float    shadow_front_leading_cm; // 车头内侧危险角前向位置,用于障碍前沿截止诊断
    float    shadow_near_remaining_cm;
    float    shadow_entry_lateral_margin_cm;
    bool     approach_lateral_safe;
    bool     approach_deadline_missed;
    uint8_t  shadow_front_safe_frames;
    uint8_t  shadow_body_safe_frames;
    uint8_t  shadow_front_reason;   // 1=横向清障 2=纵向清障
    uint8_t  shadow_body_reason;    // 1=横向清障 2=纵向清障

    DetourCtrl()
        : state(DETOUR_NORMAL), dir(0), encoder_dist(0), slowdown_frames(0), slow_red_lost_frames(0),
          raw_encoder_left(0), raw_encoder_right(0),
          target_col(0), edge_col(0), edge_valid(false), edge_observation_seq(0),
          raw_edge_col(0), edge_reject_reason(0),
          debug_edge_target_raw(0), debug_edge_target_filtered(0), debug_yaw_rate_desired(0),
          debug_speed_factor(0), debug_steer_factor(0),
          debug_scan_guide_col(0), debug_scan_mean_width(0), debug_scan_total_runs(0),
          debug_scan_valid_rows(0), debug_scan_max_streak(0), debug_scan_masked_runs(0),
          debug_scan_max_step(0), debug_scan_slope(0), debug_scan_fit_rms(0),
          debug_return_width_reject_mean(0), debug_return_width_reject_ratio(0),
          debug_return_width_reject_near_edge(0),
          debug_corridor_rows(0), debug_corridor_streak(0), debug_corridor_center_rows(0),
          debug_corridor_near_center_rows(0), debug_corridor_branch_rows(0),
          debug_corridor_max_middle_step(0), debug_corridor_max_width_step(0),
          debug_corridor_width(0), debug_corridor_width_error(0),
          debug_corridor_local_slope(0), debug_corridor_local_fit_rms(0),
          debug_corridor_fail_mask(0), debug_open_width_ratio(0),
          lost_count(0), edge_confirm_count(0), recover_count(0),
          wait_red_clear(false), rearm_frames(0), dr_heading(0), entry_mid_col(0),
          entry_lane_width(0), entry_lane_width_valid(false),
          phase(DETOUR_PHASE_CUT_OUT), phase_start_dist(0), steer_mode(DETOUR_STEER_NONE),
          heading_target(0), pass_hold_heading(0), pass_safe_heading(0),
          debug_pass_front_margin(0), return_start_dist(0),
          return_lateral_guard_reached(false), return_timeout_logged(false),
          white_observation_seq(0), return_white_col(0), return_white_row(0),
          return_white_candidate(false), return_white_confirm_count(0),
          return_white_loss_count(0), return_white_confirmed(false),
          return_white_control_active(false), debug_white_path_width(0),
          debug_white_band_left(0), debug_white_band_right(0),
          debug_white_best_score(0), debug_white_second_score(0),
          debug_white_reject_mask(0),
          return_single_candidate(false), return_single_confirm_count(0),
          return_single_loss_count(0), return_single_confirmed(false),
          return_single_edge_col(0), pass_track_handoff_ttl(0),
          return_corridor_candidate(false), return_bend_corridor_candidate(false),
          return_corridor_confirm_count(0), return_corridor_loss_count(0),
          return_corridor_confirmed(false),
          straight_cross_candidate(false), open_region_candidate(false),
          post_obstacle_cross_ttl(0),
          straight_cross_confirm_count(0), straight_cross_confirmed(false),
          straight_cross_confirm_source(0), cross_secondary_start_dist(-1),
          entry_near_red(false), entry_red_bottom(0),
          out_yaw_peak(0),
          red_observation_valid(false), front_clear(false), body_clear(false),
          red_observation_left(0), red_observation_right(0),
          red_observation_top(0), red_observation_bottom(0), red_observation_lost(0),
          shadow_distance_valid(false), shadow_entry_z_cm(0),
          shadow_forward_cm(0), shadow_lateral_cm(0),
          shadow_front_inner_cm(0), shadow_rear_inner_cm(0),
          shadow_front_forward_cm(0), shadow_rear_forward_cm(0),
          shadow_front_leading_cm(0), shadow_near_remaining_cm(0),
          shadow_entry_lateral_margin_cm(0), approach_lateral_safe(false),
          approach_deadline_missed(false),
          shadow_front_safe_frames(0), shadow_body_safe_frames(0),
          shadow_front_reason(0), shadow_body_reason(0) {}
};
extern DetourCtrl detour;

//=================================================== 对外接口 =================================================
uint8_t detour_edge_scan(uint8_t dir);   // 扫描连续赛道边线候选，返回半分辨率列号
bool    detour_is_active(void);          // DETOURING 时绕行控制激活
void    detour_state_update(void);       // 速度线程推进状态机
void    detour_track_snapshot_update(void); // 图像线程每帧更新NORMAL赛道快照
float   detour_differ(void);             // 发布EDGE观测并预热图像外环，控制权仍由steer_mode独占
void    detour_accumulate_distance(int16_t raw_left, int16_t raw_right); // 滤波值保留旧里程,原始值积分影子航位
void    detour_dead_reckon_update(void); // 速度线程积分绕行相对航向
void    detour_debug_print(void);        // 统一调试输出(节流+事件)
float   detour_speed_factor(float base_factor); // 按CUT_OUT/PASS/RETURN阶段限制绕行速度
float   detour_steer_factor_limit(float base_factor); // 近障碍CUT_OUT初段限制差速推进
bool    detour_cut_out_early_active(void); // CUT_OUT初段yaw未建立的低速强转向窗口
bool    detour_rolling_cutout_active(void); // 近障碍或有效估距CUT_OUT初段是否使用滚动强差速
float   detour_yaw_rate_set(float edge_yaw_rate_set); // 根据唯一steer_mode生成最终角速度设定

#endif
