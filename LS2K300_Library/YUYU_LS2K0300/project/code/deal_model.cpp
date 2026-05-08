#include "deal_model.h"

// model
uint8_t model_type = 0; // Weapon(left):1;Supplies(right):2;Vehicle:3
uint8_t last_model_type = 0;
uint8_t model_x = 0;
uint8_t model_y = 0;
uint8_t model_coord_flag = 0; // 0:未获取坐标 1:已获取坐标
float red_block_area = 0.0f; // 红色色块面积
float model_area = 0.0f; // 模型面积
int16_t bottom_left_x = 0, bottom_left_y = 0, red_block_w = 0, red_block_h = 0;
int8_t model_output[5] = {-1, -1, -1, -1, -1}; // 模型输出缓冲区（根据实际模型输出调整）
const char* class_labels[] = {"Supplies", "Vehicle", "Weapon"}; // 需要与train.py提示顺序一致
RedBlockDebugOverlay red_block_debug_overlay = {};

static void clear_red_block_debug_overlay(void)
{
    red_block_debug_overlay.valid = false;
    red_block_debug_overlay.row_min = 0;
    red_block_debug_overlay.row_max = 0;
    red_block_debug_overlay.col_min = 0;
    red_block_debug_overlay.col_max = 0;
    for(int16_t row = 0; row < UVC_HEIGHT; row++)
    {
        red_block_debug_overlay.left_bound[row] = -1;
        red_block_debug_overlay.right_bound[row] = -1;
        red_block_debug_overlay.line_valid[row] = 0;
    }
}

/****************************** model ******************************/
/**
 * @brief 搜索红色色块
 * @param min_row 最小行索引
 * @param max_row 最大行索引
 * @param min_col 最小列索引
 * @param max_col 最大列索引
 * @return void
 * @note 搜索红色色块，返回其左下角坐标和宽度高度
 * @author YuYu
 */
void detect_red_block(int16_t min_row, int16_t max_row, int16_t min_col, int16_t max_col)
{
    bool find_block = false;
    if(rgb_image == NULL)
    {
        clear_red_block_debug_overlay();
        stop.detect_RGB_red = false;
        return;
    }
    cv::Mat rgb565_img(UVC_HEIGHT, UVC_WIDTH, CV_8UC2, rgb_image);
    static cv::Mat bgr_img;
    cv::cvtColor(rgb565_img, bgr_img, cv::COLOR_BGR5652BGR);
    if(bgr_img.empty())
    {
        clear_red_block_debug_overlay();
        stop.detect_RGB_red = false;
        return;
    }
    // 边界处理
    int16_t row_min = std::min(min_row, max_row);
    int16_t row_max = std::max(min_row, max_row);
    int16_t col_min = std::min(min_col, max_col);
    int16_t col_max = std::max(min_col, max_col);
    row_min = std::max(static_cast<int16_t>(0), row_min);
    row_max = std::min(static_cast<int16_t>(bgr_img.rows), row_max);
    col_min = std::max(static_cast<int16_t>(0), col_min);
    col_max = std::min(static_cast<int16_t>(bgr_img.cols), col_max);
    if(row_max <= row_min || col_max <= col_min)
    {
        clear_red_block_debug_overlay();
        stop.detect_RGB_red = false;
        return;
    }
    clear_red_block_debug_overlay();
    red_block_debug_overlay.valid = true;
    red_block_debug_overlay.row_min = row_min;
    red_block_debug_overlay.row_max = row_max;
    red_block_debug_overlay.col_min = col_min;
    red_block_debug_overlay.col_max = col_max;
    // 提取矩形框 ROI
    cv::Rect roi_rect(col_min, row_min, (col_max - col_min), (row_max - row_min));
    cv::Mat roi = bgr_img(roi_rect);
    static cv::Mat hsv;
    cv::cvtColor(roi, hsv, cv::COLOR_BGR2HSV);
    // 红色 HSV 检测
    static cv::Mat mask1, mask2, red_mask;
    cv::inRange(hsv, cv::Scalar(0, 80, 60), cv::Scalar(15, 255, 255), mask1);
    cv::inRange(hsv, cv::Scalar(165, 80, 60), cv::Scalar(180, 255, 255), mask2);
    red_mask = mask1 | mask2;
    // 用左右边界生成 mask, 裁剪到赛道内
    static cv::Mat boundary_mask(red_mask.rows, red_mask.cols, CV_8UC1, cv::Scalar(0));
    boundary_mask.setTo(cv::Scalar(0));  // 全黑
    for(int16_t r = row_min; r < row_max; r++)
    {
        const int16_t local_r = r - row_min;  // 相对于 roi 的行索引
        const int16_t verge_row = r / 2;      // 边线数据来自半分辨率灰度图
        if(verge_row < 0 || verge_row >= ROW)
        {
            continue;
        }

        const bool left_valid = (verge.left[verge_row].flag == 1);
        const bool right_valid = (verge.right[verge_row].flag == 1);
        if(!left_valid && !right_valid)
        {
            continue;
        }

        int16_t left_bound = 0;
        int16_t right_bound = 0;
        if(left_valid && right_valid)
        {
            left_bound = static_cast<int16_t>(verge.left[verge_row].column * 2 + 3);
            right_bound = static_cast<int16_t>(verge.right[verge_row].column * 2 - 3);
        }
        else if(left_valid)
        {
            left_bound = static_cast<int16_t>(verge.left[verge_row].column * 2 + 10);
            right_bound = static_cast<int16_t>(RIGHT_BOUNDARY_COLUMN * 2 - 3);
        }
        else if(right_valid)
        {
            left_bound = static_cast<int16_t>(LEFT_BOUNDARY_COLUMN * 2 + 3);
            right_bound = static_cast<int16_t>(verge.right[verge_row].column * 2 - 10);
        }
        else
        {
            continue;
        }

        // 与全分辨率 ROI 取交集
        left_bound = std::max(left_bound, col_min);
        right_bound = std::min(right_bound, col_max);
        if(left_bound < right_bound)
        {
            const int16_t local_left = left_bound - col_min;
            const int16_t local_right = right_bound - col_min;
            boundary_mask.row(local_r).colRange(local_left, local_right).setTo(cv::Scalar(255));
            red_block_debug_overlay.left_bound[r] = left_bound;
            red_block_debug_overlay.right_bound[r] = right_bound - 1;
            red_block_debug_overlay.line_valid[r] = 1;
        }
    }
    // 红色 mask AND 边界 mask = 只保留赛道内的红色区域
    static cv::Mat final_mask;
    cv::bitwise_and(red_mask, boundary_mask, final_mask);
    // 形态学操作
    static cv::Mat kernel;
    if(kernel.empty())
    {
        kernel = cv::getStructuringElement(cv::MORPH_RECT, cv::Size(3, 3));
    }
    cv::morphologyEx(final_mask, final_mask, cv::MORPH_OPEN, kernel, cv::Point(-1, -1), 1);
    cv::morphologyEx(final_mask, final_mask, cv::MORPH_CLOSE, kernel, cv::Point(-1, -1), 1);
    // 连通域分析
    static std::vector<std::vector<cv::Point>> contours;
    static std::vector<cv::Vec4i> hierarchy;
    contours.clear();
    hierarchy.clear();
    cv::findContours(final_mask, contours, hierarchy, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
    double max_area = 0;
    cv::Rect best_rect;
    for(size_t i = 0; i < contours.size(); ++i)
    {
        red_block_area = cv::contourArea(contours[i]);
        if(red_block_area < MIN_AREA) continue;
        // printf("area: %.2f\n", red_block_area);
        cv::Moments m = cv::moments(contours[i]);
        if(m.m00 == 0) continue;
        double cx = m.m10 / m.m00 + col_min;  // 绝对 x
        cv::Rect current_rect = cv::boundingRect(contours[i]);
        double absolute_y = current_rect.y + row_min + current_rect.height / 2;
        bool box_center = ((cx - col_min) >= (col_max - col_min) * CENTER_TOLERANCE) 
                       && ((cx - col_min) <= (col_max - col_min) * (1.0f - CENTER_TOLERANCE));
        bool box_enough = red_block_area > MIN_AREA && red_block_area < MAX_AREA;
        if(box_center && box_enough)
        {
            find_block = true;
            if(model_coord_flag == 0)
            {
                model_coord_flag = 1;
                model_x = cx;
                model_y = absolute_y;
                model_control.block_x = (uint8_t)(cx/2);
                model_control.block_y = (uint8_t)(absolute_y/2);
                model_control.turn_count = (int16_t)(MODEL_STANDER_COUNT + abs(WANT_START_ROW - model_control.block_y) * 0.2);
                model_control.return_count = (int16_t)(MODEL_STANDER_COUNT + abs(WANT_START_ROW - model_control.block_y) * 0.8);
                printf("[SUCCESS] Red Block Found!\r\n");
                printf("\033[1;33m[DEBUG]\033[0m model coord: (%d, %d)\n", model_control.block_y, model_control.block_x);
                printf("\033[1;33m[DEBUG]\033[0m turn_count: %d, return_count: %d\n", model_control.turn_count, model_control.return_count);
            }
            if(red_block_area > max_area)
            {
                max_area = red_block_area;
                best_rect = current_rect;
            }
        }
    }
    if(find_block)
    {
        bottom_left_x = best_rect.x + col_min;
        bottom_left_y = best_rect.y + row_min + best_rect.height;
        red_block_w = best_rect.width;
        red_block_h = best_rect.height;
        model_area = red_block_w * red_block_h;
        stop.detect_RGB_red = true;
    }
}

uint8_t model_index_categorize(void)
{
    uint8_t type = 0;
    switch (classifier.getPredictionIndex())
    {
        case Weapon:        //武器
            type = 1;
            break;
        case Supplies:      //物资
            type = 2;
            break;
        case Vehicle:       //载具
            type = 3;
            break;
        default:
            break;
    }
    return type;
}

/**
 * @brief 搜索模型
 * @param void
 * @return void
 * @note 搜索模型，返回其类型
 * @author YuYu
 */
// void detect_model(void)
// {
//     // 模型识别
//     static int16_t i = 0;
//     i++;
//     model_type = 3;
//     // 识别到模型时改变偏差实现转弯
//     // if(model_type != 0)
//     // {
//     //     float model_differ = 0.0;
//     //     if(model_type == 1) // Left
//     //     {
//     //         model_differ = angle_line.differ_far + 40;
//     //     }
//     //     else if(model_type == 2) // Right
//     //     {
//     //         model_differ = angle_line.differ_far - 40;
//     //     }
//     //     else if(model_type == 3) // Str
//     //     {
//     //         model_differ = angle_line.differ_far;
//     //     }
//     //     angle_line.differ_far = model_differ;
//     // }
//     if(i >= 5) // 假设0.03s识别完模型
//     {
//         stop.detect_RGB_red = false;
//         stop.misjudge_flag = true;
//         model_type = 0;
//         classifier.resetMajorityFilter(); // 清除滤波器状态，避免误判持续影响后续识别(静态测试保持注释状态,车辆动态识别时启用)
//         i = 0;
//     }
// }

static bool model_finish_flag = false;

void detect_model(void)
{
    // 模型识别
    static uint8_t i = 0;
    model_output[i] = classifier.getPredictionIndex();
    i = (i + 1) % 5;
    if(model_output[0] == model_output[1] && model_output[0] != -1 && model_finish_flag == false)
    {
        model_type = model_index_categorize();
        model_finish_flag = true;
        printf("model output: %s; model type: %d\n", classifier.getPredictionLabel(), model_type);
    }
    else if (model_output[1] == model_output[2] && model_output[1] != -1 && model_finish_flag == false)
    {
        model_type = model_index_categorize();
        model_finish_flag = true;
        printf("model output: %s; model type: %d\n", classifier.getPredictionLabel(), model_type);
    }
    else if (model_output[2] == model_output[3] && model_output[2] != -1 && model_finish_flag == false)
    {
        model_type = model_index_categorize();
        model_finish_flag = true;
        printf("model output: %s; model type: %d\n", classifier.getPredictionLabel(), model_type);
    }
    else if (i > 3 && model_finish_flag == false)
    {
        model_type = 0;
        model_finish_flag = true;
        printf("model output failed; model type: %d\n", model_type);
    }
    if(model_finish_flag == true)
    {
        i = 0;
        classifier.resetMajorityFilter(); // 清除滤波器状态，避免误判持续影响后续识别(静态测试保持注释状态,车辆动态识别时启用)
        memset(model_output, -1, sizeof(model_output));
        model_finish_flag = false;
    }
}
/****************************** model ******************************/
  
/****************************** filter ******************************/
/**
 * @brief 初始化多数投票滤波器
 * @param window_size 滑动窗口大小
 * @param max_classes 类别总数（假设类别ID从0到max_classes-1）
 * @return MajorityVoteFilter* 多数投票滤波器指针
 * @note 初始化多数投票滤波器，用于对模型识别结果进行滑动窗口滤波
 * @author 毛线
 */
MajorityVoteFilter* majority_vote_init(int16_t window_size, int16_t max_classes)
{
    if(window_size <= 0 || max_classes <= 0)
    {
        return NULL;
    }
    MajorityVoteFilter *filter = (MajorityVoteFilter*)malloc(sizeof(MajorityVoteFilter));
    if(!filter) 
    {
        return NULL;
    }
    // 初始化窗口
    filter->window_size = window_size;
    filter->max_classes = max_classes;
    filter->history = (int16_t*)calloc(window_size, sizeof(int16_t));
    filter->counts = (int16_t*)calloc(max_classes, sizeof(int16_t));
    filter->head = 0;
    filter->filled = 0;
    // 初始化计数数组
    if(!filter->history || !filter->counts)
    {
        free(filter->history);
        free(filter->counts);
        free(filter);
        return NULL;
    }
    return filter;
}

/**
 * @brief 释放多数投票滤波器资源
 * @param filter 多数投票滤波器指针
 * @return void
 * @note 释放多数投票滤波器占用的内存资源
 * @author 毛线
 */
void majority_vote_free(MajorityVoteFilter *filter)
{
    if(filter)
    {
        free(filter->history);
        free(filter->counts);
        free(filter);
    }
}

/**
 * @brief 更新多数投票滤波器
 * @param filter 多数投票滤波器指针
 * @param class_id 类别ID（0到max_classes-1）
 * @return int 更新后的多数投票结果（0到max_classes-1）
 * @note 更新多数投票滤波器，根据当前类别ID更新窗口内的统计信息
 * @author 毛线
 */
int16_t majority_vote_update(MajorityVoteFilter *filter, int16_t class_id)
{
    if(!filter || class_id < 0 || class_id >= filter->max_classes)
    {
        return -1;
    }
    // 如果窗口已满，先移除将要被覆盖的旧类别
    if(filter->filled == filter->window_size)
    {
        int16_t old_class = filter->history[filter->head];
        filter->counts[old_class]--;
    } 
    else
    {
        filter->filled++;
    }
    // 插入新类别
    filter->history[filter->head] = class_id;
    filter->counts[class_id]++;
    filter->head = (filter->head + 1) % filter->window_size;
    // 统计当前窗口中出现次数最多的类别
    int16_t best_class = 0;
    int16_t best_count = 0;
    for (int16_t i = 0; i < filter->max_classes; i++)
    {
        if (filter->counts[i] > best_count)
        {
            best_count = filter->counts[i];
            best_class = i;
        }
    }
    return best_class;
}

/**
 * @brief 获取当前多数投票结果（不更新窗口）
 * @param filter 多数投票滤波器指针
 * @return int16_t 当前多数投票结果（0到max_classes-1）
 * @note 获取当前多数投票结果，不更新窗口内的统计信息
 * @author 毛线
 */
int16_t majority_vote_get(MajorityVoteFilter *filter)
{
    if(!filter) 
    {
        return -1;
    }
    int16_t best_class = 0;
    int16_t best_count = 0;
    for(int16_t i = 0; i < filter->max_classes; i++)
    {
        if (filter->counts[i] > best_count)
        {
            best_count = filter->counts[i];
            best_class = i;
        }
    }
    return best_class;
}
/****************************** filter ******************************/

/****************************** tensorflow ******************************/
/**
 * @brief 调试日志回调函数
 * @param s 调试日志字符串
 * @return void
 * @note 打印调试日志，用于调试和查看模型运行状态
 * @author 毛线
 */
void debug_log_printf_callback(const char* s) 
{
    if(s == NULL)
    {
        return;
    }
    printf("%s", s);
}

/**
 * @brief 初始化TFLite相机分类器
 * @param void
 * @return void
 * @note 初始化TFLite相机分类器，加载模型并配置解释器
 * @author 毛线
 */
TFLiteCameraClassifier::TFLiteCameraClassifier()
    : model_(nullptr),
      resolver_(),
      interpreter_(nullptr),          // 初始化为空指针
      frame_count_(0),
      first_frame_logged_(false),
      last_inference_time_us_(0),
      max_index_(-1),
      max_confidence_(0.0f),
      majority_filter_(nullptr)
{
    
}

/**
 * @brief 释放TFLite相机分类器资源
 * @param void
 * @return void
 * @note 释放TFLite相机分类器占用的内存资源
 * @author 毛线
 */
TFLiteCameraClassifier::~TFLiteCameraClassifier()
{
    delete interpreter_;  // 释放内存
    if(majority_filter_)
    {
        majority_vote_free(majority_filter_);
        majority_filter_ = nullptr;
    }
}

/**
 * @brief 初始化TFLite相机分类器
 * @param uvc 摄像头对象指针
 * @return bool 是否初始化成功
 * @note 初始化TFLite相机分类器，加载模型并配置解释器
 * @author 毛线
 */
bool TFLiteCameraClassifier::init(zf_device_uvc* uvc)
{
    uvc_ptr_ = uvc;   // 保存指针
    if(uvc_ptr_ == nullptr)
    {
        return false;
    }
    RegisterDebugLogCallback(debug_log_printf_callback);
    tflite::InitializeTarget();
    model_ = tflite::GetModel(loong_cnn_model_simple_tflite);
    if(model_->version() != TFLITE_SCHEMA_VERSION)
    {
        printf("模型版本不匹配！\n");
        return false;
    }
    majority_filter_ = majority_vote_init(MAJORITY_FILTER_SIZE, MODEL_OUTPUT_CLASS_NUM);
    if(!majority_filter_) 
    {
        printf("多数投票滤波器初始化失败\n");
        return false;
    }
    // 添加算子
    resolver_.AddConv2D();
    resolver_.AddDepthwiseConv2D();
    resolver_.AddMaxPool2D();
    resolver_.AddFullyConnected();
    resolver_.AddRelu6();
    resolver_.AddSoftmax();
    resolver_.AddReshape();
    resolver_.AddShape();
    resolver_.AddSlice();
    resolver_.AddQuantize();
    resolver_.AddDequantize();
    resolver_.AddCast();
    resolver_.AddSqueeze();
    resolver_.AddExpandDims();
    resolver_.AddConcatenation();
    resolver_.AddTranspose();
    resolver_.AddStridedSlice();
    resolver_.AddPack();
    // 创建解释器
    interpreter_ = new tflite::MicroInterpreter(model_, resolver_, tensor_arena_, TENSOR_ARENA_SIZE);
    if(interpreter_ == nullptr)
    {
        printf("解释器创建失败！\n");
        return false;
    }
    interpreter_->AllocateTensors();
    if(interpreter_->AllocateTensors() != kTfLiteOk)
    {
        printf("AllocateTensors failed, tensor arena too small!\n");
        return false;
    }
    printf("===== 模型初始化成功 =====\n");
    return true;
}

/**
 * @brief 捕获一帧图像
 * @param void
 * @return bool 是否捕获成功
 * @note 从摄像头捕获一帧图像，返回是否成功
 * @author 毛线
 */
bool TFLiteCameraClassifier::captureFrame()
{
    if(uvc_ptr_ == nullptr)
    {
        return false;
    }

    if(rgb_image == nullptr)
    {
        return false;
    }

    cv::Mat rgb565_img(UVC_HEIGHT, UVC_WIDTH, CV_8UC2, rgb_image);
    cv::cvtColor(rgb565_img, src_img_, cv::COLOR_BGR5652BGR);
    if(src_img_.empty())
    {
        printf("第%d帧:图像为空\n", frame_count_ + 1);
        return false;
    }
    const int block_x = bottom_left_x;
    const int block_y = bottom_left_y - red_block_h;
    const int block_w = red_block_w;
    const int block_h = red_block_h;

    const int cx = block_x + block_w / 2;
    const int cy = block_y + block_h / 2;
    const int base = std::max(block_w, block_h);
    const float turn = std::fabs(gyro_dir_inner.actual_out);
    printf("gyro_dir_inner.actual_out: %.2f\n", gyro_dir_inner.actual_out);
    int size_max = 70;
    float gain = 1.5;
    if(turn > DEVIATION_THRESHOLD_LOW)
    {
        size_max = 60;
        gain = 1.5f;
    }
    if(turn > DEVIATION_THRESHOLD_HIGH)
    {
        size_max = 60;
        gain = 1.65;
    }
    const int size = (int)std::lround(std::clamp(base * gain, 40.0f, (float)size_max));
    const int extra_w = (int)std::lround(std::clamp(size * std::max(0.0f, (gain - 1.4f)), 0.0f, (float)(size / 2)));
    const int y0 = cy - (int)std::lround(size * 0.65f);
    int x0 = cx - size / 2;
    int w = size;
    if(extra_w > 0)
    {
        const float signed_turn = gyro_dir_inner.actual_out;
        if(signed_turn < 0.0f)
        {
            x0 = x0 + extra_w - 8;
            if(fabs(signed_turn) > DEVIATION_THRESHOLD_HIGH)
            {
                x0 = x0 + extra_w - 8;
            }
            else if(fabs(signed_turn) > DEVIATION_THRESHOLD_LOW)
            {
                x0 = x0 + extra_w - 3;
            }
            // w = size + extra_w;
        }
        else if(signed_turn > 0.0f)
        {
            x0 = x0 + extra_w - 5;
            if(fabs(signed_turn) > DEVIATION_THRESHOLD_HIGH)
            {
                x0 = x0 - extra_w + 2;
                w = size + extra_w / 2;
            }
            else if(fabs(signed_turn) > DEVIATION_THRESHOLD_LOW)
            {
                x0 = x0 - extra_w + 3;
            }
            // w = size + extra_w;
        }
    }
    roi_rect_ = cv::Rect(x0, y0, w, size);
    roi_rect_ &= cv::Rect(0, 0, src_img_.cols, src_img_.rows);
    if(roi_rect_.area() <= 0)
    {
        printf("❌ ROI 区域无效！\n");
        return false;
    }
    else if(roi_rect_.area() <= ROI_MIN_AREA)
    {
        printf("❌ ROI 区域面积过小！\n");
        return false;
    }
    roi_img_ = src_img_(roi_rect_).clone();  // 从原始图像中裁剪出ROI区域，避免对整个图像进行预处理，提高效率
    frame_count_++;
    return true;
}

/**
 * @brief 预处理图像
 * @param void
 * @return bool 是否预处理成功
 * @note 对图像进行缩放、归一化和颜色转换，准备输入模型
 * @author 毛线
 */
bool TFLiteCameraClassifier::preprocessImage()
{
    resize(roi_img_, resized_img_, cv::Size(MODEL_INPUT_WIDTH, MODEL_INPUT_HEIGHT), cv::INTER_LINEAR);
    resized_img_.convertTo(float_img_, CV_32FC3, 1.0);  // 若需归一化改为 1.0/255.0
    cvtColor(float_img_, float_img_, cv::COLOR_BGR2RGB);
    if(!float_img_.isContinuous())
    {
        float_img_ = float_img_.clone();
    }
    if(ENABLE_FIRST_FRAME_DEBUG && !first_frame_logged_ && frame_count_ == 1)
    {
        printf("\n===== 第1帧预处理日志 =====\n");
        printf("原始尺寸：%d x %d\n", src_img_.cols, src_img_.rows);
        printf("原始图像数据类型：%s\n", src_img_.type() == CV_8UC3 ? "CV_8UC3 (8位BGR)" : "未知类型");
        printf("ROI 矩形:x=%d, y=%d, w=%d, h=%d\n", roi_rect_.x, roi_rect_.y, roi_rect_.width, roi_rect_.height);
        printf("ROI 图像尺寸：%d x %d\n", roi_img_.cols, roi_img_.rows);
        printf("ROI 图像数据类型：%s\n", roi_img_.type() == CV_8UC3 ? "CV_8UC3 (8位BGR)" : "未知类型");
        printf("缩放后尺寸：%d x %d\n", resized_img_.cols, resized_img_.rows);
        printf("缩放后图像数据类型：%s\n", resized_img_.type() == CV_8UC3 ? "CV_8UC3 (8位BGR)" : "未知类型");
        printf("输入数据大小：%zu 字节\n", float_img_.total() * float_img_.elemSize());
        first_frame_logged_ = true;
    }
    return true;
}

/**
 * @brief 运行推理
 * @param void
 * @return bool 是否推理成功
 * @note 运行模型推理，返回是否成功
 * @author 毛线
 */
bool TFLiteCameraClassifier::runInference()
{
    if(!interpreter_ || src_img_.empty() || roi_img_.empty())
    {
        return false;
    }
    if(!preprocessImage())
    {
        return false;
    }
    float* input_data = interpreter_->input(0)->data.f;
    memcpy(input_data, float_img_.ptr<float>(0), MODEL_INPUT_SIZE * sizeof(float));
    auto start = std::chrono::high_resolution_clock::now();
    interpreter_->Invoke();
    auto end = std::chrono::high_resolution_clock::now();
    last_inference_time_us_ = std::chrono::duration_cast<std::chrono::microseconds>(end - start).count();
    parseOutput();
    if (frame_count_ % LOG_PRINT_FREQUENCY == 0)
    {
        printf("[第%d帧] %s (%.4f) | 耗时 %lld us\n",frame_count_, class_labels[max_index_], max_confidence_, last_inference_time_us_);
        printf("ROI 矩形:x=%d, y=%d, w=%d, h=%d\n", roi_rect_.x, roi_rect_.y, roi_rect_.width, roi_rect_.height);
        printf("红色块: 左下(%d,%d) 长：%d 宽：%d\n", bottom_left_x, bottom_left_y, red_block_w, red_block_h);
    }
    return true;
}

/**
 * @brief 解析推理输出
 * @param void
 * @return void
 * @note 解析模型推理输出，提取类别ID和置信度
 * @author 毛线
 */
void TFLiteCameraClassifier::parseOutput()
{
    float* output = interpreter_->output(0)->data.f;
    int current_class = 0;
    float current_confidence = output[0];
    max_index_ = 0;
    max_confidence_ = output[0];
    for(int16_t i = 1; i < MODEL_OUTPUT_CLASS_NUM; ++i)
    {
        if(output[i] > current_confidence)
        {
            current_confidence = output[i];
            current_class = i;
        }
    }
    int16_t filtered_class = majority_vote_update(majority_filter_, current_class);
    max_index_ = filtered_class;
    max_confidence_ = output[filtered_class];
}

/**
 * @brief 重置多数投票滤波器
 * @param void
 * @return void
 * @note 重置多数投票滤波器，清除窗口内的统计信息
 * @author 毛线
 */
void TFLiteCameraClassifier::resetMajorityFilter()
{
    if (majority_filter_)
    {
        // 清空计数数组
        memset(majority_filter_->counts, 0, majority_filter_->max_classes * sizeof(int16_t));
        // 清空历史数组
        memset(majority_filter_->history, 0, majority_filter_->window_size * sizeof(int16_t));
        // 重置指针
        majority_filter_->head = 0;
        majority_filter_->filled = 0;
    }
}
/****************************** tensorflow ******************************/
