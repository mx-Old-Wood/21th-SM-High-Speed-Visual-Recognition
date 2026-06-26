#ifndef __FUZZY_CONTROL_H__
#define __FUZZY_CONTROL_H__

#include "zf_common_headfile.hpp"

//=================================================== 模糊系统 =================================================
#define FUZZY_SET_COUNT         (7) // 模糊集个数
#define FZ_ERROR_MAX            (60.0f) // 误差 E 的最大值
#define FZ_ERROR_MIN            (-60.0f) // 误差 E 的最小值
#define FZ_DELTA_ERROR_MAX      (30.0f) // 误差变化率 EC 的最大值
#define FZ_DELTA_ERROR_MIN      (-30.0f) // 误差变化率 EC 的最小值

// 模糊语言值索引 (0~6)
enum {
    FZ_NB = 0,  // 负大
    FZ_NM = 1,  // 负中
    FZ_NS = 2,  // 负小
    FZ_ZE = 3,  // 零
    FZ_PS = 4,  // 正小
    FZ_PM = 5,  // 正中
    FZ_PB = 6   // 正大
};
class FuzzyController
{
public:
    FuzzyController();
    float fuzzy_inference(float error, float error_change) const;
    int16_t fuzzy_speed_control(float err, float delta_err, int16_t base_speed) const;
private:
    // 模糊规则表 rule[E_idx][EC_idx] → 输出模糊集索引 (0~6)
    uint8_t fuzzy_rules[FUZZY_SET_COUNT][FUZZY_SET_COUNT];
    // 模糊系统参数
    float error_vertex[FUZZY_SET_COUNT]; // E 三角顶点
    float error_half_width; // E 三角形底边半宽
    float delta_error_vertex[FUZZY_SET_COUNT]; // EC 三角顶点
    float delta_error_half_width; // EC 三角形底边半宽
    float out_center[FUZZY_SET_COUNT]; // 输出各模糊集的中心值
    // 三角隶属度函数：x∈[a,c]，顶点在 b
    float triangle_function(float x, float a, float b, float c) const;
    // 计算输入 x 在 7 个模糊集上的隶属度
    void fuzzification_function(float x, const float *centers, float half_width, float *membership_degree_out) const;
};
//=================================================== 模糊系统 =================================================

#endif
