#include "detour.h"

detour_t detour;

/**
 * @brief 退出绕行，恢复所有状态
 * @param void
 * @return void
 * @note 清空类型/阶段/参照列/计数/角度，设定退出冷却防止撞回色块
 * @author YuYu
 */
void detour_t::reset_state(void)
{
    const bool was_active = active();
    if (was_active)
        exit_stop_guard_count = DETOUR_EXIT_MISJUDGE;
    type = DETOUR_NONE;
    phase = DETOUR_PHASE_NONE;
    target_middle_column = START_MIDDLE_COLUMN;
    exit_cool_count = DETOUR_EXIT_COOLDOWN;
    keep_count = 0;
    gyro_angle = 0.0f;
    max_angle = 0.0f;
    start_yaw_angle = 0.0f;
    return_yaw_angle = 0.0f;
    model_type = 0;
    stop.detect_RGB_red = false;
}

/**
 * @brief 模型出结果 → 绕行一阶段（中线偏移绕行）
 * @param type  绕行类型 DETOUR_TURN_LEFT左 / DETOUR_TURN_RIGHT右 / DETOUR_STRAIGHT直行
 * @return void
 * @note Phase1: 色块可见，参照列偏移使车辆转向绕行，速度×DETOUR_SPEED
 *       左绕行: 参照列右移(COL/2+40)，偏差驱动车左转
 *       右绕行: 参照列左移(COL/2-40)，偏差驱动车右转
 *       直行: 不偏移，由 main.cpp 直接 reset_state() 退出
 * @author YuYu
 */
void detour_t::detour_turn_state(detour_type_t type)
{
    this->type = type;
    this->phase = DETOUR_PHASE_TURN;
    this->exit_cool_count = 0;
    this->exit_stop_guard_count = 0;
    this->keep_count = 0;
    this->gyro_angle = 0.0f;
    this->max_angle = 0.0f;
    this->start_yaw_angle = 0.0f;
    this->return_yaw_angle = 0.0f;
    switch (type)
    {
        case DETOUR_STRAIGHT:
            target_middle_column = START_MIDDLE_COLUMN;
            break;
        case DETOUR_TURN_LEFT:
            target_middle_column = LEFT_MIDDLE_COLUMN;
            break;
        case DETOUR_TURN_RIGHT:
            target_middle_column = RIGHT_MIDDLE_COLUMN;
            break;
        default:
            target_middle_column = START_MIDDLE_COLUMN;
            break;
    }
}

/**
 * @brief 绕行期间速度系数
 * @param void
 * @return float  DETOUR_SPEED(绕行中) 或 1.0f(正常)
 * @note 绕行激活时返回速度系数，用于 speed_control() 中乘算设定速度
 * @author YuYu
 */
float detour_speed_ratio(void)
{
    return detour.active() ? DETOUR_SPEED : 1.0f;
}

/**
 * @brief 色块消失 → 绕行二阶段（保持偏移+帧数计时）
 * @param void
 * @return void
 * @note Phase2: 仅Phase1可进入，保持中线偏移不变继续绕行，
 *       DETOUR_PHASE_FRAME帧后自动进Phase3
 * @author YuYu
 */
void detour_t::detour_keep_state(void)
{
    if (phase != DETOUR_PHASE_TURN) return;
    phase = DETOUR_PHASE_KEEP;
    keep_count = DETOUR_PHASE_FRAME;
}

/**
 * @brief 绕行三阶段检查退出（陀螺仪达到反向目标角则退出）
 * @param void
 * @return void
 * @note Phase3: 由calculate_far()每帧调用。左绕返回到负DETOUR_RETURN_ANGLE度，
 *       右绕返回到正DETOUR_RETURN_ANGLE度时退出。
 * @author YuYu
 */
void detour_t::detour_return_state(void)
{
    if (phase != DETOUR_PHASE_RETURN) return;
    if (return_angle_reached())
        reset_state();
}

/**
 * @brief 阶段帧数递减（模型线程每帧调用）
 * @param void
 * @return void
 * @note - Phase2: keep_count 递减至0 → 进入Phase3(参照列回中START_MIDDLE_COLUMN)
 *       - 退出冷却: exit_cool_count 递减至0 → 恢复正常红色检测
 * @author YuYu
 */
void detour_t::tick_cool(void)
{
    if (phase == DETOUR_PHASE_KEEP && keep_count > 0)
    {
        keep_count--;
        if (keep_count == 0)
        {
            // 记录Phase1+Phase2结束角度，随后反向拐回转向起始方向
            return_yaw_angle = gyro.angle.yaw;
            target_middle_column = START_MIDDLE_COLUMN;
            phase = DETOUR_PHASE_RETURN;
        }
    }
    if (exit_cool_count > 0)
        exit_cool_count--;
}

/**
 * @brief 退出绕行后的停车保护屏蔽帧数递减
 * @note 仅由图像线程每帧调用，保证完整跳过DETOUR_EXIT_MISJUDGE帧停车检查
 */
void detour_t::tick_stop_guard(void)
{
    if (exit_stop_guard_count > 0)
        exit_stop_guard_count--;
}
