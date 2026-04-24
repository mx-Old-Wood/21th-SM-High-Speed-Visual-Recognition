#ifndef _DIRECTION_H_
#define _DIRECTION_H_

#include "zf_common_headfile.hpp"

/****************************** direction pid ******************************/
#define  GYRO_SCALE_FACTOR          (50.0) // dir_inner_pid 中对 gyro.angular_velocity.yaw 归一化
/****************************** gyroscope ******************************/
#define  STANDARD_DATA              (8.0) // 标准数据
/****************************** POS PID ******************************/
#define  SET_DIFFER_TYPE            (4) // set_speed以80为基础，每次增加15

/****************************** gyroscope ******************************/
struct dir // 陀螺仪数据结构体
{
    float roll;
    float pitch;
    float yaw;
};
struct gyroscope // 陀螺仪数据结构体
{
    dir init_velocity;          // 零漂
    dir angular_acceleration;   // 角加速度
    dir angular_velocity;       // 角速度
    dir magnetometer;           // 磁力计
    dir angle;                  // 角度
};
extern gyroscope gyro;
extern float imu_gyro_x, imu_gyro_y, imu_gyro_z;
struct gyro_deal_element // 陀螺仪处理元素结构体
{
    float present_time;
    float last_time;
    float time_interval;
    float island;
};
extern gyro_deal_element gyro_element;
/****************************** POS PID ******************************/
typedef struct PID_positional // 位置式PID
{
    float Kp;                       // Kp
    float Ki;                       // Ki
    float Kd;                       // Kd
    float pin;                      // 前馈
    float set;                      // 设定值
    float actual;                   // 实际值
    float err;                      // 偏差值
    float last_err;                 // 上次偏差值
    float proportion;               // 比例
    float integral;                 // 积分
    float differential;             // 微分
    float limit_integral;           // 积分限幅
    float limit_differential;       // 微分限幅
    float limit_actual_out;         // 输出限幅
    float out;                      // PID输出
    float actual_out;               // 实际输出
}PID_Pos;
extern PID_Pos gyro_dir_inner, differ_dir_outer;
extern float angle_Kp; // 角度环Kp
extern float angle_Ki; // 角度环Ki
extern float angle_Kd; // 角度环Kd
extern float differ_Kp1[10]; // 偏差环Kp1
extern float differ_Kp2[10]; // 偏差环Kp2
extern float differ_Kd[10]; // 偏差环Kd

/****************************** direction pid ******************************/
void dir_inner_init(void); // 初始化转向环PID
void dir_inner_pid(void); // 转向环PID
void differ_outer_init(void); // 初始化偏差环PID
void differ_outer_pid(void); // 偏差环PID
/****************************** gyroscope ******************************/
void gyroscope_init(void); // 初始化陀螺仪
void gyroscope_get_data(void); // 获取陀螺仪数据
void gyroscope_deal_element(void); // 处理陀螺仪数据

#endif
