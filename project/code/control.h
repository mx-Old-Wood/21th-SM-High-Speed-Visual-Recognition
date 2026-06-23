#ifndef __CONTROL_H__
#define __CONTROL_H__

#include "zf_common_headfile.hpp"

//=================================================== 有刷电机控制 =================================================
#define SYSTEM_ACC_TIME_MAX                 (200)   // 发车加速时间(x * 5ms)
#define OVERLOAD_PWM_THRESHOLD              (3000)  // 过载PWM阈值
#define OVERLOAD_SPEED_THRESHOLD            (50)    // 过载速度阈值
#define FILTER_SIZE                         (4)     // 滤波窗口大小
#define DETECT_DECREASE_SPEED               (0.2f)  // 红色色块减速速度系数
#define TURN_SPEED                          (0.8f)  // 转弯速度系数
#define ERROR_INTEGRAL                      (40)    // 积分分离

extern int16_t set_speed;
extern int16_t constant_speed;
extern uint8_t integral_limit_flag;
struct encoder_struct // 编码器结构体
{
    int16_t left;
    int16_t right;

    encoder_struct() : left(0), right(0) {}
};
extern encoder_struct encoder;
extern zf_driver_gpio  drv8701e_dir_1; // 电机1方向引脚
extern zf_driver_gpio  drv8701e_dir_2; // 电机2方向引脚
extern zf_driver_pwm   drv8701e_pwm_1; // 电机1PWM引脚
extern zf_driver_pwm   drv8701e_pwm_2; // 电机2PWM引脚
struct departure_struct // 发车结构体
{
    int16_t limit_start_pwm;    // 起始PWM限幅
    int16_t limit_pwm_max;      // 最大PWM限幅
};
extern departure_struct departure;
struct motor_stop // 电机停止结构体
{
    uint8_t stop_flag;
    uint8_t finish_stop_flag;
    bool detect_RGB_red;
    bool misjudge_flag;

    motor_stop() : stop_flag(0), finish_stop_flag(0), detect_RGB_red(false), misjudge_flag(false) {}
};
extern motor_stop stop;
struct model_control_speed // 模型控制速度结构体
{
    uint8_t block_x;            // 红色色块中心x坐标
    uint8_t block_y;            // 红色色块中心y坐标
    uint8_t middle_end_row;     // 中间结束行坐标
    uint8_t middle_end_column;  // 中间结束列坐标
    bool turn_flag;             // 转向
    bool return_flag;           // 回到赛道

    model_control_speed() : block_x(0), block_y(0), turn_flag(false), return_flag(false) {}
};
extern model_control_speed model_control;
struct moving_filter // 滑动滤波结构体
{
    int16_t buffer[FILTER_SIZE];    // 数据缓冲区
    uint8_t index;                  // 数组索引
    int32_t sum;                    // 缓冲区数据之和

    moving_filter() : index(0), sum(0) { memset(buffer, 0, sizeof(buffer)); }
    void init(int16_t initial_value);
    int16_t calculate(int16_t refresh_value);
};
extern moving_filter filter_left; // 左边电机滑动滤波
extern moving_filter filter_right; // 右边电机滑动滤波
struct PID_Inc // 增量式PID
{
    float Kp;                       // Kp
    float Ki;                       // Ki
    float Kd;                       // Kd
    float pin;                      // 前馈
    float set;                      // 设定值
    float last_set;                 // 上一次设定值
    float actual;                   // 真实值
    float err;                      // 偏差值
    float last_err;                 // 上次偏差值
    float llast_err;                // 上上次偏差值
    float increment;                // PID增量
    float proportion;               // 比例
    float integral;                 // 积分
    float differential;             // 微分
    float limit_integral;           // 积分限幅
    float limit_actual_out;         // 输出限幅
    float out;                      // PID输出
    float actual_out;               // 实际输出

    PID_Inc() : Kp(0), Ki(0), Kd(0), pin(0), set(0), last_set(0), actual(0),
                err(0), last_err(0), llast_err(0), increment(0), proportion(0),
                integral(0), differential(0), limit_integral(0), limit_actual_out(0),
                out(0), actual_out(0) {}
    void reset();
    void step();
};
extern PID_Inc right_speed, left_speed;

void motor_init(void); // 电机初始化
void speed_control(void); // 速度控制
void motor_departure(int16_t max_acc_pwm); // 发车限幅
void speed_calculate_dir(void); // 计算速度大小和方向
void motor_control(float out_max); // 电机控制
void prevent_motor_rotation(void); // 防止电机疯转
void motor_control_stop(void); // 电机控制停止
void pid_inc_init(void); // PID初始化
//=================================================== 有刷电机控制 =================================================

//=================================================== BLDC 电机控制=================================================
#define  USE_BLDC                   (0)     // 是否使用BLDC控制
#define  BLDC_MIN_PWM               (500)   // BLDC最小PWM
#define  BLDC_MAX_PWM               (1000)  // BLDC最大PWM
#define  BLDC_START_WAIT_TIME       (1000)  // BLDC起动等待时间(ms)

struct BLDC_control_struct // BLDC控制结构体
{
    bool start_lock;
    uint16_t bldc_constant_pwm;
};
void bldc_control_start(void);
extern BLDC_control_struct BLDC_control;
//=================================================== BLDC 电机控制 =================================================

//=================================================== 速度决策 =================================================
#define USE_SPEED_DECISION                  (0)
#define SPEED_DEAD_ZONE                     (6.0)   // 直道误差死区
#define STRAIGHT_SPEED                      (1.5)   // 直道最大速度
#define RAMP_DECREASE_SPEED                 (0.8)   // 坡道最大速度 0.8 * set_speed
#define MAX_SPEED_COEFFICIENT               (1.2)   // 最大速度系数
#define MIN_SPEED_COEFFICIENT               (0.9)   // 最小速度系数
#define INCREASE_MAX_SPEED                  (3)     // 最大增加速度 3
#define DECREASE_MAX_SPEED                  (6)     // 最大减少速度 6
#define STRAIGHT_ACC_SPEED                  (0.1)   // 直道路加速系数

struct speed_decision_struct // 速度决策结构体
{
    int16_t target_speed;
    int16_t last_speed;
    int16_t max_speed;
    int16_t min_speed;
    float turn_angle;
    float turn_angle_max;

    speed_decision_struct() : target_speed(0), last_speed(0), max_speed(0),
                              min_speed(0), turn_angle(0), turn_angle_max(0) {}
};
extern speed_decision_struct decision;

int16_t speed_decision(void); // 速度决策
//=================================================== 速度决策 =================================================

#endif
