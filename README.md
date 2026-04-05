# Loongson LS2K0300 软件库

为龙芯 LS2K0300 芯片开发的完整软件库，提供丰富的硬件驱动、功能组件和示例代码，帮助开发者快速构建基于 LS2K0300 芯片的应用。

## 项目简介

Loongson LS2K0300 是龙芯中低端系列芯片，本库提供了完整软件支持，包含底层驱动、通用组件、功能组件以及示例代码，适用于智能硬件、边缘计算等场景。

### 版本信息

- **版本**：V1.0.0
- **发布日期**：2026-04-05
- **适用平台**：龙芯 LS2K0300 芯片

## 项目结构

```
LS2K0300_Library/
├── LS2K300_Library/          # 主代码目录
│   ├── YUYU_LS2K0300/       # 核心库
│   │   ├── libraries/        # 库文件
│   │   │   ├── doc/          # 文档
│   │   │   ├── zf_common/    # 通用组件
│   │   │   ├── zf_components/# 功能组件
│   │   │   ├── zf_device/    # 设备驱动
│   │   │   └── zf_driver/    # 底层驱动
│   │   ├── project/          # 项目文件
│   │   └── .vscode/          # VSCode 配置
│   ├── Example/              # 示例代码
│   │   ├── Coreboard_Demo/   # 核心板示例
│   │   │   ├── E07_pit_demo/ # 定时器示例
│   │   │   ├── E08_flash_demo/ # Flash示例
│   │   │   └── libraries/    # 示例用库文件
│   │   └── Motherboard_Demo/ # 主板示例
│   ├── build_all.sh          # 构建脚本
│   ├── delete_temp_file.sh    # 清理临时文件
│   ├── LICENSE               # MIT 许可证
│   ├── README.md             # 中文说明文档
│   └── README.en.md          # 英文说明文档
```

## 功能特性

### 通用组件 (zf_common)

- **FIFO 队列**：通用数据缓冲区，支持多种数据类型的读写操作
- **字体库**：ASCII 字体点阵 (6x8, 8x16) 和中文点阵支持
- **常用函数**：字符串处理、数学计算、类型转换、格式化输出等
- **数据结构**：常用数据结构实现，如队列、栈等

### 功能组件 (zf_components)

- **ncnn**：高性能神经网络推理库，支持卷积神经网络模型运行
- **TFLM** (TensorFlow Lite Micro)：轻量级机器学习推理框架
- **SeekFree Assistant**：调试助手，支持图像传输、示波器等功能

### 设备驱动 (zf_device)

- **UVC 摄像头驱动**：支持 320x240 分辨率图像采集，提供灰度和 RGB 图像输出
- **其他设备驱动**：后续将持续添加更多设备支持

### 底层驱动 (zf_driver)

- **定时器驱动 (PIT)**：精确延时和定时中断
- **Flash 驱动**：数据存储读写
- **文件驱动**：支持文件形式的数据操作
- **GPIO 驱动**：通用输入输出控制

## 快速开始

### 环境准备

1. **开发环境**：支持 C++ 编译的环境
2. **依赖**：OpenCV (用于图像处理)
3. **硬件**：基于 LS2K0300 芯片的开发板

### 包含库文件

在您的项目中包含相应的头文件：

```cpp
#include "zf_common_headfile.hpp"
#include "zf_driver_pit.hpp"
#include "zf_device_uvc.hpp"
```

### 初始化硬件

根据硬件配置调用相应初始化函数：

```cpp
// 定时器初始化示例
zf_driver_pit_init();

// UVC 摄像头初始化
zf_device_uvc uvc_dev;
uvc_dev.init();
```

### 使用功能模块

参考 `Example` 目录下的示例代码：

- `E07_pit_demo`：定时器使用示例
- `E08_flash_demo`：Flash 读写示例

## 示例代码

### 定时器示例

```cpp
#include "zf_driver_pit.hpp"

void pit_callback() {
    // 定时器中断回调处理
}

int main() {
    zf_driver_pit timer;
    timer.init(1000);  // 1ms 定时周期
    timer.set_callback(pit_callback);
    timer.start();
    
    while(1) {
        // 主循环
    }
    return 0;
}
```

### UVC 摄像头示例

```cpp
#include "zf_device_uvc.hpp"

int main() {
    zf_device_uvc uvc_dev;
    
    // 初始化摄像头
    if(uvc_dev.init() != 0) {
        printf("摄像头初始化失败\n");
        return -1;
    }
    
    while(1) {
        // 等待图像刷新
        if(uvc_dev.wait_image_refresh() == 0) {
            // 获取图像指针
            uint8_t* gray_image = uvc_dev.get_gray_image_ptr();
            uint16_t* rgb_image = uvc_dev.get_rgb_image_ptr();
            
            if(gray_image && rgb_image) {
                // 图像处理逻辑
            }
        }
    }
    return 0;
}
```

### Flash 数据存储

```cpp
#include "zf_driver_file.hpp"

// 定义存储结构
struct my_data {
    uint32_t value;
    float data;
};

// 写入数据
my_data write_data = {100, 3.14f};
zf_driver_file_write(FILENAME, &write_data, sizeof(my_data));

// 读取数据
my_data read_data;
zf_driver_file_read(FILENAME, &read_data, sizeof(my_data));
```

## 构建说明

### 本地构建

```bash
# 使用构建脚本
./build_all.sh

# 或进入示例目录构建
cd Example/Coreboard_Demo/E07_pit_demo/user
./build.sh
```

### 交叉编译

项目支持龙芯架构交叉编译，示例中的 `cross.cmake` 和 `build.sh` 提供了远程部署支持。

## 依赖库

- **ncnn**：神经网络推理 (已包含预编译库)
- **TensorFlow Lite Micro**：ML 推理框架
- **CMSIS**：ARM Cortex-M 器件驱动接口
- **OpenCV**：图像处理库 (用于 UVC 摄像头)

## 更新日志

### V1.0.0 (2026-04-05)

- 初始版本发布
- 包含基本的硬件驱动和示例代码
- 支持 UVC 摄像头 320x240 分辨率采集
- 提供完整的定时器、Flash、文件驱动
- 集成 ncnn 和 TensorFlow Lite Micro 机器学习框架

## 许可证

本项目采用 MIT 许可证，详情请查看 [LICENSE](LICENSE) 文件。

## 联系方式

- 邮箱：3255802655@qq.com
- Gitee：https://gitee.com/amireux_fish/loongson

## 技术支持

如遇到问题，可通过以下方式获取帮助：

1. 提交 Issue：https://gitee.com/amireux_fish/loongson/issues
2. 发送邮件至项目维护邮箱
3. 查看项目文档和示例代码

## 贡献指南

欢迎提交 Pull Request 来改进本项目。在提交之前，请确保：

1. 代码风格与现有代码保持一致
2. 添加必要的注释和文档
3. 测试代码确保功能正常
4. 更新相关文档

## 免责声明

本项目仅供学习和参考使用，不保证在所有硬件平台上的兼容性。使用本项目时请自行承担风险。
