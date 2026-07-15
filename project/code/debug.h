#ifndef __DEBUG_H__
#define __DEBUG_H__

#include "zf_common_headfile.hpp"

class debug_information
{
public:
    static void far_differ_debug(float error, uint16_t time);
    static void BLDC_differ_debug(float error, uint16_t time);
    static void speed_debug(int16_t set_speed, uint16_t time, uint16_t period);
    static void detour_debug(uint16_t time);   // 绕行调试: 状态/图像偏差/双环PID/轮速
};

#endif
