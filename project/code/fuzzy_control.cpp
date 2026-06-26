#include "fuzzy_control.h"

//=================================================== 模糊控制 =================================================
/**
 * @brief 构造函数
 * @note 初始化 E/EC/输出 的三角模糊集顶点、半宽，以及 7×7 模糊规则表，|E| 越大 → 输出越偏向 NB（减速越多），|EC| 越大同理，关于 0 完全对称
 * @author YuYu
 */
FuzzyController::FuzzyController()
{
    // E 模糊集顶点: NB=-60, NM=-40, NS=-20, ZE=0, PS=20, PM=40, PB=60
    for (int16_t i = 0; i < FUZZY_SET_COUNT; i++)
        error_vertex[i] = FZ_ERROR_MIN + i * (FZ_ERROR_MAX - FZ_ERROR_MIN) / (FUZZY_SET_COUNT - 1);
    error_half_width = (FZ_ERROR_MAX - FZ_ERROR_MIN) / (FUZZY_SET_COUNT - 1);
    // EC 模糊集顶点: NB=-30, NM=-20, NS=-10, ZE=0, PS=10, PM=20, PB=30
    for (int16_t i = 0; i < FUZZY_SET_COUNT; i++)
        delta_error_vertex[i] = FZ_DELTA_ERROR_MIN + i * (FZ_DELTA_ERROR_MAX - FZ_DELTA_ERROR_MIN) / (FUZZY_SET_COUNT - 1);
    delta_error_half_width = (FZ_DELTA_ERROR_MAX - FZ_DELTA_ERROR_MIN) / (FUZZY_SET_COUNT - 1);
    // 输出各模糊集的中心值 NB=-30, NM=-20, NS=-10, ZE=0, PS=10, PM=20, PB=30
    for (int16_t i = 0; i < FUZZY_SET_COUNT; i++)
        out_center[i] = -30.0f + i * 10.0f;
    // out = 6 - 2 * max(|E_idx - 3|, |EC_idx - 3|)
    //  E/EC  NB  NM  NS  ZE  PS  PM  PB
    //  NB    NB  NB  NB  NB  NB  NB  NB
    //  NM    NB  NS  NS  NS  NS  NS  NB
    //  NS    NB  NS  PS  PS  PS  NS  NB
    //  ZE    NB  NS  PS  PM  PS  NS  NB
    //  PS    NB  NS  PS  PS  PS  NS  NB
    //  PM    NB  NS  NS  NS  NS  NS  NB
    //  PB    NB  NB  NB  NB  NB  NB  NB
    for (int16_t i = 0; i < FUZZY_SET_COUNT; i++)
        for (int16_t j = 0; j < FUZZY_SET_COUNT; j++)
        {
            int8_t danger = abs(i - 3) > abs(j - 3) ? abs(i - 3) : abs(j - 3);
            static const uint8_t out[] = {FZ_PM, FZ_PS, FZ_NS, FZ_NB};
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
 * @param error 误差 E ∈ [-60, 60]（中线偏差，正=右偏，负=左偏）
 * @param error_change 误差变化率 EC ∈ [-30, 30]
 * @return float 速度调整量 Δspeed ∈ [-30, 0]（恒 ≤ 0，只减速不加速）
 * @note E 和 EC 先模糊化到 7 个隶属度，再查对称规则表，每条规则的触发强度 = min(μ_E, μ_EC)，重心法解模糊：Δspeed = Σ(w_i × center_i) / Σ(w_i)，|E| 或 |EC| 越大，减速越多，正中偏 → 不减速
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
 * @brief 模糊速度控制
 * @param err 偏差（正/负均视为偏离，内部取绝对值）
 * @param delta_err 偏差变化率
 * @param base_speed 基准速度（通常为 constant_speed）
 * @return int16_t 模糊减速后的目标速度 = base_speed + Δspeed，Δspeed ∈ [-30, 0]
 * @note 对 err 取绝对值实现左右对称，限幅后调用 fuzzy_inference
 *       调用示例：set_speed = fuzzy.fuzzy_speed_control(differ, delta_differ, constant_speed);
 * @author YuYu
 */
int16_t FuzzyController::fuzzy_speed_control(float err, float delta_err, int16_t base_speed) const
{
    float abs_err = fabs(err);
    abs_err = (abs_err > FZ_ERROR_MAX) ? FZ_ERROR_MAX : abs_err;
    delta_err = (delta_err > FZ_DELTA_ERROR_MAX) ? FZ_DELTA_ERROR_MAX : delta_err;
    delta_err = (delta_err < FZ_DELTA_ERROR_MIN) ? FZ_DELTA_ERROR_MIN : delta_err;
    return base_speed + (int16_t)fuzzy_inference(abs_err, delta_err);
}
//=================================================== 模糊控制 =================================================
