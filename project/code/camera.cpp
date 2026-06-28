#include "camera.h"
#include <cmath>
#include <cstdio>
#include <ctime>

Camera camera; // 摄像头全局对象
uint16_t* rgb_image_ptr = nullptr;  // 定义RGB图像数据指针，用于存放摄像头采集到的RGB图像首地址
uint8_t* gray_image_ptr = nullptr;  // 灰度图像数据指针，指向摄像头采集到的灰度图像缓冲区首地址

static std::string build_default_jpg_path()
{
    std::time_t now = std::time(nullptr);
    std::tm time_info = {};
#if defined(_WIN32)
    localtime_s(&time_info, &now);
#else
    localtime_r(&now, &time_info);
#endif
    char path_buffer[128] = {0};
    std::snprintf(path_buffer, sizeof(path_buffer), CAMERA_JPG_SAVE_DIR "/camera_%04d%02d%02d_%02d%02d%02d.jpg",
                  time_info.tm_year + 1900, time_info.tm_mon + 1, time_info.tm_mday, time_info.tm_hour, time_info.tm_min, time_info.tm_sec);
    return std::string(path_buffer);
}

//-------------------------------------------------------------------------------------------------------------------
// 构造函数，初始化成员变量
//-------------------------------------------------------------------------------------------------------------------
Camera::Camera()
    : gray_image(nullptr)
    , rgb_image(nullptr)
    , exposure_type(UVC_AUTO_EXPOSURE_ENABLE)
{
}

//-------------------------------------------------------------------------------------------------------------------
// 析构函数，释放摄像头资源
//-------------------------------------------------------------------------------------------------------------------
Camera::~Camera()
{
    std::lock_guard<std::recursive_mutex> lock(mtx);
    if (cap.isOpened())
    {
        cap.release();
    }
    gray_image = nullptr;
    rgb_image = nullptr;
}

//-------------------------------------------------------------------------------------------------------------------
// 阻塞式等待刷新图像帧
// 线程安全，仅采集原始图像帧不做格式转换
//-------------------------------------------------------------------------------------------------------------------
int8 Camera::wait_image_refresh()
{
    std::lock_guard<std::recursive_mutex> lock(mtx);
    if (!cap.isOpened())
    {
        std::cerr << "\033[31m[Camera] 摄像头未初始化，无法获取图像帧！\033[0m" << std::endl;
        return -1;
    }
    try
    {
        cap >> frame_mjpg;
        if (frame_mjpg.empty())
        {
            std::cerr << "\033[31m[Camera] 未获取到有效图像帧\033[0m" << std::endl;
            gray_image = nullptr;
            rgb_image = nullptr;
            return -1;
        }
    }
    catch (const cv::Exception& e)
    {
        std::cerr << "\033[31m[Camera] OpenCV 异常: " << e.what() << "\033[0m" << std::endl;
        gray_image = nullptr;
        rgb_image = nullptr;
        return -1;
    }
    return 0;
}

//====================================================================================================================
// 一次采集完成灰度+彩色转换
// 单次加锁完成：采集帧 + 灰度转换(resize至ROW×COL) + BGR565转换
//====================================================================================================================
int8 Camera::capture_and_convert(uint8_t **gray_out, uint16_t **rgb_out)
{
    std::lock_guard<std::recursive_mutex> lock(mtx);
    if (!cap.isOpened())
    {
        std::cerr << "\033[31m[Camera] 摄像头未初始化！\033[0m" << std::endl;
        *gray_out = nullptr;
        *rgb_out  = nullptr;
        return -1;
    }
    // 采集一帧
    try
    {
        cap >> frame_mjpg;
        if (frame_mjpg.empty())
        {
            std::cerr << "\033[31m[Camera] 未获取到有效图像帧\033[0m" << std::endl;
            gray_image = nullptr;
            rgb_image  = nullptr;
            *gray_out  = nullptr;
            *rgb_out   = nullptr;
            return -1;
        }
    }
    catch (const cv::Exception& e)
    {
        std::cerr << "\033[31m[Camera] OpenCV 异常: " << e.what() << "\033[0m" << std::endl;
        gray_image = nullptr;
        rgb_image  = nullptr;
        *gray_out  = nullptr;
        *rgb_out   = nullptr;
        return -1;
    }
    // 先 Resize BGR，再转灰度 —— cvtColor 只处理 160x120=19200 像素（原 320x240=76800 的 25%）
    try
    {
        cv::resize(frame_mjpg, frame_resized, cv::Size(CAMERA_WIDTH / 2, CAMERA_HEIGHT / 2));
        cv::cvtColor(frame_resized, frame_gray, cv::COLOR_BGR2GRAY);
        gray_image = reinterpret_cast<uint8_t*>(frame_gray.ptr(0));
        *gray_out  = gray_image;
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
        cv::cvtColor(frame_mjpg, frame_rgb, cv::COLOR_BGR2BGR565);
        rgb_image = reinterpret_cast<uint16_t*>(frame_rgb.ptr(0));
        *rgb_out  = rgb_image;
    }
    catch (const cv::Exception& e)
    {
        std::cerr << "\033[31m[Camera] BGR565转换异常: " << e.what() << "\033[0m" << std::endl;
        rgb_image = nullptr;
        *rgb_out  = nullptr;
    }
    return 0;
}

//-------------------------------------------------------------------------------------------------------------------
// 获取灰度图像数据指针
//-------------------------------------------------------------------------------------------------------------------
uint8_t* Camera::get_gray_image_ptr()
{
    std::lock_guard<std::recursive_mutex> lock(mtx);
    if (frame_mjpg.empty())
    {
        std::cerr << "\033[31m[Camera] 无有效图像帧，无法获取灰度图\033[0m" << std::endl;
        gray_image = nullptr;
        return nullptr;
    }
    try
    {
        cv::cvtColor(frame_mjpg, frame_gray, cv::COLOR_BGR2GRAY);
        cv::resize(frame_gray, frame_gray, cv::Size(CAMERA_WIDTH / 2, CAMERA_HEIGHT / 2));
        gray_image = reinterpret_cast<uint8_t*>(frame_gray.ptr(0));
    }
    catch (const cv::Exception& e)
    {
        std::cerr << "\033[31m[Camera] 灰度转换异常: " << e.what() << "\033[0m" << std::endl;
        gray_image = nullptr;
    }
    return gray_image;
}

//-------------------------------------------------------------------------------------------------------------------
// 获取BGR565彩色图像数据指针
//-------------------------------------------------------------------------------------------------------------------
uint16_t* Camera::get_rgb_image_ptr()
{
    std::lock_guard<std::recursive_mutex> lock(mtx);
    if (frame_mjpg.empty())
    {
        std::cerr << "\033[31m[Camera] 无有效图像帧，无法获取彩色图\033[0m" << std::endl;
        rgb_image = nullptr;
        return nullptr;
    }
    try
    {
        cv::cvtColor(frame_mjpg, frame_rgb, cv::COLOR_BGR2BGR565);
        rgb_image = reinterpret_cast<uint16_t*>(frame_rgb.ptr(0));
    }
    catch (const cv::Exception& e)
    {
        std::cerr << "\033[31m[Camera] BGR565转换异常: " << e.what() << "\033[0m" << std::endl;
        rgb_image = nullptr;
    }
    return rgb_image;
}

//-------------------------------------------------------------------------------------------------------------------
// 获取摄像头当前的打开状态
//-------------------------------------------------------------------------------------------------------------------
bool Camera::is_opened() const
{
    std::lock_guard<std::recursive_mutex> lock(mtx);
    return cap.isOpened();
}

//-------------------------------------------------------------------------------------------------------------------
// 设置自动曝光模式
//-------------------------------------------------------------------------------------------------------------------
int8 Camera::set_auto_exposure(int32_t auto_exposure_mode)
{
    std::lock_guard<std::recursive_mutex> lock(mtx);
    if (!cap.isOpened())
    {
        std::cerr << "\033[31m[Camera] 摄像头未打开，无法设置自动曝光模式！\033[0m" << std::endl;
        return -1;
    }
    try
    {
        bool set_result = cap.set(cv::CAP_PROP_AUTO_EXPOSURE, static_cast<double>(auto_exposure_mode));
        if (!set_result)
        {
            std::cerr << "\033[31m[Camera] 设置自动曝光模式失败！\033[0m" << std::endl;
            return -1;
        }
        exposure_type = static_cast<uvc_exposure_type_enum>(auto_exposure_mode);
    }
    catch (const cv::Exception& e)
    {
        std::cerr << "\033[31m[Camera] OpenCV 异常: " << e.what() << "\033[0m" << std::endl;
        return -1;
    }
    return 0;
}

//-------------------------------------------------------------------------------------------------------------------
// 设置手动曝光值（仅在手动曝光模式下生效）
//-------------------------------------------------------------------------------------------------------------------
int8 Camera::set_exposure_value(int32_t exposure_value)
{
    std::lock_guard<std::recursive_mutex> lock(mtx);
    if (!cap.isOpened())
    {
        std::cerr << "\033[31m[Camera] 摄像头未打开，无法设置曝光值！\033[0m" << std::endl;
        return -1;
    }
    double current_auto_mode = cap.get(cv::CAP_PROP_AUTO_EXPOSURE);
    const double EPSILON = 0.5;
    if (std::abs(current_auto_mode - static_cast<double>(UVC_AUTO_EXPOSURE_ENABLE)) < EPSILON)
    {
        std::cerr << "\033[31m[Camera] 当前为自动曝光模式，无法设置固定曝光值！\033[0m\n"
                  << "\033[31m[Camera] 请先调用 set_auto_exposure(UVC_AUTO_EXPOSURE_DISABLE) 切换为手动模式。\033[0m" << std::endl;
        return -1;
    }
    try
    {
        bool set_result = cap.set(cv::CAP_PROP_EXPOSURE, static_cast<double>(exposure_value));
        if (!set_result)
        {
            std::cerr << "\033[31m[Camera] 设置曝光值失败！\033[0m" << std::endl;
            return -1;
        }
    }
    catch (const cv::Exception& e)
    {
        std::cerr << "\033[31m[Camera] OpenCV 异常: " << e.what() << "\033[0m" << std::endl;
        return -1;
    }
    return 0;
}

//-------------------------------------------------------------------------------------------------------------------
// 获取当前自动曝光模式
//-------------------------------------------------------------------------------------------------------------------
double Camera::get_auto_exposure_mode()
{
    std::lock_guard<std::recursive_mutex> lock(mtx);
    if (!cap.isOpened())
    {
        std::cerr << "\033[31m[Camera] 摄像头未打开，无法获取自动曝光模式！\033[0m" << std::endl;
        return -1.0;
    }
    try
    {
        return cap.get(cv::CAP_PROP_AUTO_EXPOSURE);
    }
    catch (const cv::Exception& e)
    {
        std::cerr << "\033[31m[Camera] OpenCV 异常: " << e.what() << "\033[0m" << std::endl;
        return -1.0;
    }
}

//-------------------------------------------------------------------------------------------------------------------
// 获取当前曝光值
//-------------------------------------------------------------------------------------------------------------------
double Camera::get_current_exposure()
{
    std::lock_guard<std::recursive_mutex> lock(mtx);
    if (!cap.isOpened())
    {
        std::cerr << "\033[31m[Camera] 摄像头未打开，无法获取当前曝光值！\033[0m" << std::endl;
        return -1.0;
    }
    try
    {
        return cap.get(cv::CAP_PROP_EXPOSURE);
    }
    catch (const cv::Exception& e)
    {
        std::cerr << "\033[31m[Camera] OpenCV 异常: " << e.what() << "\033[0m" << std::endl;
        return -1.0;
    }
}

//-------------------------------------------------------------------------------------------------------------------
// 获取MJPG格式原始图像帧（深拷贝）
//-------------------------------------------------------------------------------------------------------------------
cv::Mat Camera::get_frame_mjpg() const
{
    std::lock_guard<std::recursive_mutex> lock(mtx);
    if (frame_mjpg.empty())
    {
        return cv::Mat();
    }
    return frame_mjpg.clone();
}

//-------------------------------------------------------------------------------------------------------------------
// 保存当前帧为JPG
//-------------------------------------------------------------------------------------------------------------------
int8 Camera::save_current_frame_jpg(const char *path, int16_t quality)
{
    cv::Mat frame_to_save;
    {
        std::lock_guard<std::recursive_mutex> lock(mtx);
        if (frame_mjpg.empty())
        {
            std::cerr << "\033[31m[Camera] 无有效图像帧，无法保存 JPG\033[0m" << std::endl;
            return -1;
        }
        frame_to_save = frame_mjpg.clone();
    }

    const std::string save_path = (path != nullptr && path[0] != '\0') ? std::string(path) : build_default_jpg_path();
    const int clamped_quality = std::max(0, std::min(100, static_cast<int>(quality)));
    std::vector<int> encode_params = {cv::IMWRITE_JPEG_QUALITY, clamped_quality};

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

//-------------------------------------------------------------------------------------------------------------------
// 获取 BGR 格式图像（绕过 BGR565 精度损失）
//-------------------------------------------------------------------------------------------------------------------
int8 Camera::get_frame_bgr(cv::Mat& bgr)
{
    std::lock_guard<std::recursive_mutex> lock(mtx);
    if (frame_mjpg.empty())
    {
        std::cerr << "\033[31m[Camera] 无有效图像帧，无法获取 BGR 图像\033[0m" << std::endl;
        return -1;
    }
    bgr = frame_mjpg.clone();
    return 0;
}

//-------------------------------------------------------------------------------------------------------------------
// UVC摄像头初始化配置（OpenCV VideoCapture）
//-------------------------------------------------------------------------------------------------------------------
int8 Camera::init(const char *path)
{
    std::lock_guard<std::recursive_mutex> lock(mtx);
    if (cap.isOpened())
    {
        cap.release();
        gray_image = nullptr;
        rgb_image = nullptr;
    }
    // 打开摄像头设备
    cap.open(path);
    if (!cap.isOpened())
    {
        std::cerr << "\033[31m[Camera] 错误: 未找到 UVC 摄像头设备 (" << path << ")\033[0m" << std::endl;
        return -1;
    }
    std::cout << "\033[32m[Camera] 成功打开 UVC 摄像头设备 (" << path << ")。\033[0m" << std::endl;

    // 设置采集格式
#if (0 == CAMERA_USE_MJPG)
    bool fourcc_ok = cap.set(cv::CAP_PROP_FOURCC, cv::VideoWriter::fourcc('Y', 'U', 'Y', '2'));
#else
    bool fourcc_ok = cap.set(cv::CAP_PROP_FOURCC, cv::VideoWriter::fourcc('M', 'J', 'P', 'G'));
#endif
    bool width_ok  = cap.set(cv::CAP_PROP_FRAME_WIDTH,  CAMERA_WIDTH);
    bool height_ok = cap.set(cv::CAP_PROP_FRAME_HEIGHT, CAMERA_HEIGHT);
    bool fps_ok    = cap.set(cv::CAP_PROP_FPS,          CAMERA_FPS);

    if (!width_ok || !height_ok)
        std::cerr << "\033[32m[Camera] 警告: 设置分辨率失败（期望 " << CAMERA_WIDTH << "x" << CAMERA_HEIGHT << "）" << std::endl;
    if (!fps_ok)
        std::cerr << "\033[32m[Camera] 警告: 设置帧率失败（期望 " << CAMERA_FPS << " FPS）" << std::endl;
    if (!fourcc_ok)
        std::cerr << "\033[32m[Camera] 警告: 设置 FOURCC 格式失败" << std::endl;

    // 读取实际值
    std::cout << "\033[32m[Camera] 实际分辨率: " << cap.get(cv::CAP_PROP_FRAME_WIDTH)
              << " x " << cap.get(cv::CAP_PROP_FRAME_HEIGHT) << "\033[0m" << std::endl;
    std::cout << "\033[32m[Camera] 实际帧率: " << cap.get(cv::CAP_PROP_FPS) << " FPS" << std::endl;

    // 默认开启自动曝光
    int8 ret = set_auto_exposure(CAMERA_DEFAULT_AUTO_EXPOSURE);
    if (ret != 0)
        std::cerr << "\033[31m[Camera] 警告: 设置默认自动曝光模式失败\033[0m" << std::endl;

    std::cout << "\033[32m[Camera] 当前自动曝光模式: " << cap.get(cv::CAP_PROP_AUTO_EXPOSURE) << std::endl;
    return 0;
}

//-------------------------------------------------------------------------------------------------------------------
// 获取当前曝光模式枚举值
//-------------------------------------------------------------------------------------------------------------------
uvc_exposure_type_enum Camera::get_exposure_type() const
{
    std::lock_guard<std::recursive_mutex> lock(mtx);
    return exposure_type;
}
