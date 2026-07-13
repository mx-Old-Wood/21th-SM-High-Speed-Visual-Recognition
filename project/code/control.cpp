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
departure_t departure =
{
    .limit_start_pwm = 1000,        // 起始PWM限幅
    .limit_pwm_max = 0              // 最大PWM限幅
};
motor_stop_t stop;
model_control_t model_control;
FuzzyController fuzzy;
FuzzyController fuzzy_island(FZ_ISLAND_MAX_SPEED, FZ_ISLAND_MIN_SPEED);
int16_t duzhuan_count = 0; // 堵转保护计数
pid_inc_t right_speed, left_speed;
moving_filter_t filter_left;
moving_filter_t filter_right;
// BLDC控制初始化
bldc_control_t BLDC_control =
{
    .start_lock = false,        // BLDC发车锁
    // ================  80   100   120   140   150   160   170   180    190   200 ================ //
    // ================ 500   500   500   500   600   600   170   180    190   200 ================ //
    .bldc_constant_pwm = 600,   // BLDC常规PWM
    .bldc_red_pwm = 650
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

/**
 * @brief 速度控制
 * @param void
 * @return void
 * @note 速度控制
 * @author YuYu
 */
void speed_control(const sync_snapshot& snap)
{
    int16_t left = encoder_dir_2.get_count();
    int16_t right = -encoder_dir_1.get_count();
    encoder_dir_1.clear_count();
    encoder_dir_2.clear_count();
    encoder.left = filter_left.calculate(left);
    encoder.right = filter_right.calculate(right);
    detour_accumulate_distance();  // 绕行里程累加(与编码器同步,不漏采样)
    detour_dead_reckon_update();   // 航位推算参考中线(L3;DR关闭时退化为中心列)
    detour_state_update();         // 推进绕行状态机(速度线程独占)
    if (!integral_limit_flag)
    {
        motor_departure(2000);
    }
    else
    {
        speed_calculate_dir(snap);
        left_speed.actual = (float)encoder.left;
        right_speed.actual = (float)encoder.right;
        // 红块风险阶段临时增强前馈系数，set骤降时产生更大的负向增量实现快速制动。
        // SLOW_DOWN 阶段即使红块短丢，也继续保持前馈，避免等待模型期间制动响应断续。
        float save_left_pin  = left_speed.forward.pin;
        float save_right_pin = right_speed.forward.pin;
        bool red_feedforward_active = (stop.detect_RGB_red || detour.state == DETOUR_SLOW_DOWN) && !detour_is_active();
        if (red_feedforward_active)
        {
            left_speed.forward.pin  = RED_SPEED_FEEDFORWARD_PIN;
            right_speed.forward.pin = RED_SPEED_FEEDFORWARD_PIN;
        }
        left_speed.step();
        right_speed.step();
        left_speed.forward.pin  = save_left_pin;
        right_speed.forward.pin = save_right_pin;
        motor_control(7000);
    }
}

/**
 * @brief 发车
 * @param max_acc_pwm 最大加速度PWM
 * @return void
 * @note 发车缓加速：S曲线从0加速到目标PWM，退出时不清零输出，PID无缝接管
 * @author YuYu
 */
void motor_departure(int16_t max_acc_pwm)
{
    static int16_t time_count = 0;
    // 计算目标PWM
    int16_t target_pwm = set_speed * 10;
    target_pwm = limit_value(target_pwm, departure.limit_start_pwm, -(departure.limit_start_pwm));
    departure.limit_pwm_max = target_pwm + max_acc_pwm;
    time_count++;
    if (time_count <= SYSTEM_ACC_TIME_MAX)
    {
        // S曲线: 起点斜率=0, 终点斜率=0, 中间平滑过渡
        float phase = (float)time_count / (float)SYSTEM_ACC_TIME_MAX; // 0.0 → 1.0
        float curve = 0.5f - 0.5f * cosf(phase * (float)M_PI); // S曲线 0.0 → 1.0
        // PWM从0开始按S曲线平滑上升到目标值,实现缓加速
        float pwm_output = (float)departure.limit_pwm_max * curve;
        left_speed.out = pwm_output;
        right_speed.out = pwm_output;
        motor_control(departure.limit_pwm_max);
    }
    else
    {
        time_count = 0;
        integral_limit_flag = 1;        // 退出发车限幅
        stop.stop_flag = 1;             // 退出发车误判
        zebra_line.start_search();      // 退出斑马线发车误判
        left_speed.integral = 0.0;      // 清零积分项,防止发车阶段积分累积
        right_speed.integral = 0.0;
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
    if (stop.stop_flag == 2 && !stop.finish_stop_flag) // 紧急状况下停车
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
        if (zebra_line_count >= 100) // T = T0 * 100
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
        static float detour_speed_factor_smooth = DETECT_DECREASE_SPEED;
        static uint8_t detour_ctrl_log_cnt = 0;
        if (detour_active || slow_active)
        {
            float target_speed_factor = detour_active ? detour_speed_factor(TURN_SPEED) : DETECT_DECREASE_SPEED;
            bool cut_out_early = detour_active && detour_cut_out_early_active();
            bool cut_out_yaw_lag = detour_active && detour_cut_out_yaw_lag_active();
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
            float speed_factor = detour_speed_factor_smooth;
            float left_pulse  = set_speed * speed_factor;
            float right_pulse = set_speed * speed_factor;
            float steer_factor = speed_factor;
            if (detour_active && steer_factor < DETOUR_STEER_FACTOR_MIN)
                steer_factor = DETOUR_STEER_FACTOR_MIN;
            else if (slow_active && steer_factor < DETOUR_SLOW_STEER_FACTOR_MIN)
                steer_factor = DETOUR_SLOW_STEER_FACTOR_MIN;
            if (cut_out_early && steer_factor < DETOUR_CUT_OUT_EARLY_STEER_FACTOR_MIN)
                steer_factor = DETOUR_CUT_OUT_EARLY_STEER_FACTOR_MIN;

            // 绕行期间前进速度与差速权限分离:压低前进速度时仍保留横移能力。
            float speed_differ_out = gyro_dir_inner.actual_out;
            float max_speed_differ_out = set_speed * steer_factor;
            speed_differ_out = limit_value(speed_differ_out, max_speed_differ_out, -max_speed_differ_out);
            speed_differ_out = detour_apply_yaw_safety_differ(speed_differ_out, (float)set_speed);
            speed_differ_out = limit_value(speed_differ_out, max_speed_differ_out, -max_speed_differ_out);
            bool log_cut_out_ctrl = false;
            if (cut_out_early)
            {
                if (++detour_ctrl_log_cnt >= 20)
                {
                    detour_ctrl_log_cnt = 0;
                    log_cut_out_ctrl = true;
                }
            }
            else
            {
                detour_ctrl_log_cnt = 0;
            }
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
            float outer_wheel_cap = set_speed * DETOUR_STEER_FACTOR_MIN;
            if (cut_out_yaw_lag)
            {
                // yaw建立滞后时只限制外轮前冲;内轮保持非负,不引入反转冲击。
                if (detour.dir == 1 && right_speed.set > outer_wheel_cap)
                    right_speed.set = outer_wheel_cap;
                else if (detour.dir == 2 && left_speed.set > outer_wheel_cap)
                    left_speed.set = outer_wheel_cap;
            }
            if (log_cut_out_ctrl)
            {
                printf("[DETOUR CTRL] cut_early=1 dist=%d yaw=%.1f yawrate=%.1f "
                       "target_sf=%.2f smooth_sf=%.2f steer=%.2f gyro=%.1f "
                       "diff=%.1f maxdiff=%.1f lag=%d outercap=%.1f "
                       "base=%d wheel=%.0f/%d,%.0f/%d\n",
                       detour.encoder_dist, detour.dr_heading, gyro.angular_velocity.yaw,
                       target_speed_factor, speed_factor, steer_factor,
                       gyro_dir_inner.actual_out, speed_differ_out, max_speed_differ_out,
                       cut_out_yaw_lag ? 1 : 0, outer_wheel_cap, set_speed,
                       left_speed.set, encoder.left, right_speed.set, encoder.right);
            }
        }
        else if (stop.detect_RGB_red)
        {
            detour_speed_factor_smooth = DETECT_DECREASE_SPEED;
            detour_ctrl_log_cnt = 0;
            const float red_detect_speed = set_speed * DETECT_DECREASE_SPEED;
            left_speed.set = red_detect_speed;
            right_speed.set = red_detect_speed;
        }
        else if (snap.ramp_copy.active())
        {
            detour_speed_factor_smooth = DETECT_DECREASE_SPEED;
            detour_ctrl_log_cnt = 0;
            float speed_factor = snap.ramp_copy.decrease_type() ? RAMP_DECREASE_SPEED_RATIO : RAMP_RECOVER_SPEED_RATIO;
            float ramp_set_speed = set_speed * speed_factor;
            left_speed.set  = (gyro_dir_inner.actual_out > 0) ? ramp_set_speed - gyro_dir_inner.actual_out : ramp_set_speed;
            right_speed.set = (gyro_dir_inner.actual_out < 0) ? ramp_set_speed + gyro_dir_inner.actual_out : ramp_set_speed;
        }
        else
        {
            detour_speed_factor_smooth = DETECT_DECREASE_SPEED;
            detour_ctrl_log_cnt = 0;
            left_speed.set  = (gyro_dir_inner.actual_out > 0) ? set_speed - gyro_dir_inner.actual_out : set_speed;
            right_speed.set = (gyro_dir_inner.actual_out < 0) ? set_speed + gyro_dir_inner.actual_out : set_speed;
        }
        detour_debug_print(); // 统一绕行调试输出(DETOUR_DEBUG=0 时空函数)
    }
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
    // {
    //     prevent_motor_rotation();
    // }
    if (!stop.finish_stop_flag)
    {
        left_speed.actual_out = left_speed.out;
        right_speed.actual_out = right_speed.out;
        left_speed.actual_out = limit_value(left_speed.actual_out, out_max, -out_max);
        right_speed.actual_out = limit_value(right_speed.actual_out, out_max , -out_max);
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
 * @brief 防止电机过速
 * @param void
 * @return void
 * @note 防止电机过速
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
        if (!left_found && !right_found && mid_black) // 如果左右都没找到边界, 且中间是黑的，认为跑出赛道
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
    right_speed.set  = 0.0;                         //设定的速度
    right_speed.actual = 0.0;                       //定义实际速度
    right_speed.increment  = 0.0;                   // 定义PID增量
    right_speed.proportion = 0.0;                   // 比例
    right_speed.integral = 0.0;                     // 积分
    right_speed.differential = 0.0;                 // PID微分项
    right_speed.out = 0.0;                          // PID返回值，电机输出
    right_speed.limit_actual_out = 7000.0;
}

void pid_inc_t::reset(void)
{
    err = last_err = llast_err = set = actual = increment = proportion = integral = differential =
        out = actual_out = 0.0f;
    forward.reset();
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
//=================================================== BLDC 电机控制 =================================================
