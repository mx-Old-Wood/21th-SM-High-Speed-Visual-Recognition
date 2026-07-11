#ifndef __DEBUG_H__
#define __DEBUG_H__

#include "zf_common_headfile.hpp"

class debug_information
{
public:
    static void differ_debug(float error, uint16_t time);
    static void speed_debug(int16_t set_speed, uint16_t time, uint16_t period);
    static void detour_turn_debug(uint16_t time); // 红块检测到模型识别前每time次输出图像信息
    static void detour_debug(uint16_t time);   // 绕行角度调试: 每time帧输出 时间/当前角度/最大角度
};

#endif
