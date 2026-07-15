#ifndef __DEBUG_H__
#define __DEBUG_H__

#include "zf_common_headfile.hpp"

#define ENABLE_MODEL_CHAIN_PROFILER (1)  // 1: 打印模型线程完整链路计时 0: 关闭
#define MODEL_CHAIN_PROFILER_PERIOD (40) // 每N个运行周期打印一次窗口统计
#define ENABLE_DETOUR_CHAIN_PROFILER (1) // 1: 打印红块->模型->绕行关键链路计时 0: 关闭

enum class ModelGateState : uint8_t
{
    FastReject = 0,
    NoRed,
    Maintenance,
    Rearm,
    NoFormalRed,
    AreaLow,
    AreaHigh,
    Ready,
    Count
};

enum class ModelRoiResult : uint8_t
{
    NotRun = 0,
    Success,
    NotReady,
    FrameUnavailable,
    NoFormalRed,
    RedHeight,
    RedWidth,
    AnchorWidth,
    WarpWidth,
    WarpHeight,
    Crop,
    SymbolBottom,
    InverseTransform,
    OutputRect,
    OutputEmpty,
    OutputSmall,
    Count
};

class ModelChainProfiler
{
public:
    void begin(bool active);
    void mark_detect(void);
    void mark_gate(ModelGateState state);
    void mark_capture(bool capture_ok);
    void mark_infer(bool infer_ok);
    void mark_decide(void);
    void finish(int period_ms, bool red, bool strict, bool inference,
                long long roi_us, long long infer_us, uint8_t model);
    static void set_roi_result(ModelRoiResult result);

private:
    using clock = std::chrono::steady_clock;

    bool active_ = false;
    bool capture_ok_ = false;
    bool infer_ok_ = false;
    bool detect_marked_ = false;
    bool capture_marked_ = false;
    bool infer_marked_ = false;
    bool decide_marked_ = false;
    clock::time_point loop_start_;
    clock::time_point detect_end_;
    clock::time_point capture_end_;
    clock::time_point infer_end_;
    clock::time_point decide_end_;

    uint32_t total_count_ = 0;
    uint32_t timeout_total_ = 0;
    uint32_t window_count_ = 0;
    uint32_t window_timeout_ = 0;
    uint32_t window_infer_ = 0;
    uint32_t window_gate_counts_[static_cast<uint8_t>(ModelGateState::Count)] = {0};
    uint32_t window_roi_counts_[static_cast<uint8_t>(ModelRoiResult::Count)] = {0};
    uint32_t window_capture_ok_ = 0;
    uint32_t window_capture_fail_ = 0;
    uint32_t window_infer_fail_ = 0;
    long long window_loop_sum_us_ = 0;
    long long window_loop_max_us_ = 0;
    long long window_detect_sum_us_ = 0;
    long long window_detect_max_us_ = 0;
    long long window_capture_sum_us_ = 0;
    long long window_capture_max_us_ = 0;
    long long window_capture_ok_sum_us_ = 0;
    long long window_capture_ok_max_us_ = 0;
    long long window_capture_fail_sum_us_ = 0;
    long long window_capture_fail_max_us_ = 0;
    long long window_roi_sum_us_ = 0;
    long long window_roi_max_us_ = 0;
    long long window_run_sum_us_ = 0;
    long long window_run_max_us_ = 0;
    long long window_infer_sum_us_ = 0;
    long long window_infer_max_us_ = 0;
    long long window_decide_sum_us_ = 0;
    long long window_decide_max_us_ = 0;
    long long last_loop_us_ = 0;
    long long last_detect_us_ = 0;
    long long last_capture_us_ = 0;
    long long last_roi_us_ = 0;
    long long last_run_us_ = 0;
    long long last_infer_us_ = 0;
    long long last_decide_us_ = 0;
};

class debug_information
{
public:
    static void far_differ_debug(float error, uint16_t time);
    static void BLDC_differ_debug(float error, uint16_t time);
    static void speed_debug(int16_t set_speed, uint16_t time, uint16_t period);
    static void detour_turn_debug(uint16_t time); // 红块检测后，每time次采集一次远端误差
    static float detour_turn_result_debug(uint8_t result); // 输出并返回锁定的远端误差
};

class DetourChainProfiler
{
public:
    static void mark_red(int row, int col, int bottom, float area);
    static void mark_slow_enter(void);
    static void mark_model_decide(uint8_t model, int frames, const char* reason);
    static void mark_detour_enter(uint8_t dir, const char* phase, int32_t dist);
    static void mark_exit(const char* reason, int32_t dist);
};

#endif
