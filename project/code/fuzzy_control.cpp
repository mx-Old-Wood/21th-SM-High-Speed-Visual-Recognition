#include "fuzzy_control.h"

//-------------------------------------------------------------------------------------------------------------------
// 函数简介  构造函数，设置速度比例范围
// 参数说明  max_ratio  最大速度比例
// 参数说明  min_ratio  最小速度比例
//-------------------------------------------------------------------------------------------------------------------
FuzzyController::FuzzyController(float max_ratio, float min_ratio)
    : filtered_ratio(max_ratio), hist_idx(0), hist_fill(0),
      speed_max_ratio(max_ratio), speed_min_ratio(min_ratio),
      filter_danger(0.0f)
{
    for (uint8_t i = 0; i < FZ_EC_WINDOW; i++)
        err_history[i] = 0.0f;
}

//-------------------------------------------------------------------------------------------------------------------
// 函数简介  动态调整速度比例范围
// 参数说明  max_ratio  最大速度比例
// 参数说明  min_ratio  最小速度比例
//-------------------------------------------------------------------------------------------------------------------
void FuzzyController::set_speed_ratio(float max_ratio, float min_ratio)
{
    speed_max_ratio = max_ratio;
    speed_min_ratio = min_ratio;
}

//-------------------------------------------------------------------------------------------------------------------
// 函数简介  重置历史状态（切换赛道元素时调用，避免跨元素的状态污染）
//-------------------------------------------------------------------------------------------------------------------
void FuzzyController::reset(void)
{
    filtered_ratio = speed_max_ratio;
    filter_danger = 0.0f;
    hist_idx = 0;
    hist_fill = 0;
    for (uint8_t i = 0; i < FZ_EC_WINDOW; i++)
        err_history[i] = 0.0f;
}

//-------------------------------------------------------------------------------------------------------------------
// 函数简介  速度映射控制（E + EC 加权 + 非对称步进限幅）
// 参数说明  err        偏差（正/负均视为偏离，内部取绝对值）
// 参数说明  base_speed 基准速度（通常为 constant_speed）
// 返回参数  int16_t 滤波后的目标速度 ∈ [min_ratio×base_speed, max_ratio×base_speed]
// 备注信息  danger = abs_err + (ec>0 ? EC_WEIGHT×ec : 0)
//           进弯：err↑ Δ>0 → danger 最高 → 急减速
//           弯中：err 大 Δ≈0 → danger 中 → 维持慢速
//           出弯：err↓ Δ<0 → danger 降低 → 缓加速
//           直道：err≈0 Δ≈0 → danger 最低 → 极速
//           调用示例：set_speed = fuzzy.fuzzy_speed_control(differ, constant_speed);
//-------------------------------------------------------------------------------------------------------------------
int16_t FuzzyController::fuzzy_speed_control(float err, int16_t base_speed)
{
    // 1. 误差钳位
    float abs_err = fabs(err);
    abs_err = (abs_err > FZ_ERROR_MAX) ? FZ_ERROR_MAX : abs_err;

    // 2. 计算 50ms 窗口的误差变化率（EC = 当前 - 10帧前）
    err_history[hist_idx] = abs_err;
    hist_idx = (hist_idx + 1) % FZ_EC_WINDOW;
    if (hist_fill < FZ_EC_WINDOW)
        hist_fill++;

    uint8_t old_idx = (hist_idx - hist_fill + FZ_EC_WINDOW) % FZ_EC_WINDOW;
    float delta_err = abs_err - err_history[old_idx]; // >0 进弯, <0 出弯, ≈0 稳态

    // 3. 合成 danger 分数（EC 只惩罚恶化，不惩罚改善）
    //    进弯恶化: err↑ ec>0 → danger 高（额外减速）
    //    弯中稳态: err 大 ec≈0 → danger = err（维持慢速）
    //    出弯改善: err↓ ec<0 → danger = err（不额外惩罚，靠当前偏差自然加速）
    //    直道稳态: err≈0 ec≈0 → danger 低（极速）
    float danger = abs_err;
    if (delta_err > 0)
        danger += FZ_EC_WEIGHT * delta_err; // 恶化时额外减速
    danger = (danger > FZ_ERROR_MAX) ? FZ_ERROR_MAX : danger;

    // 4. danger 下降限幅：防止弯中图像噪声导致 danger 骤降、假出弯加速
    //    进弯/弯中 danger↑ 不受限制（立即响应恶化）
    //    出弯/噪声 danger↓ 每帧最多下降 FZ_DANGER_DECAY_MAX
    if (danger < filter_danger)
    {
        float danger_drop = filter_danger - danger;
        if (danger_drop > FZ_DANGER_DECAY_MAX)
            danger = filter_danger - FZ_DANGER_DECAY_MAX;
    }
    filter_danger = danger;

    // 5. 线性映射 danger → 速度比例
    float danger_ratio = danger / FZ_ERROR_MAX;                                          // 0.0 → 1.0
    float raw_ratio = speed_max_ratio - danger_ratio * (speed_max_ratio - speed_min_ratio);

    // 6. 非对称步进限幅：减速（1.0/帧，120ms到底），加速（0.125/帧，~1s恢复）
    float current_speed = filtered_ratio * (float)base_speed;
    float target_speed  = raw_ratio      * (float)base_speed;
    float diff = target_speed - current_speed;
    if (diff < -FZ_DEC_MAX_STEP)
        target_speed = current_speed - FZ_DEC_MAX_STEP;
    else if (diff > FZ_ACC_MAX_STEP)
        target_speed = current_speed + FZ_ACC_MAX_STEP;

    filtered_ratio = target_speed / (float)base_speed;

    int16_t result = (int16_t)(target_speed + 0.5f);

    return result;
}
