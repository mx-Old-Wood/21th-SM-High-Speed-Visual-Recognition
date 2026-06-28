#include "camera.h"
#include <cmath>
#include <cstdio>
#include <ctime>
#include <chrono>
#include <vector>
#include <cstring>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <fcntl.h>

Camera camera; // 摄像头全局对象
uint16_t* rgb_image_ptr = nullptr;  // 定义RGB图像数据指针，用于存放摄像头采集到的RGB图像首地址
uint8_t* gray_image_ptr = nullptr;  // 灰度图像数据指针，指向摄像头采集到的灰度图像缓冲区首地址

static std::string build_default_jpg_path()
{
    auto now = std::chrono::system_clock::now();
    std::time_t time = std::chrono::system_clock::to_time_t(now);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                  now.time_since_epoch()) % 1000;

    std::tm time_info = {};
#if defined(_WIN32)
    localtime_s(&time_info, &time);
#else
    localtime_r(&time, &time_info);
#endif

    char path_buffer[160] = {0};
    std::snprintf(path_buffer,
                  sizeof(path_buffer),
                  CAMERA_JPG_SAVE_DIR "/camera_%04d%02d%02d_%02d%02d%02d_%03lld.jpg",
                  time_info.tm_year + 1900,
                  time_info.tm_mon + 1,
                  time_info.tm_mday,
                  time_info.tm_hour,
                  time_info.tm_min,
                  time_info.tm_sec,
                  static_cast<long long>(ms.count()));
    return std::string(path_buffer);
}

//-------------------------------------------------------------------------------------------------------------------
// 构造函数，初始化 V4L2 成员变量
// fd_ = -1 表示未打开，buf_exist_ = false 表示缓冲区未分配
//-------------------------------------------------------------------------------------------------------------------
Camera::Camera()
    : fd_(-1)
    , buf_exist_(false)
    , gray_image(nullptr)
    , rgb_image(nullptr)
    , exposure_type(UVC_AUTO_EXPOSURE_ENABLE)
{
}

//-------------------------------------------------------------------------------------------------------------------
// 析构函数，释放 V4L2 资源
// 停止采集 → munmap 缓冲区 → 释放队列 → 关闭设备
//-------------------------------------------------------------------------------------------------------------------
Camera::~Camera()
{
    // 确保在析构函数中释放摄像头资源，防止重复释放
    std::lock_guard<std::recursive_mutex> lock(mtx);
    stop_capturing();
    destroy_buffers();
    if (fd_ >= 0)
    {
        close(fd_);
        fd_ = -1;
    }
    gray_image = nullptr;
    rgb_image = nullptr;
}

//====================================================================================================================
// V4L2 底层操作（私有）
//====================================================================================================================

//-------------------------------------------------------------------------------------------------------------------
// 请求 V4L2 缓冲区并 mmap 到用户空间（零拷贝）
// 参数: count - 缓冲区数量（建议 >= 2）
// 返回: 0=成功  -1=失败
//-------------------------------------------------------------------------------------------------------------------
int Camera::request_buffers(int count)
{
    struct v4l2_requestbuffers req = {};
    req.count  = static_cast<uint32_t>(count);
    req.type   = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    req.memory = V4L2_MEMORY_MMAP;

    if (ioctl(fd_, VIDIOC_REQBUFS, &req) == -1)
    {
        std::cerr << "\033[31m[Camera] 请求 V4L2 缓冲区失败 (count=" << count << ")\033[0m" << std::endl;
        return -1;
    }

    if (req.count < 2)
    {
        std::cerr << "\033[31m[Camera] V4L2 返回的缓冲区不足 (got " << req.count << ")\033[0m" << std::endl;
        return -1;
    }

    buf_exist_ = true;
    buffers_.resize(req.count);

    for (uint32_t i = 0; i < req.count; i++)
    {
        struct v4l2_buffer buf = {};
        buf.type   = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.memory = V4L2_MEMORY_MMAP;
        buf.index  = i;

        if (ioctl(fd_, VIDIOC_QUERYBUF, &buf) == -1)
        {
            std::cerr << "\033[31m[Camera] 查询 V4L2 缓冲区失败 (index=" << i << ")\033[0m" << std::endl;
            // 回滚已映射的缓冲区
            for (uint32_t j = 0; j < i; j++)
            {
                if (buffers_[j].data != nullptr && buffers_[j].data != MAP_FAILED)
                {
                    munmap(buffers_[j].data, buffers_[j].size);
                    buffers_[j].data = nullptr;
                }
            }
            buffers_.clear();
            buf_exist_ = false;
            return -1;
        }

        buffers_[i].size = buf.length;
        buffers_[i].data = mmap(NULL, buf.length,
                                PROT_READ | PROT_WRITE,
                                MAP_SHARED,
                                fd_, buf.m.offset);

        if (buffers_[i].data == MAP_FAILED)
        {
            std::cerr << "\033[31m[Camera] mmap 映射 V4L2 缓冲区失败 (index=" << i << ")\033[0m" << std::endl;
            // 回滚已映射的缓冲区
            for (uint32_t j = 0; j < i; j++)
            {
                if (buffers_[j].data != nullptr && buffers_[j].data != MAP_FAILED)
                {
                    munmap(buffers_[j].data, buffers_[j].size);
                    buffers_[j].data = nullptr;
                }
            }
            buffers_.clear();
            buf_exist_ = false;
            return -1;
        }

        // 初始入队，将缓冲区交给驱动填充
        if (ioctl(fd_, VIDIOC_QBUF, &buf) == -1)
        {
            std::cerr << "\033[31m[Camera] 初始入队 V4L2 缓冲区失败 (index=" << i << ")\033[0m" << std::endl;
            // QBUF 失败时当前 buffer 也要 munmap
            if (buffers_[i].data != nullptr && buffers_[i].data != MAP_FAILED)
            {
                munmap(buffers_[i].data, buffers_[i].size);
                buffers_[i].data = nullptr;
            }
            // 回滚前面已映射的
            for (uint32_t j = 0; j < i; j++)
            {
                if (buffers_[j].data != nullptr && buffers_[j].data != MAP_FAILED)
                {
                    munmap(buffers_[j].data, buffers_[j].size);
                    buffers_[j].data = nullptr;
                }
            }
            buffers_.clear();
            buf_exist_ = false;
            return -1;
        }
    }

    std::cout << "\033[32m[Camera] V4L2 缓冲区就绪: " << req.count << " 个, mmap 零拷贝模式\033[0m" << std::endl;
    return 0;
}

//-------------------------------------------------------------------------------------------------------------------
// 开启 V4L2 采集流
//-------------------------------------------------------------------------------------------------------------------
int Camera::start_capturing()
{
    enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (ioctl(fd_, VIDIOC_STREAMON, &type) == -1)
    {
        std::cerr << "\033[31m[Camera] 开启 V4L2 采集流失败\033[0m" << std::endl;
        return -1;
    }
    return 0;
}

//-------------------------------------------------------------------------------------------------------------------
// 停止 V4L2 采集流
//-------------------------------------------------------------------------------------------------------------------
void Camera::stop_capturing()
{
    if (fd_ < 0) return;
    enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    ioctl(fd_, VIDIOC_STREAMOFF, &type);
}

//-------------------------------------------------------------------------------------------------------------------
// 释放 V4L2 缓冲区（munmap + REQBUFS(0)）
//-------------------------------------------------------------------------------------------------------------------
void Camera::destroy_buffers()
{
    if (!buf_exist_) return;

    for (size_t i = 0; i < buffers_.size(); i++)
    {
        if (buffers_[i].data != nullptr && buffers_[i].data != MAP_FAILED)
        {
            munmap(buffers_[i].data, buffers_[i].size);
            buffers_[i].data = nullptr;
        }
    }
    buffers_.clear();

    struct v4l2_requestbuffers req = {};
    req.count  = 0;
    req.type   = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    req.memory = V4L2_MEMORY_MMAP;

    if (ioctl(fd_, VIDIOC_REQBUFS, &req) == -1)
    {
        std::cerr << "\033[31m[Camera] 警告: 释放 V4L2 缓冲区失败: " << strerror(errno) << "\033[0m" << std::endl;
    }

    buf_exist_ = false;
}

//-------------------------------------------------------------------------------------------------------------------
// 封装 V4L2 VIDIOC_S_CTRL 设置控制项
// 返回: 0=成功  -1=失败（不支持或硬件错误）
//-------------------------------------------------------------------------------------------------------------------
int Camera::set_v4l2_ctrl(uint32_t cid, int32_t value)
{
    if (fd_ < 0) return -1;

    struct v4l2_control ctrl = {};
    ctrl.id    = cid;
    ctrl.value = value;

    if (ioctl(fd_, VIDIOC_S_CTRL, &ctrl) == -1)
    {
        return -1;
    }
    return 0;
}

//-------------------------------------------------------------------------------------------------------------------
// 封装 V4L2 VIDIOC_G_CTRL 读取控制项
// 返回: 当前值  -1=失败
//-------------------------------------------------------------------------------------------------------------------
int Camera::get_v4l2_ctrl(uint32_t cid)
{
    if (fd_ < 0) return -1;

    struct v4l2_control ctrl = {};
    ctrl.id = cid;

    if (ioctl(fd_, VIDIOC_G_CTRL, &ctrl) == -1)
    {
        return -1;
    }
    return static_cast<int>(ctrl.value);
}

//====================================================================================================================
// 公有接口 — 初始化与采集
//====================================================================================================================

//-------------------------------------------------------------------------------------------------------------------
// 采图解码公共逻辑
// DQBUF → 解码为BGR → QBUF，结果写入 frame_bgr
// 调用前需持有 mtx 锁；成功返回 0，失败返回 -1
//-------------------------------------------------------------------------------------------------------------------
int Camera::fetch_frame_locked()
{
    struct v4l2_buffer buf = {};
    buf.type   = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    buf.memory = V4L2_MEMORY_MMAP;

    if (ioctl(fd_, VIDIOC_DQBUF, &buf) == -1)
    {
        if (errno == EAGAIN) return -1;
        std::cerr << "\033[31m[Camera] V4L2 DQBUF 出队失败: " << strerror(errno) << "\033[0m" << std::endl;
        return -1;
    }

    try
    {
#if (0 == CAMERA_USE_MJPG)
        cv::Mat yuy2_img(CAMERA_HEIGHT, CAMERA_WIDTH, CV_8UC2, buffers_[buf.index].data);
        cv::cvtColor(yuy2_img, frame_bgr, cv::COLOR_YUV2BGR_YUY2);
#else
        std::vector<uchar> jpeg_data(
            static_cast<uchar*>(buffers_[buf.index].data),
            static_cast<uchar*>(buffers_[buf.index].data) + buf.bytesused
        );
        frame_bgr = cv::imdecode(jpeg_data, cv::IMREAD_COLOR);
#endif
    }
    catch (const cv::Exception& e)
    {
        std::cerr << "\033[31m[Camera] 图像解码异常: " << e.what() << "\033[0m" << std::endl;
        gray_image = nullptr;
        rgb_image  = nullptr;
        ioctl(fd_, VIDIOC_QBUF, &buf);
        return -1;
    }

    if (ioctl(fd_, VIDIOC_QBUF, &buf) == -1)
    {
        std::cerr << "\033[31m[Camera] V4L2 QBUF 入队失败: " << strerror(errno) << "\033[0m" << std::endl;
    }

    if (frame_bgr.empty())
    {
        std::cerr << "\033[31m[Camera] 图像解码后为空\033[0m" << std::endl;
        gray_image = nullptr;
        rgb_image  = nullptr;
        return -1;
    }

    return 0;
}

//-------------------------------------------------------------------------------------------------------------------
// 阻塞式等待刷新图像帧
// 线程安全，仅采集并解码原始图像帧不做额外格式转换
// 返回: 0-获取图像成功  -1-获取图像失败/帧为空/未初始化
//-------------------------------------------------------------------------------------------------------------------
int8 Camera::wait_image_refresh()
{
    std::lock_guard<std::recursive_mutex> lock(mtx);

    if (!buf_exist_)
    {
        std::cerr << "\033[31m[Camera] 摄像头未初始化，无法获取图像帧！\033[0m" << std::endl;
        return -1;
    }

    return fetch_frame_locked();
}

//====================================================================================================================
// 一次采集完成灰度+彩色转换（锁仅覆盖 DQBUF→QBUF，转换在锁外完成）
// fetch_frame_locked (DQBUF→解码→QBUF) → clone frame_bgr → 锁外 resize + 灰度 + BGR565
// 返回值（位掩码）:
//   -1 = 摄像头未初始化或取帧失败
//    1 = 仅灰度转换成功 (gray_out 有效)
//    2 = 仅 BGR565 转换成功 (rgb_out 有效)
//    3 = 全部成功 (gray_out + rgb_out 均有效)
// 调用方应检查返回值而非仅检查指针，以区分"部分失败"与"全部成功"
//====================================================================================================================
int8 Camera::capture_and_convert(uint8_t **gray_out, uint16_t **rgb_out)
{
    cv::Mat bgr_copy;
    {
        std::lock_guard<std::recursive_mutex> lock(mtx);

        if (!buf_exist_)
        {
            std::cerr << "\033[31m[Camera] 摄像头未初始化！\033[0m" << std::endl;
            *gray_out = nullptr;
            *rgb_out  = nullptr;
            return -1;
        }

        if (fetch_frame_locked() != 0)
        {
            gray_image = nullptr;
            rgb_image  = nullptr;
            *gray_out  = nullptr;
            *rgb_out   = nullptr;
            return -1;
        }

        // clone 后即可释放锁，后续转换不阻塞其他线程访问 frame_bgr
        bgr_copy = frame_bgr.clone();
    }

    // ---- 以下在锁外执行，不阻塞 get_frame_bgr / save_current_frame_jpg / get_frame_bgr_copy ----

    int8 result = 0;

    // 灰度：先 Resize 再 cvtColor（只处理 160×120=19200 像素，原 320×240 的 25%）
    try
    {
        cv::resize(bgr_copy, frame_resized, cv::Size(CAMERA_WIDTH / 2, CAMERA_HEIGHT / 2));
        cv::cvtColor(frame_resized, frame_gray, cv::COLOR_BGR2GRAY);
        gray_image = reinterpret_cast<uint8_t*>(frame_gray.ptr(0));
        *gray_out  = gray_image;
        result |= 1;
    }
    catch (const cv::Exception& e)
    {
        std::cerr << "\033[31m[Camera] 灰度转换异常: " << e.what() << "\033[0m" << std::endl;
        gray_image = nullptr;
        *gray_out  = nullptr;
    }

    // BGR565 彩色转换
    try
    {
        cv::cvtColor(bgr_copy, frame_rgb, cv::COLOR_BGR2BGR565);
        rgb_image = reinterpret_cast<uint16_t*>(frame_rgb.ptr(0));
        *rgb_out  = rgb_image;
        result |= 2;
    }
    catch (const cv::Exception& e)
    {
        std::cerr << "\033[31m[Camera] BGR565转换异常: " << e.what() << "\033[0m" << std::endl;
        rgb_image = nullptr;
        *rgb_out  = nullptr;
    }

    return result;
}

//====================================================================================================================
// 获取摄像头当前的打开状态
// 线程安全，非阻塞快速查询
//====================================================================================================================
bool Camera::is_opened() const
{
    // 确保在查询摄像头状态时线程安全
    std::lock_guard<std::recursive_mutex> lock(mtx);
    return fd_ >= 0;
}

//====================================================================================================================
// 设置自动曝光模式（V4L2_CID_EXPOSURE_AUTO）
// 线程安全，设置成功后同步更新内部 exposure_type 状态标志
// 返回: 0-设置成功  -1-设置失败/摄像头未打开
//====================================================================================================================
int8 Camera::set_auto_exposure(int32_t auto_exposure_mode)
{
    // 确保在设置自动曝光模式时线程安全
    std::lock_guard<std::recursive_mutex> lock(mtx);

    if (fd_ < 0)
    {
        std::cerr << "\033[31m[Camera] 摄像头未打开，无法设置自动曝光模式！\033[0m\n" << std::endl;
        return -1;
    }

    struct v4l2_control ctrl = {};
    ctrl.id    = V4L2_CID_EXPOSURE_AUTO;
    ctrl.value = auto_exposure_mode;  // 原始值(3=自动,1=手动), 匹配原 OpenCV cap.set 行为

    if (ioctl(fd_, VIDIOC_S_CTRL, &ctrl) == -1)
    {
        // 尝试 V4L2 标准值 (0=自动, 1=手动) — 部分摄像头使用此定义
        ctrl.value = (auto_exposure_mode == static_cast<int32_t>(UVC_AUTO_EXPOSURE_ENABLE))
                     ? V4L2_EXPOSURE_AUTO   // 0
                     : V4L2_EXPOSURE_MANUAL; // 1

        if (ioctl(fd_, VIDIOC_S_CTRL, &ctrl) == -1)
        {
            std::cerr << "\033[31m[Camera] V4L2 设置自动曝光模式失败（摄像头可能不支持此控制）！\033[0m\n" << std::endl;
            return -1;
        }
    }

    // 同步更新内部状态标志
    exposure_type = static_cast<uvc_exposure_type_enum>(auto_exposure_mode);
    return 0;
}

//====================================================================================================================
// 设置手动曝光值（V4L2_CID_EXPOSURE_ABSOLUTE）
// 线程安全，仅在手动曝光模式下生效
// 返回: 0-设置成功  -1-设置失败/摄像头未打开/处于自动曝光模式
//====================================================================================================================
int8 Camera::set_exposure_value(int32_t exposure_value)
{
    // 确保在设置曝光值时线程安全
    std::lock_guard<std::recursive_mutex> lock(mtx);

    if (fd_ < 0)
    {
        std::cerr << "\033[31m[Camera] 摄像头未打开，无法设置曝光值！\033[0m\n" << std::endl;
        return -1;
    }

    // 检查是否为自动曝光模式
    struct v4l2_control get_ctrl = {};
    get_ctrl.id = V4L2_CID_EXPOSURE_AUTO;
    if (ioctl(fd_, VIDIOC_G_CTRL, &get_ctrl) == 0)
    {
        if (get_ctrl.value == V4L2_EXPOSURE_AUTO)
        {
            std::cerr << "\033[31m[Camera] 当前为自动曝光模式，无法设置固定曝光值！\033[0m\n"
                      << "\033[31m[Camera] 请先调用 set_auto_exposure(UVC_AUTO_EXPOSURE_DISABLE) 切换为手动模式。\033[0m\n" << std::endl;
            return -1;
        }
    }

    // 设置曝光值
    struct v4l2_control ctrl = {};
    ctrl.id    = V4L2_CID_EXPOSURE_ABSOLUTE;
    ctrl.value = exposure_value;

    if (ioctl(fd_, VIDIOC_S_CTRL, &ctrl) == -1)
    {
        std::cerr << "\033[31m[Camera] V4L2 设置曝光值失败！\033[0m\n" << std::endl;
        return -1;
    }

    return 0;
}

//====================================================================================================================
// 获取当前自动曝光模式（V4L2_CID_EXPOSURE_AUTO）
// 线程安全
// 返回: double 当前自动曝光模式值（-1.0=获取失败/摄像头未打开）
//====================================================================================================================
double Camera::get_auto_exposure_mode()
{
    // 确保在获取自动曝光模式时线程安全
    std::lock_guard<std::recursive_mutex> lock(mtx);

    if (fd_ < 0)
    {
        std::cerr << "\033[31m[Camera] 摄像头未打开，无法获取自动曝光模式！\033[0m\n" << std::endl;
        return -1.0;
    }

    struct v4l2_control ctrl = {};
    ctrl.id = V4L2_CID_EXPOSURE_AUTO;

    if (ioctl(fd_, VIDIOC_G_CTRL, &ctrl) == -1)
    {
        std::cerr << "\033[31m[Camera] V4L2 读取自动曝光模式失败\033[0m\n" << std::endl;
        return -1.0;
    }

    return static_cast<double>(ctrl.value);
}

//====================================================================================================================
// 获取当前曝光值（V4L2_CID_EXPOSURE_ABSOLUTE）
// 线程安全，手动模式下返回设置的曝光值，自动模式下返回摄像头自动调节的值
// 返回: double 当前曝光值（-1.0=获取失败/摄像头未打开）
//====================================================================================================================
double Camera::get_current_exposure()
{
    // 确保在获取当前曝光值时线程安全
    std::lock_guard<std::recursive_mutex> lock(mtx);

    if (fd_ < 0)
    {
        std::cerr << "\033[31m[Camera] 摄像头未打开，无法获取当前曝光值！\033[0m\n" << std::endl;
        return -1.0;
    }

    struct v4l2_control ctrl = {};
    ctrl.id = V4L2_CID_EXPOSURE_ABSOLUTE;

    if (ioctl(fd_, VIDIOC_G_CTRL, &ctrl) == -1)
    {
        std::cerr << "\033[31m[Camera] V4L2 读取曝光值失败\033[0m\n" << std::endl;
        return -1.0;
    }

    return static_cast<double>(ctrl.value);
}

//====================================================================================================================
// 获取BGR格式原始图像帧
// 返回 clone() 深拷贝，外部修改不会影响类内原始缓存
// 返回: cv::Mat 当前BGR原始图像帧的深拷贝副本（空Mat=无有效帧）
//====================================================================================================================
cv::Mat Camera::get_frame_bgr_copy() const
{
    // 确保在获取BGR格式原始图像帧时线程安全
    std::lock_guard<std::recursive_mutex> lock(mtx);
    // 检查是否有有效帧
    if (frame_bgr.empty())
    {
        return cv::Mat();  // 返回空 Mat
    }
    // 使用 clone() 返回真正的深拷贝，避免外部修改污染内部数据
    return frame_bgr.clone();
}

//====================================================================================================================
// 保存当前缓存帧为JPG图片
// 线程安全：锁内仅复制当前帧，锁外执行磁盘写入，避免长时间阻塞采图流程
// 参数: path-保存路径，nullptr/空字符串时自动保存到 /home/root/camera_时间戳.jpg
// 返回: 0-保存成功  -1-无有效帧/保存失败
//====================================================================================================================
int8 Camera::save_current_frame_jpg(const char *path, int quality)
{
    cv::Mat frame_to_save;
    {
        std::lock_guard<std::recursive_mutex> lock(mtx);
        if (frame_bgr.empty())
        {
            std::cerr << "\033[31m[Camera] 无有效图像帧，无法保存 JPG\033[0m" << std::endl;
            return -1;
        }
        frame_to_save = frame_bgr.clone();
    }

    const std::string save_path = (path != nullptr && path[0] != '\0') ? std::string(path) : build_default_jpg_path();
    const int clamped_quality = std::max(0, std::min(100, quality));
    std::vector<int> encode_params;
    encode_params.push_back(cv::IMWRITE_JPEG_QUALITY);
    encode_params.push_back(clamped_quality);

    try
    {
        if (!cv::imwrite(save_path, frame_to_save, encode_params))
        {
            std::cerr << "\033[31m[Camera] 保存 JPG 失败: " << save_path << "\033[0m" << std::endl;
            return -1;
        }
    }
    catch (const cv::Exception& e)
    {
        std::cerr << "\033[31m[Camera] 保存 JPG 异常: " << e.what()
                  << " 路径: " << save_path << "\033[0m" << std::endl;
        return -1;
    }

    std::cout << "\033[32m[Camera] JPG 已保存: " << save_path << "\033[0m" << std::endl;
    return 0;
}

//====================================================================================================================
// UVC摄像头初始化配置（V4L2 直接驱动）
// 步骤: open → VIDIOC_S_FMT(YUY2/MJPG) → VIDIOC_S_PARM(FPS)
//       → request_buffers(4) + mmap → VIDIOC_STREAMON → 自动曝光
// 返回: 0-初始化成功  -1-初始化失败
//====================================================================================================================
int8 Camera::init(const char *path)
{
    // 确保在初始化摄像头时线程安全
    std::lock_guard<std::recursive_mutex> lock(mtx);

    // 如果已经打开，先释放旧资源
    if (fd_ >= 0)
    {
        stop_capturing();
        destroy_buffers();
        close(fd_);
        fd_ = -1;
    }
    gray_image = nullptr;
    rgb_image  = nullptr;

    // 1. 打开设备
    fd_ = open(path, O_RDWR);
    if (fd_ < 0)
    {
        std::cerr << "\033[31m[Camera] 错误: 未找到 UVC 摄像头设备 (" << path << ")\033[0m\n" << std::endl;
        return -1;
    }
    std::cout << "\033[32m[Camera] 成功打开 UVC 摄像头设备 (" << path << ")。\033[0m\n" << std::endl;

    // 2. 设置采集格式 (YUY2 或 MJPG)
    struct v4l2_format fmt = {};
    fmt.type                = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    fmt.fmt.pix.width       = CAMERA_WIDTH;
    fmt.fmt.pix.height      = CAMERA_HEIGHT;
    fmt.fmt.pix.field       = V4L2_FIELD_ANY;
#if (0 == CAMERA_USE_MJPG)
    fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_YUYV;
#else
    fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_MJPEG;
#endif

    if (ioctl(fd_, VIDIOC_S_FMT, &fmt) == -1)
    {
        std::cerr << "\033[31m[Camera] 错误: 设置采集格式失败\033[0m" << std::endl;
        close(fd_); fd_ = -1;
        return -1;
    }

    // 3. 设置帧率
    struct v4l2_streamparm parm = {};
    parm.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    parm.parm.capture.timeperframe.numerator   = 1;
    parm.parm.capture.timeperframe.denominator = CAMERA_FPS;

    if (ioctl(fd_, VIDIOC_S_PARM, &parm) == -1)
    {
        std::cerr << "\033[32m[Camera] 警告: 设置帧率失败（期望 " << CAMERA_FPS << " FPS）" << std::endl;
    }

    // 4. 读取实际分辨率
    struct v4l2_format get_fmt = {};
    get_fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (ioctl(fd_, VIDIOC_G_FMT, &get_fmt) == 0)
    {
        double actual_width  = get_fmt.fmt.pix.width;
        double actual_height = get_fmt.fmt.pix.height;
        uint32_t actual_fourcc = get_fmt.fmt.pix.pixelformat;

        char fourcc_str[5] = {
            (char)( actual_fourcc       & 0xFF),
            (char)((actual_fourcc >>  8) & 0xFF),
            (char)((actual_fourcc >> 16) & 0xFF),
            (char)((actual_fourcc >> 24) & 0xFF),
            '\0'
        };
        std::cout << "\033[32m[Camera] 实际分辨率: " << actual_width << " x " << actual_height
                  << ", 像素格式: " << fourcc_str << "\033[0m" << std::endl;

        // 校验实际格式是否与请求一致
        uint32_t requested_fourcc;
#if (0 == CAMERA_USE_MJPG)
        requested_fourcc = V4L2_PIX_FMT_YUYV;
#else
        requested_fourcc = V4L2_PIX_FMT_MJPEG;
#endif
        if (actual_fourcc != requested_fourcc)
        {
            std::cerr << "\033[31m[Camera] 警告: 像素格式不匹配! 请求="
                      << ((requested_fourcc >> 24) & 0xFF ? (char)(requested_fourcc & 0xFF) : '?')
                      << " 实际=" << fourcc_str
                      << "  图像可能损坏!\033[0m" << std::endl;
            std::cerr << "\033[31m[Camera] 请将 CAMERA_USE_MJPG 改为 1 尝试 MJPG 模式\033[0m" << std::endl;
        }
    }

    // 5. 读取实际帧率
    struct v4l2_streamparm get_parm = {};
    get_parm.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (ioctl(fd_, VIDIOC_G_PARM, &get_parm) == 0)
    {
        double actual_fps = static_cast<double>(get_parm.parm.capture.timeperframe.denominator)
                          / static_cast<double>(get_parm.parm.capture.timeperframe.numerator);
        std::cout << "\033[32m[Camera] 实际帧率: " << actual_fps << " FPS" << std::endl;
    }

    // 6. 请求 mmap 缓冲区并开启采集
    if (request_buffers(4) < 0)
    {
        close(fd_); fd_ = -1;
        return -1;
    }

    if (start_capturing() < 0)
    {
        destroy_buffers();
        close(fd_); fd_ = -1;
        return -1;
    }

    // 7. 预热丢帧：UVC 启动后前几帧曝光不稳，丢弃避免影响识别
    std::cout << "\033[32m[Camera] 预热中，丢弃前 " << CAMERA_WARMUP_FRAMES << " 帧...\033[0m" << std::endl;
    for (int i = 0; i < CAMERA_WARMUP_FRAMES; i++)
    {
        if (wait_image_refresh() != 0)
        {
            std::cerr << "\033[31m[Camera] 警告: 预热第 " << (i + 1) << " 帧失败\033[0m" << std::endl;
        }
    }
    std::cout << "\033[32m[Camera] 预热完成\033[0m" << std::endl;

    // 8. 初始化时默认开启自动曝光
    // 使用 std::recursive_mutex 支持同一线程重入加锁，可以安全调用 set_auto_exposure()
    int8 ret = set_auto_exposure(CAMERA_DEFAULT_AUTO_EXPOSURE);
    if (ret != 0)
    {
        std::cerr << "\033[31m[Camera] 警告: 设置默认自动曝光模式失败\033[0m\n" << std::endl;
    }

    // 9. 画质默认参数：不强制检查返回值，部分摄像头可能不支持某些控制项
    // set_sharpness(CAMERA_DEFAULT_SHARPNESS);
    // set_gamma(CAMERA_DEFAULT_GAMMA);
    // set_contrast(CAMERA_DEFAULT_CONTRAST);
    // set_brightness(CAMERA_DEFAULT_BRIGHTNESS);

    // 10. 读取当前自动曝光模式
    double auto_exp_mode = get_auto_exposure_mode();
    std::cout << "\033[32m[Camera] 当前自动曝光模式: " << auto_exp_mode << std::endl;
    return 0;
}

//====================================================================================================================
// 获取当前曝光模式枚举值
// 线程安全，返回内部同步的状态标志
//====================================================================================================================
uvc_exposure_type_enum Camera::get_exposure_type() const
{
    // 确保在获取当前曝光模式时线程安全
    std::lock_guard<std::recursive_mutex> lock(mtx);
    return exposure_type;
}

//====================================================================================================================
// 画质控制（V4L2 直接控制）
//====================================================================================================================

//-------------------------------------------------------------------------------------------------------------------
// 设置摄像头锐度（V4L2_CID_SHARPNESS）
// 参数: value - 锐度值，通常范围 0~5，值越大边缘越锐利
// 返回: 0=设置成功  -1=摄像头未打开/不支持此控制项
//-------------------------------------------------------------------------------------------------------------------
int8 Camera::set_sharpness(int32_t value)
{
    std::lock_guard<std::recursive_mutex> lock(mtx);
    if (fd_ < 0)
    {
        std::cerr << "\033[31m[Camera] 摄像头未打开，无法设置锐度！\033[0m" << std::endl;
        return -1;
    }
    if (set_v4l2_ctrl(V4L2_CID_SHARPNESS, value) < 0)
    {
        std::cerr << "\033[31m[Camera] 当前摄像头不支持锐度控制 (V4L2_CID_SHARPNESS)\033[0m" << std::endl;
        return -1;
    }
    std::cout << "\033[32m[Camera] 锐度已设置: " << value << "\033[0m" << std::endl;
    return 0;
}

//-------------------------------------------------------------------------------------------------------------------
// 设置摄像头伽马值（V4L2_CID_GAMMA）
// 参数: value - 伽马值，通常 100=标准，<100 暗部更深（适合深色物体识别），>100 暗部变亮
// 返回: 0=设置成功  -1=摄像头未打开/不支持此控制项
//-------------------------------------------------------------------------------------------------------------------
int8 Camera::set_gamma(int32_t value)
{
    std::lock_guard<std::recursive_mutex> lock(mtx);
    if (fd_ < 0)
    {
        std::cerr << "\033[31m[Camera] 摄像头未打开，无法设置伽马！\033[0m" << std::endl;
        return -1;
    }
    if (set_v4l2_ctrl(V4L2_CID_GAMMA, value) < 0)
    {
        std::cerr << "\033[31m[Camera] 当前摄像头不支持伽马控制 (V4L2_CID_GAMMA)\033[0m" << std::endl;
        return -1;
    }
    std::cout << "\033[32m[Camera] 伽马已设置: " << value << "\033[0m" << std::endl;
    return 0;
}

//-------------------------------------------------------------------------------------------------------------------
// 设置摄像头对比度（V4L2_CID_CONTRAST）
// 参数: value - 对比度值，通常范围 0~64，提高让黑色更黑白色更白
// 返回: 0=设置成功  -1=摄像头未打开/不支持此控制项
//-------------------------------------------------------------------------------------------------------------------
int8 Camera::set_contrast(int32_t value)
{
    std::lock_guard<std::recursive_mutex> lock(mtx);
    if (fd_ < 0)
    {
        std::cerr << "\033[31m[Camera] 摄像头未打开，无法设置对比度！\033[0m" << std::endl;
        return -1;
    }
    if (set_v4l2_ctrl(V4L2_CID_CONTRAST, value) < 0)
    {
        std::cerr << "\033[31m[Camera] 当前摄像头不支持对比度控制 (V4L2_CID_CONTRAST)\033[0m" << std::endl;
        return -1;
    }
    std::cout << "\033[32m[Camera] 对比度已设置: " << value << "\033[0m" << std::endl;
    return 0;
}

//-------------------------------------------------------------------------------------------------------------------
// 设置摄像头亮度（V4L2_CID_BRIGHTNESS）
// 参数: value - 亮度值，通常范围 -64~64，负值降低亮度（让画面更暗）
// 返回: 0=设置成功  -1=摄像头未打开/不支持此控制项
//-------------------------------------------------------------------------------------------------------------------
int8 Camera::set_brightness(int32_t value)
{
    std::lock_guard<std::recursive_mutex> lock(mtx);
    if (fd_ < 0)
    {
        std::cerr << "\033[31m[Camera] 摄像头未打开，无法设置亮度！\033[0m" << std::endl;
        return -1;
    }
    if (set_v4l2_ctrl(V4L2_CID_BRIGHTNESS, value) < 0)
    {
        std::cerr << "\033[31m[Camera] 当前摄像头不支持亮度控制 (V4L2_CID_BRIGHTNESS)\033[0m" << std::endl;
        return -1;
    }
    std::cout << "\033[32m[Camera] 亮度已设置: " << value << "\033[0m" << std::endl;
    return 0;
}

//-------------------------------------------------------------------------------------------------------------------
// 获取 BGR 格式图像（绕过 BGR565 精度损失）
// 返回 frame_bgr 的深拷贝，数据类型 CV_8UC3，每个通道 8bit，可直接用于模型推理
// 返回: 0=成功  -1=无有效帧
// 使用示例:
//   cv::Mat bgr;
//   if (camera.get_frame_bgr(bgr) == 0) {
//       model.process(bgr);  // 直接使用，无需 BGR565→BGR 转换
//   }
//-------------------------------------------------------------------------------------------------------------------
int8 Camera::get_frame_bgr(cv::Mat& bgr)
{
    std::lock_guard<std::recursive_mutex> lock(mtx);
    if (frame_bgr.empty())
    {
        std::cerr << "\033[31m[Camera] 无有效图像帧，无法获取 BGR 图像\033[0m" << std::endl;
        return -1;
    }
    bgr = frame_bgr.clone();
    return 0;
}

//====================================================================================================================
// 【调试用】对比 BGR ↔ BGR565 精度损失
// 保存三张图: 原始BGR / BGR565来回转换 / 差值热力图
//====================================================================================================================
int8 Camera::compare_bgr565_loss(const char *save_dir) const
{
    cv::Mat bgr_full;
    {
        std::lock_guard<std::recursive_mutex> lock(mtx);
        if (frame_bgr.empty())
        {
            std::cerr << "\033[31m[Camera] 无有效图像帧，无法对比 BGR565 精度损失\033[0m" << std::endl;
            return -1;
        }
        bgr_full = frame_bgr.clone();
    }

    // ---- 以下在锁外执行：计算 + 落盘不阻塞采图线程 ----

    // 1. 模拟当前模型路径: BGR → BGR565 → BGR
    cv::Mat bgr565, bgr_roundtrip;
    cv::cvtColor(bgr_full, bgr565, cv::COLOR_BGR2BGR565);
    cv::cvtColor(bgr565, bgr_roundtrip, cv::COLOR_BGR5652BGR);

    // 2. 计算差值热力图 (放大 10 倍，肉眼可见)
    cv::Mat diff;
    cv::absdiff(bgr_full, bgr_roundtrip, diff);
    cv::Mat diff_heat;
    diff.convertTo(diff_heat, CV_8UC3, 10.0);

    // 3. 保存
    std::string dir(save_dir);
    std::string p1 = dir + "/camera_bgr.png";
    std::string p2 = dir + "/camera_bgr565.png";
    std::string p3 = dir + "/camera_diff.png";

    cv::imwrite(p1, bgr_full);
    cv::imwrite(p2, bgr_roundtrip);
    cv::imwrite(p3, diff_heat);

    // 4. 量化统计
    cv::Scalar mean_err = cv::mean(diff);
    double total_err = (mean_err[0] + mean_err[1] + mean_err[2]) / 3.0;

    cv::Mat sqr_diff;
    cv::absdiff(bgr_full, bgr_roundtrip, sqr_diff);
    sqr_diff = sqr_diff.mul(sqr_diff);
    cv::Scalar mse_scalar = cv::mean(sqr_diff);
    double mse = (mse_scalar[0] + mse_scalar[1] + mse_scalar[2]) / 3.0;
    double psnr = (mse > 0.0) ? (10.0 * std::log10(255.0 * 255.0 / mse)) : 99.0;

    std::cout << "\033[32m[Camera] ====== BGR565 精度损失对比 ======\033[0m" << std::endl;
    std::cout << "\033[32m[Camera] 原始 BGR   → " << p1 << "\033[0m" << std::endl;
    std::cout << "\033[32m[Camera] BGR565往返 → " << p2 << "\033[0m" << std::endl;
    std::cout << "\033[32m[Camera] 差值热力图 → " << p3 << " (越亮=损失越大)\033[0m" << std::endl;
    std::cout << "\033[32m[Camera] 平均像素误差: " << total_err << " (0~255, 越小越好)\033[0m" << std::endl;
    std::cout << "\033[32m[Camera] PSNR: " << psnr << " dB (越高越好, 无损=∞)\033[0m" << std::endl;
    std::cout << "\033[32m[Camera] BGR565 精度: R=5bit G=6bit B=5bit (vs 原始 8bit/通道)\033[0m" << std::endl;

    return 0;
}
