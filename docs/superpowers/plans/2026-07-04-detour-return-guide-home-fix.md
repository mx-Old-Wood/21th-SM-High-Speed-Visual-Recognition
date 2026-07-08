# 绕行 RETURN 段 guide 朝 home 修复方案(根治咬错线) + 废弃 P2

- 日期:2026-07-04
- 分支:Thread-mx
- 触发:当前代码(P3 已在)实车仍出赛道。SCAN 诊断坐实新失败模式:RETURN 段 edge_scan 咬到**最左赛道边界(col 33)**,而正确回归线(col 82)就在候选里没被选
- 前置:承接 [2026-07-04-detour-abort-gate-and-defense-fix.md](2026-07-04-detour-abort-gate-and-defense-fix.md)。本轮**废弃该文 P2**(已证有害),**重写 P1**
- 改动范围:仅 `detour.cpp`(guide_col 计算);消费端零改动

---

## 1. 失败日志(当前代码 P3 已在)

dir=1 左绕,坐标基准 COL=160、中线=80、左边界=33。

| 阶段 | dist | tgt | differ | hdg | peak | stray | SCAN(segN/hit/wrong/near) |
|---|---|---|---|---|---|---|---|
| CUT_OUT | 2061 | 46.2 | +37.9 | 24.3 | 24.3 | 0 | 1 / [45] / 0/8 / 45 |
| RETURN | 5125 | **47.4** | **+17.2** | 38.1 | 40.8 | 0 | **2** / [33] / 0/8 / **33 82** |
| RETURN | 10185 | 114 | -54.9 | 51.8 | 40.8 | 2 | 1 / [33] / 0/8 / 33 |
| abort OVERRUN | 10561 | — | — | — | — | — | dev=16 |

铁证(RETURN 5125):`near=33 82` 有两个候选段——col 33(最左赛道边界)和 col 82(原车道左线,随车回归出现在中线附近)。edge_scan 选了 **33**。

---

## 2. 根因:guide_col 正反馈,RETURN 段选段偏向"车现在的位置"而非"该回去的位置"

`detour_edge_scan` 选段评分 `-|edge_col - guide_col|`([detour.cpp:265](../../project/code/detour.cpp)),`guide_col = detour.target_col`([detour.cpp:312](../../project/code/detour.cpp))。
RETURN 5125:guide≈55(=滞后的 target,切出时左线位置)。到 33 距离 22,到 82 距离 27 → **选 33(更近)**。
于是死咬最左边界 → `differ=+17 持续左打` → hdg 38→51 爬升 → 冲出赛道。**正确的 col 82 明明在候选里,只因 guide 偏左没选中。**

矛盾本质:guide = 滞后 target("我在哪") → RETURN 段该回归时,却把选段拉向车当前偏左的位置,锁死最左边界,回不来。

---

## 3. 废弃原 P2(错误侧硬门):无效且有害

- RETURN 5125 咬 col 33 时 `wrong=0/8`——col 33 在中线左侧,按"错误侧"定义算"正确侧"。**wrong 指标对"咬边界线"完全无效**。
- HOLD/RETURN 段车偏左时,原车道左线**本就该**出现在中线右侧(正常几何,历史正常绕行日志 wrong=8/8 仍成功)。硬门会**误拒正常回归线**,破坏所有绕行。
- 结论:P2 两头不讨好,删除。

---

## 4. 修复:重写 P1 — RETURN 段 guide_col 朝 home 拉

`detour_edge_scan` 的 guide_col([detour.cpp:312](../../project/code/detour.cpp)):RETURN 段(`dist >= DETOUR_D_BACK`)guide 不用滞后 target,改为**朝 home_col 拉**("该回哪去"),让选段优先命中回归线。
- 效果:RETURN 5125 时 guide→home(84)附近 → col 82(距 84 差 2)碾压 col 33(距 84 差 51)被选中 → target 爬到 82 → differ 翻负 → 车自然回归。**根本不需护栏介入,hdg 也不会失控。**
- **关键**:必须在 TRACK 态(stray=0)就生效(咬错线发生在 stray=0 的正常 RETURN),不能像旧 P1 只在 FORCE/PROBE 改 guide。

实现(guide_col 计算处):
```c
float guide_col;
if (detour.target_col > 0.0f)
    guide_col = detour.target_col;
else
    guide_col = detour_entry_seed_from_track(dir);

#if DETOUR_STRAY_ENABLE == 1
// RETURN 段:guide 朝 home 拉,使选段优先命中回归线而非最左边界
if (detour.locked_once && detour.encoder_dist >= DETOUR_D_BACK)
{
    float home = detour_home_col();
    guide_col = guide_col + DETOUR_RETURN_GUIDE_ALPHA * (home - guide_col);
}
#endif
```
`DETOUR_RETURN_GUIDE_ALPHA`(起步 0.6):guide 向 home 靠拢比例。1.0=完全用 home,0=完全用 target。取 0.6 兼顾"偏向回归"与"仍参考当前线连续性"。

---

## 5. 改动清单

### detour.h
- 新增:`DETOUR_RETURN_GUIDE_ALPHA`(起步 0.6)。
- **删除**上一版计划拟加的 `DETOUR_EDGE_WRONG_BAND`(P2 废弃,不再引入)。

### detour.cpp
- `detour_edge_scan` guide_col([detour.cpp:312](../../project/code/detour.cpp)):P1 新版,RETURN 段 guide 朝 home 拉。
- **不做** P2 硬门。

### 消费端 — 无需改动。

---

## 6. 标定参数

| 宏 | 起步 | 调参方向 |
|----|------|---------|
| `DETOUR_RETURN_GUIDE_ALPHA` | 0.6 | 大了(→1)强制选最靠 home 的线,回归快但可能跳过近端真实边线;小了(→0)退化回原 bug。先 0.6,若仍咬边界线调到 0.8 |

---

## 7. 验证顺序
1. **P1 新版单上**:RETURN 段 SCAN 应选中靠 home 的候选(near 里靠 82 而非 33),tgt 顺利爬向 home,differ 及时翻负,hdg 不再爬升,`stray` 保持 0(护栏不需介入)。
2. 若仍偶发咬边界:调大 `RETURN_GUIDE_ALPHA`。
3. 全程核对 `[SCAN]`:RETURN 段 hit 应落在回归线(接近 home)而非边界(33)。

> 无法跑硬件,验证限于编译 + 逻辑走查;实车效果需标定。

---

## 8. 次要观察项(本轮不改)
- **护栏迟滞**:RETURN 5125 时 suspect 条件已满足,但 FORCE 拖到 dist≈10000 才接管(太晚)。若 P1 修好选线、根本不咬错线,此迟滞不重要。暂列观察,不动。
- 若 P1 后 hdg 仍偏高,再回到上一版计划的 P0+(阻尼调强 SOFT 20→15、GAIN 0.03→0.05)。

---

## 9. 不做 / 风险
- 不改已标定里程/速度/PID/margin。
- **P1 风险**:guide 朝 home 拉过强,可能在近端真有本车道边线(非边界)时跳过它选更靠 home 的线 → ALPHA 起步 0.6 不满档,保留部分当前线参考。
- 仅 RETURN 段(dist≥D_BACK)生效,CUT_OUT/HOLD 段 guide 仍用 target,不影响切出咬线。
- 根本局限:若 RETURN 段候选里根本没有靠 home 的回归线(本车道线完全缺失),guide 朝 home 拉也无线可选 → 仍走 L2 缓漂 + 护栏 + force_exit 兜底。
