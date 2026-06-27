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
#include <linux/videodev2.h>
#include <vector>

//=================================================== V4L2 缓冲区结构 ==================================================
struct CameraBuffer
{
    void*  data;   // mmap 映射的用户空间地址
    size_t size;   // 缓冲区大小
};

//=================================================== UVC摄像头类 =====================================================
class Camera
{
private:
    // V4L2 直接驱动成员
    int                           fd_;              // V4L2 设备文件描述符
    std::vector<CameraBuffer>     buffers_;         // mmap 缓冲区池
    bool                          buf_exist_;       // 缓冲区是否已分配并映射
    // 图像缓存
    cv::Mat                       frame_mjpg;       // BGR原始图像缓存（YUY2 cvtColor 或 MJPG imdecode 后的 BGR 数据）
    cv::Mat                       frame_resized;    // BGR缩小后缓存(160x120，先resize再转灰度减少计算量)
    cv::Mat                       frame_gray;       // 灰度图像缓存
    cv::Mat                       frame_rgb;        // BGR565彩色图像缓存
    uint8_t*                      gray_image;       // 灰度图像数据指针
    uint16_t*                     rgb_image;        // BGR565彩色图像数据指针
    uvc_exposure_type_enum        exposure_type;    // 当前曝光模式（复用 zf_device_uvc.hpp 枚举类型）
    mutable std::recursive_mutex  mtx;              // 递归互斥锁（允许 init() 调用 set_auto_exposure()；mutable 允许 const 函数加锁）

    //-------------------------------------------------------------------------------------------------------------------
    // V4L2 底层操作（私有）
    //-------------------------------------------------------------------------------------------------------------------
    int  request_buffers(int count);                // 请求并 mmap 映射 V4L2 缓冲区（count=4 平衡延迟与丢帧）
    int  start_capturing();                         // 开启 V4L2 采集流（VIDIOC_STREAMON）
    void stop_capturing();                          // 停止 V4L2 采集流（VIDIOC_STREAMOFF）
    void destroy_buffers();                         // munmap 并释放所有 V4L2 缓冲区
    int  set_v4l2_ctrl(uint32_t cid, int32_t v);    // 封装 VIDIOC_S_CTRL
    int  get_v4l2_ctrl(uint32_t cid);               // 封装 VIDIOC_G_CTRL，返回当前值（失败返回 -1）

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

    //-------------------------------------------------------------------------------------------------------------------
    // V4L2 画质控制（公有）
    // 说明: 通过 V4L2_CID 直接控制摄像头硬件参数，绕过 OpenCV 限制
    //       不是所有 UVC 摄像头都支持全部控制项，不支持时打印警告并返回 -1
    //-------------------------------------------------------------------------------------------------------------------
    int8 set_sharpness(int32_t value);              // 锐度: 通常范围 0~5，值越大边缘越锐利
    int8 set_gamma(int32_t value);                  // 伽马: 通常范围 100~500，100=标准，<100 暗部更深
    int8 set_contrast(int32_t value);               // 对比度: 通常范围 0~64，提高让黑色更黑白色更白
    int8 set_brightness(int32_t value);             // 亮度: 通常范围 -64~64，负值降低亮度

    //-------------------------------------------------------------------------------------------------------------------
    // 直接获取 BGR 图像（绕过 BGR565 精度损失）
    // 返回: 0=成功  -1=无有效帧
    // 说明: 返回的 cv::Mat 是 frame_mjpg 的深拷贝，数据类型 CV_8UC3，可直接用于模型推理
    //-------------------------------------------------------------------------------------------------------------------
    int8 get_frame_bgr(cv::Mat& bgr);

    //-------------------------------------------------------------------------------------------------------------------
    // 【调试用】对比 BGR ↔ BGR565 精度损失
    // 将当前帧分别保存为:
    //   /tmp/camera_bgr.png         — 原始 BGR (全精度)
    //   /tmp/camera_bgr565.png      — BGR→BGR565→BGR 来回转换后 (模拟当前模型路径)
    //   /tmp/camera_diff.png        — 差值热力图 (×10 放大差异)
    // 返回: 0=成功  -1=无有效帧
    // 说明: 差值图越亮 = 精度损失越严重；打印 PSNR 和平均误差供量化比较
    //-------------------------------------------------------------------------------------------------------------------
    int8 compare_bgr565_loss(const char *save_dir = "/tmp") const;
};

extern Camera camera;              // 摄像头全局对象
extern uint16_t* rgb_image_ptr;    // BGR565彩色图像数据指针
extern uint8_t*  gray_image_ptr;   // 灰度图像数据指针

#endif
