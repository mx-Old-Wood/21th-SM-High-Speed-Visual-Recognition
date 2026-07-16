#ifndef __CONTROL_H__
#define __CONTROL_H__

#include "zf_common_headfile.hpp"

struct sync_snapshot; // 前向声明，定义在 sync_data.h

//=================================================== 有刷电机控制 =================================================
#define SYSTEM_ACC_TIME_MAX                 (300)   // 发车目标轮速S曲线时间(300 * 5ms = 1.5s)
#define DEPARTURE_PWM_MAX_STEP              (10.0f) // 发车阶段每5ms最大PWM变化量
#define OVERLOAD_PWM_THRESHOLD              (3000)  // 堵转判断PWM阈值
#define OVERLOAD_SPEED_THRESHOLD            (50)    // 堵转判断轮速阈值
#define FILTER_SIZE                         (4)      // 滤波窗口大小
#define DETOUR_SLOW_SPEED_FACTOR            (0.05f) // SLOW_DOWN强制压速，方向继续由正常循迹控制
#define DETOUR_SLOW_DIFF_RATIO              (0.35f) // SLOW_DOWN差速上限占当前低速基准的比例
#define DETOUR_CUT_OUT_ENTRY_SPEED_FACTOR   (0.05f) // 进入CUT_OUT时重置为低速强建角起点
#define TURN_SPEED                          (0.7f)  // 转弯速度系数
#define DETOUR_SPEED_FACTOR_RISE_STEP       (0.02f) // SLOW_DOWN 到绕行速度系数的爬升步长(5ms/次)
#define DETOUR_SPEED_FACTOR_FALL_STEP       (0.04f) // 绕行风险压速时速度系数下降步长(5ms/次)
#define DETOUR_STEER_FACTOR_MIN             (0.60f) // 绕行压速时差速转向权限下限,避免近障碍横移不足
#define DETOUR_ROLLING_CUTOUT_FACTOR        (0.30f) // 有效估距CUT_OUT初段的最大滚动差速系数
#define WHEEL_IN_STEPP                      (0.18f) // 普通入弯每5ms轮速目标最大下降比例
#define WHEEL_OUT_STEPP                     (0.24f) // 普通出弯每5ms轮速目标最大上升比例
#define ACCEL_RATIO                         (0.2f)  // 普通/坡道外轮加速系数，内轮减速系数为1
#define ERROR_INTEGRAL                      (40)    // 积分分离
#define PID_MAX_PIN                         (800)       // PID前馈最大值
#define RED_SPEED_FEEDFORWARD_PIN           (16.0f)     // 红块减速时增强制动前馈(正常=4.8)

extern int16_t set_speed;
extern int16_t constant_speed;
extern uint8_t integral_limit_flag;
struct encoder_t // 编码器结构体
{
    int16_t left;
    int16_t right;

    encoder_t() : left(0), right(0) {}
};
extern encoder_t encoder;
extern zf_driver_gpio  drv8701e_dir_1; // 电机1方向引脚
extern zf_driver_gpio  drv8701e_dir_2; // 电机2方向引脚
extern zf_driver_pwm   drv8701e_pwm_1; // 电机1PWM引脚
extern zf_driver_pwm   drv8701e_pwm_2; // 电机2PWM引脚
struct motor_stop_t // 电机停止结构体（跨核共享：模型线程写入/速度线程读取）
{
    volatile uint8_t stop_flag;
    volatile uint8_t finish_stop_flag;
    volatile bool    detect_RGB_red;
    volatile bool    misjudge_flag;

    motor_stop_t() : stop_flag(0), finish_stop_flag(0), detect_RGB_red(false), misjudge_flag(false) {}
};
extern motor_stop_t stop;
struct model_control_t // 模型控制速度结构体（跨核共享：速度线程写入/模型线程读取）
{
    uint8_t block_x;            // 红色色块中心x坐标
    uint8_t block_y;            // 红色色块中心y坐标
    uint8_t middle_end_row;     // 中间结束行坐标
    uint8_t middle_end_column;  // 中间结束列坐标

    model_control_t() : block_x(0), block_y(0) {}
};
extern model_control_t model_control;
struct moving_filter_t // 滑动滤波结构体
{
    int16_t buffer[FILTER_SIZE];    // 数据缓冲区
    uint8_t index;                  // 数组索引
    int32_t sum;                    // 缓冲区数据之和

    moving_filter_t() : index(0), sum(0) { memset(buffer, 0, sizeof(buffer)); }
    void init(int16_t initial_value);
    int16_t calculate(int16_t refresh_value);
};
extern moving_filter_t filter_left; // 左边电机滑动滤波
extern moving_filter_t filter_right; // 右边电机滑动滤波
struct forward_control_t // 前馈控制
{
    float pin;                      // 速度前馈系数
    float last_set;                 // 上次目标速度
    float pend_increment;           // 尚未施加的前馈增量
    float increment;                // 实际施加的前馈增量
    float limit_increment;          // 前馈增量限幅

    forward_control_t() : pin(0), last_set(0), pend_increment(0), increment(0),
                          limit_increment(PID_MAX_PIN) {}
    void reset();
    void step(float set);
};
struct pid_inc_t // 增量式PID
{
    float Kp;                       // Kp
    float Ki;                       // Ki
    float Kd;                       // Kd
    float set;                      // 设定值
    float actual;                   // 真实值
    float err;                      // 偏差值
    float last_err;                 // 上次偏差值
    float llast_err;                // 上上次偏差值
    float increment;                // PID增量
    float proportion;               // 比例
    float integral;                 // 积分
    float differential;             // 微分
    forward_control_t forward;      // 前馈控制
    float limit_actual_out;         // 输出限幅
    float out;                      // PID输出
    float actual_out;               // 实际输出

    pid_inc_t() : Kp(0), Ki(0), Kd(0), set(0), actual(0),
                err(0), last_err(0), llast_err(0), increment(0), proportion(0),
                integral(0), differential(0), forward(),
                limit_actual_out(0), out(0), actual_out(0) {}
    void step();
};
extern pid_inc_t right_speed, left_speed;

void motor_init(void); // 电机初始化
bool speed_feedback_update(void); // 5ms周期前半：采集编码器并推进绕行状态，返回本周期是否进入绕行
void speed_control(const sync_snapshot& snap); // 速度控制
void motor_departure(void); // 发车目标轮速S曲线
void speed_calculate_dir(const sync_snapshot& snap); // 计算速度大小和方向
void motor_control(float out_max); // 电机控制
void prevent_motor_rotation(void); // 堵转保护
void motor_control_stop(void); // 电机控制停止
void pid_inc_init(void); // PID初始化
//=================================================== 有刷电机控制 =================================================

//=================================================== BLDC 电机控制=================================================
#define  USE_BLDC                   (1)     // 是否使用BLDC控制
#define  BLDC_MIN_PWM               (500)   // BLDC最小PWM
#define  BLDC_MAX_PWM               (900)   // BLDC最大PWM
#define  BLDC_START_WAIT_TIME       (1000)  // BLDC起动等待时间(ms)
#define  BLDC_CURVE_THRESHOLD       (8.0f)  // 进入弯道PWM的偏差阈值
#define  BLDC_CURVE_PWM_INCREMENT   (40)    // 弯道相对常规PWM增量
#define  BLDC_ISLAND_PWM_INCREMENT  (30)    // 环岛相对常规PWM增量
#define  BLDC_RAMP_PWM_INCREMENT    (40)    // 坡道相对常规PWM增量
#define  BLDC_RED_PWM_INCREMENT     (60)    // SLOW_DOWN阶段相对常规负压PWM增量

enum bldc_mode_t
{
    NORMAL = 0,
    CURVE = 1,
    RED = 2,
    ISLAND = 3,
    RAMP = 4,
    STOP = 5,
};
struct bldc_control_t // BLDC控制结构体
{
    bool start_lock;
    uint16_t bldc_constant_pwm;

    void start(void);
    void control(float err);
};
extern bldc_control_t BLDC_control;
//=================================================== BLDC 电机控制 =================================================

#endif
