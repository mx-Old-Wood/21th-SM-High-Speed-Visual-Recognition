#include "upper_computer.h"
#include "zf_device_uvc.hpp"
#include "zf_driver_udp.hpp"
#include <vector>
#include <string>

//=================================================== UDP 上位机 =================================================

// 全局上位机句柄（upper_computer_initial 初始化后有效）
static upper_computer_t *global_upper_computer = nullptr;

float cur_speed = 0.0f, max_speed = 0.0f, min_speed = 0.0f;
// 前瞻控制行
int16_t bldc_l = 0, far_l = 0, near_l = 0;
// 前瞻偏差
float bldc_d = 0.0f, far_d = 0.0f, near_d = 0.0f;
// 道路状态
uint8_t long_straight = 0, short_straight = 0;
uint8_t left_cross = 0, right_cross = 0, front_cross = 0;
uint8_t left_round = 0, right_round = 0;
uint8_t slope = 0;
uint8_t obs_left = 0, obs_right = 0;
uint8_t zebra = 0;
// 起点
int16_t left_start_x = 0, left_start_y = 0;
uint8_t left_start_status = 0;
int16_t right_start_x = 0, right_start_y = 0;
uint8_t right_start_status = 0;
// 终点
int16_t left_end_x = 0, left_end_y = 0;
uint8_t left_end_status = 0;
int16_t right_end_x = 0, right_end_y = 0;
uint8_t right_end_status = 0;
// 拐点
int16_t left_ip_x = 0, left_ip_y = 0;
uint8_t left_ip_status = 0;
int16_t right_ip_x = 0, right_ip_y = 0;
uint8_t right_ip_status = 0;
// 行信息
int16_t end_line = 0, max_white_col = 0;
// 左边界
uint8_t left_boundary_status = 0;
float left_boundary_slope = 0.0f;
int16_t left_boundary_lat_dev = 0;
int16_t left_boundary_lon_dev = 0;
// 右边界
uint8_t right_boundary_status = 0;
float right_boundary_slope = 0.0f;
int16_t right_boundary_lat_dev = 0;
int16_t right_boundary_lon_dev = 0;

/**
 * @brief Base64 编码表
 * @note 用于将二进制数据编码为 Base64 字符串
 * @author YuYu
 */
static const char kBase64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

/**
 * @brief 上位机实例结构
 * @note 包含 UVC 设备、UDP 服务器、指令接收 socket 等
 * @author YuYu
 */
struct upper_computer
{
    zf_device_uvc   uvc;            // UVC 设备句柄
    zf_driver_udp   udp;            // 图像上传 socket（sendto）
    int             cmd_sock;       // 指令接收 socket（bind+recv）
    int8_t          uvc_ok;         // UVC 设备是否初始化成功
    int8_t          udp_ok;         // UDP 服务器是否初始化成功
    int8_t          cmd_sock_ok;    // 指令接收 socket 是否初始化成功
    uint32_t        frame_cnt;      // 已发送图像帧数
    // 自定义图像（UPPER_MODE_SELF 模式使用）
    const uint8_t  *custom_data;    // 图像数据指针
    int16_t         custom_w;       // 图像宽度
    int16_t         custom_h;       // 图像高度
};

/**
 * @brief Base64 编码函数
 * @param data 要编码的数据
 * @param len 数据长度
 * @return 编码后的字符串，调用者负责 free()
 * @note 将 data[0..len) 编码为 Base64 字符串，返回 malloc 分配的 C 字符串
 * @author YuYu
 */
static char *base64_encode(const unsigned char *data, size_t len)
{
    size_t out_len = ((len + 2) / 3) * 4;
    char *out = (char *)malloc(out_len + 1); // +1 for '\0'
    if (out == nullptr) 
    {
        return nullptr;
    }
    size_t j = 0;
    for (size_t i = 0; i < len; i += 3)
    {
        // 将 3 个字节转换为 4 个 Base64 字符
        unsigned a = data[i];
        unsigned b = (i + 1 < len) ? data[i + 1] : 0;
        unsigned c = (i + 2 < len) ? data[i + 2] : 0;
        // 4 个 Base64 字符对应 3 个输入字节
        out[j++] = kBase64[(a >> 2) & 0x3F];
        out[j++] = kBase64[((a << 4) | (b >> 4)) & 0x3F];
        out[j++] = (i + 1 < len) ? kBase64[((b << 2) | (c >> 6)) & 0x3F] : '=';
        out[j++] = (i + 2 < len) ? kBase64[c & 0x3F] : '=';
    }
    out[j] = '\0';
    return out;
}

/**
 * @brief 编码并发送图像帧
 * @param upper 上位机实例
 * @param img 要编码的图像
 * @return 0 成功 -1 失败
 * @note JPEG 编码 → Base64 → JSON → UDP 发送（内部函数）
 * @author YuYu
 */
static int8_t encode_and_send(upper_computer_t *upper, const cv::Mat &img)
{
    // 编码图像为 JPEG 格式
    std::vector<uchar> jpeg_buf;
    cv::imencode(".jpg", img, jpeg_buf, std::vector<int>{cv::IMWRITE_JPEG_QUALITY, 70});
    // 编码 JPEG 图像为 Base64 字符串
    char *b64 = base64_encode(jpeg_buf.data(), jpeg_buf.size());
    if (b64 == nullptr)
    {
        printf("[upper] base64_encode malloc failed\n");
        return -1;
    }
    // 拼装 JSON 字符串
    size_t b64_len  = strlen(b64);
    size_t json_len = b64_len + 32;  // "{\"image\":\"" + "\"}" + '\0'
    char *json = (char *)malloc(json_len);
    if (json == nullptr)
    {
        printf("[upper] json malloc failed\n");
        free(b64);
        return -1;
    }
    int written = snprintf(json, json_len, "{\"image\":\"%s\"}", b64);
    // UDP 发送 JSON 字符串
    uint32 sent = upper->udp.send_data((const uint8 *)json, (uint32)strlen(json));
    // 检查发送是否成功
    if (sent != (uint32)strlen(json))
    {
        printf("[upper] send failed! jpeg=%zu b64=%zu json=%d sent=%u\n",
               jpeg_buf.size(), b64_len, written, sent);
        free(json);
        free(b64);
        return -1;
    }
    // 释放内存
    free(json);
    free(b64);
    return 0;
}

extern "C" {

/**
 * @brief 初始化上位机
 * @note 仅初始化 UDP 发送套接字，不打开 UVC（图像由 Camera 类提供，避免抢占 /dev/video0）
 * @author YuYu
 */
int8_t upper_computer_initial(void)
{
    global_upper_computer = upper_computer_create();
    if (global_upper_computer == nullptr)
    {
        printf("[upper] create failed\n");
        return -1;
    }
    // UDP 发送 socket
    if (global_upper_computer->udp.init("172.21.166.249", 8080) != 0)
    {
        printf("[upper] udp send socket init failed\n");
        upper_computer_destroy(global_upper_computer);
        global_upper_computer = nullptr;
        return -1;
    }
    global_upper_computer->udp_ok = 1;
    printf("[upper] udp send socket ok, target: 172.21.166.249:8080\n");
    // 指令接收 socket
    global_upper_computer->cmd_sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (global_upper_computer->cmd_sock < 0)
    {
        printf("[upper] cmd socket create failed, errno=%d\n", errno);
    }
    else
    {
        sockaddr_in local_addr;
        memset(&local_addr, 0, sizeof(local_addr));
        local_addr.sin_family = AF_INET;
        local_addr.sin_addr.s_addr = INADDR_ANY;
        local_addr.sin_port = htons(8080);
        if (bind(global_upper_computer->cmd_sock, (sockaddr *)&local_addr, sizeof(local_addr)) < 0)
        {
            printf("[upper] cmd socket bind :8080 failed, errno=%d\n", errno);
            close(global_upper_computer->cmd_sock);
            global_upper_computer->cmd_sock = -1;
        }
        else
        {
            global_upper_computer->cmd_sock_ok = 1;
            printf("[upper] cmd socket ok, listening on :8080\n");
        }
    }
    printf("[upper] init done (udp_send=%d cmd_recv=%d)\n", global_upper_computer->udp_ok, global_upper_computer->cmd_sock_ok);
    return 0;
}

/**
 * @brief 创建上位机实例
 * @return 上位机实例指针，调用者负责 free()
 * @note 分配内存，初始化 UVC 设备、UDP 服务器、指令接收 socket 等
 * @author YuYu
 */
upper_computer_t *upper_computer_create(void)
{
    // 分配内存
    upper_computer_t *upper = new upper_computer_t;
    if (upper == nullptr) 
    {
        return nullptr;
    }
    // 初始化成员变量
    upper->uvc_ok      = 0;
    upper->udp_ok      = 0;
    upper->cmd_sock_ok = 0;
    upper->frame_cnt   = 0;
    upper->cmd_sock    = -1;
    upper->custom_data = nullptr;
    upper->custom_w    = 0;
    upper->custom_h    = 0;
    return upper;
}

/**
 * @brief 销毁上位机实例
 * @param upper 上位机实例指针
 * @note 释放内存，关闭 socket，关闭 UVC 设备
 * @author YuYu
 */
void upper_computer_destroy(upper_computer_t *upper)
{
    // 关闭指令接收 socket
    if (upper != nullptr)
    {
        // 关闭指令接收 socket
        if (upper->cmd_sock >= 0)
        {
            close(upper->cmd_sock);
        }
        // 释放内存
        delete upper;
    }
}

/**
 * @brief 发送一帧图像/数据
 * @param upper 上位机实例指针
 * @param width 图像宽度
 * @param height 图像高度
 * @param mode 图像模式（UPPER_MODE_GRAY 或 UPPER_MODE_COLOR）
 * @return 0 成功 -1 失败
 * @note 等待新帧，缩放（如需要），编码并发送
 * @author YuYu
 */
int8_t upper_computer_send_one_frame(upper_computer_t *upper, int16_t width, int16_t height, upper_img_mode_t mode)
{
    if (upper == nullptr || !upper->udp_ok)
    {
        return -1;
    }
    cv::Mat resized;
    // 自定义图像模式：直接使用预设的 uint8_t* 缓冲区
    if (mode == UPPER_MODE_SELF)
    {
        if (upper->custom_data == nullptr)
        {
            printf("[upper] custom_data is NULL, call upper_computer_set_custom_image first\n");
            return -1;
        }
        // 包装为单通道灰度 Mat
        cv::Mat src(upper->custom_h, upper->custom_w, CV_8UC1, (void *)upper->custom_data);
        if (width != upper->custom_w || height != upper->custom_h)
            cv::resize(src, resized, cv::Size(width, height));
        else
            resized = src;
    }
    else
    {
        // UVC 模式：从摄像头采集
        if (!upper->uvc_ok)
        {
            return -1;
        }
        if (upper->uvc.wait_image_refresh() != 0)
        {
            printf("[upper] wait_image_refresh failed\n");
            return -1;
        }
        cv::Mat frame = upper->uvc.get_frame_mjpg();
        if (frame.empty())
        {
            printf("[upper] frame empty\n");
            return -1;
        }
        if (width != frame.cols || height != frame.rows)
            cv::resize(frame, resized, cv::Size(width, height));
        else
            resized = frame;
    }

    int8 ret;
    if (mode == UPPER_MODE_GRAY || mode == UPPER_MODE_SELF)
    {
        // 灰度发送（SELF 模式假定数据已是灰度）
        cv::Mat gray;
        if (mode == UPPER_MODE_GRAY)
            cv::cvtColor(resized, gray, cv::COLOR_BGR2GRAY);
        else
            gray = resized;  // SELF 模式无需转换
        ret = encode_and_send(upper, gray);
        upper->frame_cnt++;
        // if (upper->frame_cnt % 30 == 1)
        //     printf("[upper] frame#%u sent, ret=%d\n", upper->frame_cnt, ret);
        return ret;
    }
    // 彩色直发
    ret = encode_and_send(upper, resized);
    upper->frame_cnt++;
    // if (upper->frame_cnt % 30 == 1)
    //     printf("[upper] frame#%u sent, ret=%d\n", upper->frame_cnt, ret);
    return ret;
}

/**
 * @brief 接收速度命令
 * @param upper 上位机实例指针
 * @param left  左轮速度指针
 * @param right 右轮速度指针
 * @return 0 成功 -1 失败
 * @note 从 UDP 或 cmd_sock 接收 JSON 格式的速度命令，解析并存储到 left/right
 * @author YuYu
 */
int8_t upper_computer_recv_speed_command(upper_computer_t *upper, int16_t *left, int16_t *right)
{
    if (upper == nullptr || left == nullptr || right == nullptr) return -1;
    uint8 buf[256];
    // 优先用 udp 的 socket 接收。
    if (upper->udp_ok)
    {
        uint32 len = upper->udp.read_data(buf, sizeof(buf) - 1);
        if (len > 0)
        {
            buf[len] = '\0';
            goto parse;
        }
    }
    // 备败时，再用 cmd_sock 接收。
    if (upper->cmd_sock_ok && upper->cmd_sock >= 0)
    {
        ssize_t len = recvfrom(upper->cmd_sock, buf, sizeof(buf) - 1, MSG_DONTWAIT, nullptr, NULL);
        if (len > 0)
        {
            buf[len] = '\0';
            goto parse;
        }
    }
    return -1; 
parse:
    const char *json = (const char *)buf;
    int l = 0, r = 0;
    if (sscanf(json, "{\"left\":%d,\"right\":%d}", &l, &r) == 2)
    {
        *left  = (int16_t)l;
        *right = (int16_t)r;
        printf("[upper] recv cmd: left=%d right=%d\n", l, r);
        return 0;
    }
    // 格式不匹配
    printf("[upper] recv unknown: %s\n", json);
    return -1;
}

/**
 * @brief 发送示波器调试参数到上位机
 * @param upper 上位机实例指针
 * @param name  通道名称数组（长度 = count），每个名称对应一个通道
 * @param value 通道数值数组（长度 = count）
 * @param count 通道数量，范围 1..6
 * @return 0 成功  -1 参数无效/UDP 未就绪/发送失败
 * @note  JSON 格式: {"type":"osc","ch":[{"n":"ch1","v":1.0},...]}
 *        上位机通过 "type":"osc" 与图像帧区分，绘制多通道波形
 * @author YuYu
 */
int8 oscilloscop_send_parameter(upper_computer_t *upper, const char *name[], const float value[], int count)
{
    if (upper == nullptr || name == nullptr || value == nullptr)
        return -1;
    if (count < 1 || count > 6)
        return -1;
    if (!upper->udp_ok)
        return -1;
    // 拼装 JSON: {"type":"osc","ch":[{"n":"ch1","v":1.0},{"n":"ch2","v":2.0}]}
    char json[2048];
    int pos = snprintf(json, sizeof(json), "{\"type\":\"osc\",\"ch\":[");
    if (pos < 0 || pos >= (int)sizeof(json))
        return -1;

    for (int i = 0; i < count; i++)
    {
        int n = snprintf(json + pos, sizeof(json) - pos,
                         "%s{\"n\":\"%s\",\"v\":%.4f}",
                         (i > 0) ? "," : "",
                         name[i],
                         (double)value[i]);
        if (n < 0 || pos + n >= (int)sizeof(json))
            return -1;
        pos += n;
    }

    {
        int n = snprintf(json + pos, sizeof(json) - pos, "]}");
        if (n < 0 || pos + n >= (int)sizeof(json))
            return -1;
        pos += n;
    }

    /* UDP 发送 */
    uint32 sent = upper->udp.send_data((const uint8 *)json, (uint32)pos);
    if (sent != (uint32)pos)
    {
        printf("[osc] send failed: sent=%u expected=%d\n", sent, pos);
        return -1;
    }
    // printf("[osc] sent %u bytes: %s\n", sent, json);
    return 0;
}

/**
 * @brief 发送数据反馈到上位机，通过数组传参，按字段类型输出整数/浮点格式
 * @param upper  上位机实例指针
 * @param name   字段名数组（长度 = count）
 * @param value  字段值数组（长度 = count）
 * @param type   字段类型数组（长度 = count），决定 JSON 中 v 的输出格式
 * @param count  字段数量
 * @return 0 成功  -1 参数无效/UDP 未就绪/发送失败
 * @note  JSON 示例:
 *        INT:   {"n":"bldc_l","v":128}
 *        FLOAT: {"n":"cur_speed","v":1.5000}
 * @author YuYu
 */
int8 upper_computer_data_feedback(upper_computer_t *upper, const char *name[], const float value[], const feedback_type_t type[], int count)
{
    if (upper == nullptr || name == nullptr || value == nullptr || type == nullptr)
        return -1;
    if (count < 1)
        return -1;
    if (!upper->udp_ok)
        return -1;
    // 格式串: INT 不带小数点, FLOAT 保留 4 位
    static const char kFmtInt[]   = "%s{\"n\":\"%s\",\"v\":%.0f}";
    static const char kFmtFloat[] = "%s{\"n\":\"%s\",\"v\":%.3f}";
    // 拼装 JSON
    char json[2048];
    int pos = snprintf(json, sizeof(json), "{\"type\":\"feedback\",\"d\":[");
    if (pos < 0 || pos >= (int)sizeof(json))
        return -1;
    // 拼装 JSON 字段
    for (int i = 0; i < count; i++)
    {
        const char *fmt = (type[i] == FEEDBACK_TYPE_INT) ? kFmtInt : kFmtFloat;
        int n = snprintf(json + pos, sizeof(json) - pos,
                         fmt,
                         (i > 0) ? "," : "",
                         name[i],
                         (double)value[i]);
        if (n < 0 || pos + n >= (int)sizeof(json))
            return -1;
        pos += n;
    }
    // 拼装 JSON 结尾
    {
        int n = snprintf(json + pos, sizeof(json) - pos, "]}");
        if (n < 0 || pos + n >= (int)sizeof(json))
            return -1;
        pos += n;
    }
    // UDP 发送
    uint32 sent = upper->udp.send_data((const uint8 *)json, (uint32)pos);
    if (sent != (uint32)pos)
    {
        printf("[feedback] send failed: sent=%u expected=%d\n", sent, pos);
        return -1;
    }
    return 0;
}

/**
 * @brief 发送数据反馈（封装 48 字段），每 100ms 调用一次
 * @param upper 上位机实例指针
 * @note  读取全局变量，拼装后通过 UDP 发送
 * @author YuYu
 */
void send_feedback_data(upper_computer_t *upper)
{
    const char *names[] = 
    {
        // 速度
        "cur_speed",         "max_speed",          "min_speed",              // float
        // 前瞻控制行
        "bldc_l",            "far_l",              "near_l",                 // int16_t
        // 前瞻偏差
        "bldc_d",            "far_d",              "near_d",                 // float
        // 道路状态
        "long_straight",     "short_straight",                               // uint8_t
        "left_cross",        "right_cross",        "front_cross",            // uint8_t
        "left_round",        "right_round",                                  // uint8_t
        "slope",                                                             // uint8_t
        "obs_left",          "obs_right",                                    // uint8_t
        "zebra",                                                             // uint8_t
        // 起点
        "left_start_x",      "left_start_y",       "left_start_status",      // int16_t/uint8_t
        "right_start_x",     "right_start_y",      "right_start_status",     // int16_t/uint8_t
        // 终点
        "left_end_x",        "left_end_y",         "left_end_status",        // int16_t/uint8_t
        "right_end_x",       "right_end_y",        "right_end_status",       // int16_t/uint8_t
        // 拐点
        "left_ip_x",         "left_ip_y",          "left_ip_status",         // int16_t/uint8_t
        "right_ip_x",        "right_ip_y",         "right_ip_status",        // int16_t/uint8_t
        // 行信息
        "end_line",          "max_white_col",                                // int16_t
        // 左边界
        "left_boundary_status",  "left_boundary_slope",                      // uint8_t/float
        "left_boundary_lat_dev", "left_boundary_lon_dev",                    // int16_t
        // 右边界
        "right_boundary_status", "right_boundary_slope",                     // uint8_t/float
        "right_boundary_lat_dev","right_boundary_lon_dev",                   // int16_t
    };
    // 斜率预先计算（除数可能为0，导致浮点异常）
    float left_slope = 0.0f;
    {
        int dr = verge.left_first_point.row - verge.left_last_point.row;
        if (dr != 0) 
        {
            left_slope = (float)(verge.left_first_point.column - verge.left_last_point.column) / (float)dr;
        }
    }
    float right_slope = 0.0f;
    {
        int dr = verge.right_first_point.row - verge.right_last_point.row;
        if (dr != 0) 
        {
            right_slope = (float)(verge.right_first_point.column - verge.right_last_point.column) / (float)dr;
        }
    }
    float values[] =
    {
        cur_speed,           max_speed,            min_speed,
        (float)angle_line.BLDC, (float)angle_line.far, (float)angle_line.near, // 前瞻控制行
        angle_line.differ_BLDC, angle_line.differ_far, angle_line.differ_near, // 前瞻偏差
        (float)judge_straight.long_straight_flag, (float)judge_straight.short_straight_flag, // 直道
        (float)judge_crossroad.cross_left_flag, (float)judge_crossroad.cross_right_flag, (float)judge_crossroad.cross_flag, // 十字路口
        (float)judge_island.left_island_type, (float)judge_island.right_island_type, // 环岛
        (float)judge_ramp.flag, // 坡道
        (float)judge_roadblock.left_roadblock_flag, (float)judge_roadblock.right_roadblock_flag, // 障碍
        (float)judge_zebra_line.flag, // 斑马线
        (float)verge.left_first_point.row, (float)verge.left[verge.left_first_point.row].column, (float)verge.left_first_point.flag, // 左起点
        (float)verge.right_first_point.row, (float)verge.right[verge.right_first_point.row].column, (float)verge.right_first_point.flag, // 右起点
        (float)verge.left_last_point.row, (float)verge.left_last_point.column, (float)verge.left_last_point.flag, // 左终点
        (float)verge.right_last_point.row, (float)verge.right_last_point.column, (float)verge.right_last_point.flag, // 右终点
        (float)verge.left_inflection.row, (float)verge.left_inflection.column, (float)verge.left_inflection.flag, // 左拐点
        (float)verge.right_inflection.row, (float)verge.right_inflection.column, (float)verge.right_inflection.flag, // 右拐点
        (float)longest_white_column.row, (float)longest_white_column.column, // 最长白列
        (float)verge.left_first_point.flag, // 左边界状态
        left_slope, // 左边界斜率
        (float)abs(verge.left_first_point.column - verge.left_last_point.column), // 左边界x偏差（绝对值）
        (float)abs(verge.left_first_point.row - verge.left_last_point.row), // 左边界y偏差（绝对值）
        (float)verge.left_first_point.flag, // 右边界状态
        right_slope, // 右边界斜率
        (float)abs(verge.right_first_point.column - verge.right_last_point.column), // 右边界横向偏差（绝对值）
        (float)abs(verge.right_first_point.row - verge.right_last_point.row), // 右边界y偏差（绝对值）
    };
    const feedback_type_t types[] = 
    {
        // 速度
        FEEDBACK_TYPE_FLOAT, FEEDBACK_TYPE_FLOAT, FEEDBACK_TYPE_FLOAT,
        // 前瞻控制行
        FEEDBACK_TYPE_INT,   FEEDBACK_TYPE_INT,   FEEDBACK_TYPE_INT,
        // 前瞻偏差
        FEEDBACK_TYPE_FLOAT, FEEDBACK_TYPE_FLOAT, FEEDBACK_TYPE_FLOAT,
        // 道路状态
        FEEDBACK_TYPE_INT,   FEEDBACK_TYPE_INT,
        FEEDBACK_TYPE_INT,   FEEDBACK_TYPE_INT,   FEEDBACK_TYPE_INT,
        FEEDBACK_TYPE_INT,   FEEDBACK_TYPE_INT,
        FEEDBACK_TYPE_INT,
        FEEDBACK_TYPE_INT,   FEEDBACK_TYPE_INT,
        FEEDBACK_TYPE_INT,
        // 起点
        FEEDBACK_TYPE_INT,   FEEDBACK_TYPE_INT,   FEEDBACK_TYPE_INT,
        FEEDBACK_TYPE_INT,   FEEDBACK_TYPE_INT,   FEEDBACK_TYPE_INT,
        // 终点
        FEEDBACK_TYPE_INT,   FEEDBACK_TYPE_INT,   FEEDBACK_TYPE_INT,
        FEEDBACK_TYPE_INT,   FEEDBACK_TYPE_INT,   FEEDBACK_TYPE_INT,
        // 拐点
        FEEDBACK_TYPE_INT,   FEEDBACK_TYPE_INT,   FEEDBACK_TYPE_INT,
        FEEDBACK_TYPE_INT,   FEEDBACK_TYPE_INT,   FEEDBACK_TYPE_INT,
        // 行信息
        FEEDBACK_TYPE_INT,   FEEDBACK_TYPE_INT,
        // 左边界
        FEEDBACK_TYPE_INT,   FEEDBACK_TYPE_FLOAT,
        FEEDBACK_TYPE_INT,   FEEDBACK_TYPE_INT,
        // 右边界
        FEEDBACK_TYPE_INT,   FEEDBACK_TYPE_FLOAT,
        FEEDBACK_TYPE_INT,   FEEDBACK_TYPE_INT,
    };
    upper_computer_data_feedback(upper, names, values, types, 48);
}

/**
 * @brief 获取全局上位机句柄
 * @return 上位机实例指针，未初始化时返回 NULL
 * @note  供图像线程等获取句柄，调用 upper_computer_send_mat 发送帧
 * @author YuYu
 */
upper_computer_t *upper_computer_get_handle(void)
{
    return global_upper_computer;
}

/**
 * @brief 设置自定义图像数据（供 UPPER_MODE_SELF 模式使用）
 * @param upper 上位机实例指针
 * @param data  uint8_t* 灰度图像数据指针
 * @param w     图像宽度
 * @param h     图像高度
 * @note  调用后 upper_computer_send_one_frame(..., UPPER_MODE_SELF) 将发送此缓冲区内容
 * @author YuYu
 */
void upper_computer_set_custom_image(upper_computer_t *upper, const uint8_t *data, int16_t w, int16_t h)
{
    if (upper != nullptr)
    {
        upper->custom_data = data;
        upper->custom_w    = w;
        upper->custom_h    = h;
    }
}
}

/**
 * @brief 发送外部 cv::Mat 图像帧（C++ only）
 * @param upper 上位机实例指针
 * @param img   要发送的 cv::Mat（标准 OpenCV 格式：单通道灰度或三通道 BGR）
 * @return 0 成功  -1 失败
 * @note  JPEG 编码 → Base64 → JSON → UDP 发送；
 *        不自行采集图像，帧来自图像处理线程的 Camera 输出，避免重复打开 /dev/video0
 * @author YuYu
 */
int8_t upper_computer_send_mat(upper_computer_t *upper, const cv::Mat &img)
{
    if (upper == nullptr || !upper->udp_ok) return -1;
    if (img.empty()) return -1;
    return encode_and_send(upper, img);
}

//=================================================== UDP 上位机 =================================================
