# 绕行切出航向失控修复方案(切出航向阻尼 + guide 抗污染 + 咬线方向门)

- 日期:2026-07-04
- 分支:Thread-mx
- 触发:实车三次绕行日志 + 新增 `[SCAN]` 咬线诊断。护栏(FORCE/航向门/home 归位)已能把车救回,但仍压色块 + 晚退出撞 force_exit。SCAN 诊断证明**切出段 edge_scan 咬线正确(wrong=0)**,病根是切出段航向失控暴涨
- 前置:承接 [2026-07-04-detour-force-home-fix.md](2026-07-04-detour-force-home-fix.md)。本轮是**上游治本**:护栏是下游救火,不修上游航向失控则永远在救火
- 改动范围:仅 `detour.h` / `detour.cpp`,不动已标定里程/速度/PID/margin;消费端零改动
- **实现进度(2026-07-04)**:P0 航向阻尼已实现([detour.cpp:572-586](../../project/code/detour.cpp),3 宏已定义)。**P1/P2 暂缓**——先实车验证 P0 能否压住航向暴涨;若 P0 后 hdg 仍失控或仍偶发 FORCE 咬错线,再按需启用 P1(guide 抗污染)/P2(方向门,`DETOUR_EDGE_WRONG_BAND` 宏尚未定义)

---

## 1. SCAN 诊断结论:切出咬线是对的,航向先失控

坐标基准:COL=160,`START_MIDDLE_COLUMN=80`;dir=1 左绕咬左线(target 偏小)。

三次绕行关键帧(hit=命中列范围,wrong=命中落中线错误侧行数,near=近端候选段贴边列):

| 次 | 阶段 | dist | hdg | tgt | stray | segN | hit | wrong | near |
|---|---|---|---|---|---|---|---|---|---|
| 1 | CUT_OUT | 770 | 16.2 | 45.4 | 0 | 1 | 44..50 | **0/8** | 44 |
| 1 | RETURN | 4927 | 57.1 | 99.5 | 2 | 1 | 77..86 | 6/8 | 77 |
| 3 | CUT_OUT | 113 | **-3.9** | 44.3 | 0 | 1 | 40..46 | **0/8** | 40 |
| 3 | CUT_OUT | 657 | **28.9** | 42.7 | 0 | 1 | 41..48 | **0/8** | 41 |
| 3 | RETURN | 4526 | 64.7 | 127 | 2 | 0 | — | 0/0 | (丢线) |
| 3 | RETURN | 8752 | -4.5 | 127 | 2 | 2 | 91..124 | 8/8 | 90 124 |

铁证(第三次两切出帧):**edge_scan 完全正确(wrong=0、咬左线 42)的前提下**,dist 113→657 仅 544 脉冲,hdg 从 -3.9° 暴涨到 28.9°。车在正确咬左线时就疯狂左转。

---

## 2. 根因

### 根因 A(上游,总源头)— 切出/保持段无回正机制,航向线性失控
`detour_differ` 输出 `differ = START_MIDDLE_COLUMN - effective_target`([detour.cpp:571](../../project/code/detour.cpp))。dir=1 咬左线 tgt≈42,即使叠加 margin(切出 0→12),effective≈42→54,`differ` 结构性偏大(+26~+38)。
内环是**角速度环**(`gyro_dir_inner.set = 外环输出`,[direction.cpp:306](../../project/code/direction.cpp)):持续大 differ = 持续大角速度指令 = 车不停左旋,**hdg 线性暴涨**(0→28→57→68°)。
切出该转向没错,但**保持段 target 一直钉最左、differ 一直大、无任何让航向回落的机制** → 航向发散。

### 根因 B(下游连锁)— FORCE 把 guide 污染到右侧,edge_scan 才咬错线
hdg 超 `DETOUR_STRAY_HEADING_ABORT(40°)` 触发 FORCE → FORCE 把 target 往右推(97→127)。而 edge_scan 的选段参照 `guide_col = detour.target_col`([detour.cpp:312](../../project/code/detour.cpp)) → guide 跟着跑到右侧 → edge_scan 用右侧 guide 选段,选中错误侧线(RETURN 段 `wrong=8/8`,near 里明明有左侧候选却选了右侧)。
**RETURN 段咬错线是 FORCE 污染 guide 的连锁后果,根不在 edge_scan。**

### 根因 C — edge_scan 对错误侧命中照单全收
`detour_pick_lane_segment` 只有软 `side_penalty(30)`([detour.cpp:270](../../project/code/detour.cpp)),压不住;`wrong=8/8` 说明命中列整体越到中线错误侧仍报 `edge_valid=true`,无硬门拦截。

### 因果链
```
切出正确咬左线 → differ 结构性偏大 → 角速度环持续大左打
  → 保持段无回正,hdg 失控暴涨(A)
  → 超 ABORT 触发 FORCE → target/guide 被推右
  → guide 污染,RETURN 咬错误侧线(B,C)
  → 纠正 60°+ 大偏航耗光里程 → OVERRUN/force_exit
```

---

## 3. 分层修复(上游优先)

### P0 — 切出/保持段航向阻尼(治本,最高杠杆)
在 `detour_differ` 算出 `differ` 后、`return` 前([detour.cpp:571](../../project/code/detour.cpp))叠加航向阻尼:当 `|dr_heading|` 超过"正常切出上限"后,抑制**同向**打角,防止 hdg 继续暴涨。
- 语义:differ>0(左打)且 dr_heading 已朝左偏很大时,把 differ 往 0 拉;右打时不抑制(允许回正)。
- 实现:
  ```c
  #if DETOUR_STRAY_ENABLE == 1
  float head = detour.dr_heading;                 // 左打为正
  float over = fabsf(head) - DETOUR_CUTOUT_HEADING_SOFT;
  if (over > 0.0f)
  {
      // 只抑制"继续朝当前航向偏转"的同向打角
      bool same_dir = (head > 0.0f && differ > 0.0f) || (head < 0.0f && differ < 0.0f);
      if (same_dir)
      {
          float atten = 1.0f - over * DETOUR_CUTOUT_HEADING_GAIN;   // 线性衰减
          if (atten < DETOUR_CUTOUT_HEADING_FLOOR) atten = DETOUR_CUTOUT_HEADING_FLOOR;
          differ *= atten;
      }
  }
  #endif
  ```
- 效果:hdg 到软阈值(如 20°)后同向打角快速衰减,车不再无限左旋;hdg 稳住 → 大概率 FORCE 都不触发,压色块 + 晚退出一起消失。
- `DETOUR_STRAY_ENABLE=0` 时整段 `#if` 排除,回归基线。

### P1 — guide 抗污染(阻断下游连锁)
`detour_edge_scan` 的 `guide_col`([detour.cpp:312](../../project/code/detour.cpp)):FORCE/PROBE 期间(`stray_phase != STRAY_TRACK`)改用 `detour_home_col()` 而非被污染的 `target_col`,让 edge_scan 始终以原车道为参照选段,不被 FORCE 推右的 target 带偏。
- TRACK 正常段仍用 target_col(正反馈风险在正常段可接受,靠 P0 抑制航向即可)。

### P2 — edge_scan 咬线硬方向门(纯防御)
`detour_edge_scan` 命中统计后、置 `edge_valid=true` 前([detour.cpp:354](../../project/code/detour.cpp)):若命中均值落在中线**错误侧**超过带宽 `DETOUR_EDGE_WRONG_BAND`(dir=1 即 `hit_avg >= 中线 + band`;dir=2 反之),判 `edge_valid=false`(视为丢线,走 L2 缓漂),不把错误侧线当有效边线。
- 与 SCAN 诊断的 `wrong` 口径一致,`wrong` 高时本门生效。
- 防止咬错线正反馈,即使 P0/P1 偶发失手也有硬底。

---

## 4. 改动清单(按文件)

### detour.h
- 新增宏:
  - `DETOUR_CUTOUT_HEADING_SOFT`(起步 20.0°):航向阻尼软阈值,超此开始抑制同向打角。
  - `DETOUR_CUTOUT_HEADING_GAIN`(起步 0.03/度):超阈后每度衰减比例。
  - `DETOUR_CUTOUT_HEADING_FLOOR`(起步 0.2):衰减下限,保留最小打角避免完全失舵。
  - `DETOUR_EDGE_WRONG_BAND`(起步 8.0 列):P2 错误侧硬门带宽。

### detour.cpp
- `detour_differ`([detour.cpp:571](../../project/code/detour.cpp) return 前):P0 航向阻尼。
- `detour_edge_scan` guide_col([detour.cpp:312](../../project/code/detour.cpp)):P1 FORCE/PROBE 期改用 `detour_home_col()`。
- `detour_edge_scan` 置 valid 前([detour.cpp:354](../../project/code/detour.cpp)):P2 错误侧硬门。
- `detour_debug_print`:已有 hdg/differ/SCAN,无需加;可选打印阻尼后的 atten 便于标定。

### 消费端 — 无需改动
误差仍由 `detour_differ()` 出口输出。

---

## 5. 新增标定参数(实车)

| 宏 | 起步 | 调参方向 |
|----|------|---------|
| `DETOUR_CUTOUT_HEADING_SOFT` | 20.0° | 阻尼起效点。小了切出弧度不够(可能压障碍另一侧/绕不开),大了航向仍会冲高。看正常绕行 peak,取略高于它 |
| `DETOUR_CUTOUT_HEADING_GAIN` | 0.03 | 衰减陡度。大了航向一超阈打角骤降易画折线,小了抑制不住 |
| `DETOUR_CUTOUT_HEADING_FLOOR` | 0.2 | 最小保留打角。太小则完全失舵贴不住边,太大则抑制无效 |
| `DETOUR_EDGE_WRONG_BAND` | 8.0 列 | 错误侧硬门。小了正常切回(本车道线过中线)被误拒,大了拦不住错线 |

---

## 6. 验证顺序
1. **P0 先上**(单项治本):目标——切出/保持段 hdg 不再暴涨,稳在软阈值附近(如 ≤25°),`stray` 大概率保持 0(FORCE 不触发)。核对 `hdg/differ` 时序:hdg 到 20° 后 differ 明显被压。
2. **P1**:若 P0 后仍偶发 FORCE,观察 FORCE 期 SCAN 的 `guide/near/wrong`——guide 应锚在 home 附近,`wrong` 回落。
3. **P2**:极端场景硬底,观察 `wrong` 高时 edge_valid 是否被正确拒为丢线。
4. 全程核对 `[DETOUR]` + `[SCAN]`:hdg 不失控、wrong 归 0、退出回到 D_EXIT 附近(不再撞 force_exit)。

> 无法在此环境跑硬件,验证限于编译 + `ENABLE=0` 回归 + 逻辑走查;实车效果需标定。

---

## 7. 不做 / 风险
- 不改已标定里程/速度/PID/margin;不动符号(已证明正确)。
- **P0 风险**:阻尼过强则切出弧度不足,可能贴障碍太近或绕不开(压色块从"轨迹变形"变成"绕行不够")。缓解:SOFT 取略高于正常 peak,FLOOR 保留最小打角;先在直道障碍标定,再上弯道。
- **P0 与内环耦合**:differ 被压后,角速度环设定点变小,车转弯变缓;若 margin 未同步,可能贴边距离变化——上车观察 eff/edge 关系。
- **P2 弯道风险**:弯道本车道线可能正常越中线,`WRONG_BAND` 过小会误拒 → 起步宁大勿小,或仅在 `locked_once` 后启用。
- 根本局限:P0 是"航向软限幅",非闭环航向控制;极端几何仍靠护栏(FORCE/航向门)+ force_exit 里程兜底 + 出赛道停车保底。
- **保留观测**:`DETOUR_SCAN_DEBUG` 暂留开,标定期用于验证 wrong 归 0;稳定后置 0。
