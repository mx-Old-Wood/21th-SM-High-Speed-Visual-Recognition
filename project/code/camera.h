#ifndef __CAMERA_HPP__
#define __CAMERA_HPP__

//=================================================== Camera 尺寸配置 =================================================
#define CAMERA_USE_MJPG             0               // 采集格式: 0=YUY2  1=MJPG
#define CAMERA_WIDTH                320             // 分辨率宽度
#define CAMERA_HEIGHT               240             // 分辨率高度
#define CAMERA_FPS                  60              // 帧率
#define CAMERA_PATH                 "/dev/video0"   // 设备节点路径
#define CAMERA_JPG_SAVE_DIR         "/home/root"    // 默认JPG保存目录（龙芯板卡）
#define CAMERA_WARMUP_FRAMES        4               // 初始化后丢弃的预热帧数
#define CAMERA_DQBUF_TIMEOUT_MS     200             // DQBUF 等待超时，避免摄像头异常时永久阻塞

//=================================================== 系统头文件 =======================================================
#include "zf_common_headfile.hpp"

#include <opencv2/core.hpp>
#include <opencv2/imgproc/imgproc.hpp>
#include <opencv2/imgcodecs.hpp>
#include <iostream>
#include <mutex>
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
    //---- V4L2 直接驱动成员 ----
    int                           fd_;              // V4L2 设备文件描述符
    std::vector<CameraBuffer>     buffers_;         // mmap 缓冲区池
    bool                          buf_exist_;       // 缓冲区是否已分配并映射
    //---- 图像缓存 ----
    cv::Mat                       frame_bgr;        // 原始BGR图像缓存（YUY2 cvtColor / MJPG imdecode 统一输出BGR）
    cv::Mat                       frame_resized;    // BGR缩小后缓存(160x120)
    cv::Mat                       frame_gray;       // 灰度图像缓存
    cv::Mat                       frame_rgb;        // BGR565彩色图像缓存
    uint8_t*                      gray_image;       // 灰度图像数据指针
    uint16_t*                     rgb_image;        // BGR565彩色图像数据指针
    mutable std::recursive_mutex  mtx;              // 递归互斥锁

    //---- V4L2 底层操作 ----
    int  request_buffers(int count);                // 请求并 mmap 映射 V4L2 缓冲区
    void rollback_buffers(size_t mapped_count);     // 回滚已 mmap 的缓冲区
    int  start_capturing();                         // 开启 V4L2 采集流
    void stop_capturing();                          // 停止 V4L2 采集流
    void destroy_buffers();                         // munmap 并释放所有 V4L2 缓冲区

    //---- 采图解码（调用前需持有 mtx 锁） ----
    int  wait_frame_ready_locked(int timeout_ms);   // poll 等待一帧可出队
    int  fetch_frame_locked();

    //---- 阻塞等待一帧（init 预热用） ----
    int8 wait_image_refresh();

public:
    Camera();
    ~Camera();

    //---- 主采图流程：取帧 + 灰度 + BGR565 ----
    int8 capture_and_convert(uint8_t **gray_out, uint16_t **rgb_out);

    //---- 模型用：BGR 深拷贝到外部 Mat ----
    int8 get_frame_bgr(cv::Mat& bgr);

    //---- JPG 保存 ----
    int8 save_current_frame_jpg(const char *path = nullptr, int quality = 95);

    //---- 初始化 ----
    int8 init(const char *path = CAMERA_PATH);
};

extern Camera camera;              // 摄像头全局对象
extern uint16_t* rgb_image_ptr;    // BGR565彩色图像数据指针（capture_and_convert 输出）
extern uint8_t*  gray_image_ptr;   // 灰度图像数据指针（capture_and_convert 输出）

#endif
