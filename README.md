# Loongson LS2K0300 Project

## 项目简介

本项目是基于龙芯 LS2K0300 芯片的自动驾驶小车项目，实现了图像处理、模型识别、速度控制和方向控制等功能。

## 项目结构

```
.
├── libraries/          # 库文件目录
│   ├── zf_common/      # 通用库
│   ├── zf_components/  # 组件库
│   ├── zf_device/      # 设备驱动
│   └── zf_driver/      # 底层驱动
├── project/            # 项目代码目录
│   ├── code/           # 源代码文件
│   │   ├── main.cpp           # 主程序
│   │   ├── device.cpp         # 设备管理
│   │   ├── direction.cpp      # 方向控制
│   │   ├── speed_control.cpp  # 速度控制
│   │   ├── deal_image.cpp     # 图像处理
│   │   ├── deal_model.cpp     # 模型识别
│   │   ├── get_image.cpp      # 图像获取
│   │   └── menu.cpp           # 菜单界面
│   ├── model/          # 模型文件
│   └── user/           # 用户代码
└── README.md           # 项目说明文档
```

## 主要功能

### 1. 图像处理
- 图像二值化处理
- 边界搜索与中线提取
- 赛道元素识别（十字路口、斑马线、障碍物、坡道、环岛等）

### 2. 模型识别
- TFLite 模型分类器
- 多数投票过滤
- 红色色块检测

### 3. 速度控制
- 增量式 PID 电机速度控制
- 基于赛道曲率的速度决策
- 启停控制

### 4. 方向控制
- 双环 PID 控制（偏差环+转向环）
- 陀螺仪数据处理
- 姿态角解算与低通滤波

## 编译说明

```bash
cd project/user
./build.sh
```

## 分支说明

- **YUYU**: 主开发分支
- **mx**: 备用分支
- **Safe_Life**: 安全功能分支

## 硬件平台

- 芯片: 龙芯 LS2K0300
- 摄像头: UVC 摄像头
- 陀螺仪: IMU 模块
- 电机: BLDC 电机

## 许可证

本项目仅供学习和研究使用。
