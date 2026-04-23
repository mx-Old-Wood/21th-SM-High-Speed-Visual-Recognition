#include "direction.h"  

// POS PID
PID_Pos gyro_dir_inner, differ_dir_outer;
// 角速度环 set_speed = 80时gyro_Kp = 0.32，gyro_Ki = 0.0，gyro_Kd = 0.1
float gyro_Kp = 0.32; // 0.28
float gyro_Ki = 0.0;
float gyro_Kd = 0.1; // 0.1
// 角度环 set_speed = 80时angle_Kp = 1.2，angle_Ki = 0.0，angle_Kd = 16.0
float angle_Kp = 1.0; // 1.2
float angle_Ki = 0.0;
float angle_Kd = 12.0; // 12.0
float island_angle_Kp = 1.2; // 1.2
float island_angle_Ki = 0.0;
float island_angle_Kd = 18.0; // 18.0
// 偏差环 set_speed = 80时differ_Kp1 = 0.0，differ_Kp2 = 1.0，differ_Kd = 0.0
#if 0 == USE_SPEED_DECISION
float differ_Kp1[10] = {0.0, 0.0, 0.2, 0.2, 0.4, 0.0, 0.0, 0.0, 0.0, 0.0};
float differ_Kp2[10] = {1.0, 1.2, 1.4, 1.6, 2.0, 1.0, 1.0, 1.0, 1.0, 1.0};
float differ_Kd[10] = {0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
#elif 1 == USE_SPEED_DECISION
float differ_Kp1[10] = {0.0, 0.0, 0.2, 0.2, 0.4, 0.0, 0.0, 0.0, 0.0, 0.0}; 
float differ_Kp2[10] = {1.0, 1.2, 1.4, 1.6, 2.0, 1.0, 1.0, 1.0, 1.0, 1.0};
float differ_Kd[10] = {0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
#endif 
// gyroscope
gyroscope gyro;
low_pass_filter gyro_yaw_filter;
float imu_gyro_x, imu_gyro_y, imu_gyro_z;
gyro_deal_element gyro_element =
{
    .present_time = 0.0f,
    .last_time = 0.0f,
    .time_interval = 0.0f,
    .island = 0.0f,
};

/****************************** direction pid ******************************/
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
    gyro_dir_inner.err = 0.0;
    gyro_dir_inner.last_err = 0.0;
    gyro_dir_inner.proportion = 0.0;
    gyro_dir_inner.integral = 0.0;
    gyro_dir_inner.differential = 0.0;
    gyro_dir_inner.out = 0.0;
    gyro_dir_inner.actual_out = 0.0;
    gyro_dir_inner.limit_actual_out = set_speed * 0.8; // 转向环限幅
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
    #if 1 == USE_SPEED_DECISION
    gyro_dir_inner.limit_actual_out = set_speed * 0.8; // 动态更新限幅
    #endif
    float actual_filter = lowpass_filter(&gyro_yaw_filter, gyro.angular_velocity.yaw, 0.8);
    gyro_dir_inner.set = differ_dir_outer.actual_out; // 30.0（differ_dir_outer.actual_out）为基础图像偏差来确定 gyro_dir_inner.Kp, gyro_dir_inner.Kd 
    gyro_dir_inner.actual = actual_filter/GYRO_SCALE_FACTOR;
    gyro_dir_inner.err = gyro_dir_inner.set - gyro_dir_inner.actual;
    gyro_dir_inner.proportion = gyro_dir_inner.Kp * gyro_dir_inner.err;
    gyro_dir_inner.integral += gyro_dir_inner.Ki * gyro_dir_inner.err;
    gyro_dir_inner.differential = gyro_dir_inner.Kd * (gyro_dir_inner.err - gyro_dir_inner.last_err);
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
    differ_dir_outer.err = 0.0;
    differ_dir_outer.last_err = 0.0;
    differ_dir_outer.proportion = 0.0;
    differ_dir_outer.integral = 0.0;
    differ_dir_outer.differential = 0.0;
    differ_dir_outer.out = 0.0;
    differ_dir_outer.actual_out = 0.0;
    differ_dir_outer.limit_actual_out = PID_DIFFER_MAX; // 偏差环限幅
}

/**
 * @brief 偏差环PID
 * @param void
 * @return void
 * @note 偏差环PID，根据图像偏差计算角度
 * @author YuYu
 */
void differ_outer_pid(void)
{
    if((judge_island.left_island_type == 2 || judge_island.left_island_type == 3 || judge_island.left_island_type == 4) 
        || (judge_island.right_island_type == 2 || judge_island.right_island_type == 3 || judge_island.right_island_type == 4))
    {
        differ_dir_outer.Kp = island_angle_Kp;
        differ_dir_outer.Ki = island_angle_Ki;
        differ_dir_outer.Kd = island_angle_Kd;
    }
    else
    {
        differ_dir_outer.Kp = angle_Kp;
        differ_dir_outer.Ki = angle_Ki;
        differ_dir_outer.Kd = angle_Kd;
    }
    differ_dir_outer.err = angle_line.differ_far;
    differ_dir_outer.proportion = differ_dir_outer.Kp * differ_dir_outer.err;
    differ_dir_outer.integral += differ_dir_outer.Ki * differ_dir_outer.err;
    differ_dir_outer.differential = differ_dir_outer.Kd * (differ_dir_outer.err - differ_dir_outer.last_err);
    differ_dir_outer.last_err = differ_dir_outer.err;
    differ_dir_outer.out = differ_dir_outer.proportion + differ_dir_outer.integral + differ_dir_outer.differential;
    differ_dir_outer.actual_out = limit_value(differ_dir_outer.out, differ_dir_outer.limit_actual_out, -differ_dir_outer.limit_actual_out);
}
/****************************** direction pid ******************************/

/****************************** gyroscope ******************************/
/**
 * @brief 初始化陀螺仪
 * @param void
 * @return void
 * @note 初始化陀螺仪，设置零点漂移
 * @author YuYu
 */
void gyroscope_init(void)
{
    int16_t gyro_count = 0;
    // 计算陀螺仪零点漂移
    for(int16_t i = 0; i < 200; i++)
    {
        imu_gyro_x = imu_dev.get_gyro_x();
        imu_gyro_y = imu_dev.get_gyro_y();
        imu_gyro_z = imu_dev.get_gyro_z();
        if(abs(imu_gyro_x) < STANDARD_DATA && abs(imu_gyro_y) < STANDARD_DATA && abs(imu_gyro_z) < STANDARD_DATA)
        {
            gyro_count++;
            gyro.init_velocity.roll += imu_gyro_x;
            gyro.init_velocity.pitch += imu_gyro_y;
            gyro.init_velocity.yaw += imu_gyro_z;
        }
        system_delay_ms(5);
    }
    // 计算陀螺仪零点漂移
    if(gyro_count < 50)
    {
        gyro.init_velocity.roll = 0.0;
        gyro.init_velocity.pitch = 0.0;
        gyro.init_velocity.yaw = 0.0;
        printf("gyroscope initial error.\r\n");
    }
    else
    {
        gyro.init_velocity.roll /= gyro_count;
        gyro.init_velocity.pitch /= gyro_count;
        gyro.init_velocity.yaw /= gyro_count;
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
void gyroscope_get_data(void)
{
    // 获取陀螺仪数据
    if(DEV_IMU660RA == imu_dev.imu_type || DEV_IMU660RB == imu_dev.imu_type) // 六轴
    {
        gyro.angular_acceleration.roll = imu_dev.get_acc_x();
        gyro.angular_acceleration.pitch = imu_dev.get_acc_y();
        gyro.angular_acceleration.yaw = imu_dev.get_acc_z();
        gyro.angular_velocity.roll = imu_dev.get_gyro_x() - gyro.init_velocity.roll;
        gyro.angular_velocity.pitch = imu_dev.get_gyro_y() - gyro.init_velocity.pitch;
        gyro.angular_velocity.yaw = imu_dev.get_gyro_z() - gyro.init_velocity.yaw;
    }
    else if(DEV_IMU963RA == imu_dev.imu_type) // 九轴
    {
        gyro.angular_acceleration.roll = imu_dev.get_acc_x();
        gyro.angular_acceleration.pitch = imu_dev.get_acc_y();
        gyro.angular_acceleration.yaw = imu_dev.get_acc_z();
        gyro.angular_velocity.roll = imu_dev.get_gyro_x() - gyro.init_velocity.roll;
        gyro.angular_velocity.pitch = imu_dev.get_gyro_y() - gyro.init_velocity.pitch;
        gyro.angular_velocity.yaw = imu_dev.get_gyro_z() - gyro.init_velocity.yaw;
        gyro.magnetometer.roll = imu_dev.get_mag_x();
        gyro.magnetometer.pitch = imu_dev.get_mag_y();
        gyro.magnetometer.yaw = imu_dev.get_mag_z();
    }
    // 处理陀螺仪数据
    gyroscope_deal_element();
}

/**
 * @brief 处理陀螺仪数据
 * @param void
 * @return void
 * @note 处理陀螺仪数据，包括元素积分
 * @author YuYu
 */
void gyroscope_deal_element(void)
{
    gyro_element.present_time = clock();
    if(gyro_element.last_time == 0)
    {
        gyro_element.time_interval = 0.0;
    }
    else
    {
        gyro_element.time_interval = (gyro_element.present_time - gyro_element.last_time) / CLOCKS_PER_SEC;
    }
    gyro_element.last_time = gyro_element.present_time;
    // 环岛积分
    if(judge_island.left_island_type >= 2 || judge_island.right_island_type >= 2)
    {
        gyro_element.island += gyro.angular_velocity.yaw * gyro_element.time_interval;
    }
}
/****************************** gyroscope ******************************/
