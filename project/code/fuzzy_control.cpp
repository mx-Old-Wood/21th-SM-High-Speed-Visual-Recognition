#include "fuzzy_control.h"

//=================================================== 模糊控制 =================================================
/**
 * @brief 构造函数
 * @note E 论域 [0,40]（abs后），PB=0 最快 NB=40 最慢；EC 论域 [-20,20]，ZE=0 最快 NB/PB 两端最慢；7×7 规则表对称
 * @author YuYu
 */
FuzzyController::FuzzyController()
    : prev_err(0.0f)
    , filtered_ratio(1.0f)
{
    // E 模糊集顶点（绝对值论域 [0,40]）: PB=0, PM≈6.7, PS≈13.3, ZE≈20, NS≈26.7, NM≈33.3, NB=40
    // 顶点从大到小：NB 在 40（大偏差→慢），PB 在 0（无偏差→快）
    for (int16_t i = 0; i < FUZZY_SET_COUNT; i++)
        error_vertex[i] = FZ_ERROR_MAX - i * (FZ_ERROR_MAX - FZ_ERROR_MIN) / (FUZZY_SET_COUNT - 1);
    error_half_width = (FZ_ERROR_MAX - FZ_ERROR_MIN) / (FUZZY_SET_COUNT - 1);
    // EC 模糊集顶点: NB=-20, NM≈-13.3, NS≈-6.7, ZE=0, PS≈6.7, PM≈13.3, PB=20
    for (int16_t i = 0; i < FUZZY_SET_COUNT; i++)
        delta_error_vertex[i] = FZ_DELTA_ERROR_MIN + i * (FZ_DELTA_ERROR_MAX - FZ_DELTA_ERROR_MIN) / (FUZZY_SET_COUNT - 1);
    delta_error_half_width = (FZ_DELTA_ERROR_MAX - FZ_DELTA_ERROR_MIN) / (FUZZY_SET_COUNT - 1);
    // 输出各模糊集的中心值（速度比例）: NB=0.80, NM≈0.883, NS≈0.967, ZE≈1.05, PS≈1.133, PM≈1.217, PB=1.30
    for (int16_t i = 0; i < FUZZY_SET_COUNT; i++)
        out_center[i] = FZ_SPEED_MIN_RATIO + i * (FZ_SPEED_MAX_RATIO - FZ_SPEED_MIN_RATIO) / (FUZZY_SET_COUNT - 1);
    // out = {PB, ZE, NS, NB}[max(E_danger, EC_danger)]
    // E 顶点 PB=0…NB=40，E_danger = (6 - i) / 2；EC_danger = abs(j - 3)
    //  E/EC  NB  NM  NS  ZE  PS  PM  PB
    //  NB    NB  NB  NB  NB  NB  NB  NB   E_danger=3
    //  NM    NB  NS  NS  NS  NS  NS  NB   E_danger=2
    //  NS    NB  NS  NS  NS  NS  NS  NB   E_danger=2
    //  ZE    NB  NS  ZE  ZE  ZE  NS  NB   E_danger=1
    //  PS    NB  NS  ZE  ZE  ZE  NS  NB   E_danger=1
    //  PM    NB  NS  ZE  PB  ZE  NS  NB   E_danger=0
    //  PB    NB  NS  ZE  PB  ZE  NS  NB   E_danger=0 → PB(1.30) 最快
    for (int16_t i = 0; i < FUZZY_SET_COUNT; i++)
        for (int16_t j = 0; j < FUZZY_SET_COUNT; j++)
        {
            int8_t danger_e = (FUZZY_SET_COUNT - 1 - i) / 2;
            int8_t danger_ec = abs(j - 3);
            int8_t danger = danger_e > danger_ec ? danger_e : danger_ec;
            static const uint8_t out[] = {FZ_PB, FZ_ZE, FZ_NS, FZ_NB};
            fuzzy_rules[i][j] = out[danger];
        }
}

/**
 * @brief 三角隶属度函数
 * @param x 输入值
 * @param a 左底点
 * @param b 顶点 (μ = 1)
 * @param c 右底点
 * @return float 隶属度 [0, 1]
 * @note a ≤ b ≤ c，x ∈ [a, b] 线性上升，x ∈ [b, c] 线性下降，x 超出 [a, c] 返回 0
 * @author YuYu
 */
float FuzzyController::triangle_function(float x, float a, float b, float c) const
{
    if (x <= a || x >= c)
        return 0.0f;
    if (x < b)
        return (x - a) / (b - a);
    return (c - x) / (c - b);
}

/**
 * @brief 模糊化：计算输入 x 在 7 个模糊集上的隶属度
 * @param x 输入值
 * @param center 各模糊集的三角顶点数组 (7 个)
 * @param half_width 三角半宽（相邻顶点间距）
 * @param membership_degree_out 输出隶属度数组 μ[0..6]
 * @return void
 * @note 三角分布均匀，相邻模糊集重叠 50%。x 最多同时激活 2 个模糊集
 * @author YuYu
 */
void FuzzyController::fuzzification_function(float x, const float *center, float half_width, float *membership_degree_out) const
{
    for (int16_t i = 0; i < FUZZY_SET_COUNT; i++)
    {
        float c = center[i];
        membership_degree_out[i] = triangle_function(x, c - half_width, c, c + half_width);
    }
}

/**
 * @brief 模糊推理 (Mamdani + 重心法)
 * @param error 误差 E（取绝对值后的偏差）
 * @param error_change 误差变化率 EC
 * @return float 速度比例 ∈ [0.80, 1.30]（小偏差→加速，大偏差→减速）
 * @note E 和 EC 先模糊化到 7 个隶属度，再查对称规则表，每条规则的触发强度 = min(μ_E, μ_EC)，重心法解模糊：ratio = Σ(w_i × center_i) / Σ(w_i)
 * @author YuYu
 */
float FuzzyController::fuzzy_inference(float error, float error_change) const
{
    float error_array[FUZZY_SET_COUNT], delta_error_arrayc[FUZZY_SET_COUNT];
    fuzzification_function(error, error_vertex, error_half_width, error_array);
    fuzzification_function(error_change, delta_error_vertex, delta_error_half_width, delta_error_arrayc);
    float numerator = 0.0f;
    float denominator = 0.0f;
    for (int16_t i = 0; i < FUZZY_SET_COUNT; i++)
    {
        if (error_array[i] == 0.0f)
            continue;
        for (int16_t j = 0; j < FUZZY_SET_COUNT; j++)
        {
            if (delta_error_arrayc[j] == 0.0f)
                continue;
            float w = (error_array[i] < delta_error_arrayc[j]) ? error_array[i] : delta_error_arrayc[j];
            uint8_t out_idx = fuzzy_rules[i][j];
            numerator   += w * out_center[out_idx];
            denominator += w;
        }
    }
    if (denominator == 0.0f)
        return 0.0f;
    return numerator / denominator;
}

/**
 * @brief 模糊速度控制（直接返回目标速度，带非对称滤波）
 * @param err 偏差（正/负均视为偏离，内部取绝对值）
 * @param base_speed 基准速度（通常为 constant_speed）
 * @return int16_t 滤波后的目标速度 ∈ [0.8×base_speed, 1.3×base_speed]
 * @note delta_err 由函数内部自动计算；减速/加速均步进限幅，减速(0.33/次)快于加速(0.2/次)
 *       调用示例：set_speed = fuzzy.fuzzy_speed_control(differ, constant_speed);
 * @author YuYu
 */
int16_t FuzzyController::fuzzy_speed_control(float err, int16_t base_speed) const
{
    float delta_err = err - prev_err;
    prev_err = err;
    float abs_err = fabs(err); // E 按绝对值，论域 [0, 40]，7 个模糊集全覆盖
    abs_err = (abs_err > FZ_ERROR_MAX) ? FZ_ERROR_MAX : abs_err;
    delta_err = (delta_err > FZ_DELTA_ERROR_MAX) ? FZ_DELTA_ERROR_MAX : delta_err;
    delta_err = (delta_err < FZ_DELTA_ERROR_MIN) ? FZ_DELTA_ERROR_MIN : delta_err;
    // 模糊推理直接得到速度比例 ∈ [FZ_SPEED_MIN_RATIO, FZ_SPEED_MAX_RATIO]
    float raw_ratio = fuzzy_inference(abs_err, delta_err);
    // 硬限幅兜底
    raw_ratio = (raw_ratio > FZ_SPEED_MAX_RATIO) ? FZ_SPEED_MAX_RATIO : raw_ratio;
    raw_ratio = (raw_ratio < FZ_SPEED_MIN_RATIO) ? FZ_SPEED_MIN_RATIO : raw_ratio;
    // 非对称步进限幅：减速每2次-1，加速每6次+1（减速更激进，加速更保守）
    float current_speed = filtered_ratio * (float)base_speed;
    float target_speed = raw_ratio * (float)base_speed;
    float diff = target_speed - current_speed;
    if (diff < -FZ_DEC_MAX_STEP)
        target_speed = current_speed - FZ_DEC_MAX_STEP;
    else if (diff > FZ_ACC_MAX_STEP)
        target_speed = current_speed + FZ_ACC_MAX_STEP;
    filtered_ratio = target_speed / (float)base_speed;
    return (int16_t)(target_speed + 0.5f);
}
//=================================================== 模糊控制 =================================================
