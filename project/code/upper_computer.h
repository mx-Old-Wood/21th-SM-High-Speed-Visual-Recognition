#ifndef __UPPER_COMPUTER_H__
#define __UPPER_COMPUTER_H__

#include "zf_common_headfile.hpp"
#include <stdint.h>

//=================================================== UDP 上位机初始化 =================================================
#define USE_IMAGE_SEND              (0) // 是否使用图像发送（使用图传关闭示波器模式）
#define UDP_SEND_MODE               (2) // 0=灰度 1=彩色 2=处理后图像
#define USE_OSCILLOSCOPE            (0) // 是否使用示波器模式（使用示波器模式关闭图传）
#define USE_REMOTE_CONTROL          (0) // 是否使用远程遥控
#define USE_DATA_FEEDBACK           (0) // 是否使用数据反馈
#define UDP_TARGET_IP               "10.230.250.144" // 上位机目标 IP 10.230.250.144 192.168.43.7
#define UDP_TARGET_PORT             (8080)         // 上位机目标端口

typedef enum // 图像模式
{
    UPPER_MODE_COLOR = 0,  // 彩色 JPEG（从 UVC 采集）
    UPPER_MODE_GRAY  = 1,  // 灰度 JPEG（从 UVC 采集）
    UPPER_MODE_SELF  = 2,  // 自定义图像（从 set_custom_image 预设的缓冲区读取）
} upper_img_mode_t;
typedef enum // 数据反馈类型
{
    FEEDBACK_TYPE_INT   = 0,  // 整数: uint8_t / int16_t / uint8_t 等
    FEEDBACK_TYPE_FLOAT = 1,  // 浮点: float
} feedback_type_t;
typedef struct upper_computer upper_computer_t; // 上位机实例结构体
//=================================================== UDP 上位机初始化 =================================================

//=================================================== 数据反馈全局变量 =================================================
// 速度
extern float cur_speed, max_speed, min_speed;
// 前瞻控制行
extern int16_t bldc_l, far_l, near_l;
// 前瞻偏差
extern float   bldc_d, far_d, near_d;
// 道路状态
extern uint8_t long_straight, short_straight;
extern uint8_t left_cross, right_cross, front_cross;
extern uint8_t left_round, right_round;
extern uint8_t slope;
extern uint8_t obs_left, obs_right;
extern uint8_t zebra;
// 起点
extern int16_t left_start_x, left_start_y;
extern uint8_t left_start_status;
extern int16_t right_start_x, right_start_y;
extern uint8_t right_start_status;
// 终点
extern int16_t left_end_x, left_end_y;
extern uint8_t left_end_status;
extern int16_t right_end_x, right_end_y;
extern uint8_t right_end_status;
// 拐点
extern int16_t left_ip_x, left_ip_y;
extern uint8_t left_ip_status;
extern int16_t right_ip_x, right_ip_y;
extern uint8_t right_ip_status;
// 行信息
extern int16_t end_line, max_white_col;
// 左边界
extern uint8_t left_boundary_status;
extern float left_boundary_slope;
extern int16_t left_boundary_lat_dev, left_boundary_lon_dev;
// 右边界
extern uint8_t right_boundary_status;
extern float right_boundary_slope;
extern int16_t right_boundary_lat_dev, right_boundary_lon_dev;
//=================================================== 数据反馈全局变量 =================================================

#ifdef __cplusplus
extern "C" {
#endif

int8_t upper_computer_initial(void); // 初始化上位机
upper_computer_t *upper_computer_create(void); // 创建上位机实例
void upper_computer_destroy(upper_computer_t *upper); // 销毁上位机实例，释放资源
int8_t upper_computer_send_one_frame(upper_computer_t *upper, int16_t width, int16_t height, upper_img_mode_t mode); // 采集一帧图像，编码为 JPEG / Base64 / JSON 后通过 UDP 发出
int8_t upper_computer_recv_speed_command(upper_computer_t *upper, int16_t *left, int16_t *right); // 从 UDP 读取一条 JSON 指令，解析 left / right 速度值
void upper_computer_set_custom_image(upper_computer_t *upper, const uint8_t *data, int16_t w, int16_t h); // 设置 UPPER_MODE_SELF 的自定义图像缓冲区
int8_t oscilloscop_send_parameter(upper_computer_t *upper, const char *name[], const float value[], int count); // 发送示波器调试参数（最多 6 通道）
int8_t upper_computer_data_feedback(upper_computer_t *upper, const char *name[], const float value[], const feedback_type_t type[], int count); // 发送数据反馈
void send_feedback_data(upper_computer_t *upper); // 发送数据反馈（封装 48 字段）
upper_computer_t *upper_computer_get_handle(void); // 获取全局上位机句柄

#ifdef __cplusplus
}
#endif

#ifdef __cplusplus
#include <opencv2/core.hpp>
// C++ only: 将外部 cv::Mat 编码为 JPEG 并通过 UDP 发送（帧来自图像线程，不复用 UVC）
int8_t upper_computer_send_mat(upper_computer_t *upper, const cv::Mat &img);
#endif

#endif
