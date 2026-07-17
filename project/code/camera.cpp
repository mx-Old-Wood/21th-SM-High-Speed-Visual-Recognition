#include "camera.h"
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <ctime>
#include <chrono>
#include <vector>
#include <cstring>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

Camera camera; // 摄像头全局对象
uint16_t* rgb_image_ptr = nullptr;  // 定义RGB图像数据指针，用于存放摄像头采集到的RGB图像首地址
uint8_t* gray_image_ptr = nullptr;  // 灰度图像数据指针，指向摄像头采集到的灰度图像缓冲区首地址

static std::string build_default_jpg_path()
{
    auto now = std::chrono::system_clock::now();
    std::time_t time = std::chrono::system_clock::to_time_t(now);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;

    std::tm time_info = {};
#if defined(_WIN32)
    localtime_s(&time_info, &time);
#else
    localtime_r(&time, &time_info);
#endif

    const int ms_val = static_cast<int>(ms.count());
    char path_buffer[160] = {0};
    std::snprintf(path_buffer,
                  sizeof(path_buffer), CAMERA_JPG_SAVE_DIR "/camera_%04d%02d%02d_%02d%02d%02d_%03d.jpg",
                  time_info.tm_year + 1900, time_info.tm_mon + 1, time_info.tm_mday,
                  time_info.tm_hour, time_info.tm_min, time_info.tm_sec, ms_val);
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
// 回滚 request_buffers() 中已经 mmap 的缓冲区
//-------------------------------------------------------------------------------------------------------------------
void Camera::rollback_buffers(size_t mapped_count)
{
    mapped_count = std::min(mapped_count, buffers_.size());
    for (size_t j = 0; j < mapped_count; j++)
    {
        if (buffers_[j].data != nullptr && buffers_[j].data != MAP_FAILED)
        {
            munmap(buffers_[j].data, buffers_[j].size);
            buffers_[j].data = nullptr;
            buffers_[j].size = 0;
        }
    }
    buffers_.clear();
    buf_exist_ = false;
}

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
            rollback_buffers(i);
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
            rollback_buffers(i + 1);
            return -1;
        }

        // 初始入队，将缓冲区交给驱动填充
        if (ioctl(fd_, VIDIOC_QBUF, &buf) == -1)
        {
            std::cerr << "\033[31m[Camera] 初始入队 V4L2 缓冲区失败 (index=" << i << ")\033[0m" << std::endl;
            rollback_buffers(i + 1);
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


//====================================================================================================================
// 公有接口 — 初始化与采集
//====================================================================================================================

//-------------------------------------------------------------------------------------------------------------------
// 等待 V4L2 帧可读，避免 VIDIOC_DQBUF 在摄像头异常时永久阻塞
// 调用前需持有 mtx 锁；成功返回 0，失败/超时返回 -1
//-------------------------------------------------------------------------------------------------------------------
int Camera::wait_frame_ready_locked(int timeout_ms)
{
    if (fd_ < 0)
    {
        return -1;
    }

    struct pollfd pfd = {};
    pfd.fd = fd_;
    pfd.events = POLLIN | POLLPRI;

    while (true)
    {
        int ret = poll(&pfd, 1, timeout_ms);
        if (ret > 0)
        {
            if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL))
            {
                std::cerr << "\033[31m[Camera] V4L2 poll 异常: revents=" << pfd.revents << "\033[0m" << std::endl;
                return -1;
            }
            if (pfd.revents & (POLLIN | POLLPRI))
            {
                return 0;
            }
            std::cerr << "\033[31m[Camera] V4L2 poll 返回未知事件: revents=" << pfd.revents << "\033[0m" << std::endl;
            return -1;
        }

        if (ret == 0)
        {
            std::cerr << "\033[31m[Camera] 等待图像帧超时 (" << timeout_ms << " ms)\033[0m" << std::endl;
            return -1;
        }

        if (errno == EINTR)
        {
            continue;
        }

        std::cerr << "\033[31m[Camera] V4L2 poll 失败: " << strerror(errno) << "\033[0m" << std::endl;
        return -1;
    }
}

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

    if (wait_frame_ready_locked(CAMERA_DQBUF_TIMEOUT_MS) != 0)
    {
        return -1;
    }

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
        cv::Mat jpeg_buf(1, static_cast<int>(buf.bytesused), CV_8UC1, buffers_[buf.index].data);
        frame_bgr = cv::imdecode(jpeg_buf, cv::IMREAD_COLOR);
#endif
    }
    catch (const cv::Exception& e)
    {
        std::cerr << "\033[31m[Camera] 图像解码异常: " << e.what() << "\033[0m" << std::endl;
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

    // ---- 以下在锁外执行，不阻塞 get_frame_bgr / save_current_frame_jpg ----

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
//       → request_buffers(4) + mmap → VIDIOC_STREAMON → 预热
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
    fd_ = open(path, O_RDWR | O_NONBLOCK);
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
    return 0;
}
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
