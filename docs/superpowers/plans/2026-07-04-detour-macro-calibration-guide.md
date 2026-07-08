# 绕行宏标定指南(死宏清理 + 分层 + 标定顺序)

- 日期:2026-07-04
- 分支:Thread-mx
- 目的:绕行累积 40 个宏、多数未标定。本文用代码引用次数客观区分**死宏/主起效宏/次要宏**,给出**从上游到下游的标定顺序**,最终锁定哪几个是主控旋钮
- 说明:本文是**标定方法文档**,不含代码逻辑改动(除死宏删除)

---

## 1. 死宏(代码零引用,可直接删)

用 `grep -c` 统计 detour.cpp 引用次数得出:

| 宏 | 引用 | 处理 |
|----|----|----|
| `DETOUR_BLACK_CONFIRM` | **0** | 删除。历史遗留,当前白行程扫描未用 |
| `DETOUR_CUTOUT_HEADING_SOFT` | **0** | 删除。P0 阻尼已被 P4 航向反馈替换 |
| `DETOUR_CUTOUT_HEADING_GAIN` | **0** | 删除。同上 |
| `DETOUR_CUTOUT_HEADING_FLOOR` | **0** | 删除。同上 |

> 4 个死宏。删除不影响任何行为(编译期本就未展开到代码)。删后 40→36 个宏。

---

## 2. 冻结宏(功能关闭,标定前不用碰)

| 宏 | 状态 | 说明 |
|----|----|----|
| `DETOUR_DR_ENABLE` | =0 关闭 | L3 航位推算主导打角未启用 |
| `DETOUR_DR_COL_PER_DEG` | DR 关时无效 | 仅 `DR_ENABLE=1` 时起作用,当前冻结 |

> DR 那套(航向→列绝对换算)一直没上车标定。当前 ref_mid_col 走 `#else` 缓漂分支。**标定期间保持 `DR_ENABLE=0`,这 2 个宏搁置。**

---

## 3. 已标定/结构性宏(别动)

这些是里程骨架和图像扫描基础参数,已验证可用,标定新逻辑时**当常量,不要改**:

- 里程:`DETOUR_D_OUT / D_BACK / D_EXIT / D_FORCE_EXIT`(相位边界,固定脉冲)
- 扫描:`DETOUR_SCAN_ROWS / MIN_ROWS / MIN_STREAK / RUN_BRIDGE / RUN_MIN_LEN`(白行程切分几何)
- 时序:`DETOUR_REARM_FRAMES / SLOWDOWN_TIMEOUT_FRAMES / RECOVER_FRAMES`
- 平滑:`DETOUR_FILTER_ALPHA / MAX_DELTA`

---

## 4. 主起效宏(标定重点,按此顺序调)

绕行链路 = **切出平移 → 保持 → 切回归位 → 退出**。标定必须**从上游到下游**,否则下游被上游的错误带偏、白调。

### 阶段① 切出/保持航向(最上游,决定压不压图片)
决定车能否"平移绕开"而非"原地打转"。**这一阶段不稳,后面全乱。**

| 顺序 | 宏 | 起步 | 作用 | 平衡点公式 |
|----|----|----|----|----|
| 1 | `DETOUR_HEADING_TARGET` | 22° | 目标航向,反馈起效点 | — |
| 2 | `DETOUR_HEADING_FB_GAIN` | 1.5→**调大** | 航向回正强度(主旋钮) | 平衡 hdg ≈ TARGET + 基础differ/GAIN |
| 3 | `DETOUR_HEADING_FB_MAX` | 60 | 回正上限,防震荡 | — |

**关键认知(平衡点)**:内环是角速度环,航向停增长需净 differ→0。切出基础 differ≈35,故:
```
平衡航向 ≈ HEADING_TARGET + 基础differ / FB_GAIN
GAIN=1.5 → 平衡 ≈ 45°(压不够!)
GAIN=5   → 平衡 ≈ 29°
GAIN=8   → 平衡 ≈ 26°
```
**标定动作**:GAIN 从 1.5 逐档加(3→5→8),每档看 `[DETOUR]` 的 hdg 峰值和是否蛇形震荡。取"hdg 峰值 ≤30° 且不震荡"的最大 GAIN。TARGET/FB_MAX 一般不用大动。
**验收**:切出 hdg 峰值 ≤30°、车平移绕开不压图片、`stray` 保持 0(护栏不触发)。

### 阶段② 切回选线(决定咬对线,回得来)
| 顺序 | 宏 | 起步 | 作用 |
|----|----|----|----|
| 4 | `DETOUR_RETURN_GUIDE_ALPHA` | 0.7 | RETURN 段 guide 朝 home 拉,选回归线而非边界 |
| 5 | `DETOUR_MARGIN` | 12 | 贴边内侧余量(压线改小) |

**标定动作**:看 `[SCAN]` RETURN 段 hit 是否落在回归线(接近 home)而非边界(如 33)。若仍咬边界,ALPHA 加到 0.8~0.9。
**验收**:RETURN 段 hit 靠 home、tgt 顺利爬回、differ 及时翻负。

### 阶段③ 退出判据(决定何时交还、不撞里程)
| 顺序 | 宏 | 起步 | 作用 |
|----|----|----|----|
| 6 | `DETOUR_STRAY_HEADING_OK` | 6° | 退出航向门,航向回正才准退出 |
| 7 | `DETOUR_RECOVER_DEVIATION` | 10 | 退出中线偏差阈值 |
| 8 | `DETOUR_CENTER_EXIT_SCALE` | 2.5 | 中心列退出放宽倍数 |

**验收**:退出发生在 D_EXIT(6720)附近,不再拖到 force_exit(10528)。

---

## 5. 护栏宏(下游安全网,阶段①稳后基本不触发,最后调)

阶段① 若把 hdg 控在 30° 内,护栏(FORCE/PROBE)基本不触发,这些宏**保持默认即可**,仅当极端场景仍触发时才动:

| 宏 | 默认 | 何时调 |
|----|----|----|
| `DETOUR_STRAY_HEADING_ABORT` | 40° | hdg 已控在 30°→此宏基本不触发;若切出正常过转误触发则调高 |
| `DETOUR_STRAY_REVERT_RATIO` | 0.35 | RETURN 段真串道判据,基本不动 |
| `DETOUR_STRAY_HEADING_MARGIN` | 8° | 同上 |
| `DETOUR_STRAY_MIN_PEAK` | 2° | 基本不动 |
| `DETOUR_STRAY_CONFIRM_FRAMES` | 6 | 基本不动 |
| `DETOUR_FORCE_DRIFT` | 1.2 | FORCE 真触发且过冲才调 |
| `DETOUR_FORCE_DRIFT_GAIN` | 0.02 | FORCE 过冲主因,过冲则减到 0 |
| `DETOUR_HOME_OVERSHOOT` | 6 | FORCE 回打不够/过头微调 |
| `DETOUR_STRAY_REF_NEAR` | 14 | FORCE 交还带宽 |
| `DETOUR_PROBE_MAX_FRAMES` | 60 | PROBE 预算 |
| `DETOUR_PROBE_DRIFT` | 0.6 | PROBE 漂移 |

## 6. L2 丢线兜底宏(RETURN 真丢线才起效,最后微调)
`DETOUR_LOST_DRIFT / RETURN_OVERSHOOT / RECOVER_LOST_TRIGGER / RECOVER_CENTER_BAND / LOST_MAX / ENTRY_SEED_ROWS / ENTRY_HALF_WIDTH / REF_DRIFT` —— 仅切回段扫不到边线时起效。阶段①②正常后很少走到,**保持默认,除非日志显示频繁丢线**。

---

## 7. 标定总顺序(一句话流程)
1. **删** 4 个死宏(§1),`DR_ENABLE=0` 冻结(§2)。
2. **阶段①** 调 `HEADING_FB_GAIN`(主旋钮)——压住切出航向 ≤30°,不压图片、护栏不触发。**这一步占 80% 效果。**
3. **阶段②** 调 `RETURN_GUIDE_ALPHA`——切回咬对线。
4. **阶段③** 调 `HEADING_OK / RECOVER_DEVIATION`——退出时机正常。
5. 护栏(§5)、L2(§6)保持默认,仅日志显示仍触发时才动。
6. 全程 `DETOUR_DEBUG=1 / SCAN_DEBUG=1` 观察;稳定后置 0。

> 结论:真正的**主控旋钮就 3 个**——`DETOUR_HEADING_FB_GAIN`(切出航向,最重要)、`DETOUR_RETURN_GUIDE_ALPHA`(切回选线)、`DETOUR_STRAY_HEADING_OK`(退出)。其余多为安全网/几何常量,默认即可。

---

## 8. 不做 / 风险
- 本文仅建议**删 4 死宏**,不改逻辑。删前确认 `grep -c` 仍为 0(避免期间被新代码引用)。
- 冻结的 DR 宏保留定义(未来可能启用),不删。
- 标定必须按上游→下游顺序;跳过阶段①直接调下游=白调。
