#ifndef __CAMERA_HPP__
#define __CAMERA_HPP__

//=================================================== Camera 尺寸配置 =================================================
#define CAMERA_USE_MJPG            0             // 采集格式: 0=YUY2  1=MJPG
#define CAMERA_WIDTH               320           // 分辨率宽度
#define CAMERA_HEIGHT              240           // 分辨率高度
#define CAMERA_FPS                 60            // 帧率
#define CAMERA_PATH               "/dev/video0"  // 设备节点路径
#define CAMERA_DEFAULT_EXPOSURE    300           // 默认手动曝光值
#define CAMERA_JPG_SAVE_DIR       "/home/root"   // 默认JPG保存目录（龙芯板卡）

//=================================================== 系统头文件 =======================================================
#include "zf_common_headfile.hpp"

//=================================================== Camera 尺寸配置 =================================================
#define CAMERA_DEFAULT_AUTO_EXPOSURE  UVC_AUTO_EXPOSURE_ENABLE

#include <opencv2/imgproc/imgproc.hpp>
#include <opencv2/highgui/highgui.hpp>
#include <opencv2/opencv.hpp>
#include <iostream>
#include <mutex>
#include <cmath>

//=================================================== UVC摄像头类 =====================================================
class Camera
{
private:
    cv::VideoCapture              cap;              // opencv摄像头句柄
    cv::Mat                       frame_mjpg;       // MJPG原始图像缓存
    cv::Mat                       frame_resized;    // BGR缩小后缓存(160x120，先resize再转灰度减少计算量)
    cv::Mat                       frame_gray;       // 灰度图像缓存
    cv::Mat                       frame_rgb;        // BGR565彩色图像缓存
    uint8_t*                      gray_image;       // 灰度图像数据指针
    uint16_t*                     rgb_image;        // BGR565彩色图像数据指针
    uvc_exposure_type_enum        exposure_type;    // 当前曝光模式（复用 zf_device_uvc.hpp 枚举类型）
    mutable std::recursive_mutex  mtx;              // 递归互斥锁（允许 init() 调用 set_auto_exposure()；mutable 允许 const 函数加锁）
public:
    Camera();
    ~Camera();
    int8 wait_image_refresh();
    int8 capture_and_convert(uint8_t **gray_out, uint16_t **rgb_out);
    uint8_t* get_gray_image_ptr();
    uint16_t* get_rgb_image_ptr();
    bool is_opened() const;
    int8 set_auto_exposure(int32_t auto_exposure_mode = CAMERA_DEFAULT_AUTO_EXPOSURE);
    int8 set_exposure_value(int32_t exposure_value = CAMERA_DEFAULT_EXPOSURE);
    double get_auto_exposure_mode();
    double get_current_exposure();
    cv::Mat get_frame_mjpg() const;
    int8 save_current_frame_jpg(const char *path = nullptr, int quality = 95);
    int8 init(const char *path = CAMERA_PATH);
    uvc_exposure_type_enum get_exposure_type() const;
};

extern Camera camera;              // 摄像头全局对象
extern uint16_t* rgb_image_ptr;    // BGR565彩色图像数据指针
extern uint8_t*  gray_image_ptr;   // 灰度图像数据指针

#endif
