# 施工任务书:绕行阶段 D —— 清理废弃方案 + 选线跳变否决(找错边线修复)

> 给执行 agent 的独立施工说明。按本文施工即可,无需了解历史对话。**含删除 + 新增两部分,先删后加。**完成后**停止**,由验收方检查。

## 0. 背景(必读)

LoongArch 智能车竞赛固件,视觉循迹,遇赛道中央障碍(约17cm)绕行。逻辑在 `project/code/detour.cpp`/`detour.h`。绕行状态机 NORMAL→SLOW_DOWN→DETOURING→NORMAL;DETOURING 按里程分段:CUT_OUT(`dist<DETOUR_D_OUT`)/HOLD(`D_OUT≤dist<DETOUR_D_BACK`)/RETURN(`dist≥DETOUR_D_BACK`)。

**已用实车数据确诊的病根**:绕行"绕出去后突然拐向邻道、冲出赛道"。现象特征:HOLD 段扫到的边线列 `hit`/目标列 `tgt` 从贴边侧(如列50)**跳变/爬升到越过中线(列80),扑向邻道**。车体航向 hdg 并不高(25-48°),排除"车转过头";根因是 `detour_edge_scan`→`detour_pick_lane_segment` 选线时,**邻道的线出现在候选里、被误选**,target 跳过去后一路跟到邻道。失败都发生在"邻道近且绕行方向朝向邻道"的路段。

**本阶段两件事**:
1. **删除**两个已被数据否决的废弃方案:过头抑制闸(BRAKE)、C3陀螺预期列(exp)。
2. **新增**选线"跳变否决":选边线候选时,直接否决"离上一帧本车道目标列跳变过大"的候选(邻道线因离得远必被否决),锁住本车道线。

## 第一部分:删除废弃代码

### 1.1 删除"过头抑制闸"(BRAKE,阶段C全部)

搜索 `BRAKE` / `brake` / `overshoot` 的所有引用并删除,包括但不限于:
- detour.h 宏:`DETOUR_OVERSHOOT_BRAKE`、`DETOUR_BRAKE_HEADING`、`DETOUR_BRAKE_GAIN`、`DETOUR_BRAKE_FLOOR`。
- detour.h 结构体字段:`brake_last_heading`(及构造函数初始化 `, brake_last_heading(0)` 和其 `#if DETOUR_OVERSHOOT_BRAKE` 包裹)。
- detour.cpp:`struct DetourBrakeDiag`、`g_brake_diag`、`detour_brake_diag_reset()`、`detour_overshoot_brake_apply()` 整个函数。
- detour.cpp `detour_differ()` 里的调用 `differ = detour_overshoot_brake_apply(differ);`(及其 `#if` 包裹)——**删除后 differ 直接 return,不做任何航向衰减**。
- detour.cpp 进入 DETOURING 处的 `detour_brake_diag_reset();` 调用(及 `#if` 包裹)。
- detour.cpp `detour_debug_print` 里的 `[BRAKE]` printf 整段。

### 1.2 删除"C3陀螺预期列"(exp)

搜索 `SEL_COL_PER_DEG` / `SEL_BAND` / `expected_col` / `delta_heading` / `c3` / `C3` 的引用并删除:
- detour.h 宏:`DETOUR_SEL_COL_PER_DEG`、`DETOUR_SEL_BAND`。
- detour.cpp `struct DetourScanDiag` 里字段:`expected_col`、`delta_heading`、`near_c3_reject[]`。
- detour.cpp `detour_scan_diag_reset` 里对 `expected_col`/`delta_heading` 的赋值。
- detour.cpp `detour_scan_diag_capture_candidates` 里 `c3_reject` 的计算与 `near_c3_reject[k]` 赋值。
- detour.cpp `[SCAN]` printf 里的 `exp=%.1f dh=%.1f` 字段及 `c3=%d`(每候选)——从格式串和参数列表里移除。

### 1.3 保留(不要动)

- `detour.dr_heading` 航向积分、`detour_dead_reckon_update`(基线基础设施)。
- `entry_heading`/`entry_edge_col`/`entry_track_width`/`entry_valid` 入口快照及 `detour_capture_entry_snapshot`。
- **C1 相关**:`near_c1_reject[]`、SCAN 诊断里 c1 的计算与打印(`c1=%d`)——**保留**,新方案要用它验证。
- CUTOUT 诊断(`DetourCutoutDiag`/`g_cutout_diag`/`[CUTOUT]`)、加密节流(`DETOUR_DBG_THROTTLE_FAST/SLOW`)——保留。

## 第二部分:新增选线跳变否决(核心)

### 2.1 新增宏(detour.h)

```c
#define DETOUR_JUMP_REJECT_ENABLE   (1)     // 1=启用选线跳变否决, 0=编译期排除(回退)
#define DETOUR_JUMP_REJECT_BAND     (22.0f) // 候选边线列相对上一帧目标列的最大允许跳变(列);超此否决为邻道线
```
(起步 22:比赛道半宽小、比正常帧间移动大。可标定。)

### 2.2 在 `detour_pick_lane_segment` 加跳变否决

函数签名当前:`detour_pick_lane_segment(const DetourWhiteRun *segments, uint8_t count, uint8_t dir, float guide_col, uint8_t *hit_col)`。

**逻辑**:已锁定本车道线后(`detour.locked_once` 且 `detour.target_col > 0`),且**仅在 CUT_OUT+HOLD 段(`detour.encoder_dist < DETOUR_D_BACK`)**,对每个候选:若 `fabsf((float)edge_col - detour.target_col) > DETOUR_JUMP_REJECT_BAND`,**跳过该候选(不参与打分)**。

实现要点(在候选打分循环内,`edge_col` 算出后、打分前插入):
```c
#if DETOUR_JUMP_REJECT_ENABLE == 1
if (detour.locked_once && detour.target_col > 0.0f &&
    detour.encoder_dist < DETOUR_D_BACK)
{
    if (fabsf((float)edge_col - detour.target_col) > DETOUR_JUMP_REJECT_BAND)
        continue;   // 跳变过大 = 邻道线, 否决此候选
}
#endif
```
- **切回段(dist≥D_BACK)不否决**:RETURN 本就要大幅移回中线,放开。
- 若所有候选都被否决 → 循环结束 `found` 仍为 false → 函数返回 false → edge_scan 该行不计入命中。这会自然走向"扫不到线",由上层 `detour_differ` 的丢线保持逻辑接管(保持上一帧 target,不乱跳)。**这是期望行为**(邻道线宁可这帧不选,也不跳过去)。

### 2.3 诊断(复用现有 c1 标记验证)

现有 `near_c1_reject[]` 标记的判据应与本否决一致(都是"相对 target_col 跳变超限")。**确认 `near_c1_reject` 的阈值也用 `DETOUR_JUMP_REJECT_BAND`**(若原来用的是 `DETOUR_MAX_DELTA`,改成用 `DETOUR_JUMP_REJECT_BAND`,保持诊断与实际否决口径一致)。这样 `[SCAN]` 里 `c1=1` 的候选就是本帧被真否决的候选,便于验收对照。

## 第三部分:红线

1. 除上述删除项和新增跳变否决外,**其它控制逻辑一律不动**:edge_scan 多行门限、target_col 滤波/限幅、margin 分段、退出判据、differ 计算(除删掉 brake 调用外)全部保持。
2. **不引入**任何航向打角/反馈/FORCE/PROBE。
3. **不动**已标定宏(`D_OUT/D_BACK/D_EXIT/D_FORCE_EXIT`、速度、PID、`DETOUR_MARGIN`、`DETOUR_MAX_DELTA`)。
4. `DETOUR_DR_ENABLE` 保持 0。
5. `DETOUR_JUMP_REJECT_ENABLE=0` 时,新增否决代码被 `#if` 完全排除,行为回到"仅删除废弃代码后"的状态(可编译验证)。

## 第四部分:交付与自检

1. 编译验证(**只编译,不 scp 上传**):
   ```
   export PATH=/opt/ls_2k0300_env/loongson-gnu-toolchain-8.3-x86_64-loongarch64-linux-gnu-rc1.6/bin:$PATH
   cd project/out && cmake ../user && make -j$(nproc)
   ```
2. 删除自检:确认全局搜索 `BRAKE`/`brake`/`SEL_COL_PER_DEG`/`SEL_BAND`/`expected_col`/`c3` 无残留(注释也清理)。
3. 回退自检:`DETOUR_JUMP_REJECT_ENABLE=0` 可编译。
4. 交付说明含:删了哪些(BRAKE/C3清单)、新增宏/逻辑位置、`[SCAN]` 打印格式变化(去掉 exp/dh/c3 后的新格式)、编译结果。

## 第五部分:完成后

**停止。** 交付 `DETOUR_JUMP_REJECT_ENABLE=1`(直接启用,因为这是硬否决、逻辑明确,不需观测态)。验收方上车看:HOLD 段 target 是否不再跳变/爬升过中线扑向邻道;`[SCAN]` 里邻道候选(远处大列)是否 `c1=1` 被否决、target 锁在本车道线。若正常绕行被误否决(频繁丢线),调大 `DETOUR_JUMP_REJECT_BAND`。
