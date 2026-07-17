#include "control.h"
#include "sync_data.h"

int16_t set_speed = 140; // 80(0) 100(1) 120(2) 140(3) 150(4) 160(5) 170(6) 180(7) 190(8) 200(9)
int16_t constant_speed = 0;
uint8_t integral_limit_flag = 0; // 发车限制标志位
zf_driver_encoder encoder_dir_1(ENCODER_DIR_1_PATH);
zf_driver_encoder encoder_dir_2(ENCODER_DIR_2_PATH);
encoder_t encoder;
zf_driver_gpio drv8701e_dir_1(DIR_1_PATH, O_RDWR);
zf_driver_gpio drv8701e_dir_2(DIR_2_PATH, O_RDWR);
zf_driver_pwm drv8701e_pwm_1(PWM_1_PATH);
zf_driver_pwm drv8701e_pwm_2(PWM_2_PATH);
motor_stop_t stop;
model_control_t model_control;
FuzzyController fuzzy;
FuzzyController fuzzy_island(FZ_ISLAND_MAX_SPEED, FZ_ISLAND_MIN_SPEED);
int16_t duzhuan_count = 0; // 堵转保护计数
pid_inc_t right_speed, left_speed;
moving_filter_t filter_left;
moving_filter_t filter_right;
static bool wheel_set_slew_init = false;
static float last_left_wheel_set = 0.0f;
static float last_right_wheel_set = 0.0f;
static uint16_t departure_time_count = 0;
// BLDC控制初始化
bldc_control_t BLDC_control =
{
    .start_lock = false,        // BLDC发车锁
    // ================  80   100   120   140   150   160   170   180    190   200 ================ //
    // ================ 500   500   500   500   500   600   650   650    680   750 ================ //
    .bldc_constant_pwm = 600    // BLDC常规PWM
};

//=================================================== 有刷电机控制 =================================================
/**
 * @brief 电机初始化
 * @param void
 * @return void
 * @note 电机初始化
 * @author YuYu
 */
void motor_init(void)
{
    // 电机初始化
    drv8701e_pwm_1.get_dev_info(&drv8701e_pwm_1_info);
    drv8701e_pwm_2.get_dev_info(&drv8701e_pwm_2_info);
    constant_speed = set_speed;
    // 滤波初始化
    filter_left.init(0);
    filter_right.init(0);
    printf("motor initial ok\r\n");
}

// 先采集反馈并推进状态机，使同周期的方向环能看到SLOW_DOWN->CUT_OUT转换。
bool speed_feedback_update(void)
{
    const bool detour_was_active = detour_is_active();
    int16_t left = encoder_dir_2.get_count();
    encoder_dir_2.clear_count();
    int16_t right = -encoder_dir_1.get_count();
    encoder_dir_1.clear_count();
    encoder.left = filter_left.calculate(left);
    encoder.right = filter_right.calculate(right);
    left_speed.actual = (float)encoder.left;
    right_speed.actual = (float)encoder.right;
    if (start_misjudge.active())
        start_misjudge.accumulate(encoder.left, encoder.right);

    detour_accumulate_distance(left, right); // 旧里程用滤波值,影子航位用本周期原始脉冲
    detour_dead_reckon_update();   // 积分绕行相对航向，不生成图像目标
    detour_state_update();         // 推进绕行状态机(速度线程独占)

    return !detour_was_active && detour_is_active();
}

/**
 * @brief 速度控制
 * @param void
 * @return void
 * @note 根据已更新的状态和方向环输出计算轮速并驱动电机
 * @author YuYu
 */
void speed_control(const sync_snapshot& snap)
{

    const bool departure_active = !integral_limit_flag;
    if (departure_active)
        motor_departure();
    else
        speed_calculate_dir(snap);

    // SLOW_DOWN临时增强前馈，使状态机的限速设定快速落地。
    // 红块本身不越过绕行状态机直接改写轮速。
    float save_left_pin  = left_speed.forward.pin;
    float save_right_pin = right_speed.forward.pin;
    if (detour.state == DETOUR_SLOW_DOWN)
    {
        left_speed.forward.pin  = RED_SPEED_FEEDFORWARD_PIN;
        right_speed.forward.pin = RED_SPEED_FEEDFORWARD_PIN;
    }
    const float left_out_before = left_speed.out;
    const float right_out_before = right_speed.out;
    left_speed.step();
    right_speed.step();
    if (departure_active)
    {
        const float left_step = limit_value(left_speed.out - left_out_before, DEPARTURE_PWM_MAX_STEP, -DEPARTURE_PWM_MAX_STEP);
        const float right_step = limit_value(right_speed.out - right_out_before, DEPARTURE_PWM_MAX_STEP, -DEPARTURE_PWM_MAX_STEP);
        left_speed.out = left_out_before + left_step;
        right_speed.out = right_out_before + right_step;
        left_speed.increment = left_step;
        right_speed.increment = right_step;
    }
    left_speed.forward.pin  = save_left_pin;
    right_speed.forward.pin = save_right_pin;
    motor_control(7000);
}

/**
 * @brief 发车
 * @param void
 * @return void
 * @note 对目标轮速做S曲线，速度PID从发车第一周期开始全程闭环
 * @author YuYu
 */
void motor_departure(void)
{
    if (departure_time_count < SYSTEM_ACC_TIME_MAX)
        departure_time_count++;
    const float phase = (float)departure_time_count / (float)SYSTEM_ACC_TIME_MAX;
    const float curve = 0.5f - 0.5f * cosf(phase * (float)M_PI);
    const float departure_speed_set = (float)constant_speed * curve;
    // 发车阶段正常循迹；转向量限幅随当前轮速动态增长，避免低速时转向量超过轮速导致起步偏航。
    float departure_steer = gyro_dir_inner.actual_out;
    if (departure_steer > departure_speed_set)
        departure_steer = departure_speed_set;
    else if (departure_steer < -departure_speed_set)
        departure_steer = -departure_speed_set;
    left_speed.set = (departure_steer > 0.0f) ? departure_speed_set - departure_steer : departure_speed_set - ACCEL_RATIO * departure_steer;
    right_speed.set = (departure_steer < 0.0f) ? departure_speed_set + departure_steer : departure_speed_set + ACCEL_RATIO * departure_steer;
    // 下一周期进入普通循迹时，从S曲线终点继续执行轮速目标斜坡。
    last_left_wheel_set = left_speed.set;
    last_right_wheel_set = right_speed.set;
    wheel_set_slew_init = true;
    if (departure_time_count >= SYSTEM_ACC_TIME_MAX)
    {
        departure_time_count = 0;
        integral_limit_flag = 1;   // S曲线完成，下一周期进入普通循迹
        stop.stop_flag = 1;        // 退出发车误判
        zebra_line.start_search(); // 退出斑马线发车误判
    }
}

/**
 * @brief 设定速度控制
 * @param void
 * @return void
 * @note 设定速度控制
 * @author YuYu
 */
void speed_calculate_dir(const sync_snapshot& snap)
{
    if (stop.stop_flag == 2 && !stop.finish_stop_flag && !detour_is_active()) // 紧急状况下停车（绕行除外）
    {
        static int16_t stop_count = 0;
        left_speed.set = 0.0;
        right_speed.set = 0.0;
        stop_count++;
        if (stop_count >= 50) // T = T0 * 50
        {
            stop.finish_stop_flag = 1;
            stop_count = 0;
        }
    }
    else if (snap.zebra_line_copy.detecte_type()) // 斑马线停车
    {
        static int16_t zebra_line_count = 0;
        zebra_line_count++;
        if (zebra_line_count >= 400) // T = T0 * 400 = 2s
        {
            stop.stop_flag = 2;
            zebra_line_count = 0;
        }
    }
    else
    {
        #if 1 == FZ_CONTROL_SPPEED
        // 环岛状态跟踪：进入时重置环岛模糊，退出时重置常规模糊
        {
            static island_type_t prev_left_type  = ISLAND_NONE;
            static island_type_t prev_right_type = ISLAND_NONE;
            bool island_type  = (snap.island_copy.left.active() || snap.island_copy.right.active());
            bool last_island_type = (prev_left_type != ISLAND_NONE || prev_right_type != ISLAND_NONE);
            if (island_type && !last_island_type)
                fuzzy_island.reset();                       // 进入环岛，重置环岛模糊状态
            else if (!island_type && last_island_type)
                fuzzy.reset();                              // 退出环岛，重置常规模糊状态（避免状态滞后）
            prev_left_type  = snap.island_copy.left.type;
            prev_right_type = snap.island_copy.right.type;
            if (island_type)
            {
                bool island_phase1 = (snap.island_copy.left.type1() || snap.island_copy.right.type1());
                if (island_phase1)
                    set_speed = (int16_t)(constant_speed * FZ_ISLAND_MIN_SPEED); // 环岛一阶段固定最低速
                else
                    set_speed = fuzzy_island.fuzzy_speed_control(snap.angle_line_copy.differ_far, constant_speed);
            }
            else
                set_speed = fuzzy.fuzzy_speed_control(snap.angle_line_copy.differ_far, constant_speed);
        }
        #endif
        // 绕行阶段速度/差速:由显式状态机驱动
        bool detour_active = detour_is_active();
        bool slow_active   = (detour.state == DETOUR_SLOW_DOWN);
        static float detour_speed_factor_smooth = DETOUR_CUT_OUT_ENTRY_SPEED_FACTOR;
        static bool last_detour_active = false;
        if (detour_active && !last_detour_active)
            detour_speed_factor_smooth = DETOUR_CUT_OUT_ENTRY_SPEED_FACTOR;
        if (detour_active || slow_active)
        {
            float speed_factor;
            float max_speed_differ_out;
            if (slow_active)
            {
                // 等待分类时只限制速度包络，不改变正常循迹方向。
                detour_speed_factor_smooth = DETOUR_SLOW_SPEED_FACTOR;
                speed_factor = DETOUR_SLOW_SPEED_FACTOR;
                max_speed_differ_out = set_speed * speed_factor * DETOUR_SLOW_DIFF_RATIO;
            }
            else
            {
                float target_speed_factor = detour_speed_factor(TURN_SPEED);
                float step = (target_speed_factor > detour_speed_factor_smooth)
                             ? DETOUR_SPEED_FACTOR_RISE_STEP
                             : DETOUR_SPEED_FACTOR_FALL_STEP;
                float factor_diff = target_speed_factor - detour_speed_factor_smooth;
                if (factor_diff > step)
                    detour_speed_factor_smooth += step;
                else if (factor_diff < -step)
                    detour_speed_factor_smooth -= step;
                else
                    detour_speed_factor_smooth = target_speed_factor;
                speed_factor = detour_speed_factor_smooth;
                float steer_factor = speed_factor;
                if (steer_factor < DETOUR_STEER_FACTOR_MIN)
                    steer_factor = DETOUR_STEER_FACTOR_MIN;
                steer_factor = detour_steer_factor_limit(steer_factor);
                // 方向确认后立即用非反转强差速边减速边建角；
                // 前角达到统一横向安全线后才回到原CUT_OUT混合。
                if (detour_rolling_cutout_active())
                    steer_factor = DETOUR_ROLLING_CUTOUT_FACTOR;
                max_speed_differ_out = set_speed * steer_factor;
            }
            detour.debug_speed_factor = speed_factor;
            detour.debug_steer_factor = (set_speed != 0)
                                        ? fabsf(max_speed_differ_out /
                                                (float)set_speed)
                                        : 0.0f;
            float left_pulse  = set_speed * speed_factor;
            float right_pulse = set_speed * speed_factor;

            // 电机层只混合速度与唯一角速度环输出，不再叠加阶段转向保护。
            float speed_differ_out = gyro_dir_inner.actual_out;
            speed_differ_out = limit_value(speed_differ_out, max_speed_differ_out, -max_speed_differ_out);
            if (speed_differ_out > 0)
            {
                left_speed.set = left_pulse - speed_differ_out;
                right_speed.set = (speed_differ_out > right_pulse) ? speed_differ_out : right_pulse;
            }
            else if (speed_differ_out < 0)
            {
                left_speed.set = ((-speed_differ_out) > left_pulse) ? (-speed_differ_out) : left_pulse;
                right_speed.set = right_pulse + speed_differ_out;
            }
            else
            {
                left_speed.set = left_pulse;
                right_speed.set = right_pulse;
            }
            if (left_speed.set < 0) left_speed.set = 0;
            if (right_speed.set < 0) right_speed.set = 0;
        }
        else if (snap.ramp_copy.active())
        {
            detour_speed_factor_smooth = DETOUR_SLOW_SPEED_FACTOR;
            float speed_factor = snap.ramp_copy.decrease_type() ? RAMP_DECREASE_SPEED_RATIO : RAMP_RECOVER_SPEED_RATIO;
            float ramp_set_speed = set_speed * speed_factor;
            left_speed.set  = (gyro_dir_inner.actual_out > 0) ? ramp_set_speed - gyro_dir_inner.actual_out : ramp_set_speed - ACCEL_RATIO * gyro_dir_inner.actual_out;
            right_speed.set = (gyro_dir_inner.actual_out < 0) ? ramp_set_speed + gyro_dir_inner.actual_out : ramp_set_speed + ACCEL_RATIO * gyro_dir_inner.actual_out;
        }
        else
        {
            detour_speed_factor_smooth = DETOUR_SLOW_SPEED_FACTOR;
            left_speed.set  = (gyro_dir_inner.actual_out > 0) ? set_speed - gyro_dir_inner.actual_out : set_speed - ACCEL_RATIO * gyro_dir_inner.actual_out;
            right_speed.set = (gyro_dir_inner.actual_out < 0) ? set_speed + gyro_dir_inner.actual_out : set_speed + ACCEL_RATIO * gyro_dir_inner.actual_out;
        }
        last_detour_active = detour_active;
        detour_debug_print(); // 统一绕行调试输出(DETOUR_DEBUG=0 时空函数)
    }
    // 绕行保持原始轮速响应，紧急停车必须立即置零；其余状态限制每个5ms周期的目标变化。
    const bool bypass_wheel_set_slew = detour_is_active() ||
                                       detour.state == DETOUR_SLOW_DOWN ||
                                       stop.stop_flag == 2;
    if (!wheel_set_slew_init)
    {
        last_left_wheel_set = (float)encoder.left;
        last_right_wheel_set = (float)encoder.right;
        wheel_set_slew_init = true;
    }
    if (!bypass_wheel_set_slew)
    {
        const float speed_base = fabsf((float)set_speed);
        const float left_raw_delta = left_speed.set - last_left_wheel_set;
        const float right_raw_delta = right_speed.set - last_right_wheel_set;
        const float left_max_step = speed_base * ((left_raw_delta < 0.0f) ? WHEEL_IN_STEPP : WHEEL_OUT_STEPP);
        const float right_max_step = speed_base * ((right_raw_delta < 0.0f) ? WHEEL_IN_STEPP : WHEEL_OUT_STEPP);
        const float left_delta = limit_value(left_raw_delta, left_max_step, -left_max_step);
        const float right_delta = limit_value(right_raw_delta, right_max_step, -right_max_step);
        left_speed.set = last_left_wheel_set + left_delta;
        right_speed.set = last_right_wheel_set + right_delta;
    }
    last_left_wheel_set = left_speed.set;
    last_right_wheel_set = right_speed.set;
}

/**
 * @brief 电机控制
 * @param out_max 最大输出PWM
 * @return void
 * @note 电机控制
 * @author YuYu
 */
void motor_control(float out_max)
{
    // if (integral_limit_flag == 1)
    //     prevent_motor_rotation();
    if (!stop.finish_stop_flag)
    {
        left_speed.actual_out = left_speed.out;
        right_speed.actual_out = right_speed.out;
        left_speed.actual_out = limit_value(left_speed.actual_out, out_max, -out_max);
        right_speed.actual_out = limit_value(right_speed.actual_out, out_max, -out_max);
        uint16_t duty_left = (uint16_t)fabs(left_speed.actual_out);
        uint16_t duty_right = (uint16_t)fabs(right_speed.actual_out);
        drv8701e_dir_1.set_level(left_speed.actual_out > 0 ? 1 : 0);
        drv8701e_pwm_1.set_duty(duty_left);
        drv8701e_dir_2.set_level(right_speed.actual_out > 0 ? 1 : 0);
        drv8701e_pwm_2.set_duty(duty_right);
    }
    else
    {
        drv8701e_pwm_1.set_duty(0);
        drv8701e_pwm_2.set_duty(0);
    }
}

/**
 * @brief 堵转保护
 * @param void
 * @return void
 * @note 低轮速且高PWM持续出现时触发停车
 * @author YuYu
 */
void prevent_motor_rotation(void)
{
    if ((abs(encoder.left) < OVERLOAD_SPEED_THRESHOLD && abs(left_speed.actual_out) > OVERLOAD_PWM_THRESHOLD)
        || (abs(encoder.right) < OVERLOAD_SPEED_THRESHOLD && abs(right_speed.actual_out) > OVERLOAD_PWM_THRESHOLD))
        duzhuan_count++;
    else
        duzhuan_count = (duzhuan_count > 0) ? duzhuan_count - 1 : 0;
    if (duzhuan_count >= 100)
        stop.stop_flag = 2;
}

/**
 * @brief 电机控制停止
 * @param void
 * @return void
 * @note 电机控制停止
 * @author YuYu
 */
void motor_control_stop(void)
{
    if (stop.stop_flag == 1 && !stop.detect_RGB_red)
    {
        const uint8_t check_row = (WANT_START_ROW - 5); // 检测行
        const uint8_t left_start = (START_MIDDLE_COLUMN - 5), left_end = (START_MIDDLE_COLUMN - 20);
        const uint8_t right_start = (START_MIDDLE_COLUMN + 5), right_end = (START_MIDDLE_COLUMN + 20);
        const uint8_t mid_col = START_MIDDLE_COLUMN;
        uint8_t left_found = 0; // 是否找到左边界
        uint8_t right_found = 0; // 是否找到右边界
        for (uint8_t j = left_start; j >= left_end; j--) // 扫描左侧区域是否有白点
        {
            if (image_buffer[check_row][j] == WHITE)
            {
                left_found = 1;
                break;
            }
        }
        for (uint8_t j = right_start; j <= right_end; j++) // 扫描右侧区域是否有白点
        {
            if (image_buffer[check_row][j] == WHITE)
            {
                right_found = 1;
                break;
            }
        }
        uint8_t mid_black = (image_buffer[check_row][mid_col] == BLACK);
        if (!left_found && !right_found && mid_black && !detour_is_active()) // 跑出赛道停车（绕行除外）
        {
            stop.stop_flag = 2;
        }
    }
}

/**
 * @brief 滤波初始化
 * @param filter 滤波结构体指针
 * @param initial_value 初始值
 * @return void
 * @note 滤波初始化
 * @author YuYu
 */
void moving_filter_t::init(int16_t initial_value)
{
    index = 0;
    sum = (int32_t)initial_value * FILTER_SIZE;
    for (uint8_t i = 0; i < FILTER_SIZE; i++)
        buffer[i] = initial_value;
}

/**
 * @brief 滤波计算
 * @param filter 滤波结构体指针
 * @param refresh_value 刷新值
 * @return int16_t 滤波值
 * @note 滤波计算
 * @author YuYu
 */
int16_t moving_filter_t::calculate(int16_t refresh_value)
{
    // 减去旧值，加上新值
    sum += refresh_value - buffer[index];
    // 更新缓冲区
    buffer[index] = refresh_value;
    // 更新索引 (环形缓冲)
    index = (index + 1) % FILTER_SIZE;
    // 返回平均值
    return (int16_t)(sum / FILTER_SIZE);
}

void forward_control_t::reset(void)
{
    last_set = pend_increment = increment = 0.0f;
}

void forward_control_t::step(float set)
{
    const float set_delta = set - last_set;
    pend_increment += pin * set_delta;
    increment = limit_value(pend_increment, limit_increment, -limit_increment);
    pend_increment -= increment;
    last_set = set;
}

/**
 * @brief PID初始化
 * @param void
 * @return void
 * @note PID初始化
 * @author YuYu
 */
void pid_inc_init(void)
{
    wheel_set_slew_init = false;
    last_left_wheel_set = 0.0f;
    last_right_wheel_set = 0.0f;
    departure_time_count = 0;
    left_speed.Kp = 36.0f;                          // p参数 18.0 20.0 26.0
    left_speed.Ki = 3.2f;                           // i参数 3.0  7.5  4.8
    left_speed.Kd = 0.0f;                           // d参数 6.0  19.0 0.0
    left_speed.forward.pin = 3.8f;                  // 速度前馈初始值
    left_speed.forward.limit_increment = PID_MAX_PIN;
    left_speed.forward.reset();                     // 前馈状态初始化
    left_speed.err = 0.0;                           // 偏差值
    left_speed.last_err = 0.0;                      // 定义上一个偏差值
    left_speed.llast_err = 0.0;                     // 定义上上个偏差值
    left_speed.set  = 0.0;                          // 设定的速度
    left_speed.actual = 0.0;                        // 定义实际速度
    left_speed.increment  = 0.0;                    // 定义PID增量
    left_speed.proportion = 0.0;                    // 比例
    left_speed.integral = 0.0;                      // 积分
    left_speed.differential = 0.0;                  // PID微分项
    left_speed.out = 0.0;                           // PID返回值，电机输出
    left_speed.limit_actual_out = 7000.0;

    right_speed.Kp = 36.0f;                         // p参数 15.0 17.0 23.0
    right_speed.Ki = 3.2f;                          // i参数 3.5  7.5  4.1
    right_speed.Kd = 0.0f;                          // d参数 10.0 20.0 0.0
    right_speed.forward.pin = 3.8f;                 // 速度前馈初始值
    right_speed.forward.limit_increment = PID_MAX_PIN;
    right_speed.forward.reset();                    // 前馈状态初始化
    right_speed.err = 0.0;                          // 偏差值
    right_speed.last_err = 0.0;                     // 定义上一个偏差值
    right_speed.llast_err = 0.0;                    // 定义上上个偏差值
    right_speed.set  = 0.0;                         // 设定的速度
    right_speed.actual = 0.0;                       // 定义实际速度
    right_speed.increment  = 0.0;                   // 定义PID增量
    right_speed.proportion = 0.0;                   // 比例
    right_speed.integral = 0.0;                     // 积分
    right_speed.differential = 0.0;                 // PID微分项
    right_speed.out = 0.0;                          // PID返回值，电机输出
    right_speed.limit_actual_out = 7000.0;
}

/**
 * @brief PID增量
 * @param void
 * @return void
 * @note 增量式 PID 计算
 * @author YuYu
 */
void pid_inc_t::step(void)
{
    // 更新误差
    err = set - actual;                                                     // 偏差 = 期望 - 实际
    // PID计算
    proportion = Kp * (err - last_err);                                     // 比例 = Kp * (误差 - 上次误差)
    integral = Ki * err;                                                    // 积分 = Ki * 误差
    differential = Kd * (err - 2 * last_err + llast_err);                   // 微分 = Kd * (误差 - 2 * 上次误差 + 上上次误差)
    // 前馈控制
    forward.step(set);
    // 总体增量
    increment = proportion + differential + integral + forward.increment;  // 增量 = 比例 + 微分 + 积分 + 前馈增量
    out += increment;                                                       // 输出 = 增量
    out = limit_value(out, limit_actual_out, -limit_actual_out);            // 输出限幅
    // 更新数据
    llast_err = last_err;                                                   // 上上次误差 = 上次误差
    last_err = err;                                                         // 上次误差 = 误差
}
//=================================================== 有刷电机控制 =================================================

//=================================================== BLDC 电机控制 =================================================
void bldc_control_t::start(void)
{
    uint16_t duty = BLDC_MIN_PWM; // BLDC起动PWM
    uint16_t count_max = (bldc_constant_pwm - BLDC_MIN_PWM); // 从起动PWM增加到恒定PWM所需的步数
    for (uint16_t i = 0; i <= count_max; i++)
    {
        duty++;
        esc_set_duty(duty);
        system_delay_ms(10); // 每步增加的时间间隔，调整加速曲线
        if (duty == bldc_constant_pwm)
            break;
    }
}

/**
 * @brief 根据赛道状态和图像偏差控制BLDC占空比
 * @param err BLDC前瞻偏差
 * @note 优先级：停车 > 绕行减速 > 坡道 > 环岛 > 弯道 > 常规循迹
 */
void bldc_control_t::control(float err)
{
    bldc_mode_t mode = NORMAL;
    if (stop.stop_flag == 2)
        mode = STOP;
    else if (detour.state == DETOUR_SLOW_DOWN)
        mode = RED;
    else if (ramp.active())
        mode = RAMP;
    else if (island.left.active() || island.right.active())
        mode = ISLAND;
    else if (fabsf(err) > BLDC_CURVE_THRESHOLD)
        mode = CURVE;
    uint16_t duty = bldc_constant_pwm;
    switch (mode)
    {
        case STOP:
            duty = BLDC_MIN_PWM;
            break;
        case RED:
            duty = bldc_constant_pwm + BLDC_RED_PWM_INCREMENT;
            break;
        case RAMP:
            duty = bldc_constant_pwm + BLDC_RAMP_PWM_INCREMENT;
            break;
        case ISLAND:
            duty = bldc_constant_pwm + BLDC_ISLAND_PWM_INCREMENT;
            break;
        case CURVE:
            duty = bldc_constant_pwm + BLDC_CURVE_PWM_INCREMENT;
            break;
        case NORMAL:
            break;
    }
    duty = static_cast<uint16_t>(limit_value(duty, BLDC_MAX_PWM, BLDC_MIN_PWM));
    esc_set_duty(duty);
}
//=================================================== BLDC 电机控制 =================================================
