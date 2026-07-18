#ifndef __DEAL_MODEL_H__
#define __DEAL_MODEL_H__

#include "zf_common_headfile.hpp"

//=================================================== 色块识别 =================================================
#define  USE_GREEN_DETECT           (1)         // 是否使用绿色检测进行发车
#define  MIN_START_AERA             (2000.0)    // 最小发车面积阈值 2000.0 ( < 4000 )
#define  MIN_AREA                   (5.0)       // 最小色块面积，过滤噪声轮廓
#define  MAX_AREA                   (1840.0)    // 最大色块面积 15cm 840.0
#define  DEAL_MODEL_AREA            (60.0)     // 模型识别最小面积阈值 彩钻风100 35cm,灵眼100 30cm
#define  MAX_MODEL_AREA             (1000.0)     // 模型识别最大面积阈值 20cm 600.0
#define  CENTER_TOLERANCE           (0.1)       // 中心色块位置容差 10% 0.1
#define  RED_DETECT_MIN_ROW         (80)        // 红块检测向上扩展,提前发现远处障碍
#define  RED_DETECT_MAX_ROW         (180)       // 红块检测最大行,保持现有近处范围
#define  ENABLE_RED_FAST_PRECHECK   (1)         // 图像链路赛道域RGB565粗检,命中即减速并运行严格检测
#define  RED_FAST_ROW_STEP          (1)         // 快速粗检行步进,降低常态CPU占用
#define  RED_FAST_COL_STEP          (2)         // 快速粗检列步进,降低常态CPU占用
#define  RED_FAST_MIN_TOTAL_PIXELS  (10)        // 快速粗检最小红色采样点数
#define  RED_FAST_MIN_HIT_ROWS      (2)         // 至少跨两个采样行,拒绝单行噪点
#define  RED_FAST_MIN_ROW_PIXELS    (5)         // 快速粗检单行最小红色采样点数
#define  RED_FAST_MIN_RUN           (3)         // 快速粗检单行最小连续红色采样点数
#define  RED_FAST_MIN_BOTTOM_ROW    (95)        // 最远允许触发行,与红块检测区第80行对齐
#define  RED_FAST_SIZE_JUDGE_BOTTOM (100)       // 固定距离尺寸判定底边
#define  RED_FAST_SIZE_MIN_HEIGHT   (10)        // 避障快速红框最小高度
#define  RED_FAST_SIZE_MIN_AREA     (160)       // 避障快速红色估算面积下限
#define  RED_FAST_SIZE_CONFIRM_FRAMES (2)       // 固定距离连续尺寸确认帧数
#define  RED_FAST_SIZE_MISSING_FRAMES (5)       // 已跟踪目标允许丢失帧数
#define  ENABLE_RED_LOOSE_PRECHECK  (1)         // HSV轻量检测,用于绕行后维护红块状态
#define  ENABLE_RED_LOOSE_EARLY_SLOWDOWN (0)    // 严格检测失败后不再用宽松检测直接触发提前减速
#define  ENABLE_RED_LIGHT_AFTER_MODEL (1)       // 绕行模型已输出后,使用轻量红检测维护红块状态
#define  RED_LOOSE_MIN_AREA         (30.0f)     // 宽松/轻量检测最小轮廓面积,过滤赛道红色小噪点
#define  RED_LOOSE_MAX_AREA         (2200.0f)   // 宽松/轻量检测最大轮廓面积
#define  RED_LOOSE_MIN_WIDTH        (16)        // 宽松/轻量检测最小外接框宽度
#define  RED_LOOSE_MIN_HEIGHT       (6)         // 宽松/轻量检测最小外接框高度
#define  RED_LOOSE_MIN_BOTTOM_ROW   (92)        // 宽松/轻量检测最小底边行号,过滤靠上的远处/噪点误触发
#define  RED_LOOSE_MIN_ASPECT       (1.25f)     // 宽松/轻量检测最小宽高比,红条应偏横向
#define  RED_LOOSE_CENTER_TOLERANCE (0.04f)     // 宽松/轻量检测中心容差
#define  RED_LOOSE_ROW_EXPAND_UP    (22)        // 宽松/轻量检测向上扩展像素
#define  RED_LOOSE_COL_EXPAND       (12)        // 宽松/轻量检测左右扩展像素

struct FindBlockResult // 寻找红色色块结果结构体
{
    bool found;                     // 是否找到红色色块
    float area;                     // 色块面积
    float angle;                    // 色块旋转角度
    cv::Rect bounding_box;          // 色块边界框（左上角坐标和宽高）
    cv::RotatedRect rotated_box;    // 旋转矩形边界框（中心坐标、尺寸和旋转角度）
    cv::Point2f quad[4];            // 有序四边形（左上、右上、右下、左下）
    bool quad_valid;                // 四边形是否有效
    cv::Point2f panel_quad[4];      // 红条上方的牌面候选四边形（左上、右上、右下、左下）
    bool panel_valid;               // 上方面板候选是否可靠
    float panel_score;              // 上方面板候选得分，供ROI融合时决定信任度
};

struct FastRedResult
{
    bool found = false;
    int sampled_pixels = 0;         // 按快速检测步进采样到的红色点数
    int estimated_area = 0;          // 采样点数按行列步进换算的像素面积
    int top = 0;
    int bottom = 0;
    int left = 0;
    int right = 0;
    int width = 0;
    int height = 0;
    float aspect = 0.0f;
    float fill_ratio = 0.0f;
    float center_x = 0.0f;
};

enum RedRoiStrategyId
{
    RedRoiStrategyNone = 0,
    RedRoiStrategyMain = 1,
    RedRoiStrategyFallback = 2,
    RedRoiStrategySafeguard = 3,
    RedRoiStrategyCoarse = 4,
};

struct RedTimingStats
{
    long long detect_time_us = 0;
    long long roi_time_us = 0;
    long long chain_time_us = 0;
};

struct RedRuntimeState
{
    uint8_t active_strategy = RedRoiStrategyNone;
    cv::RotatedRect locked_rr;
    cv::Point2f locked_quad[4] = {};
    float locked_confidence = 0.0f;
    uint8_t locked_source_kind = 0;
    bool locked_valid = false;
    bool fast_size_track_valid = false;
    float fast_size_center = 0.0f;
    int fast_size_bottom = 0;
    int fast_size_width = 0;
    int fast_size_height = 0;
    uint8_t fast_size_samples = 0;
    uint8_t fast_size_large_frames = 0;
    uint8_t fast_size_missing_frames = 0;
    bool fast_size_obstacle = false;
    bool fast_size_detour_ready = false;
};

extern uint8_t model_coord_flag; // 色块坐标标志位
extern FindBlockResult Red;
extern RedTimingStats g_red_timing;
extern RedRuntimeState g_red_runtime;

#define red_detect_time_us          (g_red_timing.detect_time_us)
#define red_roi_time_us             (g_red_timing.roi_time_us)
#define red_chain_time_us           (g_red_timing.chain_time_us)

#define g_red_roi_active_strategy   (g_red_runtime.active_strategy)
#define g_red_roi_locked_rr         (g_red_runtime.locked_rr)
#define g_red_roi_locked_quad       (g_red_runtime.locked_quad)
#define g_red_roi_locked_confidence (g_red_runtime.locked_confidence)
#define g_red_roi_locked_source_kind (g_red_runtime.locked_source_kind)
#define g_red_roi_locked_valid      (g_red_runtime.locked_valid)

bool detect_red_block(int16_t min_row, int16_t max_row, int16_t min_col, int16_t max_col);      // 搜索红色色块
bool detect_red_block_precheck_fast(int16_t min_row, int16_t max_row, int16_t min_col, int16_t max_col,
                                    FastRedResult* result = nullptr); // RGB565赛道域粗检,命中即提前减速
bool detect_red_block_light(int16_t min_row, int16_t max_row, int16_t min_col, int16_t max_col); // 轻量红色检测,仅维护减速/绕行红块状态
void update_red_detection_image_chain(void); // 图像线程在边线/元素处理后更新红块状态
void reset_fast_red_size_state(void);
bool fast_red_size_obstacle_active(void);
float detect_green_block(int16_t min_row, int16_t max_row, int16_t min_col, int16_t max_col);   // 搜索绿色色块
//=================================================== 色块识别 =================================================

//=================================================== 模型识别 =================================================
#define  ROI_MIN_AREA               (32 * 32)    // ROI最小面积（像素），过小可能是噪声
#define  MODEL_INOUT_SIZE           (48)         // 模型输入图像尺寸（假设输入为正方形）
#define  USE_ROTATION_ROI_NORMALIZE (0)         // 1: 保留红块并做旋转归一化 0: 关闭该路径
#define  USE_PERSPECTIVE_CORRECT    (1)          // 1: 透视矫正ROI  0: 轴对齐裁剪（保持原始透视）
#define  CAMERA_MODEL_USE_BGR_DIRECT (1)         // 1: 模型图像走纯BGR(8bit/通道) 0: 走BGR565来回(5-6-5bit/通道,有损)
#define  USE_MODEL_ROI_WEAK_CORRECT (0)          // 1: 旋转后追加轻量弱矫正 0: 仅旋转归一化
#define  MODEL_ROI_WEAK_CORRECT_MAX (0.55f)      // 弱矫正最大强度，避免回到强透视带来的细节损伤
#define  MODEL_ROI_WARP_INTERP      (cv::INTER_LINEAR) // 几何归一化插值方式，兼顾自然边缘与细节保留
#define  MODEL_ROI_RESIZE_INTERP    (cv::INTER_LANCZOS4) // ROI缩放插值方式，提升小目标细节保留
#define  MODEL_ROI_EXTRA_PAD        (4)          // 几何归一化前额外安全边，降低边缘被截概率
#define  MAJORITY_FILTER_SIZE       (4)          // 多数投票滤波窗口大小

enum image_categories
{
    Supplies = 0,   // 物资
    Vehicle = 1,    // 载具
    Weapon = 2,     // 武器
};
enum image_subcategory
{
    Firearms = 0,                  // 武器
    Explosive = 1,                 // 爆炸物
    First_Aid_Kit = 2,             // 急救包
    Telescope = 3,                 // 望远镜
    Armoured = 4,                  // 装甲车
    Ambulance = 5,                 // 救护车
};
extern volatile uint8_t model_type; // Weapon(left):1;Supplies(right):2;Vehicle:3  volatile: 跨核共享，模型线程写入/速度线程读取
extern volatile uint8_t last_model_type; // 上一次模型类型
extern const char* class_labels[]; // 模型类别标签数组（根据实际模型调整）
struct MajorityVoteFilter // 多数投票滤波器结构体
{
    int16_t window_size;    // 滑动窗口大小
    int16_t max_classes;    // 类别总数（假设类别ID从0到max_classes-1）
    int16_t *history;       // 循环数组，存储窗口内的历史类别
    int16_t *counts;        // 统计各类别在当前窗口中的出现次数
    int16_t head;           // 循环队列的头部索引（下一个覆盖的位置）
    int16_t filled;         // 窗口已填充的数量（小于window_size时表示未满）
};

void detect_model(void); // 搜索模型
bool get_model_roi(cv::Mat& src_bgr, cv::Mat& roi_img, cv::Rect& roi_rect,
                   bool draw_result = false,
                   cv::Mat* warped_symbol_roi = nullptr);  // 红块区域 → 几何归一化 → 分类输入
void majority_vote_free(MajorityVoteFilter *filter); // 释放多数投票滤波器内存
//=================================================== 模型识别 =================================================

//=================================================== tensorflow =================================================
#define  TFLITE_INPUT_WIDTH             (48)            // tensorflow模型输入图像宽度（根据实际模型调整）
#define  TFLITE_INPUT_HEIGHT            (48)            // tensorflow模型输入图像高度（根据实际模型调整）
#define  TFLITE_INPUT_CHANNEL           (3)             // tensorflow模型输入图像通道数（RGB=3）
#define  TFLITE_OUTPUT_CLASS_NUM        (3)             // tensorflow模型输出类别数（根据实际任务调整）
#define  TFLITE_INPUT_SIZE              (TFLITE_INPUT_WIDTH * TFLITE_INPUT_HEIGHT * TFLITE_INPUT_CHANNEL) // 输入总元素数
#define  TFLITE_OP_RESOLVER_MAX_NUM     (20)            // 算子解析器最大支持算子数
#define  TENSOR_ARENA_SIZE              (128 * 1024)    // 张量空间大小（单位：字节，根据模型大小调整）

class TFLiteCameraClassifier // 模型处理类
{
public:
    TFLiteCameraClassifier(); // 构造函数
    ~TFLiteCameraClassifier(); // 析构函数
    void resetMajorityFilter(); //重置多数投票滤波器
    bool init(zf_device_uvc* uvc); // 初始化模型处理器，传入摄像头对象指针
    bool captureFrame(); // 捕获当前摄像头帧并进行预处理，准备输入模型
    bool runInference(); // 运行模型推理，返回是否成功
    bool save_current_roi_jpg(const char *path = nullptr, int quality = 95) const; // 保存当前ROI图像到JPG
    bool save_current_training_pack_jpgs(const char *path_prefix = nullptr, int quality = 95) const; // 保存原图/几何归一化中间图/最终ROI三份JPG
    int16_t getPredictionIndex() const { return max_index_; } // 获取预测类别索引
    float getPredictionConfidence() const { return max_confidence_; } // 获取预测类别置信度
    const char* getPredictionLabel() const { return class_labels[max_index_]; } // 获取预测类别标签
    int16_t getFrameCount() const { return frame_count_; } // 获取已处理帧数
    long long getLastInferenceTime() const { return last_inference_time_us_; } // 获取上次推理耗时（微秒）
    cv::Rect getRoiRect() const { return roi_rect_; }
    bool hasRoiRect() const { return roi_rect_.area() > 0; }
private:
    zf_device_uvc* uvc_ptr_; // 摄像头对象指针（用于获取图像数据）
    const tflite::Model* model_; // TFLite模型对象指针
    tflite::MicroMutableOpResolver<TFLITE_OP_RESOLVER_MAX_NUM> resolver_; // TFLite算子解析器
    uint8_t tensor_arena_[TENSOR_ARENA_SIZE]; // TFLite张量空间（静态分配）
    tflite::MicroInterpreter* interpreter_; // TFLite微型解释器对象指针
    cv::Mat src_img_; // 原始摄像头图像（BGR格式）
    cv::Mat resized_img_; // 模型输入尺寸的图像（BGR格式）
    cv::Mat float_img_; // 模型输入格式的图像（浮点数格式，归一化）
    cv::Mat roi_img_; // 模型输入的ROI图像（根据需要裁剪）
    cv::Mat warped_symbol_img_; // 几何归一化后、缩放前的中间图像
    cv::Rect roi_rect_; // ROI矩形定义（相对于原始图像坐标系）
    int16_t frame_count_; // 已处理帧数（用于日志控制）
    bool first_frame_logged_; // 是否已打印第一帧的预处理日志（调试用）
    long long last_inference_time_us_; // 上次推理耗时（微秒，用于性能监控）
    int16_t max_index_; // 模型输出的最大置信度类别索引
    float max_confidence_; // 模型输出的最大置信度值
    bool is_quantized_; // 模型是否使用int8量化
    float input_scale_; // 输入张量量化scale
    int32_t input_zero_point_; // 输入张量量化zero_point
    float output_scale_; // 输出张量量化scale
    int32_t output_zero_point_; // 输出张量量化zero_point
    bool preprocessImage(); // 图像预处理函数：从原始图像到模型输入格式的转换
    void parseOutput(); // 模型输出解析函数：从模型输出到预测结果的转换
    MajorityVoteFilter* majority_filter_; // 多数投票滤波器指针
};
//=================================================== tensorflow =================================================

//=================================================== NCNN =================================================
#define  NCNN_INPUT_WIDTH               (48)            // NCNN模型输入图像宽度（根据实际模型调整）
#define  NCNN_INPUT_HEIGHT              (48)            // NCNN模型输入图像高度（根据实际模型调整）
#define  NCNN_OUTPUT_CLASS_NUM          (6)             // NCNN模型输出类别数（根据实际任务调整）
#define  NCNN_NUM_THREADS               (1)             // NCNN推理线程数
#define  NCNN_DEFAULT_PARAM_PATH        "tiny_classifier_fp32.ncnn.param" // 默认模型参数文件路径
#define  NCNN_DEFAULT_BIN_PATH          "tiny_classifier_fp32.ncnn.bin"   // 默认模型权重文件路径

class NCNNCameraClassifier // NCNN模型处理类
{
public:
    NCNNCameraClassifier(); // 构造函数
    ~NCNNCameraClassifier(); // 析构函数
    void resetMajorityFilter(); // 兼容现有调用：清除当前原始预测，不再维护NCNN投票窗口
    bool init(); // 初始化NCNN模型处理器
    bool captureFrame(); // 捕获当前摄像头帧，调用extract_model_roi提取ROI
    bool runInference(); // 运行模型推理，返回是否成功
    bool save_current_roi_jpg(const char *path = nullptr, int quality = 95) const; // 保存当前ROI图像到JPG
    bool save_current_training_pack_jpgs(const char *path_prefix = nullptr, int quality = 95) const; // 保存原图/几何归一化中间图/最终ROI三份JPG
    int16_t getPredictionIndex() const { return max_index_; } // 获取预测类别索引
    float getPredictionConfidence() const { return max_confidence_; } // 获取预测类别置信度
    float getClassProbability(int16_t class_index) const
    {
        return (class_index >= 0 && class_index < NCNN_OUTPUT_CLASS_NUM)
            ? class_probabilities_[class_index] : 0.0f;
    }
    const char* getPredictionLabel() const; // 获取预测类别标签
    int16_t getFrameCount() const { return frame_count_; } // 获取已处理帧数
    long long getLastInferenceTime() const { return last_inference_time_us_; } // 获取上次推理耗时（微秒）
    cv::Rect getRoiRect() const { return roi_rect_; }
    bool hasRoiRect() const { return roi_rect_.area() > 0; }
    void SetModelPath(const std::string& param_path, const std::string& bin_path); // 设置模型文件路径
    void SetInputSize(int width, int height);
    void SetLabels(const std::vector<std::string>& labels);
    void SetNormalize(const float mean_vals[3], const float norm_vals[3]);
private:
    bool preprocessImage(); // 图像预处理函数：缩放、BGR→RGB、from_pixels、归一化
    void parseOutput(const ncnn::Mat& logits); // 模型输出解析函数：原始Softmax + Argmax
    ncnn::Net                 net_;              // NCNN网络
    std::vector<std::string>  labels_;           // 类别标签
    bool                     initialized_;      // 初始化标志
    std::string              param_path_;
    std::string              bin_path_;
    int                      input_width_;
    int                      input_height_;
    float                    mean_vals_[3];
    float                    norm_vals_[3];
    std::string              input_name_;
    std::string              output_name_;
    cv::Mat src_img_; // 原始摄像头图像（BGR格式）
    cv::Mat resized_img_; // 模型输入尺寸的图像
    cv::Mat rgb_img_; // BGR转RGB后的图像
    cv::Mat roi_img_; // 模型输入的ROI图像（从src_img_裁剪）
    cv::Mat warped_symbol_img_; // 几何归一化后、缩放前的中间图像
    cv::Rect roi_rect_; // ROI矩形定义（相对于原始图像坐标系）
    int16_t frame_count_; // 已处理帧数
    bool first_frame_logged_; // 是否已打印第一帧的预处理日志（调试用）
    long long last_inference_time_us_; // 上次推理耗时（微秒）
    int16_t max_index_; // 模型输出的最大置信度类别索引
    float max_confidence_; // 模型输出的最大置信度值
    float class_probabilities_[NCNN_OUTPUT_CLASS_NUM]; // 当前帧原始六小类Softmax概率
    ncnn::Mat ncnn_input_; // NCNN输入矩阵（from_pixels + normalize后的结果）
};
//=================================================== NCNN =================================================

//=================================================== 模型调试 =================================================
#define  LOG_PRINT_FREQUENCY        (1)                 // 每N帧打印一次推理结果（降低刷屏频率）
#define  ENABLE_FIRST_FRAME_DEBUG   (true)              // 打印第一帧的完整预处理日志（调试用）
#define  MODEL_TESTING              (0)                 // 模型测试标志位，0-禁用模型测试代码块 1-启用模型测试代码块
#define  ENABLE_MODEL_OUTPUT_JPG    (1)                 // 模型输出照片保存总开关：0-禁用 1-启用
#define  ENABLE_MODEL_ROI_JPG       (1)                 // 最终ROI照片保存开关：0-禁用 1-启用
#define  ENABLE_MODEL_PACK_JPG      (1)                 // 三图训练包保存开关：0-禁用 1-启用

void debug_log_printf_callback(const char* s); // 调试日志打印回调函数声明
//=================================================== 模型调试 =================================================

#endif
