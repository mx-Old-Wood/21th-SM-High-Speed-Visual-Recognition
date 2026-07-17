# LS2K0300 智能车多线程控制系统

基于龙芯 LS2K0300（LoongArch64）与 Linux 的智能车控制工程。项目将图像处理、模型识别、姿态解算、速度/转向控制和菜单交互拆分为 5 个周期线程，并集成 UVC 摄像头、IPS200、IMU、编码器、DRV8701E、TFLite Micro、ncnn 与逐飞助手通信组件。

> [!CAUTION]
> 程序会直接初始化 PWM、方向 GPIO 和编码器。首次运行前请架空驱动轮、确认急停方式，并核对板卡引脚与电机方向。不要在车辆落地且无人看护时使用 `sudo` 启动。

## 当前状态

- 目标平台：LS2K0300 / LoongArch64 / Linux
- 语言标准：C++17、C99
- 摄像头：`/dev/video0`，320 x 240 @ 60 FPS，默认 YUY2
- 赛道处理图：160 x 120 灰度/二值图
- 显示设备：`/dev/fb0`
- 默认推理后端：ncnn，6 分类，单推理线程
- 默认网络功能：TCP、UDP 图传、遥控和数据反馈均关闭
- 退出方式：`SIGINT` 或 `SIGTERM`，例如 `Ctrl+C`

当前默认的 ncnn 模型文件不在仓库中。启动程序前，运行目录必须包含：

```text
tiny_classifier_fp32.ncnn.param
tiny_classifier_fp32.ncnn.bin
```

若改用 TFLite Micro，模型数据已由 `project/model/loong_cnn_model_simple.h` 编入程序，但该示例模型仍需按实际赛题重新训练和替换。

## 系统架构

程序入口位于 `project/user/main.cpp`。启动时依次锁定内存、初始化设备和推理后端，再创建 5 个工作线程。

| 线程 | 请求 CPU | 周期 | `SCHED_FIFO` 优先级 | 主要职责 |
|---|---:|---:|---:|---|
| `thread_speed_control` | 0 | 5 ms | 80 | 编码器采样、速度 PID、转向双环调度和电机输出 |
| `thread_model` | 0 | 25 ms | 70 | ROI 生成、模型推理、大类聚合和绕行决策 |
| `thread_image_control` | 0 | 15 ms | 60 | 采图、OTSU 二值化、边界/中线/赛道元素、红块检测和图传 |
| `thread_gyro` | 0 | 10 ms | 50 | IMU 采样、四元数解算和角度积分 |
| `thread_menu` | 0 | 50 ms | 30 | 菜单交互与绿色发车检测 |

这里的 CPU 编号和周期是线程请求值，不是硬实时保证：

- 如果 CPU0 不在进程允许的亲和性集合中，程序会回退到第一个可用 CPU。
- 设置实时优先级失败只会打印警告，程序仍会继续运行。
- 单次处理超期时，下一周期从当前时间重新计算，避免持续追赶过期任务。
- `mlockall` 和 `SCHED_FIFO` 通常需要 root 或相应 capability；生产运行建议使用 RT-PREEMPT 内核并实测调度抖动。

### 数据流

```text
UVC Camera
    |
    +--> image thread --> 灰度/二值化 --> 边界与中线 --> 赛道元素
    |                         |
    |                         +--> 双缓冲 sync_snapshot
    |                                  |            |
    |                                  v            v
    |                             speed thread   gyro thread
    |
    +--> image thread --> 赛道域红块粗检/严格检测
                              |
                              +--> model thread --> 红块 ROI --> ncnn/TFLM --> detour 状态机
                                                        |
编码器 ------------------------------------------------+--> PWM/GPIO
```

图像线程通过 `sync_data` 的双缓冲快照发布边界、中线和赛道元素，速度线程与陀螺仪线程在一个周期内读取同一份已发布数据。摄像头内部使用互斥锁保护帧缓冲；红块状态与模型 ROI 使用独立互斥锁，保证模型读到同一帧的图像与红框。运行状态和遥控命令使用原子变量。其他历史共享状态仍包含 `volatile`/普通全局变量，继续扩展并发逻辑时应先明确唯一写入者，必要时改为原子变量或快照字段。

## 运行流程

1. 捕获 `SIGINT`/`SIGTERM`，尝试执行 `mlockall`。
2. 初始化 TCP（默认跳过）、电机、IPS200、摄像头、推理后端、IMU、PID 和菜单。
3. 创建 5 个周期线程，并请求 CPU 亲和性与实时优先级。
4. 菜单确认发车后，等待绿色区域满足阈值。
5. 图像线程开始循迹；可选 BLDC 完成起转后，速度、IMU 和模型线程进入工作状态。
6. 斑马线、停车条件或异常保护触发后关闭电机输出并返回菜单状态。
7. 收到退出信号后，各线程结束循环并由主线程回收。

核心控制链为：

```text
图像远端偏差
    -> 偏差外环（20 ms）
    -> 目标横摆角速度
    -> 陀螺仪内环（10 ms）
    -> 左右轮差速
    -> 速度增量式 PID（5 ms）
    -> PWM
```

图像线程先在赛道有效边界内做 RGB565 粗检，命中后立即进入低速并运行严格 HSV/轮廓检测。只有严格红框和面积门控同时通过才生成模型 ROI。ncnn 将六个小类概率合并为武器、物资、载具三大类，最多三帧完成决策；分类结果驱动 `detour` 状态机。环岛的非指定阶段、路障状态以及绕行冷却期会抑制重复识别。

## 目录结构

```text
Thread/
├── README.md
├── libraries/
│   ├── zf_common/                 # 通用类型、FIFO、字体和工具函数
│   ├── zf_device/                 # UVC、IMU、IPS200/TFT180 等设备封装
│   ├── zf_driver/                 # GPIO、PWM、编码器、ADC、网络等驱动
│   └── zf_components/
│       ├── ncnn/                  # ncnn 头文件、库及工具
│       ├── seekfree_assistant/    # 逐飞助手通信组件
│       └── tflm/                  # TFLite Micro 与依赖
└── project/
    ├── code/
    │   ├── camera.*               # V4L2 采集、格式转换和帧缓存
    │   ├── control.*              # 速度决策、速度 PID、电机与 BLDC
    │   ├── deal_image.*           # 十字、环岛、斑马线、坡道和路障
    │   ├── deal_model.*           # 色块、ROI、TFLM/ncnn 推理
    │   ├── detour.*               # 模型标志绕行状态机
    │   ├── direction.*            # IMU 姿态解算与转向双环
    │   ├── get_image.*            # 边界、中线和偏差计算
    │   ├── menu.*                 # IPS200 菜单、按键和调试视图
    │   ├── sync_data.*            # 图像结果双缓冲快照
    │   ├── upper_computer.*       # UDP 图传、遥控与数据反馈
    │   └── system_initialization.*# 外设、网络和推理后端初始化
    ├── model/                     # 内嵌 TFLite 示例模型
    ├── out/                       # CMake 构建目录（Git 忽略）
    └── user/
        ├── main.cpp               # 入口、线程和调度
        ├── CMakeLists.txt          # 工程构建规则
        ├── cross.cmake             # LoongArch64 工具链配置
        └── build.sh                # 清理、构建并通过 SCP 上传
```

## 构建

### 主机依赖

默认配置依赖以下固定路径：

```text
/opt/ls_2k0300_env/loongson-gnu-toolchain-8.3-x86_64-loongarch64-linux-gnu-rc1.6
/opt/ls_2k0300_env/opencv_4_10_build
```

同时需要 CMake 3.5+、Make 和项目提供的静态库。若安装位置不同，请修改：

- `project/user/cross.cmake` 中的 `TOOLCHAIN_DIR`
- `project/user/CMakeLists.txt` 中的 `CMAKE_PREFIX_PATH`

### 只编译

在 `Thread/` 根目录执行：

```bash
cmake -S project/user -B project/out
cmake --build project/out -j"$(nproc)"
```

产物为 `project/out/project`。可以用以下命令确认它是 LoongArch 可执行文件：

```bash
file project/out/project
```

### 编译并上传

```bash
./project/user/build.sh
```

该脚本并非纯构建脚本，它会：

1. 删除 `project/out/` 中除 `本文件夹作用.txt` 外的内容。
2. 重新运行 CMake 和 Make。
3. 将可执行文件通过 SCP 上传到 `root@10.230.250.249:/home/root/`。

运行前应先检查 `build.sh` 中的 `REMOTE_IP`、`REMOTE_USER` 和 `REMOTE_PATH`。脚本只上传可执行文件，不会上传 ncnn 的 `.param`/`.bin` 模型。

## 部署与运行

将可执行文件及当前后端所需模型放到板卡同一目录。默认 ncnn 配置示例：

```text
/home/root/
├── project
├── tiny_classifier_fp32.ncnn.param
└── tiny_classifier_fp32.ncnn.bin
```

在板卡上执行：

```bash
cd /home/root
sudo ./project
```

必须从模型文件所在目录启动，因为默认 ncnn 路径是相对路径。运行前至少检查：

```bash
test -r /dev/video0
test -r /dev/fb0
ls -l tiny_classifier_fp32.ncnn.param tiny_classifier_fp32.ncnn.bin
```

若动态链接器找不到 OpenCV，还需确认板卡 OpenCV 运行库与构建版本匹配。程序已写入 `/opt/ls_2k0300_env/opencv_4_10_build/lib` 作为 RPATH，但该路径仍须在目标系统存在，或按目标根文件系统调整 CMake 配置。

## 配置入口

编译开关目前分散在对应模块头文件中，修改后需要重新编译。

| 配置 | 默认值 | 文件 | 说明 |
|---|---:|---|---|
| `MODEL_SELECTION` | `2` | `system_initialization.h` | `1` = TFLite Micro，`2` = ncnn |
| `USE_TCP_SERVER` | `0` | `system_initialization.h` | `0` 关闭；`1..4` 为彩色、灰度、赛道图或示波器 |
| `USE_BLDC` | `0` | `control.h` | 启用可选 BLDC 电调控制 |
| `USE_GREEN_DETECT` | `1` | `deal_model.h` | 菜单确认后使用绿色区域判定发车 |
| `ENABLE_RED_FAST_PRECHECK` | `1` | `deal_model.h` | 在赛道域先做 RGB565 红色粗检 |
| `ENABLE_RED_LIGHT_AFTER_MODEL` | `1` | `deal_model.h` | 模型输出后用轻量 HSV 检测维护绕行红块状态 |
| `USE_IMAGE_SEND` | `0` | `upper_computer.h` | UDP 图传 |
| `UDP_SEND_MODE` | `2` | `upper_computer.h` | `0` 灰度，`1` 彩色，`2` 处理后图像 |
| `USE_OSCILLOSCOPE` | `0` | `upper_computer.h` | UDP 示波器数据 |
| `USE_REMOTE_CONTROL` | `0` | `upper_computer.h` | UDP 左右轮遥控 |
| `USE_DATA_FEEDBACK` | `0` | `upper_computer.h` | UDP 状态字段反馈 |
| `CAMERA_USE_MJPG` | `0` | `camera.h` | `0` YUY2，`1` MJPG |

网络地址也是编译期配置：

- TCP 目标：`system_initialization.h` 中的 `SERVER_IP`/`PORT`，当前为 `192.168.43.26:8080`。
- UDP 发送目标和本地接收端口：`upper_computer.cpp`，当前为 `192.168.43.7:8080` 和本地 `:8080`。
- SCP 部署目标：`project/user/build.sh`，当前为 `10.230.250.249`。

启用 UDP 时，`main.cpp` 仅在 `USE_IMAGE_SEND` 或 `USE_REMOTE_CONTROL` 打开时初始化 UDP 句柄。若只打开 `USE_OSCILLOSCOPE` 或 `USE_DATA_FEEDBACK`，还应同步扩展初始化条件，否则调用处拿不到有效句柄。

PID、速度、色块阈值、绕行角度和冷却帧数属于赛道标定参数，直接以源码为准：

- 速度与电机：`project/code/control.cpp`、`project/code/control.h`
- 转向双环：`project/code/direction.cpp`、`project/code/direction.h`
- 色块与模型：`project/code/deal_model.h`
- 绕行状态机：`project/code/detour.h`

## 常见问题

### 启动时报 `NCNN: 加载参数文件失败`

默认后端是 ncnn，且模型采用相对路径。确认两个模型文件存在，并从它们所在目录启动程序；或者将 `MODEL_SELECTION` 改为 `1` 后重新编译。

### 出现实时优先级或内存锁定警告

普通用户通常没有设置 `SCHED_FIFO` 和锁定全部内存的权限。使用 `sudo` 验证，或为可执行文件配置最小必要 capability。警告不会自动终止程序，但线程将不具备预期实时性。

### 摄像头或屏幕初始化失败

确认 `/dev/video0`、`/dev/fb0` 存在且当前用户可访问，摄像头支持配置的 320 x 240、60 FPS 和采集格式。还要排除其他进程占用摄像头。

### 编译成功但无法在开发机运行

产物是 LoongArch64 ELF，不能直接在 x86_64 主机原生运行。请上传到 LS2K0300 板卡，或单独维护主机构建配置和硬件替身。

### `build.sh` 编译完成但上传失败

检查脚本中的固定 IP、板卡连通性、SSH 登录方式，以及本机 OpenSSH 是否支持脚本使用的 `scp -O` 参数。

## 开发约定

- 新的图像派生状态优先加入 `sync_snapshot`，不要让控制线程直接读取正在更新的图像对象。
- 保持设备初始化失败可诊断；新增硬件时打印设备节点和错误原因。
- 修改线程周期或优先级后，同时更新 `main.cpp` 的常量、启动日志和本表。
- 模型类别数、标签顺序、输出层和 `detect_model()` 的业务映射必须同步修改。
- 上车测试前先做轮胎架空测试，再进行低速闭环和元素状态机测试。

## 说明

仓库中的模型和参数仅用于开发参考。摄像头曝光、车模机械参数、赛道材质、模型数据集和控制周期都会影响最终表现，不能直接视为比赛可用标定。
