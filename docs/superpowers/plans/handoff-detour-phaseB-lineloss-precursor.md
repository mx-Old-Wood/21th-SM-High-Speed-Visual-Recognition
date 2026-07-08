# 施工任务书:绕行阶段 B —— "丢线前兆"观测(纯观测)

> 给执行 agent 的独立施工说明。按本文施工即可,无需了解历史对话。完成后**停止**,由验收方检查。

## 0. 背景(30 秒读懂)

LoongArch 智能车竞赛固件。小车视觉循迹,遇赛道中央障碍(红块+图片,约17cm)需绕行,逻辑在 `project/code/detour.cpp`/`detour.h`。绕行状态机 NORMAL→SLOW_DOWN→DETOURING→NORMAL,DETOURING 内按里程分 CUT_OUT(`dist<DETOUR_D_OUT`)/HOLD/RETURN 三段。

**已诊断出的病根(实车数据锁定)**:绕行"冲出赛道"的原因是——切出/保持段车体航向 `detour.dr_heading` 一路累积冲到 60~68°,导致**本车道边线飞出摄像头视野 → 扫不到线(丢线)→ 失去反馈 → 冲出**。数据佐证:冲出时诊断显示 `nearN=0`(无候选)或最宽候选 `wcand=5`(只剩边界毛刺)、命中列冲到图像边缘(如 hit=123,接近右边界 128)。而绕行成功时本车道线始终在视野内(有宽走廊候选、命中列不贴边界)。

**目标思路(后续阶段才实现,本阶段不做)**:给切出/保持段加"闸"——**当检测到本车道线即将飞出视野时**,抑制车继续同向转,把车"拉住"等线回到视野,从而防冲出。关键:闸的触发不用 differ/航向的绝对值(它们在直道/弯道含义不同,易误伤弯道),而用**"本车道线要丢了"这个直接前兆信号**(直道弯道含义一致)。

**本阶段(B)目标**:先**观测验证**——"本车道线飞出视野"能否被**可靠、提前**地检测到(在还能拉回来时就报警,而非已全黑才反应)。加诊断量,**纯观测,绝不改任何控制**。用于判断哪个前兆指标最灵敏可靠,再定后续"闸"的触发条件。

## 1. 现有可复用的诊断原料(已存在,勿重复造)

在 `#if DETOUR_SCAN_DEBUG == 1` 段已有 `struct DetourScanDiag g_scan_diag`(约 252 行),每帧更新,含:
- `near_edges[]` / `near_widths[]`:近端首行各候选边线的列、白行程宽度。
- `near_edge_n`:候选个数(=0 即本帧近端无候选)。
- `near_hit_col`:近端首行实际选中的列。
- `scan_col`:多行命中均值(edge_scan 返回值)。
- `valid_rows`:多行命中的有效行数。
- `hit_min` / `hit_max`:命中列范围。
- `detour.edge_valid`:本帧是否扫到可信边线。

阶段 A2 已有 `struct DetourCutoutDiag g_cutout_diag`(约 314 行,`#if DETOUR_CUTOUT_DEBUG`),含 differ/hdg/速率/横向估计/车速等。

坐标:图像宽 `COL=160`,`LEFT_BOUNDARY_COLUMN=32`、`RIGHT_BOUNDARY_COLUMN=128`、中线 `START_MIDDLE_COLUMN=80`。`dir==1` 左绕(线在偏左)、`dir==2` 右绕(线在偏右)。

## 2. 要新增的"线健康度/前兆"观测量

用**新宏** `DETOUR_LINELOSS_DEBUG`(detour.h 定义,起步 1),与现有 DEBUG 宏独立。新增一个诊断结构(仅在 `#if DETOUR_LINELOSS_DEBUG==1` 内),在绕行**全程**(不限切出段,因为 HOLD 段也会丢线)每帧更新,记录以下"前兆候选指标":

```c
struct DetourLineLossDiag
{
    // —— 瞬时健康度 ——
    uint8_t widest_cand;        // 本帧最宽候选白行程宽度(越小越危险)
    uint8_t hit_col;            // 本帧选中列(scan_col 或 near_hit_col)
    uint8_t edge_margin;        // 命中列距贴边侧图像边界的余量:
                                //   dir=1: hit_col - LEFT_BOUNDARY_COLUMN
                                //   dir=2: RIGHT_BOUNDARY_COLUMN - hit_col
                                //   (越小=越贴边界=越接近飞出视野)
    uint8_t cand_count;         // 候选个数(near_edge_n)
    uint8_t valid_rows;         // 多行命中有效行数(越少越危险)
    // —— 趋势(相对上一帧/近几帧)——
    int8_t  width_trend;        // 最宽候选宽度相对上一采样的变化(负=在变窄)
    int8_t  margin_trend;       // edge_margin 相对上一采样的变化(负=在逼近边界)
    // —— 连续性 ——
    uint8_t low_health_streak;  // 连续多少帧处于"低健康"(见下阈值)
    uint8_t frames_to_lost;     // 观测:从首次低健康到 edge_valid=0 经过的帧数(丢线后锁存)
};
```

以及保存上一采样的 `last_widest / last_margin` 算趋势;进入 DETOURING 时全部清零。

**"低健康"的判定(仅用于统计 streak,本阶段是观测口径,可调)**:满足任一即算低健康帧——
- `widest_cand < 阈值`(新宏 `DETOUR_HEALTH_MIN_WIDTH`,起步 20);或
- `edge_margin < 阈值`(新宏 `DETOUR_HEALTH_MIN_MARGIN`,起步 8);或
- `cand_count == 0`。

`low_health_streak`:连续低健康帧计数(非低健康帧清零)。`frames_to_lost`:记录"首次进入低健康"到"edge_valid 首次变 0"之间的帧数——**这是验证前兆是否提前的关键量**(若>0 说明低健康在真丢线前若干帧就出现了 = 前兆有效;若=0 或丢线时才低健康 = 前兆太晚)。

## 3. 采样与打印

- **采样**:每帧(绕行期),放在已有速度线程诊断调用链里(参考阶段 A2 `detour_cutout_diag_sample` 的挂载位置,或 `detour_debug_print` 内 200ms 节流**之前**),保证趋势/streak 每帧更新。除零/首帧保护:`last_*` 未初始化时趋势置 0。
- **打印**:在 `detour_debug_print` 的 200ms 节流块内,增打印一行:
```
[LINEHP] dist=%d wcand=%d hit=%d emargin=%d cN=%d vrows=%d wTrend=%d mTrend=%d lowStreak=%d f2lost=%d evalid=%d
```
字段含义在注释 + 交付说明里写清。

## 4. 绝对不要做(红线)

1. **不改任何控制行为**:`detour_differ`/`detour_pick_lane_segment`/`target_col`/edge_scan 选线逻辑一律不动。只新增"读值 + 趋势统计 + 打印"。
2. **不做任何"闸"/抑制/拉回动作**——本阶段只观测前兆能否检测,不据它改控制。
3. **不在 differ 上叠加任何项**,不引入航向反馈/FORCE/PROBE/选线否决。
4. **不动**已标定宏(`D_OUT/D_BACK/D_EXIT/D_FORCE_EXIT`、速度、PID、`DETOUR_MARGIN`)。
5. **不动**阶段 A/A2 已有的 `g_scan_diag`/`g_cutout_diag`/入口快照(可读取,不修改)。
6. `DETOUR_DR_ENABLE` 保持 0。
7. 只加本阶段宏(`DETOUR_LINELOSS_DEBUG`、`DETOUR_HEALTH_MIN_WIDTH`、`DETOUR_HEALTH_MIN_MARGIN`),不预埋未来阶段的宏。

## 5. 交付与自检

1. 编译验证(**只编译,不要 scp 上传**):
   ```
   export PATH=/opt/ls_2k0300_env/loongson-gnu-toolchain-8.3-x86_64-loongarch64-linux-gnu-rc1.6/bin:$PATH
   cd project/out && cmake ../user && make -j$(nproc)
   ```
2. 回归自检:`DETOUR_LINELOSS_DEBUG=0` 时新增代码被 `#if` 完全排除,仍可编译。
3. 交付说明含:改了哪些文件、新增结构/宏清单及位置、`[LINEHP]` 每字段含义表、编译是否通过。

## 6. 完成后

**停止。** 等验收方拿实车日志(重点抓"冲出赛道"过程)分析:`low_health_streak`/`edge_margin`/`width_trend`/`frames_to_lost` 能否在真正丢线(evalid=0)**之前若干帧**就报警。确认前兆可提前检测后,再定阶段 C 的"闸"触发条件与拉回动作。本阶段不做控制修改。
