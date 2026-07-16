#include "zf_common_headfile.hpp"
#include "../code/sync_data.h"
#include <sys/mman.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <cerrno>
#include <cstring>
#include <mutex>
#include <unistd.h>

// 远程遥控参数
#define REMOTE_PWM_MAX (3000)  // 遥控最大PWM占空比
std::atomic<int16_t> remote_cmd_left{0};  // 遥控左轮速度命令（图像线程写入，速度线程读取）
std::atomic<int16_t> remote_cmd_right{0}; // 遥控右轮速度命令（图像线程写入，速度线程读取）

// 线程周期定义
#define THREAD_SPEED_PERIOD_MS      (5)
#define THREAD_GYRO_PERIOD_MS       (10)
#define THREAD_IMAGE_PERIOD_MS      (15) // 60帧
#define THREAD_MODEL_PERIOD_MS      (20) // 50帧
#define THREAD_MENU_PERIOD_MS       (50)

std::atomic<bool> system_running{true}; // 退出控制

static int first_available_cpu(const cpu_set_t& cpuset)
{
    long configured_cpus = sysconf(_SC_NPROCESSORS_CONF);
    if (configured_cpus <= 0 || configured_cpus > CPU_SETSIZE)
    {
        configured_cpus = CPU_SETSIZE;
    }

    for (int cpu = 0; cpu < configured_cpus; cpu++)
    {
        if (CPU_ISSET(cpu, &cpuset))
        {
            return cpu;
        }
    }
    return -1;
}

//-------------------------------------------------------------------------------------------------------------------
// 函数简介  信号处理函数，收到 SIGINT/SIGTERM 时通知线程退出
//-------------------------------------------------------------------------------------------------------------------
void signal_handler(int)
{
    system_running.store(false);
}

//-------------------------------------------------------------------------------------------------------------------
// 函数简介  设置线程的CPU核心亲和性和优先级
// 参数说明  cpu_core 绑定的CPU核心编号 (0-1)，龙芯LS2K0300为双核
// 参数说明  priority 优先级数值 (0-99)
// 返回参数  void
// 备注信息  绑定CPU避免迁移开销，设置SCHED_FIFO实时优先级
//-------------------------------------------------------------------------------------------------------------------
void thread_cpu_and_priority(int cpu_core, int priority)
{
    // CPU 核心绑定
    cpu_set_t allowed_set;
    CPU_ZERO(&allowed_set);
    int ret = sched_getaffinity(0, sizeof(cpu_set_t), &allowed_set);
    if (ret != 0)
    {
        printf("Warning: sched_getaffinity failed: %s\n", strerror(errno));
        CPU_SET(0, &allowed_set);
    }

    int actual_cpu = cpu_core;
    if (cpu_core < 0 || cpu_core >= CPU_SETSIZE || !CPU_ISSET(cpu_core, &allowed_set))
    {
        actual_cpu = first_available_cpu(allowed_set);
        printf("Warning: CPU%d unavailable, fallback to CPU%d\n", cpu_core, actual_cpu);
    }

    if (actual_cpu >= 0)
    {
        cpu_set_t bind_set;
        CPU_ZERO(&bind_set);
        CPU_SET(actual_cpu, &bind_set);
        ret = pthread_setaffinity_np(pthread_self(), sizeof(cpu_set_t), &bind_set);
        if (ret != 0)
            printf("Warning: pthread_setaffinity_np CPU%d failed: %s\n", actual_cpu, strerror(ret));
    }
    else
    {
        printf("Warning: no available CPU in affinity mask, skip thread affinity\n");
    }

    // 实时优先级设置
    sched_param param;
    param.sched_priority = priority;
    ret = pthread_setschedparam(pthread_self(), SCHED_FIFO, &param);
    if (ret != 0)
        printf("Warning: Failed to set real-time priority: %s (try sudo?)\n", strerror(ret));
}

//-------------------------------------------------------------------------------------------------------------------
// 函数简介  锁定内存防止交换
// 参数说明  void
// 返回参数  void
// 备注信息  防止实时线程的内存被交换到磁盘
//-------------------------------------------------------------------------------------------------------------------
void thread_lock_memory(void)
{
    if (mlockall(MCL_CURRENT | MCL_FUTURE) != 0)
        perror("mlockall warning");
}

// 速度控制
void thread_speed_control()
{
    // 设置CPU0，最高优先级80
    thread_cpu_and_priority(0, 80);
    auto next = std::chrono::steady_clock::now();
    while (system_running.load())
    {
        if (system_self_lock && green_detect && BLDC_control.start_lock)
        {
            #if 0 == USE_REMOTE_CONTROL
            // 捕获已发布的快照，本周期内所有读取保持一致
            const sync_snapshot& snap = sync_snapshot_get_published();
            // 斑马线/十字/冲出赛道 → 停车 + 切回菜单
            if (snap.zebra_line_copy.detecte_type() || stop.stop_flag == 2)
            {
                drv8701e_pwm_1.set_duty(0);
                drv8701e_pwm_2.set_duty(0);
                pid_inc_init(); // PID增量式初始化
                dir_inner_init(); // 转向环初始化
                differ_outer_init(); // 偏差环初始化
                beep.set_level(0); // 关闭蜂鸣器
                integral_limit_flag = 0;
                zebra_line.reset_state();
                crossroad.reset_state();
                island.left.reset_state();
                island.right.reset_state();
                gyro_element.island = 0.0f;
                roadblock.reset_state();
                ramp.reset_state();
                start_misjudge.reset_state();
                stop.stop_flag = 0;
                system_self_lock = false; // 切回菜单
                #if 1 == USE_BLDC
                esc_set_duty(BLDC_MIN_PWM); // 关闭BLDC
                #endif
                BLDC_control.start_lock = false; // 重置起转锁，下次发车重新等待
                continue; // 跳过本周期 PID 控制
            }
            // 速度控制逻辑
            // 先更新反馈/绕行状态，再运行方向环，避免CUT_OUT首拍沿用SLOW_DOWN转向量。
            const bool detour_entered = speed_feedback_update();
            static uint8_t PIT_5ms_count = 0;
            PIT_5ms_count = (PIT_5ms_count + 1) % 4;
            if (PIT_5ms_count == 0)
                differ_outer_pid(snap); // 偏差环(20ms)
            if (PIT_5ms_count % 2 == 0 || detour_entered)
                dir_inner_pid(); // 转向环(10ms)
            speed_control(snap); // 速度控制(5ms)
            if (stop.misjudge_flag)
            {
                static uint16_t misjudge_count = 0;
                if (detour.state != DETOUR_NORMAL)
                {
                    misjudge_count = 0;
                }
                else
                {
                    misjudge_count++;
                    if (misjudge_count > 200) // 1.0s
                    {
                        stop.misjudge_flag = false;
                        misjudge_count = 0;
                        // Vehicle 直行通过由 detour.wait_red_clear 在红块消失后复位。
                    }
                }
            }
            #elif 1 == USE_REMOTE_CONTROL
            // 远程遥控逻辑：读取上位机指令，直接驱动电机
            {
                int16_t cmd_left  = remote_cmd_left.load();
                int16_t cmd_right = remote_cmd_right.load();
                // 左轮控制
                if (cmd_left != 0)
                {
                    uint16_t duty_left = (uint16_t)abs(cmd_left) * 25; // 遥控命令转换为PWM占空比，假设遥控命令分别为60、100、140
                    if (duty_left > REMOTE_PWM_MAX) duty_left = REMOTE_PWM_MAX;
                    drv8701e_dir_1.set_level(cmd_left > 0 ? 1 : 0);
                    drv8701e_pwm_1.set_duty(duty_left);
                }
                else
                {
                    drv8701e_pwm_1.set_duty(0);
                }
                // 右轮控制
                if (cmd_right != 0)
                {
                    uint16_t duty_right = (uint16_t)abs(cmd_right) * 25; // 遥控命令转换为PWM占空比，假设遥控命令分别为60、100、140
                    if (duty_right > REMOTE_PWM_MAX) duty_right = REMOTE_PWM_MAX;
                    drv8701e_dir_2.set_level(cmd_right > 0 ? 1 : 0);
                    drv8701e_pwm_2.set_duty(duty_right);
                }
                else
                {
                    drv8701e_pwm_2.set_duty(0);
                }
            }
            #endif
        }
        else
        {
            // 菜单模式：空闲
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        next += std::chrono::milliseconds(THREAD_SPEED_PERIOD_MS);
        auto now = std::chrono::steady_clock::now();
        if (next < now)
        {
            next = now + std::chrono::milliseconds(THREAD_SPEED_PERIOD_MS);
        }
        std::this_thread::sleep_until(next);
    }
}

// 陀螺仪控制
void thread_gyro()
{
    // 设置CPU0，优先级50（低于速度线程80，高于菜单线程30）
    thread_cpu_and_priority(0, 50);
    auto next = std::chrono::steady_clock::now();
    while (system_running.load())
    {
        if (system_self_lock && green_detect && BLDC_control.start_lock)
        {
            const sync_snapshot& snap = sync_snapshot_get_published();
            gyro.get_data(snap); // IMU读取 + 四元数解算 + 元素积分 (6ms)
        }
        else
        {
            // 菜单模式：空闲
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        next += std::chrono::milliseconds(THREAD_GYRO_PERIOD_MS);
        auto now = std::chrono::steady_clock::now();
        if (next < now)
        {
            next = now + std::chrono::milliseconds(THREAD_GYRO_PERIOD_MS);
        }
        std::this_thread::sleep_until(next);
    }
}

// 图像控制
void thread_image_control()
{
    // 设置CPU1，优先级60
    thread_cpu_and_priority(1, 60);
    auto next = std::chrono::steady_clock::now();
    // 预分配 OTSU 临时缓冲和 image_buffer 包装，避免每帧构造和 memcpy
    cv::Mat otsu_temp;
    cv::Mat img_buf(ROW, COL, CV_8UC1, image_buffer[0]);
    // 获取 UDP 图传句柄（图传和遥控共用）
    #if (1 == USE_IMAGE_SEND) || (1 == USE_REMOTE_CONTROL)
    upper_computer_t *upper = upper_computer_get_handle();
    #endif
    while (system_running.load())
    {
        if (system_self_lock && green_detect)
        {
            // ===== BLDC 起转管理 =====
            if (!BLDC_control.start_lock)
            {
                system_delay_ms(BLDC_START_WAIT_TIME); // 等待BLDC起动(1000ms)
                #if 1 == USE_BLDC
                BLDC_control.start(); // BLDC控制起动
                #endif
                BLDC_control.start_lock = true;
                #if 1 == USE_REMOTE_CONTROL
                integral_limit_flag = 1; // 远程调试模式下也开启元素识别
                #endif
            }
            else
            {
                #if 1 == USE_BLDC
                BLDC_control.control(differ.differ_BLDC);
                #endif
            }
            // 图像控制逻辑，一次加锁完成采集+灰度+彩色转换
            if (camera.capture_and_convert(&gray_image_ptr, &rgb_image_ptr) == 3)
            {
                if (rgb_image_ptr != nullptr || gray_image_ptr != nullptr)
                {
                    // OTSU 二值化合并
                    cv::Mat gray_wrapper(ROW, COL, CV_8UC1, gray_image_ptr);
                    float OTSU_threshold = cv::threshold(gray_wrapper, otsu_temp, 0, 255, cv::THRESH_BINARY | cv::THRESH_OTSU);
                    cv::threshold(gray_wrapper, img_buf, (OTSU_threshold - 10), 255, cv::THRESH_BINARY);
                    // 图像处理逻辑
                    if (!stop.misjudge_flag)
                        motor_control_stop();
                    search_image_edge();
                    middle_line.obtain_middle_line(boundary);
                    // 发布双缓冲快照供速度/陀螺仪线程读取
                    {
                        int16_t feedback = 1 - global_publish_index.load(std::memory_order_relaxed);
                        sync_snapshot& dst = global_sync_buffer[feedback];
                        dst.boundary_copy = boundary;
                        dst.middle_line_copy = middle_line;
                        dst.angle_line_copy = differ;
                        dst.island_copy = island;
                        dst.crossroad_copy = crossroad;
                        dst.zebra_line_copy = zebra_line;
                        dst.roadblock_copy = roadblock;
                        dst.ramp_copy = ramp;
                        dst.cooldown_copy = cooldown;
                        global_publish_index.store(feedback, std::memory_order_release);
                    }
                    // 上位机
                    {
                        #if 1 == USE_IMAGE_SEND
                        // UDP 图传模式
                        if (upper != nullptr)
                        {
                            #if UDP_SEND_MODE == 0 // 灰度图像
                            upper_computer_send_mat(upper, gray_wrapper);
                            #elif UDP_SEND_MODE == 1 // 彩色图像 (BGR565 CV_8UC2 → BGR8 → JPEG)
                            {
                                cv::Mat rgb565(UVC_HEIGHT, UVC_WIDTH, CV_8UC2, rgb_image_ptr);
                                cv::Mat rgb_bgr;
                                cv::cvtColor(rgb565, rgb_bgr, cv::COLOR_BGR5652BGR);
                                upper_computer_send_mat(upper, rgb_bgr);
                            }
                            #elif UDP_SEND_MODE == 2 // 处理后图像 (image_buffer)
                            upper_display_image(); // 去掉则是显示二值化图像
                            upper_computer_set_custom_image(upper, image_buffer[0], COL, ROW);
                            upper_computer_send_one_frame(upper, COL, ROW, UPPER_MODE_SELF);
                            #endif
                        }
                        #endif
                        #if 1 == USE_OSCILLOSCOPE
                        const char *names[] = {"channel1", "channel2", "channel3", "channel4", "channel5", "channel6"};
                        float values[] = {1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f};
                        oscilloscop_send_parameter(upper, names, values, 6);
                        #endif
                        #if 1 == USE_REMOTE_CONTROL
                        {
                            int16_t cmd_left = 0, cmd_right = 0;
                            if (upper_computer_recv_speed_command(upper, &cmd_left, &cmd_right) == 0)
                            {
                                remote_cmd_left.store(cmd_left);
                                remote_cmd_right.store(cmd_right);
                            }
                        }
                        #endif
                        #if 1 == USE_DATA_FEEDBACK
                        send_feedback_data(upper);
                        #endif
                        // 数据发送
                        #if USE_TCP_SERVER != 0
                        static int16_t i = 0;
                        if(++i >= 5)
                        {
                            TCP_send_data();
                            i = 0;
                        }
                        #endif
                    }
                    // debug_information::BLDC_differ_debug(differ.differ_BLDC, 5);
                    // debug_information::far_differ_debug(differ_dir_outer.err, 20);
                    // ips200.displayimage_rgb565(rgb_image_ptr, UVC_WIDTH, UVC_HEIGHT); // 显示RGB图像
                    // ips200.displayimage_gray(gray_image_ptr, COL, ROW); // 显示二值化图像
                    // display_image();
                    // ips200.show_string(0, 180, "differ:");ips200.show_float(60, 180, differ.differ_far, 3, 2);
                    // ips200.show_string(0, 200, "inf:");
                    // ips200.show_int(60, 200, boundary.left_inflection.row, 3);ips200.show_int(90, 200, boundary.left_inflection.column, 3);
                    // ips200.show_int(150, 200, boundary.right_inflection.row, 3);ips200.show_int(180, 200, boundary.right_inflection.column, 3);
                    // ips200.show_string(0, 220, "fp:");
                    // ips200.show_int(60, 220, boundary.left_first_point.row, 3);ips200.show_int(90, 220, boundary.left_first_point.column, 3);
                    // ips200.show_int(150, 220, boundary.right_first_point.row, 3);ips200.show_int(180, 220, boundary.right_first_point.column, 3);
                    // ips200.show_string(0, 240, "lp:");
                    // ips200.show_int(60, 240, boundary.left_last_point.row, 3);ips200.show_int(90, 240, boundary.left_last_point.column, 3);
                    // ips200.show_int(150, 240, boundary.right_last_point.row, 3);ips200.show_int(180, 240, boundary.right_last_point.column, 3);
                    // ips200.show_string(0, 260, "element:");
                    // ips200.show_string(0, 280, "stop:");ips200.show_int(60, 280, zebra_line.type, 1);
                    // ips200.show_string(90, 280, "cross:");ips200.show_int(150, 280, crossroad.cross_type(), 1);
                    // ips200.show_string(0, 300, "ramp:");ips200.show_int(60, 300, ramp.active(), 1);
                    // ips200.show_string(90, 300, "island:");ips200.show_int(150, 300, island.left.type, 1);ips200.show_int(210, 300, island.right.type, 1);
                }
                else
                {
                    std::cerr << "\033[33m[Image Thread] 无有效图像数据，跳过处理\033[0m" << std::endl;
                }
            }
            system_delay_ms(2); // 采集间隔，避免过快循环，释放CPU资源
        }
        else
        {
            // 菜单模式：空闲
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        next += std::chrono::milliseconds(THREAD_IMAGE_PERIOD_MS);
        auto now = std::chrono::steady_clock::now();
        if (next < now)
        {
            next = now + std::chrono::milliseconds(THREAD_IMAGE_PERIOD_MS);
        }
        std::this_thread::sleep_until(next);
    }
}

// 模型识别
void thread_model()
{
    // 设置CPU1，优先级70
    thread_cpu_and_priority(1, 70);
    auto next = std::chrono::steady_clock::now();
    ModelChainProfiler model_profiler;
    while (system_running.load())
    {
        bool model_loop_active = system_self_lock && green_detect &&
                                 BLDC_control.start_lock && integral_limit_flag;
        bool model_loop_capture = false;
        bool model_loop_inference = false;
        model_profiler.begin(model_loop_active);
        if (model_loop_active)
        {
            // 绕行阶段与正常循迹使用不同的红色块检测区域
            int16_t red_min_row = DETECT_MIN_ROW;
            int16_t red_max_row = DETECT_MAX_ROW;
            int16_t red_min_col = DETECT_MIN_COLUMN;
            int16_t red_max_col = DETECT_MAX_COLUMN;
            bool detour_active_now = detour_is_active();

            if (detour_active_now)
            {
                // 绕行阶段：扩大检测区域到图像边界，以准确判断红色块是否真正消失
                red_max_row = DETOUR_DETECT_MAX_ROW;
                red_min_col = DETOUR_DETECT_MIN_COL;
                red_max_col = DETOUR_DETECT_MAX_COL;
            }
            else
            {
                // 正常循迹：用赛道边界动态计算列边界（半分辨率→原始坐标×2）
                uint8_t far_row = differ.far;
                if (boundary.left[far_row].flag == 1 && boundary.right[far_row].flag == 1)
                {
                    int16_t left_col  = (int16_t)boundary.left[far_row].column * 2 + 10;   // 向内收缩10原始像素
                    int16_t right_col = (int16_t)boundary.right[far_row].column * 2 - 10;
                    if (left_col < right_col - 40)  // 最小有效宽度40
                    {
                        red_min_col = left_col;
                        red_max_col = right_col;
                    }
                }
            }
            // 红色色块检测：常态未见红时先快速粗检；粗检命中或已见红/绕行阶段再跑严格/轻量检测
#if ENABLE_RED_LIGHT_AFTER_MODEL == 1
            bool use_light_red_detect = detour_active_now && model_type != 0;
#else
            bool use_light_red_detect = false;
#endif
            bool run_strict_red_detect = true;
            if (!use_light_red_detect && !detour_active_now && model_type == 0 &&
                stop.detect_RGB_red == false && Red.found == false)
            {
                run_strict_red_detect =
                    detect_red_block_precheck_fast(red_min_row, red_max_row,
                                                   red_min_col, red_max_col);
                if (!run_strict_red_detect)
                {
                    stop.detect_RGB_red = false;
                    model_coord_flag = 0;
                    Red.found = false;
                    Red.area = 0.0f;
                    Red.angle = 0.0f;
                    Red.bounding_box = cv::Rect();
                    Red.rotated_box = cv::RotatedRect();
                    Red.quad_valid = false;
                    Red.panel_valid = false;
                    Red.panel_score = 0.0f;
                }
            }

            if (use_light_red_detect)
                detect_red_block_light(red_min_row, red_max_row, red_min_col, red_max_col);
            else if (run_strict_red_detect)
                detect_red_block(red_min_row, red_max_row, red_min_col, red_max_col);
            model_profiler.mark_detect();
            debug_information::detour_turn_debug(1);

            if (!stop.detect_RGB_red)
            {
                if (detour_active_now)
                    model_profiler.mark_gate(ModelGateState::Maintenance);
                else if (!run_strict_red_detect)
                    model_profiler.mark_gate(ModelGateState::FastReject);
                else
                    model_profiler.mark_gate(ModelGateState::NoRed);
            }
            else if (detour.rearm_frames != 0)
            {
                model_profiler.mark_gate(ModelGateState::Rearm);
            }
            else if (model_type != 0)
            {
                model_profiler.mark_gate(ModelGateState::Maintenance);
            }
            else if (!Red.found)
            {
                model_profiler.mark_gate(ModelGateState::NoFormalRed);
            }
            else if (Red.area <= DEAL_MODEL_AREA)
            {
                model_profiler.mark_gate(ModelGateState::AreaLow);
            }
            else if (Red.area >= MAX_MODEL_AREA)
            {
                model_profiler.mark_gate(ModelGateState::AreaHigh);
            }
            else
            {
                // 严格红块和面积门控通过，尝试生成 ROI 并推理。
                model_profiler.mark_gate(ModelGateState::Ready);
                bool capture_ok = Active_classifier.captureFrame();
                model_profiler.mark_capture(capture_ok);
                if (capture_ok)
                {
                    model_loop_capture = true;
                    bool infer_ok = Active_classifier.runInference();
                    model_profiler.mark_infer(infer_ok);
                    if (infer_ok)
                    {
                        model_loop_inference = true;
                        detect_model();
                        model_profiler.mark_decide();
                        debug_information::detour_turn_result_debug(model_type);
                    }
                }
            }
        }
        else
        {
            // 菜单模式：空闲
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        if (model_loop_active)
        {
            long long infer_us = model_loop_inference ? Active_classifier.getLastInferenceTime() : 0;
            long long roi_us = model_loop_capture ? red_roi_time_us : 0;
            model_profiler.finish(THREAD_MODEL_PERIOD_MS,
                                  stop.detect_RGB_red,
                                  Red.found,
                                  model_loop_inference,
                                  roi_us,
                                  infer_us,
                                  model_type);
        }
        next += std::chrono::milliseconds(THREAD_MODEL_PERIOD_MS);
        auto now = std::chrono::steady_clock::now();
        if (next < now)
        {
            next = now + std::chrono::milliseconds(THREAD_MODEL_PERIOD_MS);
        }
        std::this_thread::sleep_until(next);
    }
}

// 菜单
void thread_menu()
{
    // 设置CPU0，优先级30
    thread_cpu_and_priority(0, 30);
    auto next = std::chrono::steady_clock::now();
    while (system_running.load())
    {
        // 菜单 / 发车过渡：仅在非运行态时进入
        if (!(system_self_lock && green_detect))
        {
            UI_menu_display(); // system_self_lock=true 时立即退出，system_self_lock=false 时阻塞等待
            // 发车过渡：检测绿色块后才允许图像/速度线程开始工作
            #if 1 == USE_GREEN_DETECT
            if (system_self_lock && !green_detect)
            {
                if (camera.capture_and_convert(&gray_image_ptr, &rgb_image_ptr) == 3)
                {
                    if (rgb_image_ptr != nullptr || gray_image_ptr != nullptr)
                    {
                        float green_area = detect_green_block(DETECT_MIN_ROW, DETECT_MAX_ROW, DETECT_MIN_COLUMN, DETECT_MAX_COLUMN);
                        if (green_area < MIN_START_AERA)
                        {
                            green_detect = true;
                            printf("[SUCCESS]发车成功\n");
                        }
                    }
                }
            }
            #endif
        }
        else
        {
            // 驱动模式：空闲
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        next += std::chrono::milliseconds(THREAD_MENU_PERIOD_MS);
        auto now = std::chrono::steady_clock::now();
        if (next < now)
        {
            next = now + std::chrono::milliseconds(THREAD_MENU_PERIOD_MS);
        }
        std::this_thread::sleep_until(next);
    }
}

int main(int, char**)
{
    // 注册信号处理
    ::signal(SIGINT, signal_handler);
    ::signal(SIGTERM, signal_handler);
    // 锁定内存
    thread_lock_memory();
    // 设备初始化
    if (device_self_detect() < 0)
    {
        printf("\033[1;31mDevice initialization failed, exiting.\033[0m\n");
        return -1;
    }
    #if (1 == USE_IMAGE_SEND) || (1 == USE_REMOTE_CONTROL)
    // 初始化 UDP 上位机
    if (upper_computer_initial() < 0)
    {
        printf("\033[1;31mUDP upper computer init failed, exiting.\033[0m\n");
        return -1;
    }
    #endif
    // 创建线程
    std::thread speed_thread(thread_speed_control);
    std::thread gyro_thread(thread_gyro);
    std::thread image_thread(thread_image_control);
    std::thread model_thread(thread_model);
    std::thread menu_thread(thread_menu);
    printf("Speed thread: request CPU0, %dms, priority 80\n", THREAD_SPEED_PERIOD_MS);
    printf("Gyro thread:  request CPU0, %dms, priority 50\n", THREAD_GYRO_PERIOD_MS);
    printf("Image thread: request CPU1, %dms, priority 60\n", THREAD_IMAGE_PERIOD_MS);
    printf("Model thread: request CPU1, %dms, priority 70\n", THREAD_MODEL_PERIOD_MS);
    printf("Menu thread:  request CPU0, %dms, priority 30\n", THREAD_MENU_PERIOD_MS);
    printf("\033[1;32mAll threads created successfully!\033[0m\n");
    printf("\033[1;32mNote: Run with 'sudo' for real-time priority!\033[0m\n");
    // 等待线程结束
    speed_thread.join();
    gyro_thread.join();
    image_thread.join();
    model_thread.join();
    menu_thread.join();
    #if (1 == USE_IMAGE_SEND) || (1 == USE_REMOTE_CONTROL)
    // 销毁 UDP 上位机
    upper_computer_destroy(upper_computer_get_handle());
    #endif
    printf("\033[1;32mAll threads exited, system shutdown complete.\033[0m\n");
    return 0;
}
