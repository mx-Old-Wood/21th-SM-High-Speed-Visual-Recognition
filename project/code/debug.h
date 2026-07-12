#ifndef __DEBUG_H__
#define __DEBUG_H__

#include "zf_common_headfile.hpp"

class debug_information
{
public:
    static void differ_debug(float error, uint16_t time);
    static void speed_debug(int16_t set_speed, uint16_t time, uint16_t period);
    static void detour_turn_debug(uint16_t time); // 红块检测后，每time次采集一次远端误差
    static float detour_turn_result_debug(uint8_t result, float *middle_profile); // 返回锁定的远端误差及中线轮廓
    static void detour_debug(uint16_t time);   // 绕行转向调试: 状态/图像偏差/双环PID/轮速
};

#endif
