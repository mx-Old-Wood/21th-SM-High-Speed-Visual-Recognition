#ifndef __FUZZY_CONTROL_H__
#define __FUZZY_CONTROL_H__

#include "zf_common_headfile.hpp"

// 速度映射参数
#define FZ_ERROR_MAX            (40.0f)     // 偏差最大值(abs)，对应最低速度
#define FZ_SPEED_MIN_RATIO      (0.85f)     // 最小速度比例（急弯）
#define FZ_SPEED_MAX_RATIO      (1.1f)      // 最大速度比例（直道）
#define FZ_ISLAND_MIN_SPEED     (0.85f)     // 环岛最小速度比例
#define FZ_ISLAND_MAX_SPEED     (1.05f)     // 环岛最大速度比例
#define FZ_DEC_MAX_STEP         (5.0f)      // 减速步进限幅
#define FZ_ACC_MAX_STEP         (0.2f)      // 加速步进限幅
#define FZ_EC_WINDOW            (10)        // EC 计算窗口（帧数，10×5ms=50ms）
#define FZ_EC_WEIGHT            (0.8f)      // EC 在 danger 分数中的权重
#define FZ_DANGER_DECAY_MAX     (2.0f)      // danger 每帧最大下降量，防止弯中噪声假出弯
#define FZ_CONTROL_SPPEED       (1)         // 速度控制开关

class FuzzyController
{
public:
    FuzzyController(float max_ratio = FZ_SPEED_MAX_RATIO, float min_ratio = FZ_SPEED_MIN_RATIO);
    void set_speed_ratio(float max_ratio, float min_ratio);  // 动态调整速度比例
    void reset(void);                                          // 重置历史状态（切换赛道元素时使用）
    // danger = abs_err + EC_weight × |Δerr_100ms|
    // danger→0 直道极速，danger→FZ_ERROR_MAX 急弯最慢
    // 非对称步进限幅：弯道急减速，直道缓加速
    int16_t fuzzy_speed_control(float err, int16_t base_speed);
private:
    float   filtered_ratio;              // 滤波后的速度比例
    float   err_history[FZ_EC_WINDOW];   // 误差历史窗口
    uint8_t hist_idx;                    // 历史窗口写指针
    uint8_t hist_fill;                   // 历史窗口已填充数量
    float   speed_max_ratio;             // 当前实例的最大速度比例
    float   speed_min_ratio;             // 当前实例的最小速度比例
    float   filter_danger;               // 滤波后的 danger（下降限幅，防噪声假出弯）
};

#endif
