#ifndef __FUZZY_CONTROL_H__
#define __FUZZY_CONTROL_H__

#include "zf_common_headfile.hpp"

// 速度映射参数
#define FZ_ERROR_MAX            (40.0f)   // 偏差最大值(abs)，对应最低速度
#define FZ_SPEED_MIN_RATIO      (0.9f)   // 最小速度比例（急弯）
#define FZ_SPEED_MAX_RATIO      (1.1f)   // 最大速度比例（直道）
#define FZ_DEC_MAX_STEP         (1.0f)    // 减速步进限幅（弯道→减速，92→68 约 120ms）
#define FZ_ACC_MAX_STEP         (0.125f)  // 加速步进限幅（直道→缓加速，68→92 约 960ms）
#define FZ_EC_WINDOW            (20)      // EC 计算窗口（帧数，20×5ms=100ms）
#define FZ_EC_WEIGHT            (0.5f)    // EC 在 danger 分数中的权重
#define FZ_CONTROL_SPPEED       (1)       // 速度控制开关

class FuzzyController
{
public:
    // danger = abs_err + EC_weight × |Δerr_100ms|
    // danger→0 直道极速，danger→FZ_ERROR_MAX 急弯最慢
    // 非对称步进限幅：弯道急减速，直道缓加速
    int16_t fuzzy_speed_control(float err, int16_t base_speed);
};

#endif
