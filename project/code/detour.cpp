#include "zf_common_headfile.hpp"
#include "detour.h"

DetourCtrl detour;

// 扫贴边侧边缘外缘(实现见 Task 3)
uint8_t detour_edge_scan(uint8_t dir)
{
    (void)dir;
    detour.edge_valid = false;
    return 0;
}

// 按里程分段算误差(实现见 Task 4)
float detour_differ(void)
{
    return 0.0f;
}

// 速度线程推进状态机(实现见 Task 5)
void detour_state_update(void)
{
}

// 里程累加(实现见 Task 6)
void detour_accumulate_distance(void)
{
}

// 统一调试输出(实现见 Task 9)
void detour_debug_print(void)
{
}
