#ifndef _DEAL_MODEL_H_
#define _DEAL_MODEL_H_

#include "zf_common_headfile.hpp"

/****************************** model ******************************/
#define  MIN_AREA              (20.0) // 最小色块面积
#define  DEAL_MODEL_AREA       (110.0) // 模型识别最小面积阈值
#define  DEAL__MODEL_DIS       (72.0) // 模型识别最小距离阈值
#define  CENTER_TOLERANCE      (0.25) // 中心色块位置容差
#define  MODEL_SPEED           (0.6) // set_speed = MODEL_SPEED * constant_speed
#define  DIFFER_SPEED          (0.4) // set_speed = DIFFER_SPEED * constant_speed + decrease_speed
enum image_category
{
    gun = 0,                        //A-枪
    explosives = 1,                 //B-爆炸物
    dagger = 2,                     //C-匕首
    baton = 3,                      //D-警棍
    fire_axe = 4,                   //E-消防斧
    first_aid_kit = 5,              //F-急救包
    flashlight = 6,                 //G-手电筒
    walkie_talkie = 7,              //H-对讲机
    bulletproof_vest = 8,           //I-防弹衣
    telescope = 9,                  //J-望远镜
    helmet = 10,                    //K-头盔
    fire_engine = 11,               //L-消防车
    ambulance = 12,                 //M-救护车
    armored_vehicle = 13,           //N-装甲车
    motorcycle = 14                 //O-摩托车
};
/****************************** filter ******************************/
#define  MAJORITY_FILTER_SIZE  (3) // 多数投票滤波窗口大小
/****************************** tensorflow ******************************/
#define  MODEL_INPUT_WIDTH          40 // 模型输入图像宽度（根据实际模型调整）
#define  MODEL_INPUT_HEIGHT         40 // 模型输入图像高度（根据实际模型调整）
#define  MODEL_INPUT_CHANNEL        3 // 模型输入图像通道数（RGB=3）
#define  MODEL_OUTPUT_CLASS_NUM     3 // 模型输出类别数（根据实际任务调整）
#define  MODEL_INPUT_SIZE           (MODEL_INPUT_WIDTH * MODEL_INPUT_HEIGHT * MODEL_INPUT_CHANNEL) // 输入总元素数
#define  TFLITE_OP_RESOLVER_MAX_NUM 20 // 算子解析器最大支持算子数
#define  TENSOR_ARENA_SIZE          (128 * 1024) // 张量空间大小（单位：字节，根据模型大小调整）
#define  ROI_MIN_AREA               (20 * 20) // ROI最小面积（像素），过小可能是噪声
/****************************** debug ******************************/
#define  LOG_PRINT_FREQUENCY        1 // 每N帧打印一次推理结果（降低刷屏频率）
#define  ENABLE_FIRST_FRAME_DEBUG   true // 打印第一帧的完整预处理日志（调试用）

// model
extern uint8_t model_type; // Weapon(left):1;Supplies(right):2;Vehicle:3
extern uint8_t last_model_type; // 上一次模型类型
extern float model_area; // 红色色块面积
extern const char* class_labels[]; // 模型类别标签数组（根据实际模型调整）
extern int16_t bottom_left_x, bottom_left_y; // 红色色块左下角坐标
struct MajorityVoteFilter // 多数投票滤波器结构体
{
    int16_t window_size;    // 滑动窗口大小
    int16_t max_classes;    // 类别总数（假设类别ID从0到max_classes-1）
    int16_t *history;       // 循环数组，存储窗口内的历史类别
    int16_t *counts;        // 统计各类别在当前窗口中的出现次数
    int16_t head;           // 循环队列的头部索引（下一个覆盖的位置）
    int16_t filled;         // 窗口已填充的数量（小于window_size时表示未满）
};
class TFLiteCameraClassifier // 模型处理类
{
public:
    TFLiteCameraClassifier(); // 构造函数
    ~TFLiteCameraClassifier(); // 析构函数
    void resetMajorityFilter(); //重置多数投票滤波器
    bool init(zf_device_uvc* uvc); // 初始化模型处理器，传入摄像头对象指针
    bool captureFrame(); // 捕获当前摄像头帧并进行预处理，准备输入模型
    bool runInference(); // 运行模型推理，返回是否成功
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
    cv::Rect roi_rect_; // ROI矩形定义（相对于原始图像坐标系）
    int16_t frame_count_; // 已处理帧数（用于日志控制）
    bool first_frame_logged_; // 是否已打印第一帧的预处理日志（调试用）
    long long last_inference_time_us_; // 上次推理耗时（微秒，用于性能监控）
    int16_t max_index_; // 模型输出的最大置信度类别索引
    float max_confidence_; // 模型输出的最大置信度值
    bool preprocessImage(); // 图像预处理函数：从原始图像到模型输入格式的转换
    void parseOutput(); // 模型输出解析函数：从模型输出到预测结果的转换
    MajorityVoteFilter* majority_filter_; // 多数投票滤波器指针
};

/****************************** model ******************************/
void detect_red_block(int16_t min_row, int16_t max_row, int16_t min_col, int16_t max_col); // 搜索红色色块
void detect_model(void); // 搜索模型
void majority_vote_free(MajorityVoteFilter *filter); // 释放多数投票滤波器内存

#endif
 
