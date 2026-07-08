# 绕行防跨道·外弯专项修复(单侧期望边线钳位 L1 + center_exit 中线约束)

- 日期:2026-07-02
- 分支:Thread-mx
- 触发:发卡弯**外弯**右绕(dir=2),绕出后直接冲进旁边赛道、无咬线趋向;之后或沿错误赛道跑、或跑到别道后停车
- 前置:白行程分割(`2026-07-detour-whiterun-scan.md`)已落地。本方案补两处**当时明确列为"未实现/待补"的兜底**:L1 半赛道宽钳位、center_exit 的真实中线约束
- 仅改 `detour.cpp` / `detour.h`;`detour_differ` / margin 分段 / 状态机主结构 **不动**

---

## 1. 根因(三段外弯日志坐实)

`START_MIDDLE_COLUMN=80`,`LEFT_BOUNDARY=32`,`RIGHT_BOUNDARY=128`。三段日志共同特征:

```
HOLD   dir=2 tgt=125.5 eff=113.5 ref=80 dev=1  differ=-40.7   ← 车还在本道(dev=1),但 target 已顶到右边界 128
HOLD   dir=2 tgt=124.4 eff=112.4 ref=80 dev=2  differ=-39.5
HOLD   dir=2 tgt=113.9 eff=101.9 ref=81 dev=16 differ=-26.2
RETURN dir=2 tgt=94.7  ref=62 dev=48 refdev=32.7 c=1          ← dev=48 明显在邻道,center_exit=1 仍触发退出
```

### Bug 1(主因)—— 挑段"错误侧惩罚"挡不住"同侧太远"的邻道段
- `detour_pick_lane_segment`([detour.cpp:156](../../project/code/detour.cpp)) 评分:
  `score = -|edge_col - guide_col| + width*WIDTH_GAIN - (错误侧 ? SIDE_PENALTY : 0)`
- 错误侧惩罚只在 `dir==2 && edge_col <= START_MIDDLE_COLUMN`(段落在中线左侧)时扣分。
- **发卡外弯右绕时,本道右线段和邻道段都在中线右侧(edge>80),都不扣惩罚**。邻道段 `right_col` 接近 128、又宽(width 加分),而 `guide_col=target_col` 已被前几帧拉到 120+ → `-|edge-guide|` 也小 → **邻道段评分最高被选中**。
- 结果 `target` 顶到 125,`differ` 恒 -40,车持续朝右冲进邻道。**dev=1 说明选错段发生在车还在本道时**,是挑段逻辑先错、车才被带出去。

> 白行程分割计划 §6 风险 A 已预警"段选错",并说明 L1 半赛道宽钳位是防跨道兜底——但 `half_track` / 钳位**从未实现**(代码仅有 `DETOUR_RUN_*` 宏,无 half_track)。本 Bug 正是这个洞。

### Bug 2(安全网失效)—— center_exit 只看 target,不看真实中线
- `center_exit`([detour.cpp:416](../../project/code/detour.cpp)):
  `dist>=D_EXIT && edge_valid && |target_col - 80| < DETOUR_RECOVER_DEVIATION*DETOUR_CENTER_EXIT_SCALE(=25)`
- 日志 `tgt=94.7` → `|94.7-80|=14.7 < 25` **成立** → 累积 rec 到阈值退出。
- 但此时 `dev=48`(far 行真实中线离图像中心 48 列),车**明显不在赛道中央**、骑在邻道边上。
- center_exit **只看咬到的边线列 target_col,不看 deviation**,无法区分"回到本道中心"和"骑邻道边上而 target 恰好接近中心列"。于是在错误赛道上"宣告成功"退出。

### Bug 3(潜伏,同源)—— detour_in_recover_phase 用写死基准 80 判"接近中线"
- `detour_in_recover_phase`([detour.cpp:18-21](../../project/code/detour.cpp)):
  `center_bias = (dir==1) ? (target - 80) : (80 - target); return center_bias >= -RECOVER_CENTER_BAND;`
- 它决定"是否提前进入切回搜索/兜底"。按 dir 取向是对称的,但**基准写死 80**。
- 外弯里真实中线(ref)漂到 90/70,车贴外线时 `target` 远离 80 → `center_bias` 偏负 → **延迟进入 recover 段**。危害弱于 Bug1/2(只影响切回时机,不直接跨道),但**病根完全相同**。

> **三处同源病根**:凡判断"边线/目标相对赛道中央的位置",都该用**动态 `ref_mid_col`**,而非写死的 `START_MIDDLE_COLUMN(80)`。直道两者相等所以早期不暴露,一进外弯 ref 漂移就出问题。Bug1 的 `SIDE_PENALTY`(边界 80)、Bug2 的 `center_exit`(基准 80)、Bug3 的 `center_bias`(基准 80)是**同一个普适性缺陷的三个实例**。本方案按阶段逐一替换,而非一次改完。

---

## 2. 修复方案

### L1 — 方向感知的单侧期望边线钳位(主修,根治 Bug 1;对四种外绕组合对称)

**思路**:绕行只咬**单侧**边线(dir=1 咬左线、dir=2 咬右线),该边线应位于"本道中线朝绕行侧偏半个赛道宽"处。把这个**期望边线列**算出来,钳位候选段的贴边端点必须落在它附近,否则判邻道否决。

**为什么不用"以 ref 为心的对称距离窗"**:`|edge - ref| > half+slack` 是个双侧对称窗,会**同时放行对侧段**(右绕时也放行左线段),仅靠"错误侧惩罚"压制;而弯道里 `ref` 漂移会让对称窗与错误侧判据(基准 80)错位,松紧在两侧不一致。改用**单侧期望边线**:窗只开在该咬的那一侧,dir 对称、判据唯一,普适性更好、更紧。

#### (a) 入口快照 half_track
- 进入 DETOURING 那帧(障碍前双边线通常齐,日志入口 `both=1`),在现有快照处([detour.cpp:373-378](../../project/code/detour.cpp),紧接 `entry_mid_col` 赋值后)加:
  ```
  if (verge.left[far].flag==1 && verge.right[far].flag==1
      && verge.right[far].column > verge.left[far].column)
      half_track = (verge.right[far].column - verge.left[far].column) / 2.0f;
  else
      half_track = DETOUR_ENTRY_HALF_WIDTH;   // 退化默认(已有宏,28)
  // 合理性钳位,防异常宽/窄
  half_track = limit_value(half_track, DETOUR_HALF_TRACK_MAX, DETOUR_HALF_TRACK_MIN);
  ```
  `far` = `angle_line.far`。取值范围日志实测赛道宽 ≈ `108-58=50` → half_track≈25。

#### (b) 挑段钳位(核心,方向感知)
- `detour_pick_lane_segment` 内,对每个候选段的 `edge_col`(dir=1 取 `left_col`、dir=2 取 `right_col`),在评分前:
  ```
  float ref_mid = (detour.ref_mid_col > 0) ? detour.ref_mid_col : START_MIDDLE_COLUMN;
  // 期望贴边线列:本道中线朝绕行侧偏半个赛道宽
  float expected_edge = (dir == 1) ? (ref_mid - detour.half_track)   // 左绕咬左线,在 ref 左侧
                                   : (ref_mid + detour.half_track);  // 右绕咬右线,在 ref 右侧
  if (fabsf((float)edge_col - expected_edge) > DETOUR_LANE_SLACK)
      continue;   // 偏离期望边线超余量 → 判邻道/障碍/对侧,否决该段(不参与评分)
  ```
- **窗只开在该咬的一侧**:右绕的窗中心是 `ref+half`,左绕是 `ref-half`。对侧段(右绕时的左线)离期望边线约一个整赛道宽,自然被否决,不再需要"错误侧惩罚"兜底。
- 发卡外弯右绕:`ref≈80`、`half≈25` → `expected_edge≈105`。本道右线段 `edge≈105`,`|105-105|≈0 < slack` → 保留;邻道段 `edge≈125`,`|125-105|=20`,若 `slack=12` → 否决。
- 发卡外弯左绕(对称):`expected_edge≈55`。本道左线段 `edge≈55` 保留;邻道段 `edge≈35`,`|35-55|=20 > slack` → 否决。
- **中心用 `ref_mid_col` 而非 target_col**:target 已被带偏,用它当中心会把窗一起拖到邻道;`ref_mid_col` 由入口中线 + 切回缓漂维护,是可信的"本道中线估计"。

#### (c) 全段被否决时的处理
- 若某帧所有段都被钳位否决(count>0 但全 continue),`detour_pick_lane_segment` 返回 false → 该行无效 → 走 `detour_differ` 丢线分支(保持/缓漂)。
- 这是**期望行为**:宁可短暂丢线靠里程前馈,也不咬邻道。连续丢线由 `lost_count` / PRELOCK 晋级 / force_exit 兜底。

#### (d) 首帧/切出段 expected_edge 的可靠性
- expected_edge 依赖 `ref_mid_col`。切出/保持段(`dist<D_BACK`)`ref_mid_col` = 入口中线 `entry_mid_col`(快照锁定,不漂),稳定可用。
- 切回段 `ref_mid_col` 随可见中线缓漂(白行程方案已实现),expected_edge 跟着内移,与"本车段展宽端点内移回中"一致,不冲突。
- 首帧 target 未建立时,评分主项(`-|edge-guide|`)的 guide 退化为入口种子,但**钳位判据不依赖 guide、只依赖 ref+half**,故首帧钳位依然有效。

### L2 — center_exit 加真实中线约束(安全网,根治 Bug 2)

- [detour.cpp:416-419](../../project/code/detour.cpp) center_exit 增加 `deviation` 项:
  ```
  bool center_exit = (encoder_dist >= DETOUR_D_EXIT
                      && edge_valid
                      && fabs(target_col - START_MIDDLE_COLUMN) < DETOUR_RECOVER_DEVIATION*DETOUR_CENTER_EXIT_SCALE
                      && deviation < DETOUR_RECOVER_DEVIATION*DETOUR_CENTER_EXIT_SCALE);   // 新增:真实中线也须接近中心
  ```
  `deviation` 已在同作用域算好([detour.cpp:406](../../project/code/detour.cpp) 附近,`= |START_MIDDLE_COLUMN - center.middle[far].column|`)。
- 效果:日志 `dev=48` 时 `48 < 25` 不成立 → center_exit=0,不会在邻道上误退出。车要么靠正确回中后再退,要么走 force_exit(不停车)交还。
- **同步改 `detour_debug_print` 里的 center_exit 计算([detour.cpp:539](../../project/code/detour.cpp))**,保持日志与实际判据一致。

### L3 — detour_in_recover_phase 的 center_bias 改用 ref 基准(收尾,根治 Bug 3)

- [detour.cpp:18-21](../../project/code/detour.cpp) center_bias 的基准 `START_MIDDLE_COLUMN` 改为动态 `ref_mid_col`:
  ```
  float ref_mid = (detour.ref_mid_col > 0) ? detour.ref_mid_col : START_MIDDLE_COLUMN;
  float center_bias = (detour.dir == 1) ? (detour.target_col - ref_mid)
                                        : (ref_mid - detour.target_col);
  return center_bias >= -DETOUR_RECOVER_CENTER_BAND;
  ```
- 效果:外弯里"target 相对本道中线的位置"用漂移后的 ref 衡量,进入 recover 的时机不再被 ref 漂移拖后。
- **放到最后阶段**:它改的是 recover **进入时机**,影响面比 L1/L2 大(牵动切回搜索、丢线缓漂何时启动)。必须在 L1/L2 已稳、能干净判断"是否只由这条引入新问题"时再动。

---

## 2.5 普适性验证(四种外绕组合 + 其他相似场景)

本方案不是只补"发卡外弯右绕"这一个日志,而是对**所有单侧咬线的绕行场景**成立。逐一验证对称性:

### 四种"外弯/外道"组合(dir × 弯向)
钳位判据 `|edge - expected_edge| > slack`,`expected_edge = ref ± half`,随 dir 自动对称:

| 场景 | dir | expected_edge | 本道贴边线 | 邻道段 | 是否否决邻道 |
|------|-----|---------------|-----------|--------|-------------|
| 发卡外弯右绕(当前日志) | 2 | `ref+half`≈105 | ≈105 保留 | ≈125,偏差20 | ✓ 否决 |
| **发卡外弯左绕** | 1 | `ref-half`≈55 | ≈55 保留 | ≈35,偏差20 | ✓ 否决 |
| 十字外道右绕 | 2 | `ref+half` | 右线保留 | 更右,偏差≈整道宽 | ✓ 否决 |
| 十字外道左绕 | 1 | `ref-half` | 左线保留 | 更左,偏差≈整道宽 | ✓ 否决 |

结论:判据只随 `dir` 决定 `±`,左右完全对称,**无需为左绕单独加逻辑**。

### 其他相似场景(不属外弯,但共享同一机制)
- **内弯绕行**:内弯本道边离 ref 更近(偏差 < half),期望边线 `ref±half` 仍是本道边,钳位不误杀;邻道更远,仍否决。已覆盖。
- **直道绕行**:`ref≈80` 不漂,`expected_edge = 80±half` 就是本道左/右线标准位置,钳位最紧、最稳。
- **环岛外侧绕行**:同外弯机制,ref 由切回缓漂维护,expected_edge 跟随,适用。
- **切回段回中**:`ref_mid_col` 内移 → expected_edge 内移 → 允许的边线位置跟着回中,与白行程"本车段展宽端点内移"一致,不冲突。

### center_exit(L2)的对称性
`deviation`(真实中线偏差)与 `|target_col - START_MIDDLE_COLUMN|` 都是**绝对值、与 dir 无关**,天然对左右绕对称。无需额外处理。

> 普适性来源:钳位中心 `expected_edge = ref ± half` 由**绕行方向 dir** 决定符号、由**运行时量到的 half_track** 决定幅度、由**动态 ref_mid_col** 决定位置。三者都不写死方向,故对所有单侧咬线场景一致成立。

---

## 3. 改动清单(按文件)

### detour.h
- `DetourCtrl` 新增字段:`float half_track;`(进入 DETOURING 快照;构造函数初始化为 `DETOUR_ENTRY_HALF_WIDTH` 或 0)。
- 新增宏:
  - `DETOUR_LANE_SLACK (12)` — 期望边线容差半径(单侧钳位窗半宽,列)。
  - `DETOUR_HALF_TRACK_MIN (14.0f)` / `DETOUR_HALF_TRACK_MAX (40.0f)` — half_track 合理性钳位,防入口量测异常。

### detour.cpp
- 进入 DETOURING 快照处([detour.cpp:373-378](../../project/code/detour.cpp)):加 half_track 快照(§2-L1-a)。
- `detour_pick_lane_segment`([detour.cpp:156](../../project/code/detour.cpp)):
  - 取 `ref_mid_col`(可直接读全局 `detour.ref_mid_col`,与现有 `detour_hit_matches_direction` 一致)与 `detour.half_track`;
  - 每段评分前算 `expected_edge = ref ± half`(按 dir),加单侧钳位 `continue`(§2-L1-b);
  - 钳位覆盖了"错误侧惩罚"的功能(对侧段离 expected_edge 约整道宽,自然否决),`SIDE_PENALTY` 可保留为冗余或后续清理。
- `detour_state_update` center_exit([detour.cpp:416](../../project/code/detour.cpp)):加 deviation 项(§2-L2)。
- `detour_debug_print` center_exit([detour.cpp:539](../../project/code/detour.cpp)):同步加 deviation 项。
- `detour_in_recover_phase`([detour.cpp:18-21](../../project/code/detour.cpp)):center_bias 基准由 `START_MIDDLE_COLUMN` 改 `ref_mid_col`(§2-L3)。
- (可选)`DETOUR_SCAN` 日志补打 `half_track`、`expected_edge` 与每段 `|edge-expected_edge|`,便于标定 slack。

### 不动
- `detour_differ`、margin 分段、退出三通路结构、force 不停车、PRELOCK 晋级、ref 缓漂、白行程切分 `detour_scan_row_runs`。

---

## 4. 新增标定参数(实车)
- `DETOUR_LANE_SLACK`(12 起步):**期望边线的容差半径**(单侧钳位窗半宽)。含义变了——不再是"半赛道宽之外的余量",而是"候选段贴边端点相对 `ref±half` 的允许偏差"。
  - **小了**:弯道里期望边线抖动 / half_track 量测误差会误否决本道边 → 丢线。
  - **大了**:窗过宽,邻道段(离期望边线约一个整赛道宽)本不会进,但障碍缝残白可能进。
  - 标定基准:`slack` 需 > 弯道里本道边相对 `ref±half` 的最大抖动,且 `slack < (整赛道宽 - 少量)`,确保邻道段(距期望边线≈整赛道宽)必被否决。
- `DETOUR_HALF_TRACK_MIN/MAX`(14/40):入口量测异常时的兜底范围。
- half_track 本身运行时量,不手标;但需确认入口首帧 `both=1` 稳定(日志三段入口 both 均=1,可靠)。

---

## 5. 分阶段执行(每阶段独立上车验证,确认无回归再进下一阶段)

> 三处修复(L1/L2/L3)虽同源,但**影响面递增**:L1 改选段、L2 改退出判据、L3 改 recover 进入时机。分阶段的目的:每次只引入一个变量,一旦出现新问题能立刻归因到刚改的那条,而非在三处混合改动里排查。**每阶段之间必须实车验证 + 确认无回归,才进下一阶段。**

### 阶段 1 — L1 单侧期望边线钳位(主修,先止血)
- 改动:half_track 快照 + `detour_pick_lane_segment` 单侧钳位 + 新宏/字段。**不动** center_exit、不动 recover_phase。
- 上车验证:
  - 发卡外弯**右**绕:`tgt` 不再顶到 113~125,稳定在本道右线(≈`ref+half`≈105);
  - 发卡外弯**左**绕:`tgt` 稳定在本道左线(≈`ref-half`≈55),不掉到邻道(≈35);
  - 邻道段被钳位否决(日志 `expected_edge` 与被选段 `edge` 一致);`differ` 不再恒 ±40。
- 无回归确认:直道左/右绕、发卡内弯、十字内外弯、环岛外侧——本道边未被误杀丢线。
- 判据:跨道现象消失,且无新增丢线 → 进阶段 2。若误杀本道边 → 调 `DETOUR_LANE_SLACK` 直到稳,再进。

### 阶段 2 — L2 center_exit 加 deviation 约束(安全网)
- 前提:阶段 1 已稳。改动仅 center_exit(state_update + debug_print 两处),其余不动。
- 上车验证:构造/复现选错段的残余场景,确认 `dev` 大时 center_exit=0、不再在邻道上误退出。
- 无回归确认:正常场景退出仍能触发(normal/relaxed/center 至少一条),不出现"该退不退、绕到 force_exit"的新卡顿。
- 判据:误退出消失,且正常退出时机未明显推后 → 进阶段 3。若正常退出变难 → 复核 `DETOUR_CENTER_EXIT_SCALE`,或接受由 force_exit(不停车)兜底。

### 阶段 3 — L3 recover_phase center_bias 改 ref 基准(收尾)
- 前提:阶段 1、2 均稳。改动仅 `detour_in_recover_phase` 一处。
- 上车验证:外弯绕行,确认进入切回搜索的时机不再被 ref 漂移拖后(切回启动更跟手)。
- 无回归确认(重点,因影响面最大):
  - 直道绕行 recover 进入时机与改前一致(ref≈80 时 center_bias 等价,应无变化);
  - 切回段丢线缓漂、PRELOCK 晋级的触发不被这条改动扰动;
  - 不出现"过早/过晚进 recover"导致的切回抖动或提前退出。
- 判据:外弯切回更跟手且无上述回归 → 三阶段完成。若引入切回抖动 → 单独回退 L3(L1/L2 保留),说明该处需更保守方案。

> 各阶段可独立回退:L1 在 `detour_pick_lane_segment`、L2 在 center_exit、L3 在 recover_phase,互不耦合。任一阶段出新问题,回退该阶段不影响已验证的前序阶段。

---

## 6. 不做 / 风险
- 不改已标定的里程/速度/PID/退出里程数值。
- L1 风险(核心权衡):钳位中心 `expected_edge = ref ± half`,幅度依赖 half_track、位置依赖 ref。slack 太小会误杀弯道抖动中的本道边导致丢线,太大放邻道进来。**两道最小间距 15cm** 是安全裕度来源:邻道段离 expected_edge 约一个整赛道宽(≈`2*half`≈50 列),只要 `slack < 一个赛道宽 - 少量`,邻道段必被否决。需实车确认镜头下"整赛道宽对应列数" ≫ `slack`。
- L1 风险 B:入口 `both` 偶发不齐 → half_track 退化为默认 28,略大于实测 25,expected_edge 略偏外,钳位偏松但不跨道,可接受。
- L1 风险 C(ref 依赖):expected_edge 依赖 `ref_mid_col` 准确。切出段 ref=入口中线(锁定可靠);切回段 ref 缓漂,若缓漂滞后于实际回中,expected_edge 会滞后 → 本道边可能瞬时落在窗边缘。缓解:slack 覆盖缓漂滞后量;或确认 `DETOUR_REF_DRIFT` 缓漂速率足够跟手。
- L2 风险:加 deviation 约束后,弯道里 deviation 天然偏大,可能让 center_exit 更难触发 → 更多依赖 relaxed_exit / force_exit。但 force_exit 已不停车,退出仍有通路,不会卡死。
- L3 风险(影响面最大,故置末阶段):改的是 recover **进入时机**,牵动切回搜索、丢线缓漂、扫描窗展开的启动点。直道 ref≈80 时与改前等价、应无变化;但外弯若 ref 缓漂不准,进入时机会随之偏。单独成阶段、可独立回退,正是为隔离这条的影响。
- 与白行程分割协同:L1 钳位作用在 `detour_pick_lane_segment` 选段阶段,用**单侧期望边线**替代/覆盖了"错误侧惩罚"的方向约束功能(并从距离维度收紧),不改白行程切分本身;`detour_hit_matches_direction` 与 `SIDE_PENALTY` 均可保留为冗余保险或后续清理(功能被 L1 覆盖)。
