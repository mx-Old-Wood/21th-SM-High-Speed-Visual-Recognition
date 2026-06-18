# LS2K0300 智能车竞赛 — 多线程实时控制系统

## 项目简介

本项目是基于**龙芯 LS2K0300**（LoongArch64 架构）芯片的智能车竞赛解决方案，采用 **C++17 多线程实时架构**，实现了视觉循迹、赛道元素识别、双环 PID 转向控制、增量式 PID 速度控制及 TFLite / ncnn 模型推理功能。

| 类别 | 说明 |
|------|------|
| **主控芯片** | 龙芯 LS2K0300 双核处理器（LoongArch64） |
| **操作系统** | Linux（推荐 RT-PREEMPT 实时内核） |
| **摄像头** | UVC 摄像头（MT9V03X），320×240 @ 60fps |
| **IMU** | ICM-20602 / IMU963RA 六轴/九轴陀螺仪 |
| **电机驱动** | DRV8701E 有刷电机 + 编码器（可选 BLDC 无刷） |
| **显示屏** | IPS200（240×320 触摸屏） |

---

## 多线程实时架构

5 个独立线程绑定到 LS2K0300 双核 CPU，使用 `SCHED_FIFO` 实时调度：

| 线程 | 核心 | 周期 | 优先级 | 功能 |
|------|------|------|--------|------|
| `thread_speed_control` | CPU0 | 5ms | 80 | 速度控制 + 双环 PID + 差速输出 |
| `thread_gyro` | CPU0 | 10ms | 50 | IMU 数据采集 + 四元数解算 + 角度积分 |
| `thread_image_control` | CPU1 | 15ms | 60 | 图像采集 + OTSU 二值化 + 赛道分析 + 图传 |
| `thread_model` | CPU1 | 40ms | 70 | TFLite 模型推理 + 色块分类 |
| `thread_menu` | CPU0 | 50ms | 30 | 菜单 UI + 按键交互 + 发车检测 |

线程间通过 `std::atomic` 变量无锁通信（`model_infer_request`、`remote_cmd_left/right` 等）。

---

## 项目结构

```
Thread/
├── README.md
├── libraries/
│   ├── zf_common/                      # 通用工具（FIFO、字体、函数库）
│   ├── zf_device/                      # 设备驱动封装
│   │   ├── zf_device_imu.cpp/hpp       # 陀螺仪驱动
│   │   ├── zf_device_ips200_fb.cpp/hpp # IPS200 屏幕帧缓冲
│   │   ├── zf_device_tft180_fb.cpp/hpp # TFT180 屏幕帧缓冲
│   │   ├── zf_device_uvc.cpp/hpp       # UVC 摄像头驱动
│   │   └── zf_device_dl1x.cpp/hpp      # DL1x 系列设备
│   ├── zf_driver/                      # 底层外设驱动（GPIO/PWM/ADC/UART/编码器/PIT/TCP/UDP）
│   └── zf_components/                  # 组件库
│       ├── ncnn/                       # ncnn 推理框架（bin + lib + include）
│       ├── seekfree_assistant/         # 逐飞助手（UDP 图传/遥控/数据反馈）
│       └── tflm/                       # TFLite Micro（推理引擎 + 静态库）
└── project/
    ├── code/                           # 核心业务代码
    │   ├── camera.cpp/h                # UVC 摄像头类（基于 OpenCV VideoCapture）
    │   ├── control.cpp/h               # 速度控制 + 增量式 PID + 速度决策 + BLDC
    │   ├── deal_image.cpp/h            # 赛道元素识别（十字/斑马线/避障/坡道/环岛）
    │   ├── deal_model.cpp/h            # TFLite 模型推理 + 红色色块检测
    │   ├── direction.cpp/h             # 陀螺仪解算 + 双环 PID（偏差+角速度）+ 滤波
    │   ├── get_image.cpp/h             # 图像数据 + 中线提取 + 偏差计算
    │   ├── menu.cpp/h                  # UI 菜单系统 + 5 键扫描
    │   ├── system_initialization.cpp/h # 系统设备初始化
    │   └── upper_computer.cpp/h        # UDP 上位机通信（图传/遥控/反馈/示波器）
    ├── model/                          # 模型文件（需自行训练）
    │   ├── loong_cnn_model_simple.h
    │   └── loong_cnn_model_simple.tflite
    └── user/                           # 入口 & 构建
        ├── main.cpp                    # 主程序（5 线程创建 & 调度）
        ├── CMakeLists.txt              # CMake 构建配置
        ├── cross.cmake                 # LoongArch64 交叉编译工具链
        └── build.sh                    # 一键构建脚本
```

---

## 控制流程

```
启动 → 设备自检(device_self_detect) → UDP 上位机初始化 → 创建 5 线程
  │
  ├─ menu 线程：等待用户按键 → system_self_lock = true
  │
  ├─ 发车检测：绿色色块检测 → green_detect = true
  │
  ├─ BLDC 起转（可选）：渐进加速到恒定 PWM
  │
  └─ 驱动模式：
       ├─ image 线程：采集 → OTSU → 边界搜索 → 中线 → 偏差 → 元素识别 → 图传
       ├─ gyro 线程：IMU 读取 → 四元数解算 → 环岛/转向角度积分
       ├─ speed 线程：偏差环(外环, 20ms) → 角速度环(内环, 10ms) → 速度环(5ms)
       ├─ model 线程：红色色块检测 → 推理请求 → TFLite 推理 → 分类结果
       └─ menu 线程：空闲
```

---

## 核心功能

### 1. 视觉循迹

- **OTSU 自适应二值化**：动态计算阈值，将灰度图像（160×120）转为二值图
- **最长白列检测**：从图像底部向上扫描，定位有效赛道区域
- **逐行边界搜索**：左右边界独立追踪，支持预测列补偿和丢线补点
- **中线提取**：`(左边界 + 右边界) / 2`，支持线性插值平滑
- **三层偏差计算**：远端偏差 / 近端偏差 / BLDC 偏差，用于不同的控制环节
- **拐点检测**：识别边界方向突变点，辅助元素判断

### 2. 赛道元素识别

| 元素 | 核心判断逻辑 | 处理策略 |
|------|------------|---------|
| **十字路口** | 双 L 拐点 + 左右尖点特征 + 黑白图案匹配 | 4 种补线方案（正入/左斜/右斜/无尖点） |
| **环岛** | 4 阶段状态机 + 黑白跳变计数 + 尖点追踪 | 单边循线 + 陀螺仪积分判定 |
| **斑马线** | 赛道宽度内黑方块密度扫描（4~9 个） | 累计 2 次判定后停车 |
| **坡道** | 赛道宽度突变 + 连续 N 帧确认 | 降速 + 编码器距离退出 |
| **避障** | 丢线行差分 + 几何判断 + 砖红色像素确认（>150） | 2 阶段动态补线绕行 |
| **长/短直道** | 边界斜率分析 | 触发直道加速 |

### 3. 双环 PID 转向控制

```
图像偏差 → [偏差环(外环, 位置式PID, 20ms)] → 目标角速度
                                                       ↓
陀螺仪反馈 ← ← ← ← ← ← ← ← ← ← ← ← ← [角速度环(内环, 位置式PID, 10ms)] → 差速输出
```

- **偏差环**（`differ_dir_outer`）：根据图像远端偏差计算目标角速度，支持环岛参数切换
- **角速度环**（`gyro_dir_inner`）：陀螺仪角速度反馈 + 低通滤波，实现精确转向
- **转向限幅**：常规 `set_speed × 0.8`，模型转向阶段扩大到 `× 1.5`

### 4. 速度控制

- **增量式 PID**（`left_speed / right_speed`）：独立控制左右轮速度
- **S 曲线发车**：`cosine` 曲线平滑加速 200 周期（1s），无缝切换到 PID
- **速度决策**（可选 `USE_SPEED_DECISION`）：
  - 非对称低通滤波：入弯快响应（0.25/0.75），出弯慢恢复（0.15/0.85）
  - 指数曲线减速：`curve = 1 - e^(-radio × 3.0)`
  - 直道渐进加速 + 坡道/环岛自适应降速
- **堵转保护**：PWM > 阈值 且 速度 < 阈值 累计 100 次 → 停车

### 5. 陀螺仪姿态解算

- **Mahony 互补滤波**（四元数）：融合加速度计 + 陀螺仪，PI 修正消除零漂
- **快速平方根**：Quake III 算法（`0x5f3759df`）
- **500 次零漂校准**：启动时自动计算零偏
- **角度积分**：环岛阶段偏航角积分，模型转向阶段角速度积分

### 6. 模型推理

- **TFLite Micro + ncnn**：双推理框架支持
- **红色色块检测**：BGR565 色彩空间砖红色（R >> G > B）识别
- **多数投票滤波**：N 帧中 M 帧以上同意才确认结果
- **异步推理**：图像线程触发请求（`model_infer_request`），模型线程独立执行

### 7. 上位机通信（UDP）

- **图传**：灰度 / 彩色(BGR565→BGR→JPEG) / 处理后图像 三种模式
- **远程遥控**：接收上位机左右轮速度指令，替代自动驾驶
- **数据反馈**：48 字段实时状态（速度/偏差/元素/边界）
- **示波器**：6 通道实时曲线显示

### 8. UI 菜单系统

- **IPS200 触摸屏**：240×320 分辨率
- **树形菜单**：文件夹 + 参数节点（int8/16/32、uint8/16/32、float、bool）
- **5 键操作**：上/下/确认/进入/退出
- **在线调参**：运行时调整 PID 参数/速度/阈值

---

## 编译与运行

### 环境要求

- LoongArch64 交叉编译工具链（`loongarch64-linux-gnu-g++`）
- OpenCV 4.10（交叉编译版，位于 `/opt/ls_2k0300_env/opencv_4_10_build/`）
- CMake 3.5+

### 编译

```bash
cd project/user
./build.sh
```

或手动编译：

```bash
cd project/user
mkdir -p ../out && cd ../out
cmake ../user -DCMAKE_TOOLCHAIN_FILE=../user/cross.cmake
make -j$(nproc)
```

### 运行

```bash
# 需要 sudo 以获取实时优先级
sudo ./project/out/project
```

### 编译选项（代码宏控制）

| 宏 | 默认值 | 说明 |
|----|--------|------|
| `USE_BLDC` | 0 | BLDC 无刷电机 |
| `USE_SPEED_DECISION` | 0 | 速度决策 |
| `USE_IMAGE_SEND` | 1 | UDP 图传 |
| `UDP_SEND_MODE` | 2 | 0=灰度 1=彩色 2=处理后图像 |
| `USE_OSCILLOSCOPE` | 0 | 示波器模式 |
| `USE_REMOTE_CONTROL` | 0 | 远程遥控 |
| `USE_DATA_FEEDBACK` | 1 | 数据反馈 |

---

## 关键 PID 参数

### 速度 PID（增量式）
```
左/右轮: Kp=40.0  Ki=3.6  Kd=0.0  前馈 pin=0.0  输出限幅=7000
```

### 角速度环（位置式）
```
gyro_Kp=1.28  gyro_Ki=0.005  gyro_Kd=1.2
积分限幅: set_speed × 0.6
输出限幅: set_speed × 0.8（转向时 × 1.5）
```

### 偏差环（位置式）
```
常规: angle_Kp=3.6  angle_Ki=0.0  angle_Kd=0.0
环岛: angle_Kp=2.6  angle_Ki=0.0  angle_Kd=2.0
输出限幅: PID_DIFFER_MAX=500
```

---

## 作者

**YuYu**

## 许可证

本项目仅供学习参考使用。模型文件（`loong_cnn_model_simple.h/tflite`）需自行训练，仅作示例用途，无法直接用于比赛。
