#ifndef __DEBUG_H__
#define __DEBUG_H__

#include "zf_common_headfile.hpp"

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
};

// deal_model 保留参考工程的链路打点接口；当前工程不启用统计输出。
class ModelChainProfiler
{
public:
    static void set_roi_result(ModelRoiResult result);
};

class DetourChainProfiler
{
public:
    static void mark_red(int row, int col, int bottom, float area);
    static void mark_model_decide(uint8_t model, int frames, const char* reason);
};

class debug_information
{
public:
    static void far_differ_debug(float error, uint16_t time);
    static void BLDC_differ_debug(float error, uint16_t time);
    static void speed_debug(int16_t set_speed, uint16_t time, uint16_t period);
    static void update_detour_control(float gyro_out, float left_set, float right_set,
                                      int16_t left_encoder, int16_t right_encoder);
    static void detour_debug(uint16_t time);   // 绕行调试: 状态/图像偏差/双环PID/轮速
};

#endif
