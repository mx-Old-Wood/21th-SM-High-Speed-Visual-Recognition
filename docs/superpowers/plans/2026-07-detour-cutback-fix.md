# 绕行切回修复方案(咬线 + 盲区参考 + 弯道航位推算)

- 日期:2026-07
- 分支:Thread-mx
- 触发:实车标定后,右绕切回段冲出赛道、跑进隔壁道、靠力竭里程才退出
- 仅改 `detour.cpp` / `detour.h`(必要时极小改 `detour_state_update` 快照),不动已标定的里程/速度/PID 数值

---

## 1. 根因(已用日志+代码坐实)

右绕日志:`edge 118→108→99 valid=1→1→0`,`tgt` 冻结 99.3,`differ` 恒 -19,dist 到 10597(力竭)才退。

- **扫描窗写死**:`detour_edge_scan` 中 dir=2 起点固定 `START_MIDDLE_COLUMN+BIAS=96`,窗 `[96,128]`。切回时右边线随车回中往左移,越过 96 即扫不到 → `valid=0`。线其实还在视野(80~96),是窗没跟上。
- **丢线处理错**:`detour_differ` 的 else 分支在 `target_col!=0` 且 `lost<=LOST_MAX` 时**冻结**上一帧外侧值(99.3),`differ` 恒负 → 持续朝外打角。超 `LOST_MAX` 后兜底又把 target 往 `expect=边界-MARGIN`(更外侧)推 → 雪上加霜。
- **退出卡死**:正常退出要求 `both_edge_valid`(far 行双边线齐)。车已冲出,双边线扫不齐 → `recover_count` 反复清零 → 只能等 `D_FORCE_EXIT` 力竭。

> 结论:不是策略错,是「咬边线」的前提(扫描窗跟得住边线)没保住,退化成「冻结+外推」最坏行为。

---

## 2. 分层修复(L1/L2 必做且确定有效;L3 弯道增强,可开关、后置验证)

### L1 — 自适应扫描窗(最高杠杆,直接根治「咬不住→冲出」)
- 扫描窗不再写死,而是**以上一帧 `target_col` 为中心**开 `±DETOUR_SCAN_HALF`(=24)的窗:
  - dir=1(左):`col` 从 `target_col+HALF` 向左扫到 `target_col-HALF`,在 `[LEFT_BOUNDARY, START_MIDDLE]` 内裁剪。
  - dir=2(右):`col` 从 `target_col-HALF` 向右扫到 `target_col+HALF`,在 `[START_MIDDLE, RIGHT_BOUNDARY]` 内裁剪。
- **首帧**(`target_col==0`,无历史):退回原固定起点(dir=1 用 `START_MIDDLE-BIAS`,dir=2 用 `START_MIDDLE+BIAS`),保留「起点偏置防扫障碍内部黑块」。
- 边线移到哪窗跟到哪,切回全程咬得住;隔壁道在窗外更外侧,扫不到。

### L2 — 丢线兜底改对方向(去掉「冻结+外推」)
真丢线(L1 仍扫不到)时,不再冻结、不再往边界外推,而是按**里程段位**给 target 一个有依据的去向:
- 切出/保持段(`d < D_BACK`):障碍还在旁边,**保持上一帧 target**(此时贴边是对的,短暂丢线不该乱动)。
- 切回段(`d >= D_BACK`):障碍已过,让 `target_col` **朝「参考中线列」缓漂**(每帧 ≤0.5~1 列),而不是冻结在外侧。参考中线列来源见 L3;L3 关闭时退化为朝 `START_MIDDLE_COLUMN` 缓漂。
- 关键:**漂的目标是「中线/参考」,不是「边界外侧」**——根治「往外冲」。且只在切回段、且确实丢线时才动,绝大多数情况靠 L1 咬住,不触发。

### L3 — 弯道航位推算(盲区参考中线,可开关 `DETOUR_DR_ENABLE`)
解决「障碍在弯道、切回段盲区不知中线在哪」。用已确认可用的量:
- **入口快照**(进 DETOURING 那帧,在 `detour_state_update` 进入分支记录):
  - `entry_yaw`:进入时的航向积分基准(见下);
  - 入口中线在 `far` 行的列 `entry_mid_col = center.middle[angle_line.far].column`(有效时);
  - 入口中线斜率 `entry_mid_slope`:用 `center.middle[]` 在 `far` 附近几行做线性拟合,代表入口处赛道弯向(°或 列/行)。
- **航位积分**(速度线程 5ms,与里程同步):
  - `dr_heading += gyro.angular_velocity.yaw * dt`(dt=0.005s,yaw 为 °/s);
  - 用 `dr_heading - entry_yaw` = 车相对入口的转角,叠加 `entry_mid_slope`,推出「原赛道中线当前应在图像哪一列」≈ `ref_mid_col`。
  - 直道:`entry_mid_slope≈0`,`ref_mid_col` 基本是 `START_MIDDLE_COLUMN`;弯道:用斜率+转角修正。
- `ref_mid_col` 仅作为 **L2 切回段缓漂的目标**和**退出辅助判据**,不直接主导打角(主导仍是 L1 咬到的边线)。
- yaw 漂移小 + 绕行仅 1~2s,短时积分误差可控(用户确认)。

### 退出条件放宽(配合,去掉力竭依赖)
正常退出在「双边线齐」之外,**或**满足:`d >= D_EXIT` 且 **贴边线**(单侧)稳定 `RECOVER_FRAMES` 帧 且 当前 target 与 `ref_mid_col` 偏差 < `RECOVER_DEVIATION`。这样 L1 咬住边线把车带回后能正常退,不必等 `D_FORCE_EXIT`。`D_FORCE_EXIT` 退回纯保险。

---

## 3. 改动清单(按文件)

### detour.h
- 新增宏:`DETOUR_SCAN_HALF (24)`、`DETOUR_DR_ENABLE (1)`、缓漂步长 `DETOUR_LOST_DRIFT (0.5f)`、(L3)`DETOUR_DR_*` 拟合行数等。
- `DetourCtrl` 新增字段:`float entry_yaw; float dr_heading; float entry_mid_slope; uint8_t entry_mid_col; float ref_mid_col;`(均在进入 DETOURING 时初始化)。

### detour.cpp
- `detour_edge_scan`:改自适应窗(L1),首帧回退固定起点。
- `detour_differ`:重写 else 分支(L2),按里程段位决定保持/缓漂,目标取 `ref_mid_col`。
- 新增 `detour_dead_reckon_update()`(L3):速度线程每帧积分 yaw、算 `ref_mid_col`;在 `detour_accumulate_distance` 或 `detour_state_update` 节拍调用。
- `detour_state_update`:进入 DETOURING 分支记录入口快照(yaw/中线列/斜率);退出条件放宽。
- `detour_debug_print`:加打印 `ref_mid_col / dr_heading`,便于实车核对。

### detour_state_update 调用侧(control.cpp)
- 若新增 `detour_dead_reckon_update()` 独立函数,需在 speed_control 里 detour 节拍处加一行调用(与现有 `detour_accumulate_distance` 并列)。否则并入现有函数,不改 control.cpp。

---

## 4. 新增标定参数(实车)
- `DETOUR_SCAN_HALF`(24 起步):窗半宽。小了边线移快跟丢,大了框进障碍/隔壁。
- `DETOUR_LOST_DRIFT`(0.5 列/帧):盲区缓漂速率。
- L3:`entry_mid_slope` 拟合行数、yaw→列 的换算系数(需实车定:每度转角对应图像多少列偏移,与前瞻行、镜头有关)。

---

## 5. 验证顺序(分层,先稳后增强)
1. **先只上 L1+L2**(关 L3,`DETOUR_DR_ENABLE=0`,缓漂目标退化为 `START_MIDDLE`):验证右绕不再冲出、能咬住边线被带回、正常退出触发。这步大概率已解决主症状。
2. L1+L2 稳定后**再开 L3**:直道验证 `ref_mid_col≈80` 不破坏 L1+L2;再上弯道障碍,核对 `ref_mid_col` 跟手、切回不压图。
3. 全程用 `detour_debug_print` 核对 `edge/valid/tgt/ref_mid_col/dr_heading/dist`。

> 务实判断:**L1+L2 是主修,确定有效且改动小;L3 是弯道增强,复杂度集中在 yaw→列换算的标定**。建议先验证 L1+L2,再决定 L3 是否值得投入标定。

---

## 6. 不做 / 风险
- 不改已标定的里程/速度/PID 数值。
- L3 风险:入口斜率只代表障碍前,若障碍后弯度突变会漂;但 17cm 短距内假设弯度近似不变合理,且 L3 只作缓漂目标+退出辅助,不主导打角,漂了也由 L1 边线纠正。
- yaw 积分清零时机:每次进 DETOURING 重置 `dr_heading=entry_yaw`,避免跨次累积。
