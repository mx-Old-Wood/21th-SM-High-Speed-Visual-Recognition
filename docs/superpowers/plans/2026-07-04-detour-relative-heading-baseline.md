# 绕行架构修正:陀螺降级为"否决裁判" + 相对航向基准(兼容弯道/环岛/十字)

- 日期:2026-07-04
- 分支:Thread-mx
- 触发:直道绕行已成功、且不再跑旁道(陀螺层达成防跑偏目的),但弯道/环岛/十字仍压图片
- 背景澄清(来自项目负责人):原方案(纯 edge_scan+里程)致命伤=易误判→跑进旁道;陀螺正是为解决"跑旁道"引入且已见效。**陀螺层不能退**
- 前置:承接 [detour-context.md](../detour-context.md) 洞察#3(退出不能用陀螺积分/弯道无法区分绕行转与弯道转)。本轮**修正陀螺的角色**,不是删它
- 改动范围:仅 `detour.h` / `detour.cpp`;消费端零改动

---

## 1. 根本设计错误:陀螺被从"裁判"误用成了"司机"

原设计分工:**edge_scan 负责转向(天然跟弯)**,陀螺本意是**当裁判**——发现 edge_scan 咬错线、车要跑偏时喊停。

但过去几轮把陀螺做成了**主动打角的司机**(航向反馈 `differ -= corr`,[detour.cpp:587](../../project/code/detour.cpp))。于是两个司机抢方向盘:
- edge_scan:"跟着这条线转"(弯道上正确,天然跟弯)
- 航向反馈:"把航向拉回目标"(弯道上错误,弯道本就该转)

**弯道压图片的根源=这个抢夺**:航向反馈用满舵(实测 differ=-119)硬把车往回拽,压过 edge_scan 正常跟弯,车被拽回障碍侧→压图片。不是基准没调好,是**航向根本不该打方向盘**。

实车铁证:弯道 dir=2 右绕 `HOLD tgt=82 differ=-119.2`——基础跟线差仅 -14,航向项 -60 满舵淹没跟线。

---

## 2. 正确架构:三层各司其职

| 层 | 职责 | 手段 |
|----|------|------|
| **转向(司机)** | 跟线、跟弯 | edge_scan + 里程(原设计,天然跟弯) |
| **裁判(守门)** | 抓 edge_scan 咬错线/要跑偏 | 陀螺**净航向**(相对基准) |
| **裁判动作** | **否决错误的线**,不打方向 | 判线不可信→当丢线(保持/里程缓漂),而非 `differ -= corr` |

**核心改动:陀螺从"主动叠加打角"降级为"否决权"。**
- 弯道 edge_scan 正常跟弯不再被抢→**不压图片**
- edge_scan 真咬错线时净航向报警→否决错误线→**不跑旁道**(保住陀螺已达成的目的)

---

## 3. 为何仍需"相对基准"(裁判在弯道正确判案的前提)

裁判要判"车朝向是否异常",但弯道上车本就在转,绝对 `dr_heading`=赛道转角+绕行转角。不扣除赛道转角,裁判会把弯道正常转向误判成跑偏。

```
赛道应转角(预测) θ_track(d) = k_entry × d      // d=已走里程, k_entry=入口曲率(度/脉冲)
绕行净航向       head_net    = dr_heading − θ_track
```
- 直道:k_entry≈0→head_net≈dr_heading(退化,零风险)
- 弯道:θ_track 跟着赛道增长,head_net 只剩绕行动作→裁判判据干净

`k_entry` 在 SLOW_DOWN 段(障碍未遮挡、循迹干净)用 `yaw角速度/车速` 测出并入口快照。

---

## 4. 分层实现(观测优先,先证符号)

### P0(必做第一步)— 只观测,不改行为
加 `entry_curvature`/`detour_track_heading()`/`detour_net_heading()` + debug 打印 `ktrack net`,**反馈仍用旧 dr_heading、edge_scan 照旧**。跑直道+弯道核对:直道 ktrack≈0;弯道 ktrack 符号与 dr_heading 同向、量级合理。**曲率符号扣反会加倍恶化,必须先证。**

### P1(核心)— 停用航向主动打角
- 删/停用 [detour.cpp:587](../../project/code/detour.cpp) 的 `differ -= corr` 航向反馈段(转向全交回 edge_scan+里程+margin)。
- 直道退化验证:去掉反馈后直道是否仍稳(原方案直道本就靠 edge_scan,应无碍)。

### P2(核心)— 陀螺改为否决裁判
- 净航向异常(如 `|head_net| > DETOUR_NET_REJECT`)时,在 [detour.cpp:415](../../project/code/detour.cpp) 的 `edge_valid` 分支**否决本次咬线**:视作丢线,走 L2 保持/里程缓漂(不更新 target_col 到可疑列),而非接受错误线。
- 现有 FORCE/PROBE 护栏保留作为"否决后如何归位"的执行,但归位由 home+里程驱动,不由航向打角驱动。

### P3(可选)— 环岛特化
环岛曲率大且持续,外推误差累积。若环岛仍压图片,用 judge_island 入口标志给环岛单独的 k_entry 修正或更大否决阈值。P1/P2 验证后按需。

---

## 5. 改动清单

### detour.h
- `DetourCtrl` 新增 `float entry_curvature;`(构造初始化 0)。
- 新增宏:`DETOUR_CURV_FILTER_ALPHA`(0.3)、`DETOUR_CURV_MAX`(0.02 度/脉冲,标定)、`DETOUR_NET_REJECT`(净航向否决阈值,起步 25°,标定)。
- 停用(不删,留标定回退):`DETOUR_HEADING_TARGET/FB_GAIN/FB_MAX`(航向主动打角相关)。

### detour.cpp
- `detour_state_update` SLOW_DOWN 分支:维护最近赛道曲率低通(yaw角速度/车速)。
- SLOW_DOWN→DETOURING([detour.cpp:634](../../project/code/detour.cpp)):快照 entry_curvature。
- 新增 `detour_track_heading()`(=entry_curvature×encoder_dist)、`detour_net_heading()`(=dr_heading−track_heading)。
- P1:移除 [detour.cpp:587](../../project/code/detour.cpp) 航向反馈段。
- P2:[detour.cpp:415](../../project/code/detour.cpp) edge_valid 分支加净航向否决门。
- `dr_heading_peak`/`heading_suspect`/`heading_recovered`/`heading_abort`:统一改用 net_heading。
- `detour_debug_print`:增 `ktrack net`。

### 消费端 — 无需改动。

---

## 6. 标定参数

| 宏 | 起步 | 调参方向 |
|----|------|---------|
| 曲率符号 | — | **首要**:观测模式确认弯道 entry_curvature 与 dr_heading 同向 |
| `DETOUR_CURV_MAX` | 0.02 | 按最急弯 yaw/速度实测定 |
| `DETOUR_CURV_FILTER_ALPHA` | 0.3 | 大跟噪声,小则入口曲率滞后 |
| `DETOUR_NET_REJECT` | 25° | 否决阈值。小了正常绕行被误否决(绕不动),大了咬错线拦不住(跑旁道) |

---

## 7. 验证顺序
1. **P0 观测**:直道 ktrack≈0、弯道 ktrack 符号/量级对。**符号不对先修,勿进 P1。**
2. **P1 停反馈**:直道去反馈后仍稳(edge_scan 主导),弯道不再被满舵拽回(压图片应明显缓解)。
3. **P2 否决裁判**:弯道 edge_scan 正常跟弯;人为诱发咬错线时净航向触发否决、不跑旁道。
4. 弯道/环岛/十字各绕多次,确认既不压图片也不跑旁道。

> 无法跑硬件,验证限于编译+逻辑走查;实车需标定,曲率符号务必先观测核对。

---

## 8. 不做 / 风险
- 不改已标定里程/速度/PID/margin。
- **外推误差**:θ_track=k_entry×d 假设绕行期曲率≈入口曲率。绕行里程短(30cm)变化有限;偏差由否决阈值+force_exit 兜底。
- **符号错误**:扣反加倍恶化,P0 观测必先核对。
- **退化保证**:直道 k_entry≈0,自动退回 edge_scan+里程,不破坏已成功的直道与防跑偏。
- **P1 风险**:去掉航向主动打角后,若某场景 edge_scan 单独仍跟错,靠 P2 否决+里程兜底;不再有航向强拉(这正是要的——强拉是压图片主因)。
- 环岛累积误差留 P3。
