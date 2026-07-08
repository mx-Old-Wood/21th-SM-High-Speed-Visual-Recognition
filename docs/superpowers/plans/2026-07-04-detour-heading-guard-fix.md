# 绕行串道护栏修复方案(航向退出门 + 早期绝对航向兜底 + 强修正)

- 日期:2026-07-04
- 分支:Thread-mx
- 触发:实车测试,`DETOUR_STRAY_ENABLE=1` 护栏已上,但左绕(dir=1)切回段仍不绕回、笔直冲进相邻赛道。陀螺仪已测到航向单调增大到 70°,护栏却未能约束
- 前置:承接 [2026-07-detour-heading-stray-guard.md](2026-07-detour-heading-stray-guard.md) 的三级子状态机。本轮修的是护栏"识别到了却约束不住"的结构缺陷
- 改动范围:仅 `detour.h` / `detour.cpp`,不动已标定的里程/速度/PID/margin

---

## 1. 实车失败日志(逐帧解剖)

坐标基准:COL=160,`START_MIDDLE_COLUMN=80`,左边界 33,右边界 127;dir=1 左绕咬左线(target 偏小)。

```
model output(early): Explosive (0.90) | model type: 1
[DETOUR] SLOW_DOWN -> DETOURING | dir=1 dist=0
[DETOUR] phase=CUT_OUT stray=0 dir=1 dist=1122 edge=39 valid=1 both=1 lost=0 lock=1 tgt=39.4 eff=45.4 ref=83.0 dev=9.0 hdg=24.3 peak=24.3 differ=57.5
[DETOUR] phase=RETURN  stray=0 dir=1 dist=5467 edge=70 valid=0 both=0 lost=1 lock=1 tgt=69.9 eff=76.6 ref=87.5 dev=0.0 hdg=70.9 peak=69.5 differ=3.0
```

| 帧 | 阶段 | dist | hdg | peak | tgt | valid | differ |
|---|---|---|---|---|---|---|---|
| 1 | CUT_OUT | 1122 | 24.3 | 24.3 | 39.4 | 1 | 57.5 |
| 2 | RETURN | 5467 | **70.9** | 69.5 | 69.9 | 0 | **3.0** |

关键现象:
- 航向 `0 → 24 → 69.5 → 70.9` **单调递增、从不回落**。健康绕行应是 `0 → +θ → 回0(保持) → −θ → 0`;这里从切出段就一直往绕行侧打死跟错线,`peak=69.5°` 本身即病态(正常 peak 一二十度)。
- 帧2 `differ≈3`:图像误差几乎归零,base 控制器认为"已居中直行",但那是**相邻车道的线**;车绝对航向仍偏 70°,于是笔直以 70° 夹角冲进旁道。

---

## 2. 根因(护栏在航向空间识别、却只在图像空间弱修正,且交还不校验航向)

### 根因 A — `heading_suspect` 有 `dist < D_BACK` 盲区,切出段发散时护栏全瞎
[detour.cpp:114](../../project/code/detour.cpp) `detour_heading_suspect()` 开头 `if (encoder_dist < DETOUR_D_BACK) return false;`。而本例发散发生在**切出段**(dist=1122 时 hdg 已 24°,一路涨到 D_BACK 时 69.5°)。护栏在最该介入的阶段完全不工作,等进 RETURN 段时航向已 70°。

### 根因 B — 三个退出出口全都只看图像、不看航向(核心)
即使 `heading_suspect` 在 RETURN 段返回 true,也拦不住退出:
- **状态机 DETOURING→NORMAL**([detour.cpp:538-543](../../project/code/detour.cpp)):normal/relaxed/center_exit 均只要 `dist>=D_EXIT` + 图像居中,**无任何航向项**。D_BACK(4480)→D_EXIT(6720) 仅 2240 脉冲,护栏"6帧确认 + PROBE 最多60帧慢漂"这条链还没走完,状态机已在错误车道判 relaxed/center_exit 退出,把 70° 偏航车交还普通循迹。
- **FORCE→TRACK 交还**([detour.cpp:409](../../project/code/detour.cpp)):`edge_valid && !target_far` 即交还,**漏了 `!heading_suspect`**。车一锁上旁道线(图像居中)FORCE 立刻"宣布胜利",航向仍 70°。
- PROBE 两个出口已查 `!heading_suspect`,唯独 FORCE 这个最该守的没查。

### 根因 C — 修正力度太弱
PROBE 仅 0.6 列/帧,且需熬满 60 帧才升 FORCE;对已 70° 的偏航杯水车薪,来不及在 2240 脉冲窗内拉回。

> 结论:陀螺仪测得没错、`heading_suspect` 也能识别,但护栏**在航向空间识别问题、只在图像列空间做微弱修正,且交还/退出完全不校验航向** → 状态机和 FORCE 都会在航向严重偏离时把车交还/判退出,护栏形同虚设。

---

## 3. 分层修复

### P0-A — 退出判据增加航向门(最高杠杆,直接止血)
`detour_state_update` 的 DETOURING 退出([detour.cpp:538-549](../../project/code/detour.cpp))三条通路各加航向收敛条件:仅当 `!detour_heading_suspect()`(或 `|dr_heading|` 已回落到小阈值 `DETOUR_STRAY_HEADING_OK`)才允许计入 `recover_count`。
- 堵死"在错误车道上凑够里程+图像居中就退出"。
- `#if DETOUR_STRAY_ENABLE == 0` 时保持原判据(航向门恒真),回归基线。
- **注意**:`force_exit`([detour.cpp:548/568](../../project/code/detour.cpp))里程兜底**不加**航向门,保持它作为最终失败保护能强制结束,避免拉不回时卡死。

### P0-B — FORCE→TRACK 交还补航向门
[detour.cpp:409](../../project/code/detour.cpp) 改为 `detour.edge_valid && !target_far && !heading_suspect`,与 PROBE 出口对齐。航向没回来就不许交还,继续 FORCE 修正。

### P1-A — 早期绝对航向兜底(消除切出段盲区)
新增宏 `DETOUR_STRAY_HEADING_ABORT`(起步 40°)。在护栏子状态机入口(不受 `dist<D_BACK` 限制、不需6帧确认):任意阶段 `|dr_heading| > DETOUR_STRAY_HEADING_ABORT` 直接 `stray_phase=STRAY_FORCE`。
- 在车偏 40° 时即介入,而非等到 70°。
- 与根因 A 对应:切出段发散也能被抓住。

### P1-B — FORCE 修正提力度 + PROBE 预算随航向缩短
- 偏航越大 FORCE 漂移越强:`FORCE_DRIFT` 基础值上叠加与 `|dr_heading|` 成比例的增量(或超 ABORT 时 target 直接钉到贴原赛道侧边界),把 differ 拉成持续硬回打。
- PROBE 预算按航向大小缩短:`|dr_heading|` 大时 `PROBE_MAX_FRAMES` 等效减小,更快升 FORCE。

---

## 4. 改动清单(按文件)

### detour.h
- 新增宏:
  - `DETOUR_STRAY_HEADING_OK`(起步 6.0°):退出航向门,`|dr_heading|` 小于此视为航向已回正,允许退出/交还。
  - `DETOUR_STRAY_HEADING_ABORT`(起步 40.0°):早期绝对航向兜底,超此任意阶段直接进 FORCE。
  - (P1-B 可选)`DETOUR_FORCE_DRIFT_GAIN`:FORCE 漂移随 `|dr_heading|` 增益系数。

### detour.cpp
- `detour_heading_suspect`([detour.cpp:112](../../project/code/detour.cpp)):保留现有相对趋势判据;考虑把"航向已回正"抽出独立内联判据 `detour_heading_recovered()`(`|dr_heading| < DETOUR_STRAY_HEADING_OK`)供退出门复用。
- 护栏子状态机入口([detour.cpp:358](../../project/code/detour.cpp)):P1-A 绝对航向兜底(任意 phase,`|dr_heading|>ABORT` → FORCE)。
- `STRAY_FORCE` 交还([detour.cpp:409](../../project/code/detour.cpp)):P0-B 加 `!heading_suspect`;P1-B 漂移力度随航向增益。
- `STRAY_PROBE`([detour.cpp:399](../../project/code/detour.cpp)):P1-B 预算随航向缩短(可选)。
- `detour_state_update` 退出([detour.cpp:538-549](../../project/code/detour.cpp)):P0-A 三条退出通路加航向门(`detour_heading_recovered()`);`force_exit` 不加。
- `detour_debug_print`([detour.cpp:670-683](../../project/code/detour.cpp)):退出条件已有 hdg/peak;可再加航向门通过标志便于核对(可选)。

### 消费端 — 无需改动
误差仍由 `detour_differ()` 出口输出。

---

## 5. 新增标定参数(实车)

| 宏 | 起步 | 调参方向 |
|----|------|---------|
| `DETOUR_STRAY_HEADING_OK` | 6.0° | 退出航向门。小了弯道退不出(净航向本就非0),大了偏航没回正就放行 |
| `DETOUR_STRAY_HEADING_ABORT` | 40.0° | 早期兜底阈值。小了正常大幅绕行/弯道误触发 FORCE,大了介入太晚(本例 70° 已晚) |
| `DETOUR_FORCE_DRIFT_GAIN` | 待定 | FORCE 随航向增益。大了回打过猛甩出,小了拉不回 |

> 弯道注意:弯中绕行净航向非 0,`HEADING_OK` 过小会导致弯道退不出。若弯道误退,`HEADING_OK` 需放宽,或退出门改用 `!heading_suspect`(相对趋势,对弯道直流偏置不敏感)而非绝对 `|dr_heading|`。**优先用 `!heading_suspect` 作退出门,`HEADING_OK` 仅作补充。**

---

## 6. 验证顺序

1. **P0-A + P0-B 先上**(改动小、最止血):目标——车在航向仍偏时不再判退出/交还,会继续绕行修正而非冲进旁道。用 debug 核对退出瞬间 `hdg` 是否已回落。
2. **P1-A**:观察切出段发散能否在 40° 被兜底进 FORCE(而非拖到 70°)。
3. **P1-B**:观察 FORCE 能否把 70°/40° 航向真正拽回、differ 呈持续硬回打。
4. 全程核对 `stray / hdg / peak / tgt / differ / exit[...]` 时序。

> 无法在此环境跑硬件,验证限于编译 + `ENABLE=0` 回归 + 逻辑走查;实车效果需标定。

---

## 7. 不做 / 风险
- 不改已标定里程/速度/PID/margin。
- **P0-A 弯道风险**:绝对航向门在弯道可能退不出 → 优先用 `!heading_suspect` 相对判据,`force_exit` 里程兜底保底不卡死。
- **P1-A 误触发风险**:大幅正常绕行/大弯 `|dr_heading|` 可能触 40° → ABORT 需实车确认正常绕行 peak 上限后再定,宁大勿小,先保守。
- **P1-B 过冲风险**:FORCE 增强回打可能甩过头 → 增益起步小,配合边界钳位。
- 根本局限:本方案在图像列空间施加修正,若旁道线与本道线在图像上完全一致,仍依赖航向门阻止错误退出 + 里程兜底;极端情况靠出赛道检测停车。
