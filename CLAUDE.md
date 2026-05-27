# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Build & Deploy

```bash
# Full build + SCP upload to device (192.168.43.25)
cd project/user && ./build.sh

# Manual cross-compile
cd project/out && cmake ../user -DCMAKE_TOOLCHAIN_FILE=../user/cross.cmake && make -j$(nproc)
```

- Toolchain: `/opt/ls_2k0300_env/loongson-gnu-toolchain-8.3-x86_64-loongarch64-linux-gnu-rc1.6/`
- OpenCV 4.10: `/opt/ls_2k0300_env/opencv_4_10_build/`
- Target: LoongArch64 (龙芯 LS2K0300), C++17, `-O3 -march=loongarch64`
- Cross-compile is optional — set `CROSS_COMPILE 0` in cross.cmake for x86 host builds

## Architecture

### Startup flow
`main()` → `device_self_detect()` (init all hardware + model) → loop: `UI_menu_display()` (menu mode) or autonomous driving pipeline (frame capture → image processing → red block detection → model inference → direction + speed control).

### Two operating modes in main loop
- `system_self_lock == false`: Menu system (parameter tuning, image preview, model ROI test)
- `system_self_lock == true`: Autonomous driving (mid button on menu exits to this)

### Model inference backends (selectable at compile time)
`device.h` defines `MODEL_SELECTION`: `1` = TFLM, `2` = NCNN. The macro `Active_classifier` expands to `TFLiteclassifier` or `NCNNclassifier`. Both classes expose the same interface (`captureFrame()`, `runInference()`, `getPredictionIndex()`, `getPredictionLabel()`, `getPredictionConfidence()`, `resetMajorityFilter()`).

### Inference pipeline (shared by both backends)
1. `detect_red_block()` — HSV color segmentation to find the red ROI in the track
2. `captureFrame()` — crop ROI, resize, convert BGR→RGB, normalize
3. `runInference()` — run model, apply majority-vote filter on output
4. `detect_model()` — categorize prediction → `model_type` (1=Weapon, 2=Supplies, 3=Vehicle)
5. `model_control` (`turn_flag`/`return_flag`) drives the turn sequence using gyro integration

### Critical label ordering
Training label order in train.py must match deployment labels. If mismatched, `model_index_categorize()` and `getPredictionLabel()` will report wrong classes. Check both `class_labels[]` in deal_model.cpp and `SetLabels()` in device.cpp.

### Direction control (dual-loop PID)
Outer loop (`differ_dir_outer`): image centerline deviation → target angular velocity. Inner loop (`gyro_dir_inner`): angular velocity error → differential steering. Gyro provides IMU feedback via `imu_dev` (quaternion-based attitude).

### Speed control
`speed_control.cpp` — asymmetric low-pass filter on track curvature deviation: fast attack into corners (0.25/0.75), slow release out (0.15/0.85). Exponential braking curve with asymmetric rate limits (decel faster than accel). Speed decisions gated by element detection state (crossroad, ramp, island, obstacle, red block).

### Image processing pipeline
`deal_image.cpp` — OTSU binarization → `search_image_edge()` (boundary tracing from bottom up) → `obtain_middle_line()` → element detectors (crossroad, zebra crossing, obstacle, ramp, island). Each detector sets flags consumed by direction/speed decision logic.

### Element detection pattern
Each element detector follows the same pattern: boundary features → geometric thresholds → state machine (entry → in-element → exit). State persists across frames via global structs (`judge_crossroad`, `judge_ramp`, `judge_island`, `judge_roadblock`, `judge_zebra_line`).

### Menu system (OLED parameter tuning)
`menu.cpp` — 5-button navigation on IPS200 display. Menu items created as linked list nodes (`UI_menu` struct) with type-tagged data pointers. Changing a parameter via the menu directly writes to the global variable through the stored pointer. "Model ROI" menu action runs live inference preview with bounding box overlay.

## Key patterns

- **No dynamic allocation in hot path**: Image buffers (`image_buffer[2]`, `cv::Mat` statics) are pre-allocated. Tensor arena for TFLM is a static byte array.
- **Blocking camera wait**: `uvc_dev.wait_image_refresh()` blocks until new frame ready, then all processing runs synchronously in the main loop.
- **State clearing on element exit**: Majority vote filters and model output buffers must be reset via `resetMajorityFilter()` and `memset(model_output, -1)` after each detection cycle to prevent cross-cycle contamination.
- **Model testing guard**: `#if MODEL_TESTING == 1` in `detect_model()` uses hardcoded fake results — disable (`0`) for real autonomous driving.

## Git remotes

Three remotes all point to `https://gitee.com/amireux_fish/Loognson.git`: `YUYU` (main dev), `mx` (user's branch), `Safe_Life`. The YUYU branch was force-pushed to a squashed single commit (`d8c4ec0cc`). Merges into mx require `--allow-unrelated-histories`.
