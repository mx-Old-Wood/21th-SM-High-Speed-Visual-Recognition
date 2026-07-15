#include "debug.h"
#include <atomic>
#include <mutex>
#include <string>

#if ENABLE_MODEL_CHAIN_PROFILER == 1
namespace
{
static long long elapsed_us(std::chrono::steady_clock::time_point end,
                            std::chrono::steady_clock::time_point start)
{
    return std::chrono::duration_cast<std::chrono::microseconds>(end - start).count();
}

static void add_sample(long long value, long long& sum, long long& max_value)
{
    sum += value;
    if (value > max_value)
        max_value = value;
}

static float avg_ms(long long sum, uint32_t count)
{
    return (count > 0) ? static_cast<float>(sum) / static_cast<float>(count) / 1000.0f : 0.0f;
}

static float ms(long long value)
{
    return static_cast<float>(value) / 1000.0f;
}

static std::atomic<uint8_t> g_last_model_roi_result{
    static_cast<uint8_t>(ModelRoiResult::NotRun)};

static const char* model_roi_result_name(ModelRoiResult result)
{
    switch (result)
    {
    case ModelRoiResult::NotReady:         return "not_ready";
    case ModelRoiResult::FrameUnavailable: return "frame";
    case ModelRoiResult::NoFormalRed:       return "no_red";
    case ModelRoiResult::RedHeight:         return "red_h";
    case ModelRoiResult::RedWidth:          return "red_w";
    case ModelRoiResult::AnchorWidth:       return "anchor";
    case ModelRoiResult::WarpWidth:         return "warp_w";
    case ModelRoiResult::WarpHeight:        return "warp_h";
    case ModelRoiResult::Crop:              return "crop";
    case ModelRoiResult::SymbolBottom:      return "symbol";
    case ModelRoiResult::InverseTransform:  return "inverse";
    case ModelRoiResult::OutputRect:        return "rect";
    case ModelRoiResult::OutputEmpty:       return "empty";
    case ModelRoiResult::OutputSmall:       return "small";
    case ModelRoiResult::NotRun:            return "not_run";
    case ModelRoiResult::Success:           return "ok";
    case ModelRoiResult::Count:             break;
    }
    return "unknown";
}
}
#endif

#if ENABLE_DETOUR_CHAIN_PROFILER == 1
namespace
{
struct DetourChainState
{
    using clock = std::chrono::steady_clock;

    bool active = false;
    bool red_seen = false;
    bool slow_seen = false;
    bool model_seen = false;
    bool detour_seen = false;
    uint32_t seq = 0;
    int first_red_row = 0;
    int first_red_col = 0;
    int first_red_bottom = 0;
    float first_red_area = 0.0f;
    int latest_red_row = 0;
    int latest_red_col = 0;
    int latest_red_bottom = 0;
    float latest_red_area = 0.0f;
    uint32_t red_updates = 0;
    uint8_t model = 0;
    int model_frames = 0;
    clock::time_point first_red_time;
    clock::time_point latest_red_time;
    clock::time_point slow_time;
    clock::time_point model_time;
    clock::time_point detour_time;
};

struct DetourPendingRed
{
    using clock = std::chrono::steady_clock;

    bool valid = false;
    int row = 0;
    int col = 0;
    int bottom = 0;
    float area = 0.0f;
    clock::time_point time;
};

static std::mutex g_detour_chain_mutex;
static DetourChainState g_detour_chain;
static DetourPendingRed g_detour_pending_red;
static uint32_t g_detour_chain_next_seq = 0;

static float detour_chain_ms(DetourChainState::clock::time_point end,
                             DetourChainState::clock::time_point start)
{
    return static_cast<float>(
        std::chrono::duration_cast<std::chrono::microseconds>(end - start).count()) / 1000.0f;
}

static void detour_chain_start_locked(int row, int col, int bottom, float area,
                                      DetourChainState::clock::time_point now)
{
    g_detour_chain = DetourChainState();
    g_detour_chain.active = true;
    g_detour_chain.red_seen = true;
    g_detour_chain_next_seq++;
    if (g_detour_chain_next_seq == 0)
        g_detour_chain_next_seq = 1;
    g_detour_chain.seq = g_detour_chain_next_seq;
    g_detour_chain.first_red_row = row;
    g_detour_chain.first_red_col = col;
    g_detour_chain.first_red_bottom = bottom;
    g_detour_chain.first_red_area = area;
    g_detour_chain.latest_red_row = row;
    g_detour_chain.latest_red_col = col;
    g_detour_chain.latest_red_bottom = bottom;
    g_detour_chain.latest_red_area = area;
    g_detour_chain.red_updates = 1;
    g_detour_chain.first_red_time = now;
    g_detour_chain.latest_red_time = now;
}

static void detour_chain_update_red_locked(int row, int col, int bottom, float area,
                                           DetourChainState::clock::time_point now)
{
    g_detour_chain.latest_red_row = row;
    g_detour_chain.latest_red_col = col;
    g_detour_chain.latest_red_bottom = bottom;
    g_detour_chain.latest_red_area = area;
    g_detour_chain.latest_red_time = now;
    g_detour_chain.red_updates++;
}
}
#endif

void DetourChainProfiler::mark_red(int row, int col, int bottom, float area)
{
#if ENABLE_DETOUR_CHAIN_PROFILER == 1
    auto now = DetourChainState::clock::now();
    std::lock_guard<std::mutex> lock(g_detour_chain_mutex);
    if (!g_detour_chain.active)
    {
        g_detour_pending_red.valid = true;
        g_detour_pending_red.row = row;
        g_detour_pending_red.col = col;
        g_detour_pending_red.bottom = bottom;
        g_detour_pending_red.area = area;
        g_detour_pending_red.time = now;
        printf("[DETOUR CHAIN] red_pending row=%d col=%d bottom=%d area=%.1f\n",
               row, col, bottom, area);
        return;
    }

    detour_chain_update_red_locked(row, col, bottom, area, now);
    printf("[DETOUR CHAIN] red_update#%u n=%u row=%d col=%d bottom=%d area=%.1f first->this=%.1fms\n",
           g_detour_chain.seq, g_detour_chain.red_updates,
           row, col, bottom, area,
           g_detour_chain.red_seen ? detour_chain_ms(now, g_detour_chain.first_red_time) : 0.0f);
#else
    (void)row;
    (void)col;
    (void)bottom;
    (void)area;
#endif
}

void DetourChainProfiler::mark_slow_enter(void)
{
#if ENABLE_DETOUR_CHAIN_PROFILER == 1
    auto now = DetourChainState::clock::now();
    std::lock_guard<std::mutex> lock(g_detour_chain_mutex);
    if (!g_detour_chain.active)
    {
        if (g_detour_pending_red.valid)
        {
            detour_chain_start_locked(g_detour_pending_red.row,
                                      g_detour_pending_red.col,
                                      g_detour_pending_red.bottom,
                                      g_detour_pending_red.area,
                                      g_detour_pending_red.time);
            printf("[DETOUR CHAIN] red#%u row=%d col=%d bottom=%d area=%.1f pending->slow=%.1fms\n",
                   g_detour_chain.seq,
                   g_detour_pending_red.row,
                   g_detour_pending_red.col,
                   g_detour_pending_red.bottom,
                   g_detour_pending_red.area,
                   detour_chain_ms(now, g_detour_pending_red.time));
        }
        else
        {
            detour_chain_start_locked(0, 0, 0, 0.0f, now);
            printf("[DETOUR CHAIN] red#%u row=0 col=0 bottom=0 area=0.0 fallback=slow\n",
                   g_detour_chain.seq);
        }
    }
    g_detour_pending_red.valid = false;
    if (g_detour_chain.slow_seen)
        return;

    g_detour_chain.slow_seen = true;
    g_detour_chain.slow_time = now;
    printf("[DETOUR CHAIN] slow#%u red->slow=%.1fms\n",
           g_detour_chain.seq,
           g_detour_chain.red_seen ? detour_chain_ms(now, g_detour_chain.first_red_time) : 0.0f);
#endif
}

void DetourChainProfiler::mark_model_decide(uint8_t model, int frames, const char* reason)
{
#if ENABLE_DETOUR_CHAIN_PROFILER == 1
    auto now = DetourChainState::clock::now();
    std::lock_guard<std::mutex> lock(g_detour_chain_mutex);
    if (!g_detour_chain.active)
    {
        detour_chain_start_locked(0, 0, 0, 0.0f, now);
        printf("[DETOUR CHAIN] red#%u row=0 col=0 bottom=0 area=0.0 fallback=model\n",
               g_detour_chain.seq);
    }
    if (g_detour_chain.model_seen)
        return;

    g_detour_chain.model_seen = true;
    g_detour_chain.model_time = now;
    g_detour_chain.model = model;
    g_detour_chain.model_frames = frames;
    printf("[DETOUR CHAIN] model#%u type=%u frames=%d reason=%s first_red->model=%.1fms latest_red->model=%.1fms slow->model=%.1fms red_updates=%u\n",
           g_detour_chain.seq, model, frames, reason ? reason : "unknown",
           g_detour_chain.red_seen ? detour_chain_ms(now, g_detour_chain.first_red_time) : 0.0f,
           g_detour_chain.red_seen ? detour_chain_ms(now, g_detour_chain.latest_red_time) : 0.0f,
           g_detour_chain.slow_seen ? detour_chain_ms(now, g_detour_chain.slow_time) : 0.0f,
           g_detour_chain.red_updates);
#else
    (void)model;
    (void)frames;
    (void)reason;
#endif
}

void DetourChainProfiler::mark_detour_enter(uint8_t dir, const char* phase, int32_t dist)
{
#if ENABLE_DETOUR_CHAIN_PROFILER == 1
    auto now = DetourChainState::clock::now();
    std::lock_guard<std::mutex> lock(g_detour_chain_mutex);
    if (!g_detour_chain.active)
    {
        detour_chain_start_locked(0, 0, 0, 0.0f, now);
        printf("[DETOUR CHAIN] red#%u row=0 col=0 bottom=0 area=0.0 fallback=detour\n",
               g_detour_chain.seq);
    }
    if (g_detour_chain.detour_seen)
        return;

    g_detour_chain.detour_seen = true;
    g_detour_chain.detour_time = now;
    printf("[DETOUR CHAIN] detour#%u dir=%u phase=%s dist=%d first_red->detour=%.1fms latest_red->detour=%.1fms model->detour=%.1fms slow->detour=%.1fms\n",
           g_detour_chain.seq, dir, phase ? phase : "unknown", dist,
           g_detour_chain.red_seen ? detour_chain_ms(now, g_detour_chain.first_red_time) : 0.0f,
           g_detour_chain.red_seen ? detour_chain_ms(now, g_detour_chain.latest_red_time) : 0.0f,
           g_detour_chain.model_seen ? detour_chain_ms(now, g_detour_chain.model_time) : 0.0f,
           g_detour_chain.slow_seen ? detour_chain_ms(now, g_detour_chain.slow_time) : 0.0f);
#else
    (void)dir;
    (void)phase;
    (void)dist;
#endif
}

void DetourChainProfiler::mark_exit(const char* reason, int32_t dist)
{
#if ENABLE_DETOUR_CHAIN_PROFILER == 1
    auto now = DetourChainState::clock::now();
    std::lock_guard<std::mutex> lock(g_detour_chain_mutex);
    if (!g_detour_chain.active)
        return;

    printf("[DETOUR CHAIN] done#%u reason=%s dist=%d model=%u frames=%d "
           "first_red->done=%.1fms latest_red->done=%.1fms slow->done=%.1fms model->done=%.1fms detour->done=%.1fms "
           "first_red=(r%d,c%d,b%d,a%.1f) latest_red=(r%d,c%d,b%d,a%.1f,n%u)\n",
           g_detour_chain.seq, reason ? reason : "unknown", dist,
           g_detour_chain.model, g_detour_chain.model_frames,
           g_detour_chain.red_seen ? detour_chain_ms(now, g_detour_chain.first_red_time) : 0.0f,
           g_detour_chain.red_seen ? detour_chain_ms(now, g_detour_chain.latest_red_time) : 0.0f,
           g_detour_chain.slow_seen ? detour_chain_ms(now, g_detour_chain.slow_time) : 0.0f,
           g_detour_chain.model_seen ? detour_chain_ms(now, g_detour_chain.model_time) : 0.0f,
           g_detour_chain.detour_seen ? detour_chain_ms(now, g_detour_chain.detour_time) : 0.0f,
           g_detour_chain.first_red_row, g_detour_chain.first_red_col,
           g_detour_chain.first_red_bottom, g_detour_chain.first_red_area,
           g_detour_chain.latest_red_row, g_detour_chain.latest_red_col,
           g_detour_chain.latest_red_bottom, g_detour_chain.latest_red_area,
           g_detour_chain.red_updates);
    g_detour_chain.active = false;
#else
    (void)reason;
    (void)dist;
#endif
}

void ModelChainProfiler::begin(bool active)
{
#if ENABLE_MODEL_CHAIN_PROFILER == 1
    active_ = active;
    capture_ok_ = false;
    infer_ok_ = false;
    detect_marked_ = false;
    capture_marked_ = false;
    infer_marked_ = false;
    decide_marked_ = false;
    if (active_)
        loop_start_ = clock::now();
#else
    (void)active;
#endif
}

void ModelChainProfiler::mark_detect(void)
{
#if ENABLE_MODEL_CHAIN_PROFILER == 1
    if (!active_) return;
    detect_end_ = clock::now();
    detect_marked_ = true;
#endif
}

void ModelChainProfiler::mark_gate(ModelGateState state)
{
#if ENABLE_MODEL_CHAIN_PROFILER == 1
    if (!active_) return;
    uint8_t index = static_cast<uint8_t>(state);
    if (index < static_cast<uint8_t>(ModelGateState::Count))
        window_gate_counts_[index]++;
#else
    (void)state;
#endif
}

void ModelChainProfiler::set_roi_result(ModelRoiResult result)
{
#if ENABLE_MODEL_CHAIN_PROFILER == 1
    g_last_model_roi_result.store(static_cast<uint8_t>(result), std::memory_order_relaxed);
#else
    (void)result;
#endif
}

void ModelChainProfiler::mark_capture(bool capture_ok)
{
#if ENABLE_MODEL_CHAIN_PROFILER == 1
    if (!active_) return;
    capture_end_ = clock::now();
    capture_ok_ = capture_ok;
    capture_marked_ = true;
    uint8_t result = g_last_model_roi_result.load(std::memory_order_relaxed);
    if (result < static_cast<uint8_t>(ModelRoiResult::Count))
        window_roi_counts_[result]++;
    if (capture_ok)
        window_capture_ok_++;
    else
        window_capture_fail_++;
#else
    (void)capture_ok;
#endif
}

void ModelChainProfiler::mark_infer(bool infer_ok)
{
#if ENABLE_MODEL_CHAIN_PROFILER == 1
    if (!active_) return;
    infer_end_ = clock::now();
    infer_ok_ = infer_ok;
    infer_marked_ = true;
    if (!infer_ok)
        window_infer_fail_++;
#else
    (void)infer_ok;
#endif
}

void ModelChainProfiler::mark_decide(void)
{
#if ENABLE_MODEL_CHAIN_PROFILER == 1
    if (!active_) return;
    decide_end_ = clock::now();
    decide_marked_ = true;
#endif
}

void ModelChainProfiler::finish(int period_ms, bool red, bool strict, bool inference,
                                long long roi_us, long long infer_us, uint8_t model)
{
#if ENABLE_MODEL_CHAIN_PROFILER == 1
    if (!active_) return;

    clock::time_point loop_end = clock::now();
    last_loop_us_ = elapsed_us(loop_end, loop_start_);
    last_detect_us_ = detect_marked_ ? elapsed_us(detect_end_, loop_start_) : 0;
    last_capture_us_ = (capture_marked_ && detect_marked_) ? elapsed_us(capture_end_, detect_end_) : 0;
    last_run_us_ = (infer_marked_ && capture_marked_) ? elapsed_us(infer_end_, capture_end_) : 0;
    last_decide_us_ = (decide_marked_ && infer_marked_) ? elapsed_us(decide_end_, infer_end_) : 0;
    last_roi_us_ = (capture_marked_ && capture_ok_) ? roi_us : 0;
    last_infer_us_ = (infer_marked_ && infer_ok_) ? infer_us : 0;

    bool timeout = (last_loop_us_ > period_ms * 1000LL);
    total_count_++;
    window_count_++;
    add_sample(last_loop_us_, window_loop_sum_us_, window_loop_max_us_);
    add_sample(last_detect_us_, window_detect_sum_us_, window_detect_max_us_);
    add_sample(last_capture_us_, window_capture_sum_us_, window_capture_max_us_);
    if (capture_marked_)
    {
        if (capture_ok_)
            add_sample(last_capture_us_, window_capture_ok_sum_us_, window_capture_ok_max_us_);
        else
            add_sample(last_capture_us_, window_capture_fail_sum_us_, window_capture_fail_max_us_);
    }
    add_sample(last_roi_us_, window_roi_sum_us_, window_roi_max_us_);
    add_sample(last_run_us_, window_run_sum_us_, window_run_max_us_);
    add_sample(last_infer_us_, window_infer_sum_us_, window_infer_max_us_);
    add_sample(last_decide_us_, window_decide_sum_us_, window_decide_max_us_);
    if (timeout)
    {
        timeout_total_++;
        window_timeout_++;
    }
    if (inference)
        window_infer_++;

    if (window_count_ >= MODEL_CHAIN_PROFILER_PERIOD)
    {
        printf("[MODEL CHAIN] n=%u loop=%.2f/%.2f/%.2fms "
               "det=%.2f/%.2f/%.2f cap=%.2f/%.2f/%.2f roi=%.2f/%.2f/%.2f "
               "run=%.2f/%.2f/%.2f infer=%.2f/%.2f/%.2f dec=%.2f/%.2f/%.2f "
               "timeout=%u/%u total=%u period=%dms red=%d strict=%d cap_ok=%d infer=%u/%u model=%u\n",
               total_count_,
               avg_ms(window_loop_sum_us_, window_count_), ms(window_loop_max_us_), ms(last_loop_us_),
               avg_ms(window_detect_sum_us_, window_count_), ms(window_detect_max_us_), ms(last_detect_us_),
               avg_ms(window_capture_sum_us_, window_count_), ms(window_capture_max_us_), ms(last_capture_us_),
               avg_ms(window_roi_sum_us_, window_count_), ms(window_roi_max_us_), ms(last_roi_us_),
               avg_ms(window_run_sum_us_, window_count_), ms(window_run_max_us_), ms(last_run_us_),
               avg_ms(window_infer_sum_us_, window_count_), ms(window_infer_max_us_), ms(last_infer_us_),
               avg_ms(window_decide_sum_us_, window_count_), ms(window_decide_max_us_), ms(last_decide_us_),
               window_timeout_, window_count_, timeout_total_, period_ms,
               red ? 1 : 0, strict ? 1 : 0, capture_ok_ ? 1 : 0,
               window_infer_, window_count_, model);

        const uint32_t gate_rearm = window_gate_counts_[static_cast<uint8_t>(ModelGateState::Rearm)];
        const uint32_t gate_formal = window_gate_counts_[static_cast<uint8_t>(ModelGateState::NoFormalRed)];
        const uint32_t gate_area_low = window_gate_counts_[static_cast<uint8_t>(ModelGateState::AreaLow)];
        const uint32_t gate_area_high = window_gate_counts_[static_cast<uint8_t>(ModelGateState::AreaHigh)];
        const uint32_t gate_ready = window_gate_counts_[static_cast<uint8_t>(ModelGateState::Ready)];
        bool path_relevant = gate_rearm != 0 || gate_formal != 0 ||
                             gate_area_low != 0 || gate_area_high != 0 ||
                             gate_ready != 0 || window_capture_fail_ != 0 ||
                             window_infer_fail_ != 0;
        if (path_relevant)
        {
            std::string roi_failures;
            for (uint8_t i = static_cast<uint8_t>(ModelRoiResult::NotRun);
                 i < static_cast<uint8_t>(ModelRoiResult::Count); i++)
            {
                if (i == static_cast<uint8_t>(ModelRoiResult::Success))
                    continue;
                uint32_t count = window_roi_counts_[i];
                if (count == 0)
                    continue;
                if (!roi_failures.empty())
                    roi_failures += ',';
                roi_failures += model_roi_result_name(static_cast<ModelRoiResult>(i));
                roi_failures += ':';
                roi_failures += std::to_string(count);
            }
            if (roi_failures.empty())
                roi_failures = "-";

            printf("[MODEL PATH] gate fast=%u no_red=%u hold=%u rearm=%u formal=%u "
                   "area=%u/%u ready=%u cap=%u/%u cap_ok=%.2f/%.2fms "
                   "cap_fail=%.2f/%.2fms infer_fail=%u roi_fail={%s}\n",
                   window_gate_counts_[static_cast<uint8_t>(ModelGateState::FastReject)],
                   window_gate_counts_[static_cast<uint8_t>(ModelGateState::NoRed)],
                   window_gate_counts_[static_cast<uint8_t>(ModelGateState::Maintenance)],
                   gate_rearm, gate_formal, gate_area_low, gate_area_high, gate_ready,
                   window_capture_ok_, window_capture_fail_,
                   avg_ms(window_capture_ok_sum_us_, window_capture_ok_),
                   ms(window_capture_ok_max_us_),
                   avg_ms(window_capture_fail_sum_us_, window_capture_fail_),
                   ms(window_capture_fail_max_us_),
                   window_infer_fail_, roi_failures.c_str());
        }

        window_count_ = 0;
        window_timeout_ = 0;
        window_infer_ = 0;
        for (uint32_t& count : window_gate_counts_)
            count = 0;
        for (uint32_t& count : window_roi_counts_)
            count = 0;
        window_capture_ok_ = 0;
        window_capture_fail_ = 0;
        window_infer_fail_ = 0;
        window_loop_sum_us_ = 0;
        window_loop_max_us_ = 0;
        window_detect_sum_us_ = 0;
        window_detect_max_us_ = 0;
        window_capture_sum_us_ = 0;
        window_capture_max_us_ = 0;
        window_capture_ok_sum_us_ = 0;
        window_capture_ok_max_us_ = 0;
        window_capture_fail_sum_us_ = 0;
        window_capture_fail_max_us_ = 0;
        window_roi_sum_us_ = 0;
        window_roi_max_us_ = 0;
        window_run_sum_us_ = 0;
        window_run_max_us_ = 0;
        window_infer_sum_us_ = 0;
        window_infer_max_us_ = 0;
        window_decide_sum_us_ = 0;
        window_decide_max_us_ = 0;
    }
#else
    (void)period_ms;
    (void)red;
    (void)strict;
    (void)inference;
    (void)roi_us;
    (void)infer_us;
    (void)model;
#endif
}

//-------------------------------------------------------------------------------------------------------------------
// 函数简介  图像差速调试记录
// 参数说明  error 当前差速偏差
// 参数说明  time  输出周期(帧数)
// 返回参数  void
// 备注信息  自动追踪最大/最小值，每time帧通过串口输出
//-------------------------------------------------------------------------------------------------------------------
void debug_information::far_differ_debug(float error, uint16_t time)
{
    static uint16_t count = 0;
    static float max_error = -1e6f;
    static float min_error =  1e6f;
    if (error > max_error) max_error = error;
    if (error < min_error) min_error = error;
    count++;
    if (count >= time)
    {
        printf("\033[35m[far differ debug] err:%.2f max:%.2f min:%.2f period:%d\033[0m\r\n", error, max_error, min_error, time);
        count = 0;
    }
}

//-------------------------------------------------------------------------------------------------------------------
// 函数简介  BLDC差速调试记录
// 参数说明  error 当前差速偏差
// 参数说明  time  输出周期(帧数)
// 返回参数  void
// 备注信息  自动追踪最大/最小值，每time帧通过串口输出
//-------------------------------------------------------------------------------------------------------------------
void debug_information::BLDC_differ_debug(float error, uint16_t time)
{
    static uint16_t count = 0;
    static float max_error = -1e6f;
    static float min_error =  1e6f;
    if (error > max_error) max_error = error;
    if (error < min_error) min_error = error;
    count++;
    if (count >= time)
    {
        printf("\033[35m[BLDC differ debug] err:%.2f max:%.2f min:%.2f period:%d\033[0m\r\n", error, max_error, min_error, time);
        count = 0;
    }
}

//-------------------------------------------------------------------------------------------------------------------
// 函数简介  模糊PID目标速度调试记录
// 参数说明  set_speed  模糊PID输出的目标速度
// 参数说明  time       输出周期(帧数)
// 参数说明  period     速度变化率计算时间窗口(ms)
// 返回参数  void
// 备注信息  自动追踪目标速度极值和变化率极值，每time帧通过串口输出
//-------------------------------------------------------------------------------------------------------------------
void debug_information::speed_debug(int16_t set_speed, uint16_t time, uint16_t period)
{
    // 假设调用周期固定为 5ms，环形缓冲最多存 period/5 + 1 个历史值
    #define SPEED_BUF_SIZE  ((2000 / 5) + 1) // 最多支持 2000ms 窗口
    static uint16_t count = 0;
    static int16_t history[SPEED_BUF_SIZE] = {0};
    static uint16_t buf_idx = 0;
    static float max_speed = 0.0f;
    static float min_speed = 1e6f;
    static float max_accel = -1e6f;
    static float min_accel =  1e6f;
    float speed = (float)set_speed;
    // 速度极值
    if (speed > max_speed) max_speed = speed;
    if (speed < min_speed) min_speed = speed;
    // 速度变化率：与 period ms 前的值比较
    uint16_t lookback = period / 5; // 调用周期固定 5ms（速度线程）
    if (lookback > SPEED_BUF_SIZE - 1) lookback = SPEED_BUF_SIZE - 1;
    if (count >= lookback)
    {
        uint16_t old_idx = (buf_idx - lookback + SPEED_BUF_SIZE) % SPEED_BUF_SIZE;
        float old_speed = (float)history[old_idx];
        float dt = period / 1000.0f; // ms → s
        float accel = (speed - old_speed) / dt;
        if (accel > max_accel) max_accel = accel;
        if (accel < min_accel) min_accel = accel;
    }
    // 存入环形缓冲
    history[buf_idx] = set_speed;
    buf_idx = (buf_idx + 1) % SPEED_BUF_SIZE;
    count++;
    // 每time帧输出一次
    if (count >= time)
    {
        printf("\033[36m[speed debug] set_speed max:%.0f min:%.0f  accel max:%.0f min:%.0f  period:%dms\033[0m\r\n", max_speed, min_speed, max_accel, min_accel, period);
        count = 0;
    }
}

//-------------------------------------------------------------------------------------------------------------------
// 函数简介  绕行转向前远端误差采样
// 参数说明  time  采样周期(有效检测次数)
// 返回参数  void
// 备注信息  从红色色块被检测到开始采样，直到模型给出识别结果
//-------------------------------------------------------------------------------------------------------------------
namespace
{
struct detour_far_error_stats_t
{
    bool active = false;
    uint32_t count = 0;
    double sum = 0.0;
    float min = 0.0f;
    float max = 0.0f;
};

detour_far_error_stats_t detour_far_error_stats;
}

void debug_information::detour_turn_debug(uint16_t time)
{
    static uint16_t count = 0;
    if (!stop.detect_RGB_red || model_type != 0 || detour_is_active())
    {
        count = 0;
        return;
    }
    count++;
    if (count < time)
        return;
    count = 0;

    const float error = differ.differ_far;
    if (!detour_far_error_stats.active)
    {
        detour_far_error_stats.active = true;
        detour_far_error_stats.count = 0;
        detour_far_error_stats.sum = 0.0;
        detour_far_error_stats.min = error;
        detour_far_error_stats.max = error;
    }
    detour_far_error_stats.sum += error;
    detour_far_error_stats.count++;
    if (error < detour_far_error_stats.min) detour_far_error_stats.min = error;
    if (error > detour_far_error_stats.max) detour_far_error_stats.max = error;
}

//-------------------------------------------------------------------------------------------------------------------
// 函数简介  输出模型识别期间的远端误差统计
// 参数说明  result  模型识别结果
// 返回参数  void
// 备注信息  样本超过两个时去掉一个最大值和一个最小值后求平均
//-------------------------------------------------------------------------------------------------------------------
float debug_information::detour_turn_result_debug(uint8_t result)
{
    if (!detour_far_error_stats.active || result == 0)
        return 0.0f;

    double trimmed_sum = detour_far_error_stats.sum;
    uint32_t trimmed_count = detour_far_error_stats.count;
    if (trimmed_count > 2)
    {
        trimmed_sum -= detour_far_error_stats.min + detour_far_error_stats.max;
        trimmed_count -= 2;
    }
    const double average = trimmed_count > 0 ? trimmed_sum / trimmed_count : 0.0;
    printf("\033[32m[red model far error] type:%u avg:%.2f samples:%u min:%.2f max:%.2f\033[0m\r\n",
           result, average, detour_far_error_stats.count,
           detour_far_error_stats.min, detour_far_error_stats.max);

    detour_far_error_stats = detour_far_error_stats_t{};
    return static_cast<float>(average);
}
