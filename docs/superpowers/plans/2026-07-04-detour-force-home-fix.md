# 绕行 FORCE 归位修复方案(绝对中心目标 + 冻结 ref 污染 + 强制穿越中线)

- 日期:2026-07-04
- 分支:Thread-mx
- 触发:实车测试,航向门(P0/P1)已上,护栏能正确识别串道(stray 跳到 2=FORCE),但 FORCE 阶段仍拉不回,车一路发散冲出赛道到 OVERRUN。用户怀疑"陀螺仪绕行值反了"
- 前置:承接 [2026-07-04-detour-heading-guard-fix.md](2026-07-04-detour-heading-guard-fix.md)。本轮**排除了符号反的假设**,定位到 FORCE 归位目标被污染的 ref 带偏
- 改动范围:仅 `detour.h` / `detour.cpp`,不动已标定里程/速度/PID/margin

---

## 1. 实车失败日志(逐帧解剖)

坐标基准:COL=160,`START_MIDDLE_COLUMN=80`,左边界 33,右边界 127;dir=1 左绕咬左线(target 偏小);
符号链路已核实:`differ_far(+) → 外环 out(+) → 内环 set(+) → 期望 yaw(+)`,即 **正 differ = 左打 = hdg 增大**。

```
model output(early): Explosive (0.96) | model type: 1
[DETOUR] SLOW_DOWN -> DETOURING | dir=1 dist=0
[DETOUR] phase=CUT_OUT stray=0 dir=1 dist=1474 tgt=54.6 eff=62.5 margin=7.9 ref=78.0  refdev=23.4 entry=78.0 dev=9  hdg=29.0 peak=29.0 differ=+32.4
[DETOUR] phase=RETURN  stray=2 dir=1 dist=6706 tgt=72.4 eff=72.5 margin=0.1 ref=100.5 refdev=28.1 entry=78.0 dev=34 hdg=41.1 peak=44.7 differ=+7.7
[DETOUR] abort: phase=OVERRUN dist=10604 target=89.2 ref=106.5 lost=0 lock=1 both=0 dev=48
[DETOUR] DETOURING -> NORMAL | dir=0 dist=10604
```

| 帧 | 阶段 | stray | dist | tgt | eff | differ | hdg | peak | ref | dev |
|---|---|---|---|---|---|---|---|---|---|---|
| 1 | CUT_OUT | 0 | 1474 | 54.6 | 62.5 | +32.4 | +29 | 29 | 78 | 9 |
| 2 | RETURN | **2(FORCE)** | 6706 | 72.4 | 72.5 | **+7.7** | 41 | 44.7 | **100.5** | 34 |
| 3 | OVERRUN | — | 10604 | 89.2 | — | — | — | — | **106.5** | 48 |

---

## 2. 先排除"陀螺仪反了"假设(两个反证)

用户怀疑符号反。日志证明**检测方向和修正方向都没反**:

1. **检测方向对**:dir=1 左绕,切出 hdg 走 +29(左打为正,自洽);帧2 `heading/peak = 41/44.7 = 0.92 > (1-0.35)=0.65` 正确判为 suspect,`stray` 由 0 跳到 2(FORCE)。若符号反,suspect 要么永不触发要么立即误判回正。
2. **修正方向对**:FORCE 把 target 一路往右推 54.6 → 72.4 → 89.2(朝原车道方向,dir=1 原车道在高列侧),方向正确。若反了 target 会被推向更小列。
3. **发散形态对**:dev 单调 9→34→48 是"跟错车道缓慢发散",不是符号翻转的"立即反向冲出"。

> 结论:符号没问题。病根在 FORCE 的**归位目标**。

---

## 3. 根因(FORCE 追着被污染的 ref,导致 differ 迟迟不翻负)

### 根因 A — `ref_mid_col` 被错误车道污染:78 → 100.5 → 106.5
[detour.cpp:691-701](../../project/code/detour.cpp) RETURN 段(`dist>=D_BACK`)无条件让 `ref_mid_col` 朝**当前可见中线** `center.middle[far]` 缓漂。但车已串到旁道,摄像头看到的"中线"是**错误车道**的中线 → ref 一路飘到 106.5,`refdev` 恒 28 不收敛。

### 根因 B — FORCE 追污染 ref,target 卡在中线内侧,differ 不翻负
- FORCE 交还判据 `!target_far`,而 `target_far = |target - ref| > DETOUR_STRAY_REF_NEAR(14)`。ref=100 → target 要涨到 86+ 才算"接近",FORCE 于是拼命把 target 往右推去追 ref=100。
- 但打角看 `differ = START_MIDDLE_COLUMN(80) - eff_target`:**target 越过中线 80 之前,differ 恒正(+7.7)= 仍命令左打 = 继续往外冲**。
- 等 target 终于推过 80、differ 翻负开始右打时,dist 已 10604 撞上 `force_exit(10528)` → dev 冲到 48 → 跑出赛道。

> 一句话:护栏用航向正确识别了串道,FORCE 也在往正确方向推,但**推的目标(污染 ref=100)让 differ 在越过中线前一直保持左打**,回打来得太晚,里程先耗尽。

---

## 4. 分层修复

### P0-A — FORCE/PROBE 归位目标改用绝对原车道中心,不追 ref(最高杠杆)
FORCE(及 PROBE)的回归参照与交还判据,由 `ref_mid_col` 改为**绝对基准** `home_col`:
- `home_col = (entry_mid_col>0 ? entry_mid_col : START_MIDDLE_COLUMN)` —— 入口时记录的、未被污染的原车道中线列。
- FORCE 交还判据 `!target_far` 的 `target_far` 用 `|target - home_col|` 而非 `|target - ref|`。
- 使 FORCE 目标锚定在 78 附近(入口中线)而非飘走的 100,target 会被推**穿过中线**,differ 及时翻负右打。

### P0-B — suspect/FORCE 期间冻结 ref 缓漂,停止追错误车道
[detour.cpp:691](../../project/code/detour.cpp) RETURN 段缓漂增加门限:`stray_phase != STRAY_TRACK`(即已进 PROBE/FORCE)时**不再让 ref 朝可见中线漂**,保持 ref 冻结在入口基准。防止污染源持续恶化,也让退出判据的 refdev 有意义。

### P1-A — FORCE 目标直接钉到穿越中线的位置,强制 differ 翻负
FORCE 不再靠每帧 `FORCE_DRIFT` 慢慢漂,而是把 target 直接拉到**原车道中心偏内侧**一点(`home_col` 朝原车道方向再多给一个 overshoot),保证 `eff_target > START_MIDDLE_COLUMN` → `differ < 0` → 立即持续右打,把航向硬拽回。
- 保留 `detour_force_drift()` 作为收敛后的微调,但初始介入用钉位。

### P1-B — force_exit 前的抢救窗(可选)
观察 P0/P1 上车效果后再定:若 FORCE 仍偶发拉不回,可在 `dist` 接近 `D_FORCE_EXIT` 前一段设"最后抢救",target 钉死到贴原车道侧边界,最大化右打力矩。

---

## 5. 改动清单(按文件)

### detour.h
- 新增宏:
  - `DETOUR_HOME_OVERSHOOT`(起步 6.0 列):FORCE 归位目标越过中线的内侧超调,保证 differ 翻负。
- 复用现有 `DETOUR_STRAY_REF_NEAR` 作为对 `home_col` 的接近带宽(语义从"接近 ref"调整为"接近原车道中心",注释同步更新)。

### detour.cpp
- 新增内联 `detour_home_col()`:返回 `(entry_mid_col>0 ? entry_mid_col : START_MIDDLE_COLUMN)`,作为未污染的绝对归位基准。
- 护栏子状态机([detour.cpp:408-478](../../project/code/detour.cpp)):
  - PROBE/FORCE 的 `ref` 与 `target_far` 计算改用 `detour_home_col()`(P0-A)。
  - FORCE 分支([detour.cpp:460](../../project/code/detour.cpp)):介入首帧起把 target 钉到 `home_col ± HOME_OVERSHOOT`(朝原车道方向穿越中线,dir=1 加、dir=2 减),再用 `detour_force_drift()` 微调(P1-A)。
- `detour_dead_reckon_update` RETURN 缓漂([detour.cpp:691](../../project/code/detour.cpp)):加 `stray_phase == STRAY_TRACK` 门,PROBE/FORCE 时冻结 ref(P0-B)。
- `detour_heading_recovered` / 退出门:退出用的 refdev 判据在 ref 冻结后恢复意义,无需改;确认 `relaxed_exit` 的 `ref_dev = |target - ref_mid_col|` 在 ref 冻结后能正常收敛。
- `detour_debug_print`:增加 `home=%.1f` 便于核对归位基准(可选)。

### 消费端 — 无需改动
误差仍由 `detour_differ()` 出口输出。

---

## 6. 新增标定参数(实车)

| 宏 | 起步 | 调参方向 |
|----|------|---------|
| `DETOUR_HOME_OVERSHOOT` | 6.0 列 | FORCE 穿越中线的超调。大了回打过猛甩过头,小了 differ 翻负不够、右打不足 |

> `entry_mid_col` 是否可靠是本方案前提:它在进入 DETOURING 时由 `center.middle[far]` 快照([detour.cpp:493 附近](../../project/code/detour.cpp))。若入口那帧中线本身就不准,`home_col` 会有偏差 → 上车用 debug 的 `entry=` 核对入口中线是否合理(本例 entry=78,接近中线 80,可靠)。

---

## 7. 验证顺序
1. **P0-A + P0-B 先上**:目标——FORCE 介入后 target 锚定 78 附近并穿过中线 80,`differ` 由正翻负,`dev` 不再单调增长而是回落,不再走到 OVERRUN。核对 `home/tgt/differ/dev/ref` 时序:ref 应冻结在 78 不再飘。
2. **P1-A**:观察钉位后 differ 是否立即持续为负、航向 hdg 是否被拽回。
3. **P1-B**(按需):极端场景抢救窗。
4. 全程核对 `stray / hdg / peak / tgt / eff / differ / ref / home / dev / exit[...]`。

> 无法在此环境跑硬件,验证限于编译 + `ENABLE=0` 回归 + 逻辑走查;实车效果需标定。

---

## 8. 不做 / 风险
- 不改已标定里程/速度/PID/margin;不动符号(已证明符号正确)。
- **P0-A 风险**:`home_col` 依赖 `entry_mid_col` 准确;入口中线不准则归位偏。缓解:退出仍有 `force_exit` 里程兜底 + 出赛道检测停车保底。
- **P1-A 风险**:钉位穿越中线可能在**弯道**造成回打过度(弯道原车道中心本就不在图像中线)。缓解:`HOME_OVERSHOOT` 起步小、保守;若弯道过冲,改用相对入口中线的比例钉位而非固定超调。
- **弯道边界**:本方案假设原车道中心≈入口中线列;大弯中绕行该假设变弱,靠航向门 + 里程兜底保底,不追求大弯完美归位。
- 根本局限:图像上旁道线与本道线难以区分时,仍依赖 home_col(绝对基准)+ 航向门阻止错误跟随;极端情况靠里程兜底与出赛道停车。
