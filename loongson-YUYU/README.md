# Loongson LS2K0300 库

## 项目介绍

Loongson LS2K0300 库是为龙芯 LS2K0300 芯片开发的一套完整的软件库，提供了丰富的硬件驱动、组件和示例代码，帮助开发者快速构建基于 LS2K0300 芯片的应用。

## 项目结构

├── YUYU_LS2K0300/           # 主代码目录
│   ├── libraries/           # 库文件
│   │   ├── doc/             # 文档
│   │   ├── zf_common/       # 通用组件
│   │   ├── zf_components/   # 功能组件
│   │   ├── zf_device/       # 设备驱动
│   │   └── zf_driver/       # 底层驱动
│   ├── project/             # 项目文件
│   └── .vscode/             # VSCode 配置
├── Example/                 # 示例代码
│   ├── Coreboard_Demo/      # 核心板示例
│   └── Motherboard_Demo/    # 主板示例
├── build_all.sh             # 构建脚本
├── delete_temp_file.sh      # 删除临时文件脚本
├── LICENSE                  # 许可证文件
├── README.md                # 中文说明文档
└── README.en.md             # 英文说明文档

## 使用说明

1. **包含库文件**
   在您的项目中包含相应的头文件和库文件。
2. **初始化硬件**
   根据您的硬件配置，调用相应的初始化函数。
3. **使用功能模块**
   参考 `Example` 目录下的示例代码，使用库中提供的功能模块。

## 许可证

本项目采用 MIT 许可证，详情请查看 [LICENSE](LICENSE) 文件。

## 联系方式

如有问题或建议，欢迎通过以下方式联系：

- 邮箱：3255802655@qq.com
- Gitee：[https://gitee.com/amireux_fish/loongson]

## 更新日志

- **v1.0.0**：初始版本，包含基本的硬件驱动和示例代码
