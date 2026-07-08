# 绕行航向反馈回正 + FORCE 去过冲修复方案(根治压图片与出赛道)

- 日期:2026-07-04
- 分支:Thread-mx
- 触发:P1(RETURN guide 朝 home)上车后,edge_scan 已能选对回归线,但仍压图片,且出现 FORCE 把车推过头冲出赛道另一侧
- 前置:承接 [2026-07-04-detour-return-guide-home-fix.md](2026-07-04-detour-return-guide-home-fix.md)(P1 已实现、有效)。本轮解决 P1 生效后凸显的两个瓶颈
- 改动范围:仅 `detour.h` / `detour.cpp`,不动已标定里程/速度/PID/margin;消费端零改动

---

## 1. 两份失败日志(P1 已在)

dir=1 左绕,坐标基准 COL=160、中线=80。

日志1(压图片):
| 阶段 | dist | tgt | differ | hdg | peak | stray | SCAN |
|---|---|---|---|---|---|---|---|
| HOLD | 2794 | 43.8 | +38.7 | 18.6 | 43.8 | 0 | hit[43] near=43 |
| RETURN | 5523 | 96 | -38.4 | 38.5 | 43.8 | **2** | guide=**88** hit[82..89] near=**82** |
| RETURN | 10512 | 116 | -57.7 | -13.6 | 43.8 | 2 | hit[68] near=68 |
| abort OVERRUN | 10649 | 117 | — | — | — | — | dev=10 |

日志2(压图片 + 出赛道):
| 阶段 | dist | tgt | differ | hdg | peak | stray |
|---|---|---|---|---|---|---|
| CUT_OUT | 708 | 41.2 | +34.8 | **38.8** | 38.8 | 0 |
| HOLD | 3100 | 98.6 | -48.9 | **67.9** | **74.5** | 0 |
| RETURN | 8399 | 121.7 | -66.7 | -4.0 | 74.5 | 2 |
| abort OVERRUN | 10635 | **127** | — | — | — | — dev=36 |

关键读数:
- **P1 生效**:日志1 RETURN `guide=88`(朝 home 拉)、`near=82`,edge_scan 选对了回归线(不再咬边界 33)。
- **切出/保持段航向暴涨**:日志2 切出 708 脉冲即 38.8°,保持段冲到 74.5°。
- **FORCE 过冲**:tgt 被推到 116/127(撞右边界),dev 36,车冲出赛道另一侧。

---

## 2. 根因(两个同源问题)

### 问题一 — 切出/保持段航向暴涨(压图片直接原因)
车咬左线(tgt≈41),`differ = 中线 - eff_target` 结构性大正值(+35~+49),内环是角速度环 → 持续大左打 → hdg 只增不减,冲到 68~74°。
车转 74° 却横向没平移够,是"原地打转"而非"平移绕开",车身蹭障碍 → 压图片。

**P0 阻尼为何压不住**:`atten = 1 - over×GAIN`,有 `FLOOR=0.2` 保底,differ 始终为正 = 一直左打。**P0 只能"减速左转",结构上不能"反向回正"**,hdg 只减缓上涨、不回落。

### 问题二 — FORCE 抢权 + 过量漂移(出赛道直接原因)
hdg 峰值 >40° 触发 `heading_abort`([detour.cpp:405](../../project/code/detour.cpp)) → FORCE → `stray_force_active=true` → **edge_scan 选对的回归线被直接丢弃**([detour.cpp:415](../../project/code/detour.cpp) `if(!stray_force_active)` 跳过 target 更新)。
FORCE 自行漂移:`force_drift = 1.2 + |hdg|×0.02`([detour.cpp:170](../../project/code/detour.cpp)),日志2 hdg=74 → 2.7 列/帧,先钉 `home+overshoot`,再狂漂到 127(撞边界) → 车被推过头反向冲出。

**矛盾**:P1 已能选对线,但 FORCE 因"航向高"抢权、扔掉选对的线、过量漂移。**P1 越有效,FORCE 抢权越帮倒忙**——FORCE 从救火变纵火。

### 同源关系
问题一(切出航向暴涨)触发 heading_abort → 问题二(FORCE 抢权过冲)。**压住问题一,问题二不触发。**

---

## 3. 分层修复

### P4(治本,最高杠杆)— P0 阻尼升级为航向反馈回正
让绕行打角从"纯衰减"变为"能反向":hdg 超过目标航向后,主动叠加**反向回正项**,把航向压回,而非靠 FLOOR 保留同向打角。
- 替换 [detour.cpp:584-598](../../project/code/detour.cpp) 的 P0 阻尼段:
  ```c
  #if DETOUR_STRAY_ENABLE == 1
  float head = detour.dr_heading;                 // 左打为正
  float ah = fabsf(head);
  if (ah > DETOUR_HEADING_TARGET)
  {
      // 超目标航向:叠加反向回正项(与 head 反号),幅度随超出量线性增
      float corr = (ah - DETOUR_HEADING_TARGET) * DETOUR_HEADING_FB_GAIN;
      if (corr > DETOUR_HEADING_FB_MAX) corr = DETOUR_HEADING_FB_MAX;
      differ -= (head > 0.0f ? corr : -corr);      // head>0(左偏)→ differ 减(右打回正)
  }
  #endif
  ```
- 语义:hdg 到 `DETOUR_HEADING_TARGET`(如 22°)后,每多 1° 施加 `FB_GAIN` 的反向打角,上限 `FB_MAX`。切出航向被钳在目标附近,车正常平移绕开、不蹭障碍,hdg 到不了 40° → FORCE 不触发。
- 保留原"同向衰减"逻辑意义不大(反馈项已覆盖),本方案**用反馈替换衰减**,更彻底。

### P5(补强)— FORCE 不再无脑抢权/过冲
P4 万一没完全压住 hdg 时的第二道保险,三项:
1. **abort 阈值放宽 + 改趋势判据**:`heading_abort` 绝对 40° 对"合法切出过转"太敏感。改为 RETURN 段且"航向不随里程回落"(已有 `heading_suspect` 趋势逻辑)才 FORCE;单纯 hdg 高不 FORCE。→ 减少 FORCE 误触发。
2. **FORCE 尊重 edge_scan**:edge_scan 选对线(`edge_valid && wrong 低 && 命中靠 home`)时,FORCE 不完全丢弃,用其命中列限制漂移目标,不越过 home 太多。
3. **force_drift 去 hdg 项 + 不过冲钳位**:`detour_force_drift` 去掉 `×|hdg|`(或增益减半),并在 FORCE 漂移后钳位 `target_col` 不越过 `home + HOME_OVERSHOOT`(dir=1)/`home - HOME_OVERSHOOT`(dir=2),防冲到边界。

---

## 4. 改动清单(按文件)

### detour.h
- 新增(P4):
  - `DETOUR_HEADING_TARGET`(起步 22.0°):绕行目标航向,超此开始反向回正。
  - `DETOUR_HEADING_FB_GAIN`(起步 1.5 /度):反向回正增益(列/度差,叠加到 differ)。
  - `DETOUR_HEADING_FB_MAX`(起步 60.0):反向回正项上限,防过冲震荡。
- 保留 `DETOUR_CUTOUT_HEADING_*`(P0 三宏)暂不删,P4 验证稳定后再清理。
- P5-3:`DETOUR_FORCE_DRIFT_GAIN` 0.02→0(或 0.01)。

### detour.cpp
- P4:替换 [detour.cpp:584-598](../../project/code/detour.cpp) 阻尼段为航向反馈回正。
- P5-1:`detour_heading_abort`([detour.cpp:147](../../project/code/detour.cpp))收紧(RETURN 段 + suspect 趋势)。
- P5-2:`STRAY_FORCE` 分支([detour.cpp:528-544](../../project/code/detour.cpp))edge_scan 命中靠 home 时限制漂移。
- P5-3:`detour_force_drift`([detour.cpp:170](../../project/code/detour.cpp))去 hdg 项;FORCE 漂移后加不过冲钳位。

### 消费端 — 无需改动。

---

## 5. 标定参数(实车)

| 宏 | 起步 | 调参方向 |
|----|------|---------|
| `DETOUR_HEADING_TARGET` | 22.0° | 绕行目标航向。小了切出弧度/平移不足(可能绕不开压障碍),大了航向仍偏高。看能干净绕开的最小航向 |
| `DETOUR_HEADING_FB_GAIN` | 1.5 | 回正强度。大了航向震荡(左右摆),小了压不住暴涨。从小往大调,出现摆动即回退 |
| `DETOUR_HEADING_FB_MAX` | 60.0 | 回正上限。防单帧回正过猛;与 MODEL_FAR_DIFFER_MAX(100)协调 |
| `DETOUR_FORCE_DRIFT_GAIN` | 0.02→0 | 去掉 hdg 项。FORCE 漂移固定 1.2 列/帧即可 |

---

## 6. 验证顺序
1. **P4 单上**(治本):切出/保持段 hdg 峰值应压到 ~25° 以内(对比之前 68~74),车能平移绕开不压图片,`stray` 保持 0(FORCE 不触发)。核对 `hdg/differ`:hdg 到 22° 后 differ 出现反向(切出段 differ 由正转负回正)。
2. **观察**:P4 后若 hdg 稳、不压图片、不进 FORCE,则 P5 可暂不上(问题二随问题一消失)。
3. **P5 按需**:若极端场景 hdg 仍冲高进 FORCE,再上 P5-3(去 hdg 项 + 不过冲钳位)止住出赛道,再上 P5-1/P5-2。
4. 全程核对 `[DETOUR]`+`[SCAN]`:hdg 受控、不压图片、不出赛道、退出回 D_EXIT 附近。

> 无法跑硬件,验证限于编译 + `ENABLE=0` 回归 + 逻辑走查;实车效果需标定。

---

## 7. 不做 / 风险
- 不改已标定里程/速度/PID/margin;不动符号。
- **P4 核心风险(震荡)**:航向反馈是闭环,增益过大 → 车左右摆动画蛇形。缓解:`FB_GAIN` 从小起调,`FB_MAX` 限幅,出现摆动立即回退;先直道障碍标定再上弯道。
- **P4 与内环耦合**:differ 叠加回正项后,角速度环设定点变化,需观察是否与现有 PID 打架。
- **P4 弧度风险**:回正太早/太强 → 切出平移不足,压障碍从"打转蹭"变成"没绕开"。`HEADING_TARGET` 不宜过小。
- **P5-1 风险**:放宽 abort 后,真串道的兜底变弱 → 依赖 P4 控住航向 + suspect 趋势 + force_exit 里程兜底。
- 根本局限:P4 是航向软目标控制,非完整航向闭环;极端几何仍靠 P5 + force_exit + 出赛道停车保底。
- **保留观测**:`DETOUR_SCAN_DEBUG` 暂留开,验证 hdg 受控与 FORCE 不触发;稳定后置 0。
