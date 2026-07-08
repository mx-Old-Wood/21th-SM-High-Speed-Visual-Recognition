# 施工任务书:绕行阶段 F —— 近端锚定连续性链选线

> 给执行 agent 的独立施工说明。按本文施工,无需了解历史对话。完成后**停止**,由验收方检查。

## 0. 背景(必读)

LoongArch 智能车竞赛固件,视觉循迹,遇赛道中央障碍(约17cm)绕行。逻辑在 `project/code/detour.cpp`/`detour.h`。绕行时用 `detour_edge_scan(dir)` 扫"贴边侧本车道边线",dir=1 左绕咬左线、dir=2 右绕咬右线。

**坐标**:图像 `image_buffer[ROW=120][COL=160]`,行号越大越靠近车(底部近、顶部远)。`WANT_START_ROW=90`(近)、`WANT_END_ROW=40`(远)、中线 `START_MIDDLE_COLUMN=80`、左界 `LEFT_BOUNDARY_COLUMN=32`、右界 `RIGHT_BOUNDARY_COLUMN=128`。

**已用实车数据锁定的病根**:绕行"绕出去后直冲隔壁赛道"的原因——`detour_edge_scan` 现在逐行选边时用**全帧统一的 `guide_col`(=上一帧 target_col)**,每行独立选离 guide 最近的候选再平均。这导致**逐帧棘轮式右漂**:每帧近端边线略偏右→被选中→target 右移→下帧 guide 跟着右移→target 一路从贴边(~42)爬过中线(80+)到邻道,车跟着冲进隔壁赛道。同时远端视野里邻道线也易被咬中。缺少"绝对锚"拉住选线。

**本阶段方案(近端锚定连续性链)**:利用"近端边线最可信"(车物理就压在那条线上,连续运动不会突跳)——**从最近的行建立锚点,向远端逐行推进时用空间连续性校验,拒绝与近端链断开的候选(邻道线)**。这样:①每帧从物理现实重新锚定,切断逐帧棘轮漂移;②邻道线因与近端链不连续被排除;③弯道时近→远边线平滑连续,不误杀(保证弯道质量)。

## 1. 现有实现(改造对象)

`detour_edge_scan`(约 463 行)结构:
- 扫描行范围:`scan_start_row = WANT_START_ROW(90)` 向远端递减,共 `DETOUR_SCAN_ROWS(=8)` 行(即 83~90)。**当前只覆盖近端,需扩展到远端**。
- 每行调 `detour_scan_row_runs(row, runs, ...)` 切出白行程候选段(结构 `DetourWhiteRun{left_col,right_col}`)。
- 每行调 `detour_pick_lane_segment(runs, count, dir, guide_col, &hit_col)` 选边:打分 = -|edge_col - guide_col| + 宽度增益 - 错误侧惩罚。**guide_col 全帧统一 = 上一帧 target_col(问题根源)**。
- 命中行的 hit_col 累加求均值 → `scan_col` 返回;经 `DETOUR_MIN_ROWS/STREAK` 门限后作为 target。
- `detour_differ` 用返回的 scan_col 更新 target_col。**单一注入点。**

`detour_pick_lane_segment` 中 `edge_col = (dir==1) ? seg.left_col : seg.right_col`(贴边侧端点)。

## 2. 要做的改造(新增,用宏开关,可回退)

### 2.1 新增宏(detour.h)

```c
#define DETOUR_CHAIN_ENABLE     (1)     // 1=启用近端锚定连续性链选线, 0=用原全帧guide逐行选
#define DETOUR_CHAIN_NEAR_ROW   (88)    // 近端锚点起始行(最近可信行,从此向远端建链)
#define DETOUR_CHAIN_FAR_ROW    (46)    // 连续性链推进到的最远行(见下:远端可信下界)
#define DETOUR_CHAIN_BAND       (10.0f) // 相邻行边列最大允许差(超此=断开,拒绝该候选)
#define DETOUR_CHAIN_MIN_LINK   (4)     // 链有效最小行数(不足则判丢线)
```

> **有效行范围硬约束(实车镜头特性,务必遵守)**:循迹有效行仅 **40~90**;镜头角度大,**行号越小(越远)透视压缩越重、越不可信**;尤其 **40 往下约 5 行(即 40~45 行)不可信,必须排除**。因此:
> - `DETOUR_CHAIN_NEAR_ROW` 取 88(近端最可信区,别超过 90)。
> - `DETOUR_CHAIN_FAR_ROW` 取 **46**(卡在可信下界之上,绝不进入 40~45 不可信区)。
> - 链推进循环边界务必 `row >= DETOUR_CHAIN_FAR_ROW`(即 ≥46),**不要**用 `WANT_END_ROW(40)` 做下界。
> - 远端行越不可信,`DETOUR_CHAIN_BAND` 的连续性校验越重要(它正好挡住远端因透视/噪声/邻道产生的异常候选)。
```

### 2.2 新增链式扫描函数

新增 `detour_edge_scan_chain(dir)`(在 `#if DETOUR_CHAIN_ENABLE == 1` 内),逻辑:

1. **建立近端锚点**:从 `DETOUR_CHAIN_NEAR_ROW`(88)向更近若干行(如 88→90)扫,取能稳定选出的贴边侧边列作 `anchor_col`。选锚时可用原打分(离 guide 近 + 宽度),或直接取贴边侧最靠边、宽度足够的段。**锚点是车当前物理压着的本车道边线,最可信。** 若近端几行都扫不到有效边 → 判丢线(edge_valid=false, 返回0)。

2. **向远端逐行建链**:从锚点行向远端(row 递减到 `DETOUR_CHAIN_FAR_ROW`)逐行推进。维护 `last_col`(上一确认行的边列,初值=anchor_col)。每行:
   - 用 `detour_scan_row_runs` 取候选段。
   - 在候选里选**贴边侧边列与 `last_col` 相差最小**的那个;若最小差 ≤ `DETOUR_CHAIN_BAND` → 接受,计入链,更新 `last_col = 该边列`。
   - 若所有候选与 last_col 差都 > BAND(断开,通常是邻道线)→ **拒绝该行**(不计入,不更新 last_col;可 break 或跳过继续尝试更远行——起步用:连续断开则 break 停止建链)。

3. **输出**:链上所有确认行的边列**均值**作为 scan_col;若链有效行数 < `DETOUR_CHAIN_MIN_LINK` → 判丢线。设 `detour.edge_valid` 相应。

> 关键:每行的选择基准是"上一更近行的边列(last_col)",不是全帧统一 guide。这既切断逐帧棘轮漂移,又用空间连续性挡住邻道线。

### 2.3 接入

在 `detour_edge_scan` 里用宏切换:
```c
#if DETOUR_CHAIN_ENABLE == 1
    return detour_edge_scan_chain(dir);   // 新:近端锚定链
#else
    ... 原逐行全帧guide实现 ...
#endif
```
保持返回值语义不变(命中列均值 + 设 detour.edge_valid),`detour_differ` 无需改动。

### 2.4 诊断打印

复用/扩展现有 `[SCAN]` 或新增一行 `[CHAIN]`,打印:锚点列 anchor_col、链有效行数、链的列范围[min..max]、每个被拒绝候选的列(邻道线)。便于验收看链是否锁住本车道、邻道是否被拒。用 `#if DETOUR_CHAIN_ENABLE == 1` 包裹。建议格式:
```
[CHAIN] dir=%d anchor=%d link=%d col[%d..%d] out=%d rejected: <列表>
```

## 3. 绝对不要做(红线)

1. **不改** `detour_differ` 的 target_col 更新、margin 分段、退出判据、`detour_scan_row_runs` 的白行程切分逻辑。
2. **不引入** 陀螺/航向相关的选线或打角(HCAP 等已是独立模块,勿动勿依赖)。
3. **不动**已标定宏(`DETOUR_D_OUT/D_BACK/D_EXIT/D_FORCE_EXIT`、速度、PID、`DETOUR_MARGIN`、`DETOUR_RUN_*`)。`DETOUR_DR_ENABLE` 保持 0。
4. **保留原逐行实现**在 `#else` 分支,`DETOUR_CHAIN_ENABLE=0` 时行为逐字节回到当前基线。
5. 只加 2.1 列出的宏。
6. **远端下界守 46,不可进入 40~45 不可信区**:链推进循环用 `row >= DETOUR_CHAIN_FAR_ROW(46)` 保护,**不要**用 `WANT_END_ROW(40)`。近端锚点行 ≤90。所有行访问加 `row < ROW` 保护。

## 4. 交付与自检

1. 编译验证(**只编译,不 scp 上传**):
   ```
   export PATH=/opt/ls_2k0300_env/loongson-gnu-toolchain-8.3-x86_64-loongarch64-linux-gnu-rc1.6/bin:$PATH
   cd project/out && cmake ../user && make -j$(nproc)
   ```
2. 回退自检:`DETOUR_CHAIN_ENABLE=0` 可编译且回到原实现。
3. 交付说明:改了哪些文件、新增函数/宏清单及位置、`[CHAIN]` 字段含义、编译结果、以及锚点行/BAND 参数的选取说明。

## 5. 完成后

**停止。** 等验收方上车看 `[CHAIN]` 日志:①anchor 是否稳定锁在本车道贴边侧(dir=1 应在中线左侧低列);②邻道候选(远处大列)是否被 rejected;③失败路段 target 是否不再逐帧右漂过中线。据此标定 BAND / 锚点行 / FAR_ROW。本阶段不改选线以外逻辑。
