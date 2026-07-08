# 施工任务书:绕行"陀螺筛边线"—— 阶段 A(观测地基)

> 给执行 agent 的独立施工说明。你无需了解历史对话,按本文施工即可。完成后**停止,不要继续后续阶段**,由验收方(另一 agent/人)检查。

## 0. 背景(30 秒读懂)

这是 LoongArch 智能车竞赛固件。小车视觉循迹,遇到赛道中央的障碍(红块+图片,约17cm)需绕行。绕行逻辑全在 `project/code/detour.cpp` / `detour.h`,核心函数:
- `detour_edge_scan(dir)`:绕行时扫描"贴边侧本车道边线",可能扫到多个候选(本车道线 vs 旁边赛道的线)。
- `detour_pick_lane_segment(...)`:从多个候选白行程里**选一条**当作本车道边线(打分制)。
- `detour_differ()`:算绕行转向误差,喂给 PID。
- `detour_dead_reckon_update()`:速度线程每 5ms 调,已在积分陀螺航向到 `detour.dr_heading`。
- `detour_state_update()`:状态机 NORMAL→SLOW_DOWN→DETOURING→NORMAL。进入 DETOURING 在约 373 行。

**总目标(仅供理解,本阶段不实现)**:用陀螺帮 `detour_pick_lane_segment` **筛掉旁边赛道的错误候选线**,选对本车道线。陀螺**只参与选线,绝不参与打角**。

**本阶段(A)目标**:只做"观测"——把后续要用的量算出来并打印,**不改变任何控制行为**。先让验收方确认这些量可信、符号正确,再进下一阶段。

## 1. 坐标约定(务必记住)

- 图像 `image_buffer[ROW=120][COL=160]`,行号越大越靠近车(底部近、顶部远)。
- `START_MIDDLE_COLUMN=80`(中线)、`LEFT_BOUNDARY_COLUMN=32`、`RIGHT_BOUNDARY_COLUMN=128`。
- `WANT_START_ROW=100`(近)、`WANT_END_ROW=40`(远)。
- `dir==1` 左绕(咬左线,target 列偏小);`dir==2` 右绕(咬右线,target 列偏大)。
- 陀螺:`gyro.angular_velocity.yaw`(°/s);`detour.dr_heading` 是进入 DETOURING 后从 0 积分的航向(已存在)。

## 2. 本阶段要做的 4 件事

### 2.1 结构体新增字段(detour.h 的 `struct DetourCtrl`)

新增以下字段,并在构造函数初始化列表末尾补 0:
```c
float   entry_heading;      // 进入 DETOURING(首次锁边)时的 dr_heading 快照
float   entry_edge_col;     // 进入时本车道边线列快照(正确边线的位置基准)
float   entry_track_width;  // 进入时赛道宽度快照(两侧边线间距)
bool    entry_valid;        // 入口快照是否可信
```

### 2.2 入口快照加固(核心,防"入口中毒")

**背景问题**:历史上进入绕行那一帧,若红块/图片糊在中线附近,会把入口中线/边线检测带偏(出现过 entry 列 =46、=96 这种离谱值,正常应在 80 附近)。整套后续约束都锚在入口快照上,故必须加固。

**在哪做**:`detour_state_update()` 里 SLOW_DOWN→DETOURING 的分支(约 360~379 行,`detour.dr_heading = 0.0f;` 附近)。

**怎么做**:
1. 计算 `entry_edge_col`:取 `dir` 对应侧边线(`verge.left[]` 或 `verge.right[]`),在 far 行附近若干行(参考已有 `detour_entry_seed_from_track` 的取行范围)取**有效点的中位数或均值**,而非单帧单点。
2. 计算 `entry_track_width`:同范围内两侧边线都有效的行,取 `right.column - left.column` 的中位数/均值。
3. 计算 `entry_heading = detour.dr_heading`(此刻应≈0,记录基准)。
4. **可信度判定** `entry_valid`:满足全部才为 true,否则 false:
   - 参与统计的有效行数达到下限(如 ≥3 行);
   - `entry_edge_col` 落在合理范围(在对应侧、不越中线太多);
   - `entry_track_width` 在合理赛道宽范围内(给一个宽松区间,如 40~140 列,具体由验收方标定,先取宽范围)。
5. 新增标定宏(detour.h),**只加本阶段用到的**:
   - `DETOUR_ENTRY_SNAP_ROWS`:入口快照统计行数(起步 6)。
   - `DETOUR_ENTRY_WIDTH_MIN` / `DETOUR_ENTRY_WIDTH_MAX`:赛道宽合理区间(起步 40 / 140,占位待标)。

> 注意:本阶段 `entry_valid` **只记录、只打印,不据它改变任何控制**(不影响绕行是否执行)。

### 2.3 恢复 SCAN 诊断(从 stash 参考)

有一份现成的 SCAN 诊断代码在 `git stash@{0}` 里(结构体 `DetourScanDiag g_scan_diag` + `[SCAN]` 打印)。**参考它、按需抄回**,用独立宏 `DETOUR_SCAN_DEBUG`(起步 1)控制。查看方式:
```
git stash show -p 'stash@{0}'
```
它记录:每帧近端候选段数、各候选段贴边列、命中列范围、落在中线错误侧的行数等。恢复它,并**扩展**打印(见 2.4)。

> 若直接抄回有编译/结构差异,以"能编译 + 打印出等价信息"为准,不必逐字符一致。

### 2.4 扩展诊断打印(观测三重约束的"预判",但不真否决)

在 `detour_edge_scan` / `detour_pick_lane_segment` 里收集、在 `detour_debug_print` 里打印(复用已有 200ms 节流):

对本帧每个候选边线,计算并打印(**仅打印,不改变选线结果**):
1. 候选列表:各候选段的贴边列。
2. **陀螺预期列** `expected_col`:`entry_edge_col + (dr_heading - entry_heading) * DETOUR_SEL_COL_PER_DEG`(新增标定宏 `DETOUR_SEL_COL_PER_DEG`,起步 1.0,占位)。
   - 含义:车相对入口转了 `Δheading`,本车道边线在图像里应平移到 expected_col 附近。
3. 对每个候选,标注"三条约束若启用是否会否决它"(仅计算布尔,打印出来):
   - C1(位移连续):`|候选列 - 上一帧 target_col| > 位移上限?`
   - C3(陀螺预期):`|候选列 - expected_col| > 带宽?`
   - (C2 宽度本阶段可暂不算,或有两侧线时打印间距)
4. 关键量:`dr_heading`、`Δheading=dr_heading-entry_heading`、`entry_heading`、`entry_edge_col`、`entry_track_width`、`entry_valid`、实际被选中的列。

新增标定宏(占位,本阶段仅用于打印计算):`DETOUR_SEL_COL_PER_DEG`(1.0)、`DETOUR_SEL_BAND`(选线带宽,起步 20)、C1 位移上限可暂复用已有 `DETOUR_MAX_DELTA`。

## 3. 绝对不要做(红线)

1. **不要改任何控制行为**:`detour_pick_lane_segment` 的选线结果、`detour_differ` 的输出、`target_col` 的更新逻辑,本阶段**一律不动**。只新增"旁路计算 + 打印"。
2. **不要在 `differ` 上叠加任何陀螺项**(不要做航向反馈/回正打角)。这是被废弃的老路。
3. **不要引入 FORCE/PROBE/航向反馈**等状态。
4. **不要动**已标定的里程宏(`D_OUT/D_BACK/D_EXIT/D_FORCE_EXIT`)、速度、PID、`DETOUR_MARGIN`。
5. **不要一次性加一堆未来阶段的宏**,只加本阶段 2.2/2.4 列出的宏。
6. `DETOUR_DR_ENABLE` 保持 0(那套 DR 换算冻结,别启用)。

## 4. 交付与自检

1. 保证可编译(交叉工具链;若无法编译,说明卡在哪)。
2. `DETOUR_SCAN_DEBUG=0` 时,新增诊断代码应被 `#if` 完全排除,行为回到未改状态(回归基线自检)。
3. 提供一段"预期日志样例":说明新打印的 `[SCAN]`/诊断行每个字段含义,方便验收方对照实车日志判断。
4. 列出你新增的所有字段和宏清单及其位置。

## 5. 完成后

**停止。** 输出:改了哪些文件、加了哪些字段/宏、诊断打印格式说明、编译是否通过。等待验收方检查入口快照是否可信、陀螺 Δheading 符号是否正确,再决定进入阶段 B。

---
（阶段 B~F 的施工任务书在阶段 A 验收通过后另行下发。总体路线:B=位移连续性选线、C=陀螺预期选线、D=赛道宽+外推保持、E=切回重锁、F=十字/环岛特化。本阶段无需关心。）
