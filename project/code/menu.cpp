#include "menu.h"
#include <atomic>

extern std::atomic<bool> system_running; // main.cpp 退出信号

/****************************** Menu Config ******************************
Up Button: + (移动/增加)
Down Button: - (移动/减少)
Left Button: 进入子菜单 (若是文件夹) / 锁定编辑 (若是参数)
Right Button: 退出子菜单 (若是文件夹) / 退出编辑 (若是参数)
Mid Button: 确认选择
 ****************************** Menu Config ******************************/

// 屏幕初始化
zf_device_ips200 ips200; // 定义IPS200屏幕的设备对象
// Menu initial
UI_menu first_totalnode; // 根菜单
static uint8 menu_array_index = 0; // 当前分配菜单的节点数量
UI_menu *last_totalnode = nullptr; // 上一次菜单层级
UI_menu *arrow; // 当前选中的菜单指针(光标)
UI_menu *last_arrow; // 上一次选中的菜单项
static bool arrow_lock = false; // 箭头是否处于“编辑”状态 = arrow->select
static uint8 step_index = STEP_DEFAULT_NUMBER; // 当前步进值索引
static float step_unit[STEP_LENGTH] = {0.02, 0.05, 0.1, 1.0, 2.0, 5.0, 10.0}; // 可调节的步进值
static int red_block_debug_stage_index = 0; // 红色色块调试步骤预览索引
const char* menu_action_name = nullptr; // 菜单动作名称
static bool departure_dialog_show = false; // 发车确认对话框显示标志
static int color_image_capture_feedback_frames = 0; // Color Image 抓图反馈显示剩余帧数
static bool color_image_capture_last_ok = false; // Color Image 上次抓图结果
static int model_roi_capture_feedback_frames = 0; // Model Detect ROI 抓图反馈显示剩余帧数
static bool model_roi_capture_last_ok = false; // Model Detect ROI 上次抓图结果
// Flash initial
static UI_menu menu_array[MENU_MAX_SIZE]; // 存储菜单节点
uint8_t Flash_Page; // 当前使用FLASH的页号
// Button initial
uint8_t key_num = 0;
zf_driver_gpio  key_1(KEY_1_PATH, O_RDWR);
zf_driver_gpio  key_2(KEY_2_PATH, O_RDWR);
zf_driver_gpio  key_3(KEY_3_PATH, O_RDWR);
zf_driver_gpio  key_4(KEY_4_PATH, O_RDWR);
zf_driver_gpio  key_5(KEY_5_PATH, O_RDWR);
zf_driver_gpio *keys[5] = {&key_1, &key_2, &key_3, &key_4, &key_5}; // 按键指针数组

static int16_t calculate_string_width(const char *string);
static void fill_rect(uint16 x, uint16 y, uint16 w, uint16 h, uint16 color);
//红色色块调试相关
RedDebugContext g_red_debug;
const char* red_debug_stage_names[RED_DEBUG_STAGE_COUNT] =
{
    "ROI",
    "RedMask",
    "Boundary",
    "Masked",
    "Morph",
    "Refined",
    "CoarseRR",
    "EdgeSnapQuad",
    "FallbackQuad",
    "CoarseQuad",
    "ChosenQuad",
    "FinalQuad"
};

bool should_capture_red_debug_images(void)
{
    if (menu_action_name == NULL) return false;
    return (std::strcmp(menu_action_name, "Red Block Debug") == 0) ||
           (std::strcmp(menu_action_name, "Model ROI Debug") == 0);
}

const char* red_roi_strategy_to_name(uint8_t strategy)
{
    switch (strategy)
    {
    case RedRoiStrategyMain: return "Main";
    case RedRoiStrategyFallback: return "Fallback";
    case RedRoiStrategySafeguard: return "Safeguard";
    case RedRoiStrategyCoarse: return "Coarse";
    default: return "None";
    }
}

const char* red_quad_source_to_name(uint8_t source_kind)
{
    switch (source_kind)
    {
    case 1: return "edge_quad";
    case 2: return "approx_quad";
    case 3: return "corner_quad";
    case 4: return "raw_rr_quad";
    default: return "None";
    }
}

//=================================================== 菜单 =================================================
/**
 * @brief 初始化菜单系统
 * @param void
 * @return void
 * @note 初始化菜单系统，包括根菜单、子菜单、参数菜单、文件夹菜单、箭头光标、参数菜单指针数组等
 * @author YuYu
 */
void UI_menu_init(void)
{
    // ips200.show_rgb565_image(0, 40, (const uint16 *)gImage_1, 240, 194, 240, 194, 0); // 少爷
    // system_delay_ms(1000);
    // ips200.clear();
    // ips200.show_rgb565_image(0, 20, (const uint16 *)gImage_2, 239, 240, 239, 240, 0); // 管家
    // system_delay_ms(1000);
    // ips200.clear();
    // 初始化根菜单（构造函数已处理零初始化）
    first_totalnode.name = "UI menu";
    last_arrow = nullptr;
    // 初始化子菜单
    UI_menu *repository_first = first_totalnode.creat_UI_menu_folder("Constant Parameter"); // 常量参数
    UI_menu *repository_second = first_totalnode.creat_UI_menu_folder("Image Parameter"); // 图像参数
    UI_menu *repository_third = first_totalnode.creat_UI_menu_folder("PID Parameter"); // PID参数
    UI_menu *repository_fourth = first_totalnode.creat_UI_menu_folder("Element Parameter"); // 元素参数
    UI_menu *repository_fifth = first_totalnode.creat_UI_menu_folder("Model Parameter"); // 模型参数
    UI_menu *repository_sixth = first_totalnode.creat_UI_menu_folder("Restore Original"); // 恢复默认参数
    // 初始化子菜单
    if (repository_first != nullptr) // Constant Parameter 目录
    {
        repository_first->creat_UI_menu_parameter("Set Speed", &set_speed, int16_data);
        repository_first->creat_UI_menu_parameter("BLDC Line", &angle_line.BLDC, uint8_data);
        repository_first->creat_UI_menu_parameter("Far Line", &angle_line.far, uint8_data);
    }
    if (repository_second != nullptr) // Image Parameter 目录
    {
        repository_second->creat_UI_menu_folder("Color Image");
        repository_second->creat_UI_menu_folder("Gray Image");
        repository_second->creat_UI_menu_folder("Binary Image");
        repository_second->creat_UI_menu_folder("Customized Image");
    }
    if (repository_third != nullptr) // PID Parameter 目录
    {
        // 初始化子菜单 PID Parameter
        UI_menu *image_loop = repository_third->creat_UI_menu_folder("Image Loop");
        UI_menu *angle_loop = repository_third->creat_UI_menu_folder("Angle Loop");
        UI_menu *acc_loop = repository_third->creat_UI_menu_folder("ACC Loop");
        UI_menu *speed_loop = repository_third->creat_UI_menu_folder("Speed Loop");
        if (image_loop != nullptr) // Image Loop 目录
        {
            image_loop->creat_UI_menu_parameter("Kp1", &differ_Kp1[SET_DIFFER_TYPE], float_data);
            image_loop->creat_UI_menu_parameter("Kp2", &differ_Kp2[SET_DIFFER_TYPE], float_data);
            image_loop->creat_UI_menu_parameter("Kd", &differ_Kd[SET_DIFFER_TYPE], float_data);
            image_loop->creat_UI_menu_parameter("Island Kp1", &island_Kp1[SET_DIFFER_TYPE], float_data);
            image_loop->creat_UI_menu_parameter("Island Kp2", &island_Kp2[SET_DIFFER_TYPE], float_data);
            image_loop->creat_UI_menu_parameter("Island Kd", &island_Kd[SET_DIFFER_TYPE], float_data);
        }
        if (angle_loop != nullptr) // Angle Loop 目录
        {
            angle_loop->creat_UI_menu_parameter("Kp", &differ_dir_outer.Kp, float_data);
            angle_loop->creat_UI_menu_parameter("Ki", &differ_dir_outer.Ki, float_data);
            angle_loop->creat_UI_menu_parameter("Kd", &differ_dir_outer.Kd, float_data);
        }
        if (acc_loop != nullptr) // ACC Loop 目录
        {
            acc_loop->creat_UI_menu_parameter("Kp", &gyro_dir_inner.Kp, float_data);
            acc_loop->creat_UI_menu_parameter("Ki", &gyro_dir_inner.Ki, float_data);
            acc_loop->creat_UI_menu_parameter("Kd", &gyro_dir_inner.Kd, float_data);
        }
        if (speed_loop != nullptr) // Speed Loop 目录
        {
            speed_loop->creat_UI_menu_parameter("Kp", &left_speed.Kp, float_data);
            speed_loop->creat_UI_menu_parameter("Ki", &left_speed.Ki, float_data);
            speed_loop->creat_UI_menu_parameter("Kd", &left_speed.Kd, float_data);
            speed_loop->creat_UI_menu_parameter("Kp", &right_speed.Kp, float_data);
            speed_loop->creat_UI_menu_parameter("Ki", &right_speed.Ki, float_data);
            speed_loop->creat_UI_menu_parameter("Kd", &right_speed.Kd, float_data);
        }
    }
    if (repository_fourth != nullptr) // Element Parameter 目录
    {
        // 初始化子菜单 Element Parameter
        UI_menu *zebra_line = repository_fourth->creat_UI_menu_folder("Zebra Line");
        UI_menu *cross_road = repository_fourth->creat_UI_menu_folder("Cross Road");
        UI_menu *obstacle = repository_fourth->creat_UI_menu_folder("Obstacle");
        UI_menu *ramp = repository_fourth->creat_UI_menu_folder("Ramp");
        UI_menu *island = repository_fourth->creat_UI_menu_folder("Island");
        if (zebra_line != nullptr) // Zebra Line 目录
        {
            zebra_line->creat_UI_menu_parameter("Flag", &::zebra_line.flag, uint8_data);
        }
        if (cross_road != nullptr) // Cross Road 目录
        {
            cross_road->creat_UI_menu_parameter("Flag", &crossroad.cross_flag, bool_data);
            cross_road->creat_UI_menu_parameter("Cross Left Flag", &crossroad.cross_left_flag, bool_data);
            cross_road->creat_UI_menu_parameter("Cross Right Flag", &crossroad.cross_right_flag, bool_data);
        }
        if (obstacle != nullptr) // Obstacle 目录
        {
            UI_menu *left_obstacle = obstacle->creat_UI_menu_folder("Left Obstacle");
            UI_menu *right_obstacle = obstacle->creat_UI_menu_folder("Right Obstacle");
            if (left_obstacle != nullptr)
            {
                left_obstacle->creat_UI_menu_parameter("Flag", &roadblock.left_roadblock_flag, bool_data);
            }
            if (right_obstacle != nullptr)
            {
                right_obstacle->creat_UI_menu_parameter("Flag", &roadblock.right_roadblock_flag, bool_data);
            }
        }
        if (ramp != nullptr) // Ramp 目录
        {
            ramp->creat_UI_menu_parameter("Flag", &::ramp.flag, bool_data);
        }
        if (island != nullptr) // Island 目录
        {
            UI_menu *left_island = island->creat_UI_menu_folder("Left Island");
            UI_menu *right_island = island->creat_UI_menu_folder("Right Island");
            if (left_island != nullptr)
            {
                left_island->creat_UI_menu_parameter("Left Type", &::island.left.island_type, uint8_data);
            }
            if (right_island != nullptr)
            {
                right_island->creat_UI_menu_parameter("Right Type", &::island.right.island_type, uint8_data);
            }
        }
    }
    if(repository_fifth != NULL) // Model Parameter 目录
    {
        repository_fifth->creat_UI_menu_folder("Model Detect");
        repository_fifth->creat_UI_menu_folder("Red Block Debug");
    }
    if (repository_sixth != nullptr) // Restore Original 目录
    {
        // UI_menu *restore = repository_sixth->creat_UI_menu_folder("Restore");
    }
    // 初始化箭头光标
    arrow = first_totalnode.subnode ? first_totalnode.subnode : &first_totalnode;
    first_totalnode.link_data_init(); // 双向循环链表连接
}

/**
 * @brief 绘制发车确认对话框
 * @param void
 * @return void
 * @note 在屏幕中央绘制"是否发车"对话框，"是"对应左键，"否"对应右键
 * @author YuYu
 */
static void draw_departure_dialog(void)
{
    uint16 box_x = 20, box_y = 20, box_w = 200, box_h = 100;
    fill_rect(box_x, box_y, box_w, box_h, RGB565_BLACK);
    ips200.draw_line(box_x, box_y, box_x + box_w - 1, box_y, RGB565_YELLOW);
    ips200.draw_line(box_x, box_y + box_h - 1, box_x + box_w - 1, box_y + box_h - 1, RGB565_YELLOW);
    ips200.draw_line(box_x, box_y, box_x, box_y + box_h - 1, RGB565_YELLOW);
    ips200.draw_line(box_x + box_w - 1, box_y, box_x + box_w - 1, box_y + box_h - 1, RGB565_YELLOW);
    ips200.show_string(box_x + 15, box_y + 15, "do you want to start?");
    ips200.show_string(box_x + 25, box_y + 70, "yes");
    ips200.show_string(box_x + 160, box_y + 70, "no");
}

/**
 * @brief 回退到根菜单并重置状态
 * @param void
 * @return void
 * @note 将箭头回退到根菜单，重置光标状态，清屏为黑色背景
 * @author YuYu
 */
static void menu_reset_to_root(void)
{
    arrow = first_totalnode.subnode;
    if (!arrow)
        arrow = &first_totalnode;
    last_arrow = nullptr;
    last_totalnode = nullptr;
    arrow_lock = false;
    ips200.full(RGB565_BLACK);
}

/**
 * @brief 显示菜单系统
 * @param void
 * @return void
 * @note 显示菜单系统，包括根菜单、子菜单、参数菜单、文件夹菜单、箭头光标、参数菜单指针数组等
 * @author YuYu、mx
 */
void UI_menu_display(void)
{
    if (system_self_lock) // 已经按下退出菜单则不再进入菜单系统
        return;
    // 初始显示
    if (!arrow || !arrow->totalnode) // 回退到根菜单系统
        menu_reset_to_root();
    display_title(); // 显示当前菜单标题
    display_menu(); // 显示当前菜单
    // 预分配 OTSU 临时缓冲和 image_buffer 包装，避免反复构造和 memcpy
    cv::Mat otsu_temp;
    cv::Mat img_buf(ROW, COL, CV_8UC1, image_buffer[0]);
    while (1)
    {
        if (system_self_lock || !system_running.load()) // 退出菜单系统 / Ctrl+C
        {
            ips200.full(RGB565_BLACK); // 黑色背景
            break;
        }
        if (departure_dialog_show) // 发车确认对话框
        {
            key_num = key_scan();
            if (key_num == 4) // 左键 - 是
            {
                departure_dialog_show = false;
                system_self_lock = true; // 退出菜单系统
                ips200.full(RGB565_BLACK);
                break;
            }
            else if (key_num == 5) // 右键 - 否
            {
                departure_dialog_show = false;
                ips200.full(RGB565_BLACK);
                display_title();
                display_menu();
            }
            system_delay_ms(20);
            continue;
        }
        if (menu_action_name != nullptr) // 图像显示模式
        {
            if (camera.capture_and_convert(&gray_image_ptr, &rgb_image_ptr) == 0 && (rgb_image_ptr != nullptr || gray_image_ptr != nullptr))
            {
                uint8_t binary_img[ROW * COL];
                if (strcmp(menu_action_name, "Color Image") == 0 && rgb_image_ptr != nullptr)
                {
                    ips200.displayimage_rgb565(rgb_image_ptr, UVC_WIDTH, UVC_HEIGHT);
                    if (color_image_capture_feedback_frames > 0)
                    {
                        fill_rect(0, SCREEN_HEIGHT - 18, SCREEN_WIDTH, 18, RGB565_BLACK);
                        ips200.show_string(0, SCREEN_HEIGHT - 18,
                                           color_image_capture_last_ok ? "JPG saved: /home/root/" : "JPG save failed");
                        color_image_capture_feedback_frames--;
                    }
                }
                else if (strcmp(menu_action_name, "Gray Image") == 0 && gray_image_ptr != nullptr)
                {
                    ips200.displayimage_gray(gray_image_ptr, COL, ROW);
                }
                else if (strcmp(menu_action_name, "Binary Image") == 0 && gray_image_ptr != nullptr)
                {
                    cv::Mat gray_wrapper(ROW, COL, CV_8UC1, gray_image_ptr);
                    cv::Mat binary_wrapper(ROW, COL, CV_8UC1, binary_img);
                    float OTSU_threshold = cv::threshold(gray_wrapper, otsu_temp, 0, 255, cv::THRESH_BINARY | cv::THRESH_OTSU);
                    cv::threshold(gray_wrapper, binary_wrapper, OTSU_threshold, 255, cv::THRESH_BINARY);
                    ips200.displayimage_gray(binary_img, COL, ROW);
                }
                else if (strcmp(menu_action_name, "Customized Image") == 0 && gray_image_ptr != nullptr)
                {
                    cv::Mat gray_wrapper(ROW, COL, CV_8UC1, gray_image_ptr);
                    float OTSU_threshold = cv::threshold(gray_wrapper, otsu_temp, 0, 255, cv::THRESH_BINARY | cv::THRESH_OTSU);
                    cv::threshold(gray_wrapper, img_buf, OTSU_threshold, 255, cv::THRESH_BINARY);
                    element_debug = 1;
                    search_image_edge();
                    element_debug = 0;
                    center.obtain_middle_line(verge);
                    display_image();
                    ips200.show_string(0, 180, "differ:");ips200.show_float(60, 180, angle_line.differ_far, 3, 2);
                    ips200.show_string(0, 200, "inf:");
                    ips200.show_int(60, 200, verge.left_inflection.row, 3);ips200.show_int(90, 200, verge.left_inflection.column, 3);
                    ips200.show_int(150, 200, verge.right_inflection.row, 3);ips200.show_int(180, 200, verge.right_inflection.column, 3);
                    ips200.show_string(0, 220, "fp:");
                    ips200.show_int(60, 220, verge.left_first_point.row, 3);ips200.show_int(90, 220, verge.left_first_point.column, 3);
                    ips200.show_int(150, 220, verge.right_first_point.row, 3);ips200.show_int(180, 220, verge.right_first_point.column, 3);
                    ips200.show_string(0, 240, "lp:");
                    ips200.show_int(60, 240, verge.left_last_point.row, 3);ips200.show_int(90, 240, verge.left_last_point.column, 3);
                    ips200.show_int(150, 240, verge.right_last_point.row, 3);ips200.show_int(180, 240, verge.right_last_point.column, 3);
                }
                else if (strcmp(menu_action_name, "Model Detect") == 0 && rgb_image_ptr != nullptr && gray_image_ptr != nullptr)
                {
                    bool roi_valid = false;
                    bool roi_debug_valid = false;
                    bool saved_detect = stop.detect_RGB_red;
                    int16_t saved_blx = bottom_left_x, saved_bly = bottom_left_y;
                    int16_t saved_brw = red_block_w, saved_brh = red_block_h;
                    float saved_area = red_block_area;
                    uint8_t saved_coord_flag = model_coord_flag;
                    uint8_t saved_block_x = model_control.block_x;
                    uint8_t saved_block_y = model_control.block_y;
                    bool saved_return_flag = model_control.return_flag;
                    static cv::Mat debug_roi_img;
                    static cv::Rect debug_roi_rect;
                    cv::Mat rgb565_menu(UVC_HEIGHT, UVC_WIDTH, CV_8UC2, (void*)rgb_image_ptr);
                    static cv::Mat bgr_menu;
                    static cv::Mat frame_rgb565;
                    static cv::Mat roi_preview;
                    static cv::Mat roi_preview_rgb565;
                    cv::cvtColor(rgb565_menu, bgr_menu, cv::COLOR_BGR5652BGR);

                    memcpy(image_buffer[0], gray_image_ptr, COL * ROW * sizeof(uint8_t));
                    cv::Mat menu_binary(ROW, COL, CV_8UC1, image_buffer[0]);
                    float OTSU_threshold = cv::threshold(menu_binary, menu_binary, 0, 255, cv::THRESH_BINARY | cv::THRESH_OTSU);
                    cv::threshold(menu_binary, menu_binary, OTSU_threshold, 255, cv::THRESH_BINARY);
                    search_image_edge();
                    center.obtain_middle_line(verge);

                    model_control.return_flag = false;
                    bool detected = detect_red_block(DETECT_MIN_ROW, DETECT_MAX_ROW, DETECT_MIN_COLUMN, DETECT_MAX_COLUMN);
                    if(detected)
                    {
                        roi_debug_valid = get_model_roi(bgr_menu, debug_roi_img, debug_roi_rect, true);
                    }
                    if(detected && red_block_area > DEAL_MODEL_AREA && Active_classifier.captureFrame())
                    {
                        Active_classifier.runInference();
                        roi_valid = true;
                    }

                    cv::cvtColor(bgr_menu, frame_rgb565, cv::COLOR_BGR2BGR565);
                    ips200.show_rgb565_image(0, 0, (const uint16 *)frame_rgb565.data,
                                             UVC_WIDTH, UVC_HEIGHT,
                                             SCREEN_WIDTH, 176, 0);

                    fill_rect(0, 176, SCREEN_WIDTH, SCREEN_HEIGHT - 176, RGB565_BLACK);
                    ips200.show_string(0, 178, "Model ROI Debug");

                    if(roi_debug_valid && !debug_roi_img.empty())
                    {
                        const int preview_size = 64;
                        const int preview_x = SCREEN_WIDTH - preview_size - 8;
                        const int preview_y = 232;
                        cv::resize(debug_roi_img, roi_preview, cv::Size(preview_size, preview_size), 0, 0, cv::INTER_NEAREST);
                        cv::cvtColor(roi_preview, roi_preview_rgb565, cv::COLOR_BGR2BGR565);
                        ips200.show_rgb565_image(preview_x, preview_y, (const uint16 *)roi_preview_rgb565.data,
                                                 preview_size, preview_size,
                                                 preview_size, preview_size, 0);
                        ips200.draw_line(preview_x - 1, preview_y - 1, preview_x + preview_size, preview_y - 1, RGB565_GREEN);
                        ips200.draw_line(preview_x - 1, preview_y + preview_size, preview_x + preview_size, preview_y + preview_size, RGB565_GREEN);
                        ips200.draw_line(preview_x - 1, preview_y - 1, preview_x - 1, preview_y + preview_size, RGB565_GREEN);
                        ips200.draw_line(preview_x + preview_size, preview_y - 1, preview_x + preview_size, preview_y + preview_size, RGB565_GREEN);
                        // ips200.show_string(preview_x, 196, "ROI 40x40");
                    }
                    else
                    {
                        ips200.show_string(156, 178, "ROI invalid");
                    }

                    ips200.show_string(0, 196, detected ? "red: yes" : "red: no");
                    ips200.show_string(76, 196, roi_debug_valid ? "warp: ok" : "warp: fail");
                    ips200.show_string(0, 214, "area:");
                    ips200.show_float(46, 214, Red.area, 5, 1);
                    ips200.show_string(90, 214, "ang:");
                    ips200.show_float(126, 214, Red.angle, 4, 1);
                    ips200.show_string(0, 232, "ctr:");
                    ips200.show_int(36, 232, (int)Red.rotated_box.center.x, 3);
                    ips200.show_string(68, 232, ",");
                    ips200.show_int(78, 232, (int)Red.rotated_box.center.y, 3);
                    ips200.show_string(0, 250, "size:");
                    ips200.show_int(46, 250, (int)Red.rotated_box.size.width, 3);
                    ips200.show_string(78, 250, ",");
                    ips200.show_int(88, 250, (int)Red.rotated_box.size.height, 3);
                    ips200.show_string(0, 268, "rect:");
                    ips200.show_int(46, 268, debug_roi_rect.x, 3);
                    ips200.show_string(78, 268, ",");
                    ips200.show_int(88, 268, debug_roi_rect.y, 3);
                    ips200.show_string(0, 286, "wh:");
                    ips200.show_int(28, 286, debug_roi_rect.width, 3);
                    ips200.show_string(60, 286, ",");
                    ips200.show_int(70, 286, debug_roi_rect.height, 3);

                    if(roi_valid && Active_classifier.hasRoiRect())
                    {
                        ips200.show_string(0, 304, "cls:");
                        ips200.show_string(40, 304, Active_classifier.getPredictionLabel());
                        ips200.show_string(122, 304, "cf:");
                        ips200.show_float(152, 304, Active_classifier.getPredictionConfidence(), 1, 2);
                        Active_classifier.resetMajorityFilter();
                    }
                    else
                    {
                        ips200.show_string(0, 304, "cls: ---");
                    }

                    if (model_roi_capture_feedback_frames > 0)
                    {
                        fill_rect(0, SCREEN_HEIGHT - 18, SCREEN_WIDTH, 18, RGB565_BLACK);
                        ips200.show_string(0, SCREEN_HEIGHT - 18,
#if ENABLE_MODEL_OUTPUT_JPG == 0
                                           "Model JPG save disabled");
#elif ENABLE_MODEL_PACK_JPG == 1
                                           model_roi_capture_last_ok ? "Train JPGs saved: /home/root/" : "Train JPGs save failed");
#elif ENABLE_MODEL_ROI_JPG == 1
                                           model_roi_capture_last_ok ? "ROI JPG saved: /home/root/" : "ROI JPG save failed");
#else
                                           "Train JPG save disabled");
#endif
                        model_roi_capture_feedback_frames--;
                    }

                    stop.detect_RGB_red = saved_detect;
                    bottom_left_x = saved_blx;
                    bottom_left_y = saved_bly;
                    red_block_w = saved_brw;
                    red_block_h = saved_brh;
                    red_block_area = saved_area;
                    model_coord_flag = saved_coord_flag;
                    model_control.block_x = saved_block_x;
                    model_control.block_y = saved_block_y;
                    model_control.return_flag = saved_return_flag;
                }
                else if(strcmp(menu_action_name, "Red Block Debug") == 0 && rgb_image_ptr != NULL && gray_image_ptr != NULL)
                {
                    bool saved_detect = stop.detect_RGB_red;
                    int16_t saved_blx = bottom_left_x, saved_bly = bottom_left_y;
                    int16_t saved_brw = red_block_w, saved_brh = red_block_h;
                    float saved_area = red_block_area;
                    uint8_t saved_coord_flag = model_coord_flag;
                    uint8_t saved_block_x = model_control.block_x;
                    uint8_t saved_block_y = model_control.block_y;
                    bool saved_return_flag = model_control.return_flag;
                    cv::Mat rgb565_menu(UVC_HEIGHT, UVC_WIDTH, CV_8UC2, (void*)rgb_image_ptr);
                    static cv::Mat bgr_menu;
                    static cv::Mat bgr_menu_clean;
                    static cv::Mat frame_rgb565;
                    static cv::Mat red_preview;
                    static cv::Mat red_preview_mask;
                    static cv::Mat red_mask_preview;
                    static cv::Mat red_mask_preview_bgr;
                    static cv::Mat red_preview_rgb565;
                    cv::cvtColor(rgb565_menu, bgr_menu, cv::COLOR_BGR5652BGR);
                    bgr_menu.copyTo(bgr_menu_clean);

                    memcpy(image_buffer[0], gray_image_ptr, COL * ROW * sizeof(uint8_t));
                    cv::Mat menu_binary(ROW, COL, CV_8UC1, image_buffer[0]);
                    float OTSU_threshold = cv::threshold(menu_binary, menu_binary, 0, 255, cv::THRESH_BINARY | cv::THRESH_OTSU);
                    cv::threshold(menu_binary, menu_binary, OTSU_threshold, 255, cv::THRESH_BINARY);
                    search_image_edge();
                    center.obtain_middle_line(verge);

                    model_control.return_flag = false;
                    bool detected = detect_red_block(DETECT_MIN_ROW, DETECT_MAX_ROW, DETECT_MIN_COLUMN, DETECT_MAX_COLUMN);
                    const cv::Scalar debug_purple(255, 0, 255);
                    const cv::Scalar debug_purple_text(255, 160, 255);
                    const uint16_t debug_purple_565 = 0xF81F;
                    auto draw_quad_overlay =
                        [&](cv::Mat& canvas, const cv::Rect& display_rect, const cv::Point2f quad[4], bool draw_labels)
                    {
                        if(display_rect.width <= 0 || display_rect.height <= 0) return;
                        float sx = static_cast<float>(canvas.cols) / static_cast<float>(display_rect.width);
                        float sy = static_cast<float>(canvas.rows) / static_cast<float>(display_rect.height);
                        cv::Point pts[4];
                        for (int i = 0; i < 4; i++)
                        {
                            float local_x = (quad[i].x - display_rect.x) * sx;
                            float local_y = (quad[i].y - display_rect.y) * sy;
                            pts[i] = cv::Point((int)std::lround(local_x), (int)std::lround(local_y));
                        }
                        cv::polylines(canvas,
                                      std::vector<std::vector<cv::Point>>{{pts[0], pts[1], pts[2], pts[3]}},
                                      true, debug_purple, 1);
                        for (int i = 0; i < 4; i++)
                        {
                            cv::circle(canvas, pts[i], (canvas.cols > 80 ? 3 : 1), debug_purple, cv::FILLED);
                            if(draw_labels)
                            {
                                char label[4];
                                snprintf(label, sizeof(label), "%d", i);
                                cv::putText(canvas, label, pts[i] + cv::Point(4, -4),
                                            cv::FONT_HERSHEY_SIMPLEX, 0.35, debug_purple_text, 1);
                            }
                        }
                    };
                    auto draw_rr_overlay =
                        [&](cv::Mat& canvas, const cv::Rect& display_rect, const cv::RotatedRect& rr)
                    {
                        if(display_rect.width <= 0 || display_rect.height <= 0) return;
                        cv::Point2f rr_pts_f[4];
                        rr.points(rr_pts_f);
                        float sx = static_cast<float>(canvas.cols) / static_cast<float>(display_rect.width);
                        float sy = static_cast<float>(canvas.rows) / static_cast<float>(display_rect.height);
                        cv::Point pts[4];
                        for (int i = 0; i < 4; i++)
                        {
                            float local_x = (rr_pts_f[i].x - display_rect.x) * sx;
                            float local_y = (rr_pts_f[i].y - display_rect.y) * sy;
                            pts[i] = cv::Point((int)std::lround(local_x), (int)std::lround(local_y));
                        }
                        cv::polylines(canvas,
                                      std::vector<std::vector<cv::Point>>{{pts[0], pts[1], pts[2], pts[3]}},
                                      true, debug_purple, 1);
                    };
                    auto draw_stage_geometry =
                        [&](cv::Mat& canvas, const cv::Rect& display_rect, bool draw_labels)
                    {
                        if(!detected) return;
                        if(red_block_debug_stage_index == 6 && g_red_debug.coarse_valid)
                        {
                            draw_rr_overlay(canvas, display_rect, g_red_debug.coarse_rr);
                        }
                        else if(red_block_debug_stage_index == 7 && g_red_debug.local_bbox_valid)
                        {
                            draw_quad_overlay(canvas, display_rect, g_red_debug.local_bbox_quad, draw_labels);
                        }
                        else if(red_block_debug_stage_index == 8 && g_red_debug.fallback_valid)
                        {
                            draw_quad_overlay(canvas, display_rect, g_red_debug.fallback_quad, draw_labels);
                        }
                        else if(red_block_debug_stage_index == 9 && g_red_debug.coarse_valid)
                        {
                            draw_quad_overlay(canvas, display_rect, g_red_debug.coarse_quad, draw_labels);
                        }
                        else if(red_block_debug_stage_index == 10 && g_red_debug.chosen_valid)
                        {
                            draw_quad_overlay(canvas, display_rect, g_red_debug.chosen_quad, draw_labels);
                        }
                        else if(red_block_debug_stage_index == 11 && Red.quad_valid)
                        {
                            draw_quad_overlay(canvas, display_rect, Red.quad, draw_labels);
                        }
                        else if(Red.quad_valid)
                        {
                            draw_quad_overlay(canvas, display_rect, Red.quad, draw_labels);
                        }
                    };
                    if(detected)
                    {
                        draw_stage_geometry(bgr_menu, cv::Rect(0, 0, bgr_menu.cols, bgr_menu.rows), true);
                    }

                    if(red_block_debug_stage_index < 0 || red_block_debug_stage_index >= RED_DEBUG_STAGE_COUNT)
                    {
                        red_block_debug_stage_index = 0;
                    }
                    if(!g_red_debug.stage_images[red_block_debug_stage_index].empty() &&
                       g_red_debug.stage_rois[red_block_debug_stage_index].width > 0 &&
                       g_red_debug.stage_rois[red_block_debug_stage_index].height > 0)
                    {
                        const int mask_preview_size = MODEL_INOUT_SIZE;
                        const int mask_preview_x = 6;
                        const int mask_preview_y = 128;
                        cv::Mat stage_crop = g_red_debug.stage_images[red_block_debug_stage_index];
                        cv::Rect stage_display_rect = g_red_debug.stage_rois[red_block_debug_stage_index];
                        cv::Rect red_rect = Red.rotated_box.boundingRect() & cv::Rect(0, 0, bgr_menu.cols, bgr_menu.rows);
                        if(detected && red_rect.width > 0 && red_rect.height > 0 &&
                           stage_display_rect.width > 0 && stage_display_rect.height > 0)
                        {
                            cv::Rect stage_crop_rect = red_rect & stage_display_rect;
                            if(stage_crop_rect.width > 0 && stage_crop_rect.height > 0)
                            {
                                cv::Rect local_rect(stage_crop_rect.x - stage_display_rect.x,
                                                    stage_crop_rect.y - stage_display_rect.y,
                                                    stage_crop_rect.width, stage_crop_rect.height);
                                stage_crop = g_red_debug.stage_images[red_block_debug_stage_index](local_rect);
                                stage_display_rect = stage_crop_rect;
                            }
                        }
                        cv::resize(stage_crop, red_mask_preview, cv::Size(mask_preview_size, mask_preview_size), 0, 0, cv::INTER_NEAREST);
                        if(red_mask_preview.channels() == 1)
                        {
                            cv::cvtColor(red_mask_preview, red_mask_preview_bgr, cv::COLOR_GRAY2BGR);
                        }
                        else
                        {
                            red_mask_preview.copyTo(red_mask_preview_bgr);
                        }
                        draw_stage_geometry(red_mask_preview_bgr, stage_display_rect, false);
                        red_mask_preview_bgr.copyTo(bgr_menu(cv::Rect(mask_preview_x, mask_preview_y, mask_preview_size, mask_preview_size)));
                        cv::rectangle(bgr_menu,
                                      cv::Rect(mask_preview_x - 1, mask_preview_y - 1, mask_preview_size + 2, mask_preview_size + 2),
                                      debug_purple, 1);
                        cv::putText(bgr_menu, red_debug_stage_names[red_block_debug_stage_index], cv::Point(mask_preview_x, mask_preview_y - 4),
                                    cv::FONT_HERSHEY_SIMPLEX, 0.35, debug_purple_text, 1);
                    }

                    cv::cvtColor(bgr_menu, frame_rgb565, cv::COLOR_BGR2BGR565);
                    ips200.show_rgb565_image(0, 0, (const uint16 *)frame_rgb565.data,
                                             UVC_WIDTH, UVC_HEIGHT,
                                             SCREEN_WIDTH, 176, 0);

                    fill_rect(0, 176, SCREEN_WIDTH, SCREEN_HEIGHT - 176, RGB565_BLACK);
                    ips200.show_string(0, 178, "Red Block Debug");
                    ips200.show_string(0, 196, detected ? "red: yes" : "red: no");
                    ips200.show_string(76, 196, Red.quad_valid ? "quad: ok" : "quad: fail");
                    ips200.show_string(0, 286, "step:");
                    ips200.show_string(44, 286, red_debug_stage_names[red_block_debug_stage_index]);
                    ips200.show_string(118, 286, "U/D");
                    ips200.show_string(150, 286, g_red_debug.strategy_name);
                    ips200.show_string(0, 214, "area:");
                    ips200.show_float(46, 214, Red.area, 5, 1);
                    ips200.show_string(90, 214, "ang:");
                    ips200.show_float(126, 214, Red.angle, 4, 1);
                    ips200.show_string(0, 232, "ctr:");
                    ips200.show_int(36, 232, (int)Red.rotated_box.center.x, 3);
                    ips200.show_string(68, 232, ",");
                    ips200.show_int(78, 232, (int)Red.rotated_box.center.y, 3);
                    ips200.show_string(0, 250, "p0:");
                    ips200.show_int(28, 250, Red.quad_valid ? (int)Red.quad[0].x : 0, 3);
                    ips200.show_string(60, 250, ",");
                    ips200.show_int(70, 250, Red.quad_valid ? (int)Red.quad[0].y : 0, 3);
                    ips200.show_string(118, 250, "p1:");
                    ips200.show_int(146, 250, Red.quad_valid ? (int)Red.quad[1].x : 0, 3);
                    ips200.show_string(178, 250, ",");
                    ips200.show_int(188, 250, Red.quad_valid ? (int)Red.quad[1].y : 0, 3);
                    ips200.show_string(0, 268, "p2:");
                    ips200.show_int(28, 268, Red.quad_valid ? (int)Red.quad[2].x : 0, 3);
                    ips200.show_string(60, 268, ",");
                    ips200.show_int(70, 268, Red.quad_valid ? (int)Red.quad[2].y : 0, 3);
                    ips200.show_string(118, 268, "p3:");
                    ips200.show_int(146, 268, Red.quad_valid ? (int)Red.quad[3].x : 0, 3);
                    ips200.show_string(178, 268, ",");
                    ips200.show_int(188, 268, Red.quad_valid ? (int)Red.quad[3].y : 0, 3);

                    cv::Rect red_rect = Red.rotated_box.boundingRect();
                    red_rect &= cv::Rect(0, 0, bgr_menu.cols, bgr_menu.rows);
                    if(detected && red_rect.width > 0 && red_rect.height > 0)
                    {
                        const int preview_size = MODEL_INOUT_SIZE;
                        const int preview_x = SCREEN_WIDTH - preview_size - 8;
                        const int preview_y = 206;
                        red_preview = bgr_menu_clean(red_rect).clone();
                        red_preview_mask = cv::Mat::zeros(red_rect.height, red_rect.width, CV_8UC1);
                        cv::Point preview_pts[4];
                        if (Red.quad_valid)
                        {
                            for (int i = 0; i < 4; i++)
                            {
                                preview_pts[i].x = (int)std::lround(Red.quad[i].x) - red_rect.x;
                                preview_pts[i].y = (int)std::lround(Red.quad[i].y) - red_rect.y;
                            }
                        }
                        else
                        {
                            cv::Point2f box_pts_f[4];
                            Red.rotated_box.points(box_pts_f);
                            for (int i = 0; i < 4; i++)
                            {
                                preview_pts[i].x = (int)std::lround(box_pts_f[i].x) - red_rect.x;
                                preview_pts[i].y = (int)std::lround(box_pts_f[i].y) - red_rect.y;
                            }
                        }
                        cv::fillConvexPoly(red_preview_mask, preview_pts, 4, cv::Scalar(255));
                        cv::Mat masked_preview = cv::Mat::zeros(red_preview.size(), red_preview.type());
                        red_preview.copyTo(masked_preview, red_preview_mask);
                        red_preview = masked_preview;
                        cv::resize(red_preview, red_preview, cv::Size(preview_size, preview_size), 0, 0, cv::INTER_NEAREST);
                        cv::cvtColor(red_preview, red_preview_rgb565, cv::COLOR_BGR2BGR565);
                        ips200.show_rgb565_image(preview_x, preview_y, (const uint16 *)red_preview_rgb565.data,
                                                 preview_size, preview_size,
                                                 preview_size, preview_size, 0);
                        ips200.draw_line(preview_x - 1, preview_y - 1, preview_x + preview_size, preview_y - 1, debug_purple_565);
                        ips200.draw_line(preview_x - 1, preview_y + preview_size, preview_x + preview_size, preview_y + preview_size, debug_purple_565);
                        ips200.draw_line(preview_x - 1, preview_y - 1, preview_x - 1, preview_y + preview_size, debug_purple_565);
                        ips200.draw_line(preview_x + preview_size, preview_y - 1, preview_x + preview_size, preview_y + preview_size, debug_purple_565);
                        ips200.show_string(preview_x - 2, 188, "Red Block");
                    }
                    else
                    {
                        ips200.show_string(146, 206, "No Block");
                    }

                    stop.detect_RGB_red = saved_detect;
                    bottom_left_x = saved_blx;
                    bottom_left_y = saved_bly;
                    red_block_w = saved_brw;
                    red_block_h = saved_brh;
                    red_block_area = saved_area;
                    model_coord_flag = saved_coord_flag;
                    model_control.block_x = saved_block_x;
                    model_control.block_y = saved_block_y;
                    model_control.return_flag = saved_return_flag;
                }
            }
            uint8_t key = key_scan();
            if (key == 5)
            {
                menu_action_name = nullptr;
                color_image_capture_feedback_frames = 0;
                model_roi_capture_feedback_frames = 0;
                ips200.full(RGB565_BLACK);
                display_title();
                display_menu();
            }
            else if (strcmp(menu_action_name, "Color Image") == 0 && key == 4)
            {
                color_image_capture_last_ok = (camera.save_current_frame_jpg() == 0);
                color_image_capture_feedback_frames = 25;
            }
            else if (strcmp(menu_action_name, "Model Detect") == 0 && key == 4)
            {
#if ENABLE_MODEL_OUTPUT_JPG == 0
                model_roi_capture_last_ok = false;
#elif ENABLE_MODEL_PACK_JPG == 1
                model_roi_capture_last_ok = Active_classifier.save_current_training_pack_jpgs();
#elif ENABLE_MODEL_ROI_JPG == 1
                model_roi_capture_last_ok = Active_classifier.save_current_roi_jpg();
#else
                model_roi_capture_last_ok = false;
#endif
                model_roi_capture_feedback_frames = 25;
            }
            else if (strcmp(menu_action_name, "Red Block Debug") == 0 && key != 0)
            {
                if (key == 1) // 上键 - 切换到上一个调试阶段
                {
                    red_block_debug_stage_index--;
                    if (red_block_debug_stage_index < 0)
                        red_block_debug_stage_index = RED_DEBUG_STAGE_COUNT - 1;
                }
                else if (key == 2) // 下键 - 切换到下一个调试阶段
                {
                    red_block_debug_stage_index++;
                    if (red_block_debug_stage_index >= RED_DEBUG_STAGE_COUNT)
                        red_block_debug_stage_index = 0;
                }
            }
            system_delay_ms(20);
            continue;
        }
        if (!arrow || !arrow->totalnode) // 回退到根菜单系统
        {
            menu_reset_to_root();
            display_title(); // 显示当前菜单标题
            display_menu(); // 显示当前菜单
        }
        key_num = key_scan(); // 扫描按键
        if (key_num != 0) // 有按键按下
        {
            arrow_scan(); // 扫描方向键
            if (menu_action_name != nullptr)
                continue;
            if (departure_dialog_show)
                continue; // 对话框已显示，跳过菜单重绘
            ips200.full(RGB565_BLACK); // 黑色背景
            display_title(); // 显示当前菜单标题
            display_menu(); // 显示当前菜单
        }
        system_delay_ms(20); // 延时，防止CPU占用过高
    }
}

/**
 * @brief 创建菜单项
 * @param nownode 子菜单指针
 * @param name 菜单项名称
 * @param data 菜单项数据
 * @param type 菜单项类型
 * @return void
 * @note 向当前菜单节点添加子菜单项
 * @author YuYu
 */
void UI_menu::creat_UI_menu(UI_menu *nownode, const char name[], void *data, menu_type type)
{
    if (this->type != menu_folder) // 只有文件夹才能添加子项
        return;
    // 初始化子菜单项（构造函数已零初始化，仅需设非零字段）
    nownode->name = name;
    nownode->totalnode = this;
    nownode->data = data;
    nownode->type = type;
    // 添加子菜单项
    if (member == 0)
        subnode = nownode; // 第一个子节点
    else
    {
        UI_menu *p = subnode;
        while (p->nextnode != nullptr)
            p = p->nextnode;
        p->nextnode = nownode;
        nownode->lastnode = p;
    }
    nownode->sequence_number = member;
    member++; // 父节点成员数加一
}

/**
 * @brief 创建文件夹菜单项
 * @param name 菜单项名称
 * @return UI_menu* 文件夹菜单项指针，菜单已满返回 nullptr
 * @note 从静态数组中分配并添加文件夹子节点
 * @author YuYu
 */
UI_menu *UI_menu::creat_UI_menu_folder(const char name[])
{
    if (menu_array_index >= MENU_MAX_SIZE)
        return nullptr;
    UI_menu *nownode = &menu_array[menu_array_index++];
    creat_UI_menu(nownode, name, nullptr, menu_folder);
    return nownode;
}

/**
 * @brief 创建参数菜单项
 * @param name 菜单项名称
 * @param data 菜单项数据
 * @param type 菜单项类型
 * @return void
 * @note 从静态数组中分配并添加参数子节点
 * @author YuYu
 */
void UI_menu::creat_UI_menu_parameter(const char name[], void *data, menu_type type)
{
    if (menu_array_index >= MENU_MAX_SIZE)
        return;
    UI_menu *nownode = &menu_array[menu_array_index++];
    creat_UI_menu(nownode, name, data, type);
}

/**
 * @brief 初始化双向循环链表
 * @param void
 * @return void
 * @note 递归处理当前节点及其所有子菜单，形成双向循环链表
 * @author YuYu
 */
void UI_menu::link_data_init(void)
{
    if (!subnode)
        return;
    UI_menu *first = subnode;
    UI_menu *current = first;
    while (current->nextnode) // 先连接 next/last (形成双向链表)
    {
        current->nextnode->lastnode = current;
        current = current->nextnode;
    }
    first->lastnode = current;
    current->nextnode = first; // 循环闭环
    current = first;
    do {
        if (current->type == menu_folder)
            current->link_data_init(); // 递归处理子菜单
        current = current->nextnode;
    } while (current != first);
}

/**
 * @brief 计算字符串宽度
 * @param string 字符串指针
 * @return int16_t 字符串宽度，单位为像素
 * @note 计算字符串宽度，包括 ASCII 字符、2 字节 UTF-8（如带音标的拉丁文，不常见）和3 字节 UTF-8（中文）
 * @author YuYu
 */
static int16_t calculate_string_width(const char *string)
{
    int16_t width = 0;
    for (int16_t i = 0; string[i] != '\0'; i++)
    {
        unsigned char length = string[i];
        if (length < 0x80) // ASCII 字符：8 像素宽
            width += 8;
        else if ((length & 0xE0) == 0xC0 && string[i + 1] != '\0') // 2 字节 UTF-8（如带音标的拉丁文，不常见）：16 像素
        {
            width += 16;
            i++;
        }
        else if ((length & 0xF0) == 0xE0 && string[i+1] != '\0' && string[i+2] != '\0') // 3 字节 UTF-8（中文）：16 像素
        {
            width += 16;
            i += 2;
        }
    }
    return width;
}

/**
 * @brief 显示当前菜单标题
 * @param void
 * @return void
 * @note 显示当前菜单标题，包括根菜单、子菜单、参数菜单、文件夹菜单等
 * @author YuYu
 */
void display_title(void)
{
    if (!arrow || !arrow->totalnode)
        return;
    if (arrow_lock)
        ips200.show_float(0, 0, step_unit[step_index], 1, 2);
    const char *title = "UI MENU";
    if (arrow != nullptr && arrow->totalnode != nullptr)
        title = arrow->totalnode->name;
    int16_t length = calculate_string_width(title);
    int8_t x = (SCREEN_WIDTH - length) / 2;
    ips200.show_string(x, (0 * SCREEN_FONT_SIZE), title);
    // 标题分隔线
    ips200.draw_line(0, (SCREEN_FONT_SIZE + 1), SCREEN_WIDTH, (SCREEN_FONT_SIZE + 1), DEFAULT_PENCOLOR);
    ips200.draw_line(0, (SCREEN_FONT_SIZE + 2), SCREEN_WIDTH, (SCREEN_FONT_SIZE + 2), DEFAULT_PENCOLOR);
}

/**
 * @brief 填充矩形
 * @param x 矩形左上角 x 坐标
 * @param y 矩形左上角 y 坐标
 * @param w 矩形宽度
 * @param h 矩形高度
 * @param color 填充颜色
 * @return void
 * @note 填充矩形，包括边框和内部
 * @author YuYu
 */
static void fill_rect(uint16 x, uint16 y, uint16 w, uint16 h, uint16 color)
{
    for (uint16 row = y; row < y + h; row++)
        ips200.draw_line(x, row, x + w - 1, row, color);
}

/**
 * @brief 显示当前菜单
 * @param void
 * @return void
 * @note 显示当前菜单，包括子菜单项、参数菜单项、文件夹菜单项等
 * @author YuYu
 */
void display_menu(void)
{
    if (!arrow || !arrow->totalnode)
        return;
    UI_menu *h = arrow->totalnode;  // 当前要显示的菜单层级
    UI_menu *s = h->subnode;
    for (int16_t i = 0; i < h->member; i++)
    {
        if (s == nullptr)
            break;
        int16_t y_pos = (i + 1) * SCREEN_FONT_SIZE + 4;
        if (s == arrow)
        {
            int16_t name_width = calculate_string_width(s->name);
            int16_t highlight_left = 25;
            if (highlight_left < 0)
                highlight_left = 0;
            int16_t highlight_right = 35 + name_width;
            fill_rect(highlight_left, y_pos + 1, highlight_right - highlight_left, 18, RGB565_WHITE);
            ips200.set_pen_color(RGB565_BLACK);
            ips200.set_background_color(RGB565_WHITE);
        }
        // 显示菜单项名称
        ips200.show_string(30, y_pos + 2, s->name);
        if (s == arrow)
        {
            ips200.set_pen_color(DEFAULT_PENCOLOR);
            ips200.set_background_color(DEFAULT_BGCOLOR);
        }
        // 显示选中标记
        if (s->select)
            ips200.show_string((SCREEN_WIDTH - 20), y_pos, "<<");
        else
            ips200.show_string((SCREEN_WIDTH - 20), y_pos, "  ");
        // 显示菜单项数值
        switch (s->type)
        {
            case int8_data:
                ips200.show_int((SCREEN_WIDTH - 70), y_pos, *(int8_t *)s->data, 3);
                break;
            case int16_data:
                ips200.show_int((SCREEN_WIDTH - 70), y_pos, *(int16_t *)s->data, 3);
                break;
            case int32_data:
                ips200.show_int((SCREEN_WIDTH - 70), y_pos, *(int32_t *)s->data, 3);   
                break;
            case uint8_data:
                ips200.show_int((SCREEN_WIDTH - 70), y_pos, *(uint8_t *)s->data, 3);
                break;
            case uint16_data:
                ips200.show_int((SCREEN_WIDTH - 70), y_pos, *(uint16_t *)s->data, 3);  
                break;
            case uint32_data:
                ips200.show_int((SCREEN_WIDTH - 70), y_pos, *(uint32_t *)s->data, 3);
                break;
            case float_data:
                ips200.show_float((SCREEN_WIDTH - 70), y_pos, *(float *)s->data, 3, 1);
                break;
            case bool_data:
                ips200.show_string((SCREEN_WIDTH - 70), y_pos, (*(bool *)s->data) ? "True" : "False");
                break;
            default:
                break;
        }
        // 显示箭头
        if (s == arrow)
            ips200.show_string(0, y_pos + 2, ">>");
        else
            ips200.show_string(0, y_pos + 2, "  ");
        s = s->nextnode; // 移动到下一个节点
    }
    int16_t bottom_line_y = (h->member + 1) * SCREEN_FONT_SIZE + 6;
    ips200.draw_line(0, bottom_line_y + 1, SCREEN_WIDTH, bottom_line_y + 1, DEFAULT_PENCOLOR);
    ips200.draw_line(0, bottom_line_y + 2, SCREEN_WIDTH, bottom_line_y + 2, DEFAULT_PENCOLOR);
    int16_t help_y = bottom_line_y + 6;
    if (arrow_lock)
    {
        ips200.show_string(90, help_y, "+Value");
        ips200.show_string(40, help_y + 18, "Step   Start   Exit");
        ips200.show_string(90, help_y + 36, "-Value");
    }
    else
    {
        ips200.show_string(95, help_y, "+Move");
        ips200.show_string(40, help_y + 18, "Into   Start   Back");
        ips200.show_string(95, help_y + 36, "-Move");
    }
    last_arrow = arrow;
    last_totalnode = h;  // 记录当前菜单层级
}

/**
 * @brief 上移箭头光标
 * @param void
 * @return void
 * @note 上移箭头光标，将箭头光标移动到上一个菜单项
 * @author YuYu
 */
static void arrow_up(void)
{
    if (arrow->totalnode && arrow->totalnode->subnode)
    {
        UI_menu *parent = arrow->totalnode;
        UI_menu *current = arrow;
        arrow = arrow->lastnode;
        if (arrow->totalnode != parent)
            arrow = current;
    }
}

/**
 * @brief 下移箭头光标
 * @param void
 * @return void
 * @note 下移箭头光标，将箭头光标移动到下一个菜单项
 * @author YuYu
 */
static void arrow_down(void)
{
    if (arrow->totalnode && arrow->totalnode->subnode)
    {
        UI_menu *parent = arrow->totalnode;
        UI_menu *current = arrow;
        arrow = arrow->nextnode;
        if (arrow->totalnode != parent)
            arrow = current;
    }
}

/**
 * @brief 进入子菜单项
 * @param void
 * @return void
 * @note 进入子菜单项，将箭头光标移动到子菜单项
 * @author YuYu
 */
static void arrow_enter(void) // 进入子菜单
{
    if (arrow->type == menu_folder && arrow->member > 0)
    {
        arrow = arrow->subnode;
        ips200.clear();
        last_arrow = nullptr;
        last_totalnode = nullptr;
        // system_self_lock = false;
    }
}

/**
 * @brief 退出子菜单项
 * @param void
 * @return void
 * @note 退出子菜单项，将箭头光标移动到上一级菜单项
 * @author YuYu
 */
static void arrow_quit(void) // 退出子菜单
{
    if (arrow->totalnode && arrow->totalnode->totalnode != nullptr)
    {
        arrow = arrow->totalnode;
        ips200.clear();
        last_arrow = nullptr;
        last_totalnode = nullptr;
        // system_self_lock = false;
    }
}

/**
 * @brief 扫描按键
 * @param void
 * @return void
 * @note 扫描按键，包括上移、下移、进入子菜单项、退出子菜单项、确认选择、锁定编辑、退出编辑等
 * @author YuYu
 */
void arrow_scan(void)
{
    if (key_num == 1) // Up Button
    {
        if (!arrow_lock)
            arrow_up();
        else
            key_increase();
    }
    if (key_num == 2) // Down Button
    {
        if (!arrow_lock)
            arrow_down();
        else
            key_decrease();
    }
    if (key_num == 3) // Mid Button
    {
        departure_dialog_show = true;
        ips200.full(RGB565_BLACK);
        draw_departure_dialog();
    }
    if (key_num == 4) // Left Button
    {
        if (arrow->type == menu_folder)
        {
            if (strcmp(arrow->name, "Color Image") == 0
                || strcmp(arrow->name, "Gray Image") == 0
                || strcmp(arrow->name, "Binary Image") == 0
                || strcmp(arrow->name, "Customized Image") == 0
                || strcmp(arrow->name, "Model Detect") == 0
                || strcmp(arrow->name, "Red Block Debug") == 0)
            {
                menu_action_name = arrow->name;
            }
            else
            {
                arrow_enter();
            }
        }
        else if (arrow->type != bool_data)
        {
            if (!arrow_lock)
            {
                arrow->select = true;
                arrow_lock = true;
            }
            else
            {
                step_index++;
                if (step_index >= STEP_LENGTH)
                    step_index = 0;
            }
        }
    }
    if (key_num == 5) // Right Button
    {
       if (!arrow_lock)
           arrow_quit();
       else
       {
           // 退出锁定状态
           arrow->select = false;
           arrow_lock = false;
       }
    }
}
//=================================================== 菜单 =================================================

//=================================================== 按键 =================================================
/**
 * @brief 选择当前菜单项
 * @param void
 * @return void
 * @note 选择当前菜单项，将选中标记切换到当前菜单项上
 * @author YuYu
 */
void key_select(void)
{
    // start_departure = 0;
    if (arrow->type != menu_folder && arrow->type != bool_data)
    {
        arrow->select = !arrow->select;
        arrow_lock = !arrow_lock;
    }
}

/**
 * @brief 调整当前菜单项的值
 * @param sign 调整方向 (+1: 增加, -1: 减少)
 * @return void
 * @note 根据当前菜单项的类型进行增减
 * @author YuYu
 */
static void key_adjust(int8_t sign)
{
    switch (arrow->type)
    {
        case int8_data:  *(int8_t *)arrow->data += (int8_t)step_unit[step_index] * sign; break;
        case int16_data: *(int16_t *)arrow->data += (int16_t)step_unit[step_index] * sign; break;
        case int32_data: *(int32_t *)arrow->data += (int32_t)step_unit[step_index] * sign; break;
        case uint8_data: *(uint8_t *)arrow->data += (uint8_t)step_unit[step_index] * sign; break;
        case uint16_data:*(uint16_t *)arrow->data += (uint16_t)step_unit[step_index] * sign; break;
        case uint32_data:*(uint32_t *)arrow->data += (uint32_t)step_unit[step_index] * sign; break;
        case float_data: *(float *)arrow->data += step_unit[step_index] * sign; break;
        default: break;
    }
}

void key_increase(void) { key_adjust(1); }
void key_decrease(void) { key_adjust(-1); }

/**
 * @brief 扫描按键
 * @param void
 * @return uint8_t 按键号，0 表示无按键按下，1 ~ KEY_MAX_NUMBER 表示按键号
 * @note 扫描按键，包括上移、下移、进入子菜单项、退出子菜单项、确认选择、锁定编辑、退出编辑等
 * @author YuYu
 */
uint8_t key_scan(void)
{
    for (int i = 0; i < KEY_MAX_NUMBER; i++)
    {
        if (keys[i]->get_level() == 0) // 按键按下
        {
            system_delay_ms(KEY_WAIT_MS);
            if (keys[i]->get_level() == 0)
            {
                while (keys[i]->get_level() == 0);
                system_delay_ms(KEY_WAIT_MS);
                return (i + 1); // 返回按键号 1 ~ KEY_MAX_NUMBER
            }
        }
    }
    return 0;
}
//=================================================== 按键 =================================================
