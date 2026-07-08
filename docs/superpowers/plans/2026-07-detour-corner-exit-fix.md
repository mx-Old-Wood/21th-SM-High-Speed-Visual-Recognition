# 绕行外侧弯退出修复方案(不停车交还 + 弯道参考中线 + 锁边方向校验)

- 日期:2026-07-02
- 分支:Thread-mx
- 触发:实车测试后,十字弯/环岛外侧弯绕行,绕出障碍后不咬线,离开赛道停车;十字内弯右绕锁错边冲出;十字外道左绕全程 PRELOCK 无法锁边
- 前置:承接 [2026-07-detour-cutback-fix.md](2026-07-detour-cutback-fix.md) 的 L1/L2/L3 分层。本轮 `DETOUR_DR_ENABLE=0`(DR 关闭),问题集中在退出链路而非咬边
- 仅改 `detour.cpp` / `detour.h` / 极小改 `direction.cpp`,不动已标定的里程/速度/PID 数值

---

## 1. 根因(三段实车日志坐实)

三个失败场景共享同一条脆弱链路:**弯道里 `ref_mid_col` 冻结在入口列 → `refdev` 恒大 → relaxed_exit 永不触发 → 只能等 force_exit → 停车**。

### 场景 A — 十字外道左绕(dir=1):PRELOCK 全程无法锁边
```
PRELOCK dist=1084  valid=0 lost=6  lock=0
PRELOCK dist=4759  valid=0 lost=15 lock=0   ← D_BACK=4480 已过,仍 PRELOCK
RETURN  dist=8948  valid=1 lost=0  lock=1   ← 此帧才首次锁边,refdev=19.9
DETOURING->NORMAL dist=10494
```
- 外侧弯边线被弯道曲率+障碍物遮挡,`detour_edge_scan` 从 dist=0 到 ~8948 恒 `valid=0`。
- `locked_once=false` → `detour_in_recover_phase()` 恒 false → 扫描窗不扩展、margin 冻结在 D_OUT 段、无法进切回。
- `tgt` 从 52 漂到 68.6:探不到边时 `detour_entry_seed_from_track` 用中线估半赛道宽,弯道里估算错,目标一路漂向中间,盲绕。

### 场景 B — 十字内弯右绕(dir=2):RETURN 锁错边,OVERRUN 停车
```
CUT_OUT dist=176   edge=109 tgt=108.8 both=0        ← 右线109,正常
CUT_OUT dist=1235  edge=95  tgt=95.3  both=1        ← 右线左移
RETURN  dist=6301  edge=76  tgt=76.3  both=1 refdev=24.7 dev=9  ← edge=76 已在中线(82)左侧!
abort OVERRUN dist=10583 tgt=78.8 both=0 dev=9      ← 停车
```
- `edge` 一路 `109→95→76`。dir=2 右绕本应咬右线(列>中线 82),但 RETURN 段扫描窗 `scan_min = MIDDLE - RECOVER_SCAN_CROSS ≈ 62`,放宽到中线左侧。
- 十字缺口处右线缺失时,扫描命中左赛道边线(76),误判为右线 → 车往左打冲出赛道 → `both` 1→0 → OVERRUN 停车。

### 场景 C — 共通:force_exit 直接停车
- [detour.cpp:427](../../project/code/detour.cpp) `force_exit` 分支设 `stop.stop_flag = 2`。
- 外侧弯切回路径比直道长,`encoder_dist` 易超 `DETOUR_D_FORCE_EXIT`(10528 ~47cm),而 relaxed_exit 因 `ref_mid_col` 冻结永不触发 → 必然走到 force_exit → 停车。
- 场景 A 的 dist=10494 < 10528 只是侥幸没触发,一旦超过即停。

> 结论:咬边(L1/L2)在直道/发卡弯已够用;外侧弯的病灶在**退出判据依赖冻结的 `ref_mid_col`**,加上**force_exit 停车**和**扫描窗跨中过度锁错边**。

---

## 2. 分层修复

### P0-1 — force_exit 不停车(三场景共用,最高杠杆)
- `force_exit` 仅作控制权交还,不再停车。外侧弯绕完车其实还在赛道上,交给正常循迹自行回中。
- 保留 `printf` 诊断行,便于统计 force_exit 触发率。

### P0-2 — 锁边方向校验(修场景 B 锁错边)
- `detour_edge_scan` 命中后加方向合理性门限,只在 `locked_once` 后(切回段)生效:
  - dir=2(右绕):接受的 `hit_col` 不应显著小于参考中线 → 要求 `hit_col > ref_mid_col - K`;
  - dir=1(左绕):要求 `hit_col < ref_mid_col + K`。
- 不满足视为本行未命中(等价丢线),走 L2 缓漂而非锁错对侧边线。
- `K` 取 `DETOUR_RECOVER_SCAN_CROSS` 量级(标定,起步 20)。

### P1-1 — RETURN 段动态更新 ref_mid_col(三场景共用)
- `detour_dead_reckon_update` 的 `#else`(DR 关闭)分支:切回段且 `center.middle[far].flag==1` 时,`ref_mid_col` 向当前可见中线列缓漂(每帧限幅 ≤1.5 列);切出/保持段保持入口基准。
- 使 RETURN 段 `refdev` 能收敛到 <10,relaxed_exit 正常触发,不再拖到 OVERRUN。

### P1-2 — 增加中心列退出判据(不依赖 ref_mid_col)
- 新增退出通路 C:`center_exit = (dist>=D_EXIT && edge_valid && |target_col - START_MIDDLE_COLUMN| < DETOUR_RECOVER_DEVIATION*2.5)`。
- 并入 `recover_count` 累积条件(`normal_exit || relaxed_exit || center_exit`)。
- 给弯道一条不依赖对侧边线、不依赖 ref 的退出通路。场景 B 的 dist=6301 `dev=9` 已接近正轨,只差里程和 both。

### P1-3 — PRELOCK 超时强制晋级(修场景 A 外道左绕)
- 在 `case DETOUR_DETOURING:` 开头:`!locked_once && encoder_dist>=D_BACK && lost_count>=LOST_MAX/2` 时强制 `locked_once=true`,展开扫描窗(+RECOVER_SCAN_CROSS)找回边线。
- **必须与 P0-2 方向校验配合**,避免强制晋级后立刻锁到对侧边线。
- 保留 `printf` 记录强制晋级事件。

### P2 — 退出时清外环 PID 历史
- [direction.cpp:362-364](../../project/code/direction.cpp) detour 状态切换时,在清 `integral` 之外同时清 `last_err`/`err`,防切回瞬间比例/微分跳变引起打角抖动,减少"刚退出就冲出赛道"。

---

## 3. 改动清单(按文件)

### detour.h
- 新增宏:`DETOUR_LOCK_DIR_MARGIN (20)`(P0-2 方向校验容差 K)、`DETOUR_REF_DRIFT (1.5f)`(P1-1 ref 缓漂步长)、`DETOUR_CENTER_EXIT_SCALE (2.5f)`(P1-2 中心列退出放宽系数)。
- `DETOUR_RECOVER_SCAN_CROSS` 视 P0-2 效果决定是否从 20 增到 30(外侧弯切回边线可能过中线更多)。

### detour.cpp
- `detour_edge_scan`(L101-226):命中处理加 P0-2 方向校验(dir/ref_mid_col 门限)。
- `detour_state_update`(L392 起):
  - 分支开头加 P1-3 PRELOCK 强制晋级;
  - 退出判据加 P1-2 center_exit;
  - `force_exit` 分支(L422-438)删除 `stop.stop_flag = 2`(P0-1)。
- `detour_dead_reckon_update`(L462-479):重写 `#else` 分支为 P1-1 RETURN 段缓漂。
- `detour_debug_print`(L493 起):退出条件打印加 `center_exit` 一列,便于核对。

### direction.cpp
- `differ_outer_pid`(L358-364):P2 状态切换时清 `last_err`/`err`。

---

## 4. 新增标定参数(实车)
- `DETOUR_LOCK_DIR_MARGIN`(20 起步):方向校验容差。小了弯道正常边线被误拒,大了失去锁错边防护。
- `DETOUR_REF_DRIFT`(1.5 列/帧):ref 缓漂速率。快了跟噪声,慢了 refdev 收敛不及退出。
- `DETOUR_CENTER_EXIT_SCALE`(2.5):中心列退出放宽系数。大了误退出,小了弯道退不出。

---

## 5. 验证顺序(先止血,再修根)
1. **第一批:P0-1 + P1-2**(改动集中在状态机分支,不碰扫描逻辑,最易快速验证)
   - 目标:三场景都"不停车",弯道靠中心列判据能正常退出。这步大概率消除主症状(绕后停车)。
2. **第二批:P0-2 + P1-1**(修锁边方向 + ref 收敛)
   - 目标:场景 B 内弯右绕不再锁左线;RETURN 段 refdev 收敛,relaxed_exit 正常触发。
3. **第三批:P1-3 + P2**(修外道 PRELOCK + 平滑交还)
   - 目标:场景 A 外道左绕能中途展开扫描窗找回边线;交还控制权时转向平滑。
- 全程用 `detour_debug_print` 核对 `phase/edge/valid/tgt/ref/refdev/dev/exit[n/r/f]`。

> 建议补充日志:在 `detour_edge_scan` 命中处打印 `scan_start/scan_stop/hit_col/ref_mid_col`,用于标定 P0-2 的 `K` 值(当前只能推断内弯右绕锁到了 76,不知扫描窗左界具体扫到哪)。

---

## 6. 不做 / 风险
- 不改已标定的里程/速度/PID 数值。
- P0-1 风险:force_exit 不停车后,若车确实已掉进隔壁赛道,会把错误的循迹交还出去。缓解:P0-2/P1-1/P1-3 降低走到 force_exit 的概率;force_exit 本身退回纯保险,靠 `motor_control_stop` 的出赛道检测兜底停车。
- P0-2 风险:方向校验依赖 `ref_mid_col`,而 P1-1 前 ref 是冻结的入口列。故 P0-2 与 P1-1 应同批上,或 P0-2 的 `K` 取足够宽避免误拒正常边线。
- P1-3 风险:强制晋级后扫描窗展开,若无 P0-2 保护可能立刻锁对侧边线 → 两者必须配合。
