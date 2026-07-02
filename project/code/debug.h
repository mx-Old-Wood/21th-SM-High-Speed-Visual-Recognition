#ifndef __DEBUG_H__
#define __DEBUG_H__

#include "zf_common_headfile.hpp"

class debug_information
{
public:
    static void differ_debug(float error, uint16_t time);
    static void speed_debug(int16_t set_speed, uint16_t time, uint16_t period);
};

#endif
