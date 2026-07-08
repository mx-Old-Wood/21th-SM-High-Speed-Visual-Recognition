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
#define CAMERA_DQBUF_TIMEOUT_MS   200            // DQBUF 等待超时，避免摄像头异常时永久阻塞

//=================================================== 系统头文件 =======================================================
#include "zf_common_headfile.hpp"

//=================================================== Camera 配置补充 =================================================
#define CAMERA_DEFAULT_AUTO_EXPOSURE  UVC_AUTO_EXPOSURE_ENABLE

// ---- 画质默认参数（小目标识别对源图质量敏感，通过 V4L2 硬件控制优化） ----
#define CAMERA_DEFAULT_SHARPNESS    2             // 默认锐度 (0~5)
#define CAMERA_DEFAULT_GAMMA        100           // 默认伽马 (<100 暗部更深)
#define CAMERA_DEFAULT_CONTRAST     32            // 默认对比度 (0~64)
#define CAMERA_DEFAULT_BRIGHTNESS   0             // 默认亮度 (-64~64)
#define CAMERA_WARMUP_FRAMES        4             // 初始化后丢弃的预热帧数

#include <opencv2/imgproc/imgproc.hpp>
#include <opencv2/highgui/highgui.hpp>
#include <opencv2/imgcodecs.hpp>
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
    cv::Mat                       frame_bgr;        // 原始BGR图像缓存（YUY2 cvtColor / MJPG imdecode 统一输出BGR）
    cv::Mat                       frame_resized;    // BGR缩小后缓存(160x120)
    cv::Mat                       frame_gray;       // 灰度图像缓存
    cv::Mat                       frame_rgb;        // BGR565彩色图像缓存
    uint8_t*                      gray_image;       // 灰度图像数据指针
    uint16_t*                     rgb_image;        // BGR565彩色图像数据指针
    uvc_exposure_type_enum        exposure_type;    // 当前曝光模式
    mutable std::recursive_mutex  mtx;              // 递归互斥锁（允许 init() 调用 set_auto_exposure()）

    //-------------------------------------------------------------------------------------------------------------------
    // V4L2 底层操作（私有）
    //-------------------------------------------------------------------------------------------------------------------
    int  request_buffers(int count);                // 请求并 mmap 映射 V4L2 缓冲区
    void rollback_buffers(size_t mapped_count);     // 回滚已 mmap 的缓冲区
    int  start_capturing();                         // 开启 V4L2 采集流
    void stop_capturing();                          // 停止 V4L2 采集流
    void destroy_buffers();                         // munmap 并释放所有 V4L2 缓冲区
    int  set_v4l2_ctrl(uint32_t cid, int32_t v);    // 封装 VIDIOC_S_CTRL
    int  get_v4l2_ctrl(uint32_t cid);               // 封装 VIDIOC_G_CTRL

    // 采图解码公共逻辑：DQBUF → 解码为BGR → QBUF，结果写入 frame_bgr
    // 调用前需持有 mtx 锁；成功返回 0，失败返回 -1
    int  wait_frame_ready_locked(int timeout_ms);   // poll 等待一帧可出队
    int  fetch_frame_locked();

public:
    Camera();
    ~Camera();

    // ---- 基础采图接口 ----
    int8 wait_image_refresh();                      // 阻塞等待一帧，仅更新 frame_bgr
    int8 capture_and_convert(uint8_t **gray_out, uint16_t **rgb_out);  // 主流程：取帧 + 灰度 + BGR565

    // ---- 状态查询 ----
    bool is_opened() const;

    // ---- 曝光控制 ----
    int8 set_auto_exposure(int32_t auto_exposure_mode = CAMERA_DEFAULT_AUTO_EXPOSURE);
    int8 set_exposure_value(int32_t exposure_value = CAMERA_DEFAULT_EXPOSURE);
    double get_auto_exposure_mode();
    double get_current_exposure();
    uvc_exposure_type_enum get_exposure_type() const;

    // ---- 帧数据获取（线程安全，返回深拷贝） ----
    cv::Mat get_frame_bgr_copy() const;              // 返回 BGR 深拷贝
    int8 get_frame_bgr(cv::Mat& bgr);               // 模型用：BGR 深拷贝到外部 Mat

    // ---- 数据采集 ----
    int8 save_current_frame_jpg(const char *path = nullptr, int quality = 95);

    // ---- 初始化 ----
    int8 init(const char *path = CAMERA_PATH);

    // ---- V4L2 画质控制 ----
    int8 set_sharpness(int32_t value);
    int8 set_gamma(int32_t value);
    int8 set_contrast(int32_t value);
    int8 set_brightness(int32_t value);

};

extern Camera camera;              // 摄像头全局对象
extern uint16_t* rgb_image_ptr;    // BGR565彩色图像数据指针（capture_and_convert 输出）
extern uint8_t*  gray_image_ptr;   // 灰度图像数据指针（capture_and_convert 输出）

#endif
