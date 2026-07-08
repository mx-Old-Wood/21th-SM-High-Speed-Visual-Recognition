# 绕行 FORCE 里程门 + 阻尼调强 + RETURN 防御网修复方案

- 日期:2026-07-04
- 分支:Thread-mx
- 触发:P0 航向阻尼上车后,新现象——同一地点时好时坏,有时绕行幅度太小压到障碍/图片,有时正常。SCAN 诊断显示切出段咬线正确(wrong=0)但 FORCE 在切出段就把车拽回
- 前置:承接 [2026-07-04-detour-cutout-heading-damp-fix.md](2026-07-04-detour-cutout-heading-damp-fix.md)(P0 已实现,P1/P2 暂缓)。本轮定位 P0 的副作用 + 决定 P1/P2 去留
- 改动范围:仅 `detour.h` / `detour.cpp`,不动已标定里程/速度/PID/margin;消费端零改动

---

## 1. 新现象与根因:FORCE 在切出段提前拽回

### 铁证(第三次 dir=1 左绕)
| 阶段 | dist | tgt | stray | hdg |
|---|---|---|---|---|
| CUT_OUT | 637 | **39.9** | 0 | -1.5 |
| CUT_OUT | 1276 | **105.1** | **2(FORCE)** | 48.7 |

dist=1276 **仍在切出段**(< D_OUT=2240,障碍未绕过),但 hdg 冲过 `DETOUR_STRAY_HEADING_ABORT(40°)` → `heading_abort` 触发 FORCE → target 被从 40 钉到 `home+overshoot≈103`(右侧) → **命令车切回原车道** → 障碍没绕过就被拽回 → **幅度不足,压障碍**。
第二次同样:CUT_OUT dist=1783 时 hdg=53、stray=2,也是切出段被 FORCE 拽回。

### 为什么时好时坏
FORCE 是否在切出段触发,取决于航向能否在切出段冲过 40°,而这对入口条件(进入角度/车速/位置)敏感,是**临界状态**:航向没过 40°→正常绕过;过了 40°→提前拽回压障碍。同一张图不同次入口微差就决定落哪边。

### 根本矛盾
`detour_heading_abort()`([detour.cpp:147](../../project/code/detour.cpp))**无任何里程门**,任意阶段 `|hdg|>40°` 即触发 FORCE。但**切出段本就需要大幅转向绕障,大航向是合法的**,FORCE 误判成串道提前拽回。`heading_abort` 与"合法切出"打架。
且切出段航向冲到 48~53°(历史正常绕行 HOLD 段仅 3.9°)本身偏大——P0 阻尼(SOFT=20°)没压住,车带角动量冲过 40°。

### 明确回答:不是里程不够
里程相位边界(D_OUT/D_BACK/D_EXIT)是固定脉冲距离,同一地点每次相同,不可能造成 run-to-run 差异。变的是航向 + FORCE 提前拽回。

---

## 2. P1/P2 去留结论:保留,降级为 RETURN 段防御网

最新日志(P0 已在)RETURN 段**仍咬错线**:
| 次 | RETURN | guide | near | wrong |
|---|---|---|---|---|
| 2 | dist=4547 | 98.0 | 79 **120** | 6/8 |
| 3 | dist=9837 | 127.0 | 78 **120** | **8/8** |

- 切出段"幅度不足"→ 本轮 P3(里程门)+ P0 调强解决。
- RETURN 段若真串道,FORCE 是正当防线(不能禁);FORCE 一启动就推右 target/guide → guide 污染 → 咬错误侧线(wrong=8/8)。**这条链只有 P1/P2 能堵**。
- 故 P1(guide 抗污染)、P2(方向门)保留,作为 RETURN 段 FORCE 启动后的防误咬底,成本低、纯防御。

---

## 3. 分层修复(本轮)

### P3 — heading_abort 加里程门(最高优先,直接消除压障碍)
`heading_abort` 触发 FORCE 仅在 RETURN 段(`dist >= DETOUR_D_BACK`)生效,与 `heading_suspect` 的 `dist<D_BACK` 门对齐:
- 切出/保持段大航向是合法绕障,**只靠 P0 阻尼限制转速,不靠 FORCE 拽回**。
- 实现:`detour_heading_abort()` 开头加 `if (detour.encoder_dist < DETOUR_D_BACK) return false;`。
- 两个调用点([detour.cpp:393](../../project/code/detour.cpp)、[detour.cpp:464](../../project/code/detour.cpp))自动受益,无需各自改。

### P0+ — 阻尼调强(切出航向根本到不了 40°)
切出段仍冲到 48~53° 偏大,P0 阻尼不够:
- `DETOUR_CUTOUT_HEADING_SOFT` 20°→**15°**(更早起效)。
- `DETOUR_CUTOUT_HEADING_GAIN` 0.03→**0.05**(衰减更陡)。
- 目标:切出航向峰值压在 30~35° 以内,本就到不了 ABORT(40°),与 P3 双保险。
- 注意与"幅度不足"的平衡:阻尼过强则切出弧度不够——SOFT 不宜再低于 15°,FLOOR(0.2)保留最小打角。

### P1 — guide 抗污染(RETURN 段防误咬)
`detour_edge_scan` 的 `guide_col`([detour.cpp:312](../../project/code/detour.cpp)):FORCE/PROBE 期(`stray_phase != STRAY_TRACK`)改用 `detour_home_col()`,不被 FORCE 推右的 target 带偏。TRACK 正常段仍用 target_col。

### P2 — edge_scan 咬线硬方向门(RETURN 段最终防线)
`detour_edge_scan` 置 `edge_valid=true` 前([detour.cpp:354](../../project/code/detour.cpp)):命中均值落在中线错误侧超 `DETOUR_EDGE_WRONG_BAND`(dir=1 即 `hit_avg >= 中线+band`;dir=2 反之)→ 判 `edge_valid=false`(视为丢线走 L2 缓漂)。仅在 `locked_once` 后启用,避免入口误拒。

---

## 4. 改动清单(按文件)

### detour.h
- 调参:`DETOUR_CUTOUT_HEADING_SOFT` 20.0→15.0;`DETOUR_CUTOUT_HEADING_GAIN` 0.03→0.05(P0+)。
- 新增:`DETOUR_EDGE_WRONG_BAND`(起步 8.0 列,P2)。

### detour.cpp
- `detour_heading_abort()`([detour.cpp:147](../../project/code/detour.cpp)):开头加 `dist < DETOUR_D_BACK → return false`(P3)。
- `detour_edge_scan` guide_col([detour.cpp:312](../../project/code/detour.cpp)):FORCE/PROBE 期改 `detour_home_col()`(P1)。
- `detour_edge_scan` 置 valid 前([detour.cpp:354](../../project/code/detour.cpp)):P2 错误侧硬门,`locked_once` 后启用。
- P0 阻尼段([detour.cpp:572](../../project/code/detour.cpp)):仅宏调参,代码不动。

### 消费端 — 无需改动。

---

## 5. 标定参数(实车)

| 宏 | 原→新 | 调参方向 |
|----|------|---------|
| `DETOUR_CUTOUT_HEADING_SOFT` | 20→15° | 阻尼起效点。再低则切出弧度不足压障碍;高则航向仍冲高 |
| `DETOUR_CUTOUT_HEADING_GAIN` | 0.03→0.05 | 衰减陡度。大了打角骤降画折线,小了压不住 |
| `DETOUR_EDGE_WRONG_BAND` | 8.0 列 | 错误侧硬门。小了正常切回(本车道线过中线)误拒,大了拦不住错线 |

---

## 6. 验证顺序
1. **P3 先上**(单项、最直接):切出段 FORCE 不再触发(CUT_OUT/HOLD 段 `stray` 恒 0),绕行幅度恢复,不再压障碍。核对:切出段即使 hdg>40,`stray` 仍为 0;FORCE 只在 RETURN 段出现。
2. **P0+ 调参**:切出 hdg 峰值压到 ≤35°,双保险。
3. **P1 + P2**:RETURN 段若仍进 FORCE,SCAN 的 `guide` 应锚 home、`wrong` 回落到 0;极端错线被硬门拒为丢线。
4. 全程核对 `[DETOUR]`+`[SCAN]`:切出不被拽回、幅度够、hdg 不失控、wrong 归 0、退出回 D_EXIT 附近。

> 无法跑硬件,验证限于编译 + `ENABLE=0` 回归 + 逻辑走查;实车效果需标定。

---

## 7. 不做 / 风险
- 不改已标定里程/速度/PID/margin;不动符号。
- **P3 风险**:切出段不再有 FORCE 兜底,若切出段真发散(非合法绕障),只能靠 P0 阻尼 + RETURN 段 FORCE 兜。缓解:P0+ 调强确保切出航向受控;RETURN 段 FORCE + force_exit 里程仍保底。
- **P0+ 风险**:阻尼过强→切出弧度不足(压障碍从"被拽回"变成"转不够")。缓解:SOFT 不低于 15°,先直道障碍标定再上弯道。
- **P2 弯道风险**:弯道本车道线可能正常越中线,BAND 过小误拒 → 仅 locked_once 后启用,起步宁大勿小。
- **保留观测**:`DETOUR_SCAN_DEBUG` 暂留开,标定期验证 wrong 归 0 与 FORCE 触发相位;稳定后置 0。
