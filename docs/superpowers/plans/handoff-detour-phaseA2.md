# 施工任务书:绕行阶段 A2 —— 切出段专项诊断(纯观测)

> 给执行 agent 的独立施工说明。按本文施工即可,无需了解历史对话。完成后**停止**,由验收方检查。

## 0. 背景(30 秒读懂)

LoongArch 智能车竞赛固件。小车视觉循迹,遇赛道中央障碍(红块+图片,约17cm)需绕行,逻辑在 `project/code/detour.cpp`/`detour.h`。

绕行状态机:NORMAL→SLOW_DOWN→DETOURING→NORMAL。DETOURING 内按里程分三段:
- **CUT_OUT 切出段**:`dist < DETOUR_D_OUT`(车斜向切出、避开障碍)
- **HOLD 保持段**:`DETOUR_D_OUT ≤ dist < DETOUR_D_BACK`
- **RETURN 切回段**:`dist ≥ DETOUR_D_BACK`

**当前问题**:切出段转向"时好时坏"——有时切出幅度不够(横向没拉开)压到图片;有时转向过猛(实测车体航向 hdg 冲到 70~80°),本车道边线飞出摄像头视野导致丢线、冲出赛道。怀疑根因是切出转向是**失控闭环**:转向误差 differ 越大转越猛,视角变化又让下一帧 differ 更大(正反馈),但 differ 大小当前无人管控。

**本阶段(A2)目标**:在切出段**加专项诊断打印**,量化 differ、航向变化速率、横向位移、本车道线可见性、车速的联动关系。**纯观测,绝对不改任何控制行为。** 用于后续判断"压图片"和"冲出"分别是差速太慢还是转向太猛主导。

## 1. 关键量与数据源(均在速度线程可直接取)

- `detour.encoder_dist`(int32):绕行累计里程(脉冲),进入 DETOURING 清零。
- `detour.dr_heading`(float):进入 DETOURING 后从 0 积分的车体航向(度),已在 `detour_dead_reckon_update` 维护。
- `encoder.left` / `encoder.right`(int16,来自 `control.h`):每 5ms 编码器脉冲增量,`|left|+|right|` 可作**车速代理**(单位:脉冲/5ms)。`detour_accumulate_distance` 已用它累加里程。
- `angle_line.differ_far`(float):当前喂给 PID 的转向误差(绕行时 = `detour_differ()` 的输出)。
- `detour.target_col`(float):当前跟踪目标列。
- `detour.entry_edge_col` / `detour.entry_heading`(float):阶段 A 已加的入口快照(本车道边线列、入口航向)。
- 本车道线可见性:`detour.edge_valid`(bool)、以及阶段 A 诊断结构 `g_scan_diag` 里的 `valid_rows`/`near_edge_n`/近端候选宽度(已存在,见 `DETOUR_SCAN_DEBUG` 段)。

坐标:中线列 `START_MIDDLE_COLUMN=80`;`dir==1` 左绕(目标列偏小)、`dir==2` 右绕(偏大)。

## 2. 要做的事

### 2.1 新增诊断结构体(独立于阶段 A 的 g_scan_diag)

用新宏 `DETOUR_CUTOUT_DEBUG`(detour.h 定义,起步 1)控制,与 `DETOUR_SCAN_DEBUG` 独立,便于单独开关。

新增文件级静态结构(仅在 `#if DETOUR_CUTOUT_DEBUG == 1` 内),记录切出段最近一次采样的:
```c
struct DetourCutoutDiag
{
    int32_t dist;             // 当前里程
    float   differ;           // 当前 differ(angle_line.differ_far)
    float   differ_rate;      // differ 的里程微分:(differ - last_differ) / (dist - last_dist)
    float   hdg;              // 当前 dr_heading
    float   hdg_rate;         // 航向里程微分:(hdg - last_hdg) / (dist - last_dist) 度/脉冲
    float   lateral_est;      // 估算横向位移(见 2.3)
    int16_t speed_proxy;      // |encoder.left|+|encoder.right| 车速代理
    uint8_t line_visible;     // 本车道线是否在视野:edge_valid && near_edge_n>0
    uint8_t widest_cand;      // 本帧最宽候选白行程宽度(从 g_scan_diag 取,反映是否咬到宽走廊)
};
```
以及保存上一次采样的 `last_dist / last_differ / last_hdg`(算里程微分用),进入 DETOURING 时清零。

### 2.2 采样时机

**只在切出段采样**:`detour.state == DETOUR_DETOURING && detour.encoder_dist < DETOUR_D_OUT`。
采样位置放在速度线程已有的调用链里(如 `detour_dead_reckon_update` 尾部,或 `detour_debug_print` 内),复用现有节拍。**不要新开线程、不要改调用频率。**

里程微分注意除零保护:`dist - last_dist` 为 0 时该帧跳过速率计算(沿用上次值或置 0)。

### 2.3 横向位移估算(粗略即可,仅供观测)

车切出时横向偏离原轨迹的距离,用航向和里程粗估:
```
lateral_est ≈ Σ sin(dr_heading) × 里程步进    (对切出段累加)
```
简化实现:每次采样 `lateral_est += sin(dr_heading * PI/180) * (dist - last_dist)`,进入 DETOURING 清零。单位是脉冲,只看相对趋势,不要求物理精确。**这是估算,打印时标注 est。**

### 2.4 打印(节流,复用 200ms)

在 `detour_debug_print` 的 DETOURING 节流块内,若在切出段,增打印一行(与现有 `[DETOUR]`/`[SCAN]` 并列):
```
[CUTOUT] dist=%d differ=%.1f dRate=%.2f hdg=%.1f hRate=%.3f latEst=%.0f spd=%d vis=%d wcand=%d
```
字段含义在代码注释里写清,并在交付说明里给一份字段解释表。

## 3. 绝对不要做(红线)

1. **不改任何控制行为**:`detour_differ`/`detour_pick_lane_segment`/`target_col`/`differ` 的计算逻辑一律不动。只新增"读值 + 累加估算 + 打印"。
2. **不在 differ 上叠加任何项**(不做航向反馈/回正打角——这是已废弃的老路)。
3. **不引入** FORCE/PROBE/航向反馈/选线否决等控制逻辑(那是后续阶段,本阶段只观测)。
4. **不动**已标定宏(`D_OUT/D_BACK/D_EXIT/D_FORCE_EXIT`、速度、PID、`DETOUR_MARGIN`)。
5. **不动**阶段 A 已有的 `g_scan_diag`/入口快照逻辑(可读取它的值,不修改它)。
6. `DETOUR_DR_ENABLE` 保持 0。
7. 只加本阶段用到的宏(`DETOUR_CUTOUT_DEBUG`),不预埋未来阶段的宏。

## 4. 交付与自检

1. 用项目构建验证可编译:
   ```
   export PATH=/opt/ls_2k0300_env/loongson-gnu-toolchain-8.3-x86_64-loongarch64-linux-gnu-rc1.6/bin:$PATH
   cd project/out && cmake ../user && make -j$(nproc)
   ```
   (只需编译,**不要执行 build.sh 的 scp 上传步骤**。)
2. 回归自检:`DETOUR_CUTOUT_DEBUG=0` 时新增代码被 `#if` 完全排除,仍可编译。
3. 交付说明含:改了哪些文件、新增结构/宏清单及位置、`[CUTOUT]` 每个字段的含义表、编译是否通过。

## 5. 完成后

**停止。** 等验收方拿实车日志(成功几次 + 压图几次 + 冲出几次)对照分析,确定切出失控是"差速太慢/太快"还是"转向幅度"主导,再决定阶段 B 方案。本阶段不做任何控制修改。
