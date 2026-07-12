#include "direction.h"
#include "sync_data.h"

// gyroscope
zf_device_imu imu_dev; // 定义陀螺仪的设备对象
gyroscope_t gyro;
float imu_gyro_x = 0.0f, imu_gyro_y = 0.0f, imu_gyro_z = 0.0f;
float imu_acc_x = 0.0f, imu_acc_y = 0.0f, imu_acc_z = 0.0f;
quaternion_t gyro_quaternion =
{
    .q0 = 1.0f,
};
float I_ex = 0.0f, I_ey = 0.0f, I_ez = 0.0f;
float param_Kp = 0.17; // 0.17
float param_Ki = 0.004; // 0.004
gyro_deal_element_t gyro_element = {};
// POS PID
pid_pos_t gyro_dir_inner, differ_dir_outer;
// 角速度环 set_speed = 80
float gyro_Kp = 1.28f;
float gyro_Ki = 0.005f;
float gyro_Kd = 1.6f;
// 角度环 set_speed = 80
// float angle_Kp = 6.4f;
// float angle_Ki = 0.0f;
// float angle_Kd = 1.6f;
// float angle_island_Kp = 7.0f;
float angle_Kp = 6.4f;
float angle_Ki = 0.0f;
float angle_Kd = 1.6f;
float angle_island_Kp = 7.0f;
// 偏差环
// ==================  80   100   120   140   150   160   170   180    190   200 ================== //
// ================== 500   500   500   500   600   600   170   180    190   200 ================== //
// float differ_Kp1[] = {  0,  0.1,  0.2,  0.3, 0.35, 0.35, 0.35,  0.4,  0.4,   0};
// float differ_Kp2[] = {1.0,  1.1,  1.2, 1.35, 1.45, 1.55, 1.65,  1.7, 1.75,  1.0};
// float differ_Kd[]  = {0.0,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0};
// float island_Kp1[] = {0.1, 0.15, 0.25, 0.35,  0.4,  0.4,  0.4,  0.4,  0.4, 0.45};
// float island_Kp2[] = {1.0, 1.15, 1.25, 1.35,  1.5, 1.55, 1.65, 1.75,  1.8, 1.7};
// float island_Kd[]  = {1.0,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0};
float differ_Kp1[] = {  0,  0.1,  0.2,  0.3, 0.35, 0.35, 0.35,  0.4,  0.4,   0};
float differ_Kp2[] = {1.0,  1.1,  1.2, 1.35, 1.45, 1.55, 1.65,  1.7, 1.75,  1.0};
float differ_Kd[]  = {0.0,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0};
float island_Kp1[] = {0.1, 0.15, 0.25, 0.35,  0.4,  0.4,  0.4,  0.4,  0.4, 0.45};
float island_Kp2[] = {1.0, 1.15, 1.25, 1.35,  1.5, 1.55, 1.65, 1.75,  1.8, 1.7};
float island_Kd[]  = {1.0,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0};
// 滤波
low_pass_filter_t gyro_yaw_filter;

//=================================================== 陀螺仪 =================================================
/**
 * @brief 初始化陀螺仪
 * @param void
 * @return void
 * @note 初始化陀螺仪，设置零点漂移
 * @author YuYu
 */
void gyroscope_t::init(void)
{
    int16_t gyro_count = 0;
    // 计算陀螺仪零点漂移
    for (int16_t i = 0; i < GYROSCOPE_INIT_COUNT; i++)
    {
        // 获取陀螺仪原始值数据
        imu_gyro_x = imu_dev.get_gyro_x();
        imu_gyro_y = imu_dev.get_gyro_y();
        imu_gyro_z = imu_dev.get_gyro_z();
        imu_acc_x = imu_dev.get_acc_x();
        imu_acc_y = imu_dev.get_acc_y();
        imu_acc_z = imu_dev.get_acc_z();
        if (abs(imu_gyro_x) < GYRO_STANDARD_DATA || abs(imu_gyro_y) < GYRO_STANDARD_DATA || abs(imu_gyro_z) < GYRO_STANDARD_DATA)
        {
            gyro_count++;
            gyro.init_velocity.acc_roll += imu_acc_x;
            gyro.init_velocity.acc_pitch += imu_acc_y;
            gyro.init_velocity.acc_yaw += imu_acc_z;
            gyro.init_velocity.gyro_roll += imu_gyro_x;
            gyro.init_velocity.gyro_pitch += imu_gyro_y;
            gyro.init_velocity.gyro_yaw += imu_gyro_z;
        }
        system_delay_ms(2);
    }
    // 计算陀螺仪零点漂移
    if (gyro_count < GYROSCOPE_INIT_COUNT / 5)
    {
        memset(&gyro.init_velocity, 0, sizeof(gyro.init_velocity));
        printf("gyroscope initial error.\r\n");
    }
    else
    {
        float inv = 1.0f / gyro_count;
        gyro.init_velocity.gyro_roll  *= inv;
        gyro.init_velocity.gyro_pitch *= inv;
        gyro.init_velocity.gyro_yaw   *= inv;
        gyro.init_velocity.acc_roll   *= inv;
        gyro.init_velocity.acc_pitch  *= inv;
        gyro.init_velocity.acc_yaw    *= inv;
        printf("gyroscope initial ok.\r\n");
    }
}

/**
 * @brief 获取陀螺仪数据
 * @param void
 * @return void
 * @note 获取陀螺仪数据，包括加速度、角速度、磁力计
 * @author YuYu
 */
static inline float gyro_calibrate(float raw, float offset, float scale, float deadzone)
{
    float value = (raw - offset) / scale;
    return (fabs(value) < deadzone) ? 0.0f : value;
}

/**
 * @brief 陀螺仪原始值校准
 * @param raw 传感器原始值
 * @param offset 零偏
 * @param scale 缩放系数
 * @param deadzone 死区阈值
 * @return 校准后的值
 * @author YuYu
 */
void gyroscope_t::get_data(const sync_snapshot& snap)
{
    gyro.angular_acceleration.roll  = gyro_calibrate(imu_dev.get_acc_x(), gyro.init_velocity.acc_roll,  ACC_SCALE_FACTOR, ACC_STANDARD_DATA);
    gyro.angular_acceleration.pitch = gyro_calibrate(imu_dev.get_acc_y(), gyro.init_velocity.acc_pitch, ACC_SCALE_FACTOR, ACC_STANDARD_DATA);
    gyro.angular_acceleration.yaw   = gyro_calibrate(imu_dev.get_acc_z(), gyro.init_velocity.acc_yaw,  ACC_SCALE_FACTOR, ACC_STANDARD_DATA);
    gyro.angular_velocity.roll  = gyro_calibrate(imu_dev.get_gyro_x(), gyro.init_velocity.gyro_roll,  GYRO_SCALE_FACTOR, GYRO_STANDARD_DATA);
    gyro.angular_velocity.pitch = gyro_calibrate(imu_dev.get_gyro_y(), gyro.init_velocity.gyro_pitch, GYRO_SCALE_FACTOR, GYRO_STANDARD_DATA);
    gyro.angular_velocity.yaw   = gyro_calibrate(imu_dev.get_gyro_z(), gyro.init_velocity.gyro_yaw,   GYRO_SCALE_FACTOR, GYRO_STANDARD_DATA);
    if (DEV_IMU963RA == imu_dev.imu_type) // 九轴
    {
        gyro.magnetometer.roll  = imu_dev.get_mag_x();
        gyro.magnetometer.pitch = imu_dev.get_mag_y();
        gyro.magnetometer.yaw   = imu_dev.get_mag_z();
    }
    // 互补滤波 + 角度转换
    gyro_quaternion.acc_roll  = gyro.angular_acceleration.roll  * GYROSCOPE_FILTER_ALPHA + gyro_quaternion.acc_roll  * (1.0f - GYROSCOPE_FILTER_ALPHA);
    gyro_quaternion.acc_pitch = gyro.angular_acceleration.pitch * GYROSCOPE_FILTER_ALPHA + gyro_quaternion.acc_pitch * (1.0f - GYROSCOPE_FILTER_ALPHA);
    gyro_quaternion.acc_yaw   = gyro.angular_acceleration.yaw   * GYROSCOPE_FILTER_ALPHA + gyro_quaternion.acc_yaw   * (1.0f - GYROSCOPE_FILTER_ALPHA);
    gyro_quaternion.gyro_roll  = gyro.angular_velocity.roll  * MY_PI / 180.0f;
    gyro_quaternion.gyro_pitch = gyro.angular_velocity.pitch * MY_PI / 180.0f;
    gyro_quaternion.gyro_yaw   = gyro.angular_velocity.yaw   * MY_PI / 180.0f;
    gyro_element.deal(snap);
}

/**
 * @brief 四元数解算
 * @param float gx 陀螺仪角速度X轴
 * @param float gy 陀螺仪角速度Y轴
 * @param float gz 陀螺仪角速度Z轴
 * @param float ax 加速度X轴
 * @param float ay 加速度Y轴
 * @param float az 加速度Z轴
 * @return void
 * @note 四元数解算，根据陀螺仪数据和加速度数据更新四元数
 * @author YuYu
 */
void quaternion_t::update(float gx, float gy, float gz, float ax, float ay, float az)
{
    // 计算四元数微分方程中的半周期系数
    float halfT = 0.5 * delta_T;
    // 姿态估算出的重力向量、姿态误差向量
    float vx, vy, vz;
    float ex, ey, ez;
    // 获取当前的姿态四元数
    float q0 = gyro_quaternion.q0;
    float q1 = gyro_quaternion.q1;
    float q2 = gyro_quaternion.q2;
    float q3 = gyro_quaternion.q3;
    // 预计算四元数乘积
    float q0q0 = q0 * q0;
    float q0q1 = q0 * q1;
    float q0q2 = q0 * q2;
    float q1q1 = q1 * q1;
    float q1q3 = q1 * q3;
    float q2q2 = q2 * q2;
    float q2q3 = q2 * q3;
    float q3q3 = q3 * q3;
    // 计算加速度向量的模长
    float norm = fast_sqrt(ax * ax + ay * ay + az * az);
    ax = ax * norm;
    ay = ay * norm;
    az = az * norm;
    // 从四元数构成的旋转矩阵中提取出重力方向
    vx = 2 * (q1q3 - q0q2);
    vy = 2 * (q0q1 + q2q3);
    vz = q0q0 - q1q1 - q2q2 + q3q3;
    // 衡量姿态误差
    ex = ay * vz - az * vy;
    ey = az * vx - ax * vz;
    ez = ax * vy - ay * vx;
    // 积分项累加误差，用于消除稳态误差
    I_ex += halfT * ex;
    I_ey += halfT * ey;
    I_ez += halfT * ez;
    float integral_limit = 0.05f;
    I_ex = limit_value(I_ex, integral_limit, -integral_limit);
    I_ey = limit_value(I_ey, integral_limit, -integral_limit);
    I_ez = limit_value(I_ez, integral_limit, -integral_limit);
    // 修正后的角速度 = 原始角速度 + 比例修正 + 积分修正
    gx = gx + param_Kp * ex + param_Ki * I_ex;
    gy = gy + param_Kp * ey + param_Ki * I_ey;
    gz = gz + param_Kp * ez + param_Ki * I_ez;
    // 使用修正后的角速度(gx, gy, gz)和一阶龙格-库塔法（本质上是欧拉法）来更新四元数
    q0 = q0 + (-q1 * gx - q2 * gy - q3 * gz) * halfT;
    q1 = q1 + (q0 * gx + q2 * gz - q3 * gy) * halfT;
    q2 = q2 + (q0 * gy - q1 * gz + q3 * gx) * halfT;
    q3 = q3 + (q0 * gz + q1 * gy - q2 * gx) * halfT;
    // 归一化四元数
    norm = fast_sqrt(q0 * q0 + q1 * q1 + q2 * q2 + q3 * q3);
    gyro_quaternion.q0 = q0 * norm;
    gyro_quaternion.q1 = q1 * norm;
    gyro_quaternion.q2 = q2 * norm;
    gyro_quaternion.q3 = q3 * norm;
}

/**
 * @brief 获取陀螺仪角度
 * @param void
 * @return void
 * @note 获取陀螺仪角度，包括滚转、俯仰、偏航
 * @author YuYu
 */
void gyroscope_t::get_angle(void)
{
    // gyro.get_data();
    gyro_quaternion.update(gyro_quaternion.gyro_roll, gyro_quaternion.gyro_pitch, gyro_quaternion.gyro_yaw, gyro_quaternion.acc_roll, gyro_quaternion.acc_pitch, gyro_quaternion.acc_yaw);
    float q0 = gyro_quaternion.q0;
    float q1 = gyro_quaternion.q1;
    float q2 = gyro_quaternion.q2;
    float q3 = gyro_quaternion.q3;
    gyro.angle.roll = atan2(2 * q2 * q3 + 2 * q0 * q1, -2 * q1 * q1 - 2 * q2 * q2 + 1) * 180 / MY_PI;
    gyro.angle.pitch = asin(-2 * q1 * q3 + 2 * q0 * q2) * 180 / MY_PI;
    gyro.angle.yaw = atan2(2 * q1 * q2 + 2 * q0 * q3, -2 * q2 * q2 - 2 * q3 * q3 + 1) * 180 / MY_PI;
}

/**
 * @brief 处理陀螺仪数据
 * @param void
 * @return void
 * @note 处理陀螺仪数据，包括元素积分
 * @author YuYu
 */
void gyro_deal_element_t::deal(const sync_snapshot& snap)
{
    bool island_active = snap.island_copy.left.active() || snap.island_copy.right.active();
    bool detour_active = detour.active();
    // 每段独立跟踪必须在退出后重新置首帧，否则下次激活会混入空闲期间的yaw变化。
    static float last_yaw_island, last_yaw_detour;
    static bool run_island_active = true, run_detour_active = true;
    if (!island_active) run_island_active = true;
    if (!detour_active) run_detour_active = true;
    if (island_active || detour_active)
    {
        gyro.get_angle();
        if (island_active)
        {
            float delta = 0.0f;
            if (!run_island_active)
            {
                delta = gyro.angle.yaw - last_yaw_island;
                delta += (delta >  180.0f) ? -360.0f : (delta < -180.0f) ?  360.0f : 0.0f;
            }
            else run_island_active = false;
            last_yaw_island = gyro.angle.yaw;
            gyro_element.island += delta;
        }
        if (detour_active)
        {
            float delta = 0.0f;
            if (!run_detour_active)
            {
                delta = gyro.angle.yaw - last_yaw_detour;
                delta += (delta >  180.0f) ? -360.0f : (delta < -180.0f) ?  360.0f : 0.0f;
            }
            else
            {
                run_detour_active = false;
                detour.start_yaw_angle = gyro.angle.yaw;
            }
            last_yaw_detour = gyro.angle.yaw;
            detour.gyro_angle += delta;
            float abs_angle = fabsf(detour.gyro_angle);
            if (abs_angle > detour.max_angle)
                detour.max_angle = abs_angle;
        }
    }
}

/**
 * @brief 快速平方根
 * @param float x
 * @return float
 * @note 快速平方根算法
 * @author YuYu
 */
float fast_sqrt(float x)
{
    float halfx = 0.5f * x;
    float y = x;
    long i;
    memcpy(&i, &y, sizeof(float));
    i = 0x5f3759df - (i >> 1);
    memcpy(&y, &i, sizeof(float));
    y = y * (1.5f - (halfx * y * y));
    return y;
}
//=================================================== 陀螺仪 =================================================

//=================================================== 转向环 =================================================
/**
 * @brief PID 状态字段归零
 * @param p PID结构体指针
 * @author YuYu
 */
void pid_pos_t::reset(void)
{
    err = last_err = proportion = integral = differential = out = actual_out = 0.0f;
}

/**
 * @brief 初始化转向环PID
 * @param void
 * @return void
 * @note 初始化转向环PID，设置Kp、Ki、Kd
 * @author YuYu
 */
void dir_inner_init(void)
{
    gyro_dir_inner.Kp = gyro_Kp;
    gyro_dir_inner.Ki = gyro_Ki;
    gyro_dir_inner.Kd = gyro_Kd;
    gyro_dir_inner.reset();
    gyro_dir_inner.limit_integral  = set_speed * LIMIT_INNER_INTEGRAL;
    gyro_dir_inner.limit_actual_out = set_speed * LIMIT_INNER_OUT;
}

/**
 * @brief 转向环PID
 * @param void
 * @return void
 * @note 转向环PID，根据陀螺仪数据计算转向角度
 * @author YuYu
 */
void dir_inner_pid(void)
{
    const float integral_ratio = detour.active() ? DETOUR_INNER_INTEGRAL : LIMIT_INNER_INTEGRAL;
    const float output_ratio = detour.active() ? DETOUR_INNER_OUT : LIMIT_INNER_OUT;
    gyro_dir_inner.limit_integral = set_speed * integral_ratio;
    gyro_dir_inner.limit_actual_out = set_speed * output_ratio;
    // 角速度环
    float actual_filter = gyro_yaw_filter.apply(gyro.angular_velocity.yaw * GYRO_SCALE_FACTOR, INNER_FILTER_ALPHA);
    gyro_dir_inner.set    = differ_dir_outer.actual_out;
    gyro_dir_inner.actual = actual_filter / GYRO_SCALE_FACTOR;
    gyro_dir_inner.err    = gyro_dir_inner.set - gyro_dir_inner.actual;
    gyro_dir_inner.proportion = gyro_dir_inner.Kp * gyro_dir_inner.err;
    float delta_err = gyro_dir_inner.err - gyro_dir_inner.last_err;
    // 积分：大偏差时累积，稳态时衰减
    if (fabs(delta_err) > INNER_DELTA_THRESHOLD)
        gyro_dir_inner.integral += gyro_dir_inner.Ki * gyro_dir_inner.err;
    else
        gyro_dir_inner.integral *= 0.95f;
    gyro_dir_inner.integral = limit_value(gyro_dir_inner.integral, gyro_dir_inner.limit_integral, -gyro_dir_inner.limit_integral);
    gyro_dir_inner.differential = gyro_dir_inner.Kd * delta_err;
    gyro_dir_inner.last_err = gyro_dir_inner.err;
    gyro_dir_inner.out = gyro_dir_inner.proportion + gyro_dir_inner.integral + gyro_dir_inner.differential;
    gyro_dir_inner.actual_out = limit_value(gyro_dir_inner.out, gyro_dir_inner.limit_actual_out, -gyro_dir_inner.limit_actual_out);
}

/**
 * @brief 初始化偏差环PID
 * @param void
 * @return void
 * @note 初始化偏差环PID，设置Kp、Ki、Kd
 * @author YuYu
 */
void differ_outer_init(void)
{
    differ_dir_outer.Kp = angle_Kp;
    differ_dir_outer.Ki = angle_Ki;
    differ_dir_outer.Kd = angle_Kd;
    differ_dir_outer.reset();
    differ_dir_outer.limit_actual_out = PID_DIFFER_MAX;
}

/**
 * @brief 偏差环PID
 * @param void
 * @return void
 * @note TURN/KEEP阶段根据图像偏差生成目标yaw角速度，RETURN阶段根据累计yaw角度闭环返回
 * @author YuYu
 */
void differ_outer_pid(const sync_snapshot& snap)
{
    static bool return_angle_loop_active = false;
    if (detour.phase == DETOUR_PHASE_RETURN)
    {
        if (!return_angle_loop_active)
        {
            differ_dir_outer.reset();
            gyro_dir_inner.reset();
            return_angle_loop_active = true;
        }
        // 左绕以负角度为目标，右绕以正角度为目标，使车头形成回原赛道的横向趋势。
        differ_dir_outer.Kp = DETOUR_RETURN_ANGLE_KP;
        differ_dir_outer.err = detour.return_target_angle() - detour.gyro_angle;
        differ_dir_outer.proportion = differ_dir_outer.Kp * differ_dir_outer.err;
        differ_dir_outer.integral = 0.0f;
        differ_dir_outer.differential = 0.0f;
        differ_dir_outer.last_err = differ_dir_outer.err;
        differ_dir_outer.out = differ_dir_outer.proportion;
        differ_dir_outer.actual_out = limit_value(differ_dir_outer.out, DETOUR_RETURN_YAW_MAX, -DETOUR_RETURN_YAW_MAX);
        if (!detour.return_angle_reached())
        {
            if (fabsf(differ_dir_outer.actual_out) < DETOUR_RETURN_YAW_MIN)
                differ_dir_outer.actual_out = (differ_dir_outer.err > 0.0f) ? DETOUR_RETURN_YAW_MIN : -DETOUR_RETURN_YAW_MIN;
        }
        else
        {
            // 角度达到后由赛道轮廓误差调节返回角速度，接近目标轮廓时逐渐减弱。
            float profile_yaw = 0.0f;
            if (detour.return_profile_error > DETOUR_PROFILE_ERROR_MAX)
            {
                profile_yaw = DETOUR_RETURN_ANGLE_KP * detour.return_profile_error;
                profile_yaw = limit_value(profile_yaw, DETOUR_RETURN_YAW_MAX, 0.0f);
            }
            differ_dir_outer.actual_out = (detour.type == DETOUR_TURN_RIGHT) ? profile_yaw : -profile_yaw;
        }
        return;
    }
    if (return_angle_loop_active)
    {
        differ_dir_outer.reset();
        gyro_dir_inner.reset();
        return_angle_loop_active = false;
    }
    bool island_statue = (snap.island_copy.left.active() || snap.island_copy.right.active());
    differ_dir_outer.Kp = island_statue ? angle_island_Kp : angle_Kp;
    differ_dir_outer.err = snap.angle_line_copy.differ_far;
    differ_dir_outer.proportion = differ_dir_outer.Kp * differ_dir_outer.err;
    // 偏差过零时清零积分，防止出弯后残留偏置
    if ((differ_dir_outer.err > 0) != (differ_dir_outer.last_err > 0))
        differ_dir_outer.integral = 0.0f;
    else
    {
        differ_dir_outer.integral += differ_dir_outer.Ki * differ_dir_outer.err;
        // 积分衰减，阻止出弯残留
        differ_dir_outer.integral *= 0.95f;
    }
    differ_dir_outer.differential = differ_dir_outer.Kd * snap.angle_line_copy.raw_delta;
    differ_dir_outer.last_err = differ_dir_outer.err;
    differ_dir_outer.out = differ_dir_outer.proportion + differ_dir_outer.integral + differ_dir_outer.differential;
    differ_dir_outer.actual_out = limit_value(differ_dir_outer.out, differ_dir_outer.limit_actual_out, -differ_dir_outer.limit_actual_out);
}
//=================================================== 转向环 =================================================

//=================================================== 滤波 =================================================
/**
 * @brief 低通滤波
 * @param flt 低通滤波结构体指针
 * @param input 输入值
 * @param alpha 低通滤波系数
 * @return float 低通滤波值
 * @note 低通滤波
 * @author YuYu
 */
float low_pass_filter_t::apply(float input, float alpha)
{
    float y = alpha * input + (1.0f - alpha) * last_prev;
    last_prev = y;
    return y;
}
//=================================================== 滤波 =================================================
