# Loongson LS2K0300 Software Library

A comprehensive software library for Loongson LS2K0300 chip, providing rich hardware drivers, functional components, and example code to help developers quickly build applications based on LS2K0300 chip.

## Project Introduction

Loongson LS2K0300 is a mid-to-low-end series chip from Loongson. This library provides complete software support, including low-level drivers, general components, functional components, and example code, suitable for smart hardware, edge computing, and other scenarios.

### Version Information

- **Version**: V1.0.0
- **Release Date**: 2026-04-05
- **Supported Platform**: Loongson LS2K0300 chip

## Project Structure

```
LS2K0300_Library/
├── LS2K300_Library/          # Main code directory
│   ├── YUYU_LS2K0300/       # Core library
│   │   ├── libraries/        # Library files
│   │   │   ├── doc/          # Documentation
│   │   │   ├── zf_common/    # Common components
│   │   │   ├── zf_components/# Functional components
│   │   │   ├── zf_device/    # Device drivers
│   │   │   └── zf_driver/    # Low-level drivers
│   │   ├── project/          # Project files
│   │   └── .vscode/          # VSCode configuration
│   ├── Example/              # Example code
│   │   ├── Coreboard_Demo/   # Core board examples
│   │   │   ├── E07_pit_demo/ # Timer example
│   │   │   ├── E08_flash_demo/ # Flash example
│   │   │   └── libraries/    # Example library files
│   │   └── Motherboard_Demo/ # Motherboard examples
│   ├── build_all.sh          # Build script
│   ├── delete_temp_file.sh    # Cleanup script
│   ├── LICENSE               # MIT license
│   ├── README.md             # Chinese documentation
│   └── README.en.md          # English documentation
```

## Features

### Common Components (zf_common)

- **FIFO Queue**: General data buffer, supporting read and write operations for multiple data types
- **Font Library**: ASCII font点阵 (6x8, 8x16) and Chinese点阵 support
- **Common Functions**: String processing, mathematical calculations, type conversion, formatted output, etc.
- **Data Structures**: Common data structure implementations, such as queues, stacks, etc.

### Functional Components (zf_components)

- **ncnn**: High-performance neural network inference library, supporting convolutional neural network model operation
- **TFLM** (TensorFlow Lite Micro): Lightweight machine learning inference framework
- **SeekFree Assistant**: Debugging assistant, supporting image transmission, oscilloscope, and other functions

### Device Drivers (zf_device)

- **UVC Camera Driver**: Supports 320x240 resolution image capture, providing grayscale and RGB image output
- **Other Device Drivers**: More device support will be added in the future

### Low-level Drivers (zf_driver)

- **Timer Driver (PIT)**: Precise delay and timer interrupt
- **Flash Driver**: Data storage read and write
- **File Driver**: Support file-based data operations
- **GPIO Driver**: General purpose input/output control

## Quick Start

### Environment Preparation

1. **Development Environment**: Environment supporting C++ compilation
2. **Dependencies**: OpenCV (for image processing)
3. **Hardware**: Development board based on LS2K0300 chip

### Include Library Files

Include the corresponding header files in your project:

```cpp
#include "zf_common_headfile.hpp"
#include "zf_driver_pit.hpp"
#include "zf_device_uvc.hpp"
```

### Initialize Hardware

Call the corresponding initialization functions according to the hardware configuration:

```cpp
// Timer initialization example
zf_driver_pit_init();

// UVC camera initialization
zf_device_uvc uvc_dev;
uvc_dev.init();
```

### Use Functional Modules

Refer to the example code in the `Example` directory:

- `E07_pit_demo`: Timer usage example
- `E08_flash_demo`: Flash read and write example

## Example Code

### Timer Example

```cpp
#include "zf_driver_pit.hpp"

void pit_callback() {
    // Timer interrupt callback processing
}

int main() {
    zf_driver_pit timer;
    timer.init(1000);  // 1ms timing period
    timer.set_callback(pit_callback);
    timer.start();
    
    while(1) {
        // Main loop
    }
    return 0;
}
```

### UVC Camera Example

```cpp
#include "zf_device_uvc.hpp"

int main() {
    zf_device_uvc uvc_dev;
    
    // Initialize camera
    if(uvc_dev.init() != 0) {
        printf("Camera initialization failed\n");
        return -1;
    }
    
    while(1) {
        // Wait for image refresh
        if(uvc_dev.wait_image_refresh() == 0) {
            // Get image pointers
            uint8_t* gray_image = uvc_dev.get_gray_image_ptr();
            uint16_t* rgb_image = uvc_dev.get_rgb_image_ptr();
            
            if(gray_image && rgb_image) {
                // Image processing logic
            }
        }
    }
    return 0;
}
```

### Flash Data Storage

```cpp
#include "zf_driver_file.hpp"

// Define storage structure
struct my_data {
    uint32_t value;
    float data;
};

// Write data
my_data write_data = {100, 3.14f};
zf_driver_file_write(FILENAME, &write_data, sizeof(my_data));

// Read data
my_data read_data;
zf_driver_file_read(FILENAME, &read_data, sizeof(my_data));
```

## Build Instructions

### Local Build

```bash
# Use build script
./build_all.sh

# Or enter example directory to build
cd Example/Coreboard_Demo/E07_pit_demo/user
./build.sh
```

### Cross Compilation

The project supports Loongson architecture cross-compilation. The `cross.cmake` and `build.sh` in the examples provide remote deployment support.

## Dependencies

- **ncnn**: Neural network inference (pre-compiled library included)
- **TensorFlow Lite Micro**: ML inference framework
- **CMSIS**: ARM Cortex-M device driver interface
- **OpenCV**: Image processing library (for UVC camera)

## Changelog

### V1.0.0 (2026-04-05)

- Initial version release
- Includes basic hardware drivers and example code
- Supports UVC camera 320x240 resolution capture
- Provides complete timer, Flash, and file drivers
- Integrates ncnn and TensorFlow Lite Micro machine learning frameworks

## License

This project is licensed under the MIT License. For details, please see the [LICENSE](LICENSE) file.

## Contact

- Email: 3255802655@qq.com
- Gitee: https://gitee.com/amireux_fish/loongson

## Technical Support

If you encounter any problems, you can get help through the following methods:

1. Submit an Issue: https://gitee.com/amireux_fish/loongson/issues
2. Send an email to the project maintenance email
3. Check project documentation and example code

## Contribution Guidelines

Contributions are welcome! Before submitting a pull request, please ensure:

1. Code style is consistent with existing code
2. Add necessary comments and documentation
3. Test code to ensure functionality
4. Update related documentation

## Disclaimer

This project is for learning and reference purposes only, and does not guarantee compatibility on all hardware platforms. Use this project at your own risk.
