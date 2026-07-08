# 绕行串道护栏方案(航向反转检测 + 探测保持 + 强制归位)

- 日期:2026-07-04
- 分支:Thread-mx
- 触发:实车测试,绕行切回段咬到旁边赛道的边线,导致后续循迹跟错线,车跑进相邻赛道或跑出赛道外停下
- 前置:承接 [2026-07-detour-corner-exit-fix.md](2026-07-detour-corner-exit-fix.md) 与 [2026-07-detour-outer-corner-lane-clamp.md](2026-07-detour-outer-corner-lane-clamp.md) 的退出链路/锁边修复。本轮引入陀螺仪航向作为**独立护栏**,不改已标定的里程/速度/PID/margin 数值
- 核心思路:绕行 = 绕出去 + 保持 + 绕回来,航向积分 `dr_heading` 呈 `0 → ±θ(峰值) → 回落 → 反向 → 0` 形态。切回段航向应从峰值**按预期反转回落**;若不回落甚至继续朝绕行侧增大,说明车跟上了旁道线正在往外拐 → 判为疑似串道,接管归位
- 改动范围:仅 `detour.h` / `detour.cpp`,消费端 `get_image.cpp` / `control.cpp` 零改动(误差仍由 `detour_differ()` 出口输出)

---

## 1. 根因

绕行切回段(`encoder_dist >= DETOUR_D_BACK`)的失败链路:
- 障碍旁的**本车赛道边线在切回段常缺失/被遮挡**,`detour_edge_scan` 的白行程选段可能命中**相邻赛道的边线**。
- 一旦 `target_col` 锁到旁道线,现有逻辑(L1 自适应窗 / L2 缓漂 / edge_scan 评分)都以"扫到的边线可信"为前提,会**自信地跟着错误的线继续跑**,越跟越偏。
- 现有退出判据(normal/relaxed/center)与 `ref_mid_col` 都基于图像列,**无法分辨"扫到的是本车道线还是旁道线"** —— 图像上旁道线看起来同样合理。
- 结果:车跟旁道线拐进相邻赛道,或彻底跑出赛道由出赛道检测停车。

> 关键缺口:现有所有判据都在**图像列空间**内,缺少一个**与图像无关的独立信号**来判断"车是不是在往错误方向拐"。陀螺仪航向积分正是这个独立信号。

---

## 2. 几何原理(为何用航向反转而非绝对回零)

以左绕(dir=1)为例,区分**航向角**(陀螺仪 yaw 积分)与**横向位置**两个量:

| 阶段 | 动作 | 航向角 dr_heading | 横向位置 |
|------|------|------------------|----------|
| 切出 CUT_OUT | 先向左打,再回正 | 0 → +θ → ≈0 | 0 → 偏左 |
| 保持 HOLD | 平行前进 | ≈0 | 保持偏左 |
| 切回 RETURN | 向右打,再回正 | 0 → **−θ** → 0 | 偏左 → 0 |

- **横向位置**是梯形/U 形(出去→保持→回来)。
- **航向角**是 `0 → +θ → 0 → −θ → 0` 的 S 形(两个反号驼峰),因为航向是横向位置的"导数":要左移必须先左打再回正,回来必须右打再回正。
- 正常切回的标志是航向**朝反 dir 侧反转回落**;串道失败的标志是航向**不反转、甚至继续朝 dir 侧增大**(一直跟旁道线往外拐)。

判据选择:
- **不用"绝对回零"**:弯道绕行时净航向 ≠ 0(含弯道弧角),绝对回零判据在弯道会频繁误报。
- **用"相对峰值反转"**:记录切出/保持段航向峰值 `dr_heading_peak`,切回段判断"当前航向相对峰值是否回落到一定比例"。弯道弧角作为直流偏置在"相对自身峰值回落"里大部分抵消,误报低。
- **用相对 dir 的符号**,回避 yaw 绝对符号标定(IMU 安装方向未知);峰值本身带符号,比例判据 `dr_heading / dr_heading_peak` 天然消符号依赖。

---

## 3. 三级子状态机(DETOURING 内)

在 `DETOUR_DETOURING` 内新增子状态 `stray_phase`,只在 `locked_once`(真正咬过线)且切回段生效:

```
TRACK(正常 edge_scan 循迹,现有逻辑不变)
   │  切回段: 航向未按预期从峰值反转回落(相对趋势)
   │        ∧ (edge 不可信 或 target 远离 ref)   ← 交叉判断
   │        连续确认 DETOUR_STRAY_CONFIRM_FRAMES 帧
   ▼
PROBE(探测保持)  ── target 朝原赛道侧"轻微"漂移(DETOUR_PROBE_DRIFT),给 edge_scan 恢复机会
   │                 受 DETOUR_PROBE_MAX_FRAMES 预算约束,不会一直冲
   ├─ edge 可信 ∧ target 已朝 ref 收敛 ∧ 航向恢复反转 ──► 交还 TRACK
   │  (三门同时满足才交还,堵住"咬回旁道线就交还")
   ├─ 已不疑似但没找到线 ────────────────────────────► 回 TRACK(交给里程兜底)
   └─ 探测预算耗尽仍未恢复 ──────────────────────────► STRAY_FORCE
                                                            ▼
                                              STRAY_FORCE(强制接管)
                                              完全 override target_col,无视 edge_scan,
                                              受控漂向原赛道(DETOUR_FORCE_DRIFT),
                                              直到 edge 可信且靠近 ref → 回 TRACK,
                                              或由 D_FORCE_EXIT 里程兜底结束
```

设计要点:
- **PROBE 用"轻微朝原赛道漂"而非纯直行**:纯直行若已在旁道会一直待在旁道;轻微漂既给 edge_scan 机会又已在往回收,安全。
- **交还三门**:找到边线 ∧ 朝 ref 收敛 ∧ 航向恢复反转,缺一不可 —— 单靠"找到边线"可能是旁道线。
- **FORCE 独占**:完全接管 target_col,与 L2 `detour_in_recover_phase` 缓漂**互斥**(护栏段在缓漂段之后执行,后写覆盖取得接管优先级)。
- **总开关** `DETOUR_STRAY_ENABLE`:置 0 时整段被 `#if` 排除,行为与现状完全一致,作为回归基线。

---

## 4. 改动清单(按文件)

### detour.h

**新增标定宏**(接 `DETOUR_CENTER_EXIT_SCALE` 之后):
```c
// —— 串道护栏(航向反转检测 + 强制归位)——
#define DETOUR_STRAY_ENABLE         (1)     // 1=开启串道护栏, 0=关闭(退化为原逻辑,回归基线)
#define DETOUR_STRAY_REVERT_RATIO   (0.35f) // 切回段航向需从峰值回落该比例才算"正常反转";未达视为疑似
#define DETOUR_STRAY_HEADING_MARGIN (8.0f)  // 航向超过峰值该余量(°)判定继续外拐(强异常)
#define DETOUR_STRAY_CONFIRM_FRAMES (6)     // 疑似连续确认帧数(5ms*6=30ms)才进 PROBE
#define DETOUR_PROBE_MAX_FRAMES     (60)    // PROBE 探测保持最长帧数(5ms*60=300ms)预算
#define DETOUR_PROBE_DRIFT          (0.6f)  // PROBE 段 target 朝原赛道侧每帧轻微漂移列数
#define DETOUR_FORCE_DRIFT          (1.2f)  // FORCE 段 target 朝原赛道侧每帧受控漂移列数(比 PROBE 强)
#define DETOUR_STRAY_REF_NEAR       (14.0f) // target 距 ref 小于此且 edge 可信 → 视为已回归/可交还
```

**新增子状态枚举**(接 `DetourState` 之后):
```c
enum DetourStray { STRAY_TRACK = 0, STRAY_PROBE, STRAY_FORCE };
```

**`DetourCtrl` 新增字段**(接 L3 航位推算字段之后):
```c
float    dr_heading_peak;   // 切出/保持段朝 dir 侧航向峰值(带符号,进入 DETOURING 清零)
uint8_t  stray_phase;       // DetourStray 子状态
uint8_t  stray_confirm;     // 疑似确认计帧
uint16_t probe_frames;      // PROBE 已探测帧数
```
构造函数初始化列表追加这 4 个字段 = 0。

> 保留 `DETOUR_DR_ENABLE` 与 `ref_mid_col` 逻辑不动;本方案只让 `dr_heading` 积分不再被 `DR_ENABLE` 门控。

### detour.cpp

- **`detour_dead_reckon_update`**(L479 起):在 `if (state != DETOURING) return;` 之后、`#if DETOUR_DR_ENABLE` 之前,**无条件**积分 `dr_heading` 并在切出段(`dist < D_BACK`)累积 `dr_heading_peak`(取绝对值更大者,保留符号);同时**删除** `#if DETOUR_DR_ENABLE==1` 分支内原有的 `dr_heading += ...` 行,避免双重积分。`ref_mid_col` 逻辑保持不动。

- **`detour_state_update`** 进入 DETOURING 分支(L373 附近,`detour.dr_heading = 0.0f;` 处):追加清零 `dr_heading_peak / stray_phase / stray_confirm / probe_frames`。

- **`detour_differ`**(L247 起):新增静态判据函数 `detour_heading_suspect()`(切回段 + 峰值足够大时,判断 `dr_heading/dr_heading_peak` 是否未回落到阈值,或超峰值余量继续外拐)。在 `detour_edge_scan` 之后、里程分段 margin 计算**之前**插入 `#if DETOUR_STRAY_ENABLE` 子状态机:
  - `locked_once` 为前提;`ref` 取 `ref_mid_col`(<=0 时退化 `START_MIDDLE_COLUMN`)。
  - `STRAY_TRACK`:交叉判断(航向疑似 ∧ (edge 不可信 或 |target-ref|>REF_NEAR))连续确认 → 进 PROBE;否则清确认计数。
  - `STRAY_PROBE`:`probe_frames++`,target 朝原赛道侧(dir=1 列增,dir=2 列减)漂 `PROBE_DRIFT`;交还三门满足回 TRACK;已不疑似但没找线回 TRACK;预算耗尽进 FORCE。
  - `STRAY_FORCE`:target 朝原赛道侧漂 `FORCE_DRIFT`(无视 edge_scan);edge 可信且 |target-ref|<REF_NEAR 回 TRACK。
  - 末尾对 `target_col` 做 `limit_value` 边界钳位(RIGHT_BOUNDARY-1, LEFT_BOUNDARY+1)。
  - **执行顺序**:护栏段必须在 L2 `detour_in_recover_phase` 缓漂之后,以取得对 `target_col` 的接管优先级。

- **`detour_state_update`** 两处退出分支(L428 normal/relaxed/center 退出、L445 force_exit):各追加复位 `stray_phase=STRAY_TRACK / stray_confirm=0 / dr_heading_peak=0 / probe_frames=0`。

- **`detour_debug_print`**(L546 printf):追加 `stray=%d peak=%.1f` 字段,便于上车观察护栏动作与阈值标定。

### 消费端 — 无需改动
`detour_differ()` 出口仍是 `differ`,[get_image.cpp:674](../../project/code/get_image.cpp) / [control.cpp](../../project/code/control.cpp) 不动。护栏完全内聚在 detour 模块。

---

## 5. 新增标定参数(实车)

| 宏 | 起步值 | 调参方向 |
|----|-------|---------|
| `DETOUR_STRAY_REVERT_RATIO` | 0.35 | 大了灵敏(误报多),小了迟钝(漏报串道)。先看日志确认正常切回时 `dr_heading/peak` 回落到多少 |
| `DETOUR_STRAY_HEADING_MARGIN` | 8.0° | 强异常余量。小了正常切回抖动就触发,大了失去"继续外拐"的强信号 |
| `DETOUR_STRAY_CONFIRM_FRAMES` | 6 | 防抖帧数。小了瞬时噪声误触发,大了响应慢来不及拉回 |
| `DETOUR_PROBE_MAX_FRAMES` | 60 | 探测预算。小了太快升级 FORCE,大了在旁道待太久 |
| `DETOUR_PROBE_DRIFT` | 0.6 列/帧 | PROBE 漂移速率。快了冲过头,慢了收不回 |
| `DETOUR_FORCE_DRIFT` | 1.2 列/帧 | FORCE 漂移速率。应比 PROBE 明显强,但过快会甩出赛道 |
| `DETOUR_STRAY_REF_NEAR` | 14.0 列 | 回归/交还判定带宽。小了难交还反复 FORCE,大了没真回归就交还 |

> 标定顺序建议:先看 `detour_debug_print` 的 `peak`/`hdg`(即 `dr_heading`) 符号与量级 → 确认正常绕行的峰值范围和切回回落比例 → 定 `REVERT_RATIO`/`HEADING_MARGIN` → 再放开 `PROBE_DRIFT`/`FORCE_DRIFT`。

---

## 6. 验证顺序(先基线,再放开护栏)

1. **回归基线**:`DETOUR_STRAY_ENABLE=0` 编译,确认行为与现状完全一致(护栏整段被 `#if` 排除)。
2. **只观察不接管**:`DETOUR_STRAY_ENABLE=1` 但把 `PROBE_DRIFT`/`FORCE_DRIFT` 暂设 0,先跑几圈用调试输出核对 `peak`/`hdg`/`stray` 的符号与时序,确认 `detour_heading_suspect()` 在真串道时触发、正常切回时不误触发。
3. **放开 PROBE**:给 `PROBE_DRIFT` 起步值,观察疑似串道时能否靠轻微漂移+edge 恢复交还 TRACK。
4. **放开 FORCE**:给 `FORCE_DRIFT` 起步值,观察 PROBE 预算耗尽后能否强制拉回原赛道。
5. 全程用 `detour_debug_print` 核对 `phase / stray / peak / hdg / edge / valid / tgt / ref / exit[...]`。

> 我无法在此环境跑硬件,交付时验证限于编译通过 + `ENABLE=0` 回归自检 + 逻辑走查;实车效果需按上表标定。

---

## 7. 不做 / 风险

- **不改**已标定的里程(`D_OUT/D_BACK/D_EXIT/D_FORCE_EXIT`)、速度系数、PID、`DETOUR_MARGIN`、扫描/退出判据数值。
- **弯道大弯风险**:峰值本身含弯道弧角分量,`REVERT_RATIO` 用比例而非绝对值已缓解;极端弯中绕行仍可能误报,靠保守阈值 + 总开关兜底。
- **交还误判风险**:PROBE 交还要求 edge 可信 ∧ 朝 ref 收敛 ∧ 航向恢复三门,堵住"咬回旁道线就交还";若三门标定过松仍可能误交还,`REF_NEAR` 需实车收紧。
- **FORCE 拉不回风险**:`D_FORCE_EXIT` 里程兜底仍在最外层,FORCE 拉不回也会被里程强制结束退出,不会卡死。
- **yaw 漂移风险**:`dr_heading` 为短时积分(单次绕行 < 2s),陀螺仪零漂在此时间尺度内可忽略;进入 DETOURING 每次清零,不跨绕行累积。
- **执行顺序风险**:护栏段对 `target_col` 的接管依赖"在缓漂段之后执行",实现时须确保代码顺序,否则缓漂会覆盖护栏输出导致接管失效。



