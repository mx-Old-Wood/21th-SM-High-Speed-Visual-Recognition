# 施工任务书:绕行阶段 C —— 保持段"过头抑制闸"(首个改控制的阶段)

> 给执行 agent 的独立施工说明。按本文施工即可,无需了解历史对话。**这是第一个真正修改控制行为的阶段**,红线格外严格,闸必须能一键关闭回退。完成后**停止**,由验收方检查。

## 0. 背景(必读)

LoongArch 智能车竞赛固件,视觉循迹,遇赛道中央障碍(约17cm)绕行。逻辑在 `project/code/detour.cpp`/`detour.h`。绕行状态机 NORMAL→SLOW_DOWN→DETOURING→NORMAL;DETOURING 按里程分段:
- CUT_OUT 切出段:`dist < DETOUR_D_OUT`
- HOLD 保持段:`DETOUR_D_OUT ≤ dist < DETOUR_D_BACK`
- RETURN 切回段:`dist ≥ DETOUR_D_BACK`

**已用实车数据锁定的病根**:绕行"冲出赛道"是因为——切出后,车体航向 `detour.dr_heading` 在**保持段持续朝同一方向累积、冲到 68~71° 且不回落**,车"转过头冲向障碍外侧",最终冲出赛道。对比:绕行成功时该段航向峰值通常更低或会回落。切出段(CUT_OUT)早期航向还不高,**不是问题所在**(切出该转,限它会导致横向拉不开、压图片)。

**本阶段目标**:加一个"过头抑制闸"——**仅在保持/切回段、航向已高位且仍在继续同向增大时**,抑制"继续同向转"的转向量,让车停止继续外转、走平,等航向回落。**只抑制,不反向打角**(反向猛打在弯道会导致呆板/拽回,是已废弃的老路,严禁)。目标把该段航向峰值从 ~70° 压到 ~45°,拉开安全裕度。

## 1. 关键量与符号约定

- `detour.encoder_dist`(int32):绕行里程,进入 DETOURING 清零。
- `detour.dr_heading`(float):进入 DETOURING 后从 0 积分的车体航向(度),已在 `detour_dead_reckon_update` 维护。**注意:符号随左右绕而不同,不要假设正负,用下述"同向"相对判据。**
- **转向误差 differ 的符号**(见 `detour_differ` 末尾,约 570 行):`differ = START_MIDDLE_COLUMN - effective_target`。
  - `dir==1` 左绕:target 偏小 → differ 通常 >0,differ 越正=越往左转。
  - `dir==2` 右绕:target 偏大 → differ 通常 <0,differ 越负=越往右转。
- **切出方向**:dir==1 左绕时车持续左转,dr_heading 朝某固定方向单调增大;dir==2 反向。切出/保持段的"过头"= dr_heading 绝对值持续变大。

## 2. "闸"的设计(软压,渐进)

### 2.1 触发条件(三者同时满足才踩闸)

```
1) 已切出到位:  detour.encoder_dist >= DETOUR_D_OUT        // 只在 HOLD/RETURN 段, 切出段绝不踩闸
2) 航向高位:    fabsf(detour.dr_heading) > DETOUR_BRAKE_HEADING     // 新宏, 起步 45.0
3) 仍在同向增大: dr_heading 与其变化率同号(航向还在往过头方向继续涨,不是已在回落)
```

**条件3(同向增大)的实现**:需要一个航向变化率。可复用/参考阶段 A2 已算的 `hdg_rate`(切出诊断里的航向里程微分),或在本函数内用"当前 dr_heading - 上一帧 dr_heading"得到帧间增量 `dhead`。判据:
```
bool still_turning_out = (detour.dr_heading * dhead > 0.0f);   // 航向与其增量同号 = 绝对值在变大
```
维护一个 `static float last_heading`(或结构体字段)存上一帧 dr_heading;进入 DETOURING 时清零。**注意 detour_differ 每图像帧调一次,dhead 用帧间差即可。**

### 2.2 抑制动作(软压,只压同向,不反打)

踩闸时,对 differ 中"继续同向转"的分量做**渐进衰减**:超过阈值越多,衰减越强,但保留一部分(不清零、更不反号)。

```c
#if DETOUR_OVERSHOOT_BRAKE == 1
if (detour.encoder_dist >= DETOUR_D_OUT)
{
    float dhead = detour.dr_heading - last_heading;
    bool still_turning_out = (detour.dr_heading * dhead > 0.0f);
    float over = fabsf(detour.dr_heading) - DETOUR_BRAKE_HEADING;
    if (over > 0.0f && still_turning_out)
    {
        // 判断 differ 是否是"继续同向转"方向:
        //   dir==1 左绕过头(dr_heading 朝左增大)时,differ>0 是继续左转 → 需压
        //   dir==2 右绕过头时,differ<0 是继续右转 → 需压
        bool differ_is_outward =
            (detour.dir == 1 && differ > 0.0f) || (detour.dir == 2 && differ < 0.0f);
        if (differ_is_outward)
        {
            float atten = 1.0f - over * DETOUR_BRAKE_GAIN;      // 线性衰减
            if (atten < DETOUR_BRAKE_FLOOR) atten = DETOUR_BRAKE_FLOOR;  // 保留下限,不清零
            differ *= atten;
        }
    }
}
last_heading = detour.dr_heading;   // 注意:即使没踩闸也要更新,放在合适位置保证每帧更新
#endif
```

- **只衰减 outward 方向的 differ**;若 differ 已是回正方向(differ 符号相反),不干预(让它自由回正)。
- **绝不反号**:atten 有下限 `DETOUR_BRAKE_FLOOR`(>0),differ 最多被压小,不会变成反向。
- 航向开始回落(`still_turning_out` 为假)→ 不衰减,自然松闸。

### 2.3 落点

在 `detour_differ()` 计算出 `differ`(约 570 行 `float differ = ...`)之后、`return differ` 之前插入上述逻辑。**不要改 differ 之前的任何计算(margin/effective_target/target_col/edge_scan 全不动)。**

## 3. 新增宏(detour.h,只加这几个)

```c
#define DETOUR_OVERSHOOT_BRAKE   (1)      // 1=启用过头抑制闸, 0=编译期完全排除(一键回退)
#define DETOUR_BRAKE_HEADING     (45.0f)  // 触发阈值:保持/切回段航向绝对值超此且仍同向增大才抑制
#define DETOUR_BRAKE_GAIN        (0.02f)  // 软压增益:超阈每度衰减比例(起步温和)
#define DETOUR_BRAKE_FLOOR       (0.3f)   // 衰减下限:同向 differ 最多压到原值的 30%, 不清零/不反向
```

`last_heading` 若用结构体字段则在 `DetourCtrl` 加 `float brake_last_heading;` 并在进入 DETOURING 及构造时清零;若用函数内 `static` 则进入 DETOURING 时需有清零手段(优先用结构体字段,避免跨绕行残留)。

## 4. 诊断打印(便于验收判断闸是否正确触发)

在 `detour_debug_print` 的 200ms 节流块内增打印(或并入现有 [DETOUR] 行):
```
[BRAKE] on=%d hdg=%.1f dhead=%.2f over=%.1f outward=%d atten=%.2f differ_raw=%.1f differ_out=%.1f
```
(on=本帧是否踩闸;differ_raw=衰减前;differ_out=衰减后)。用 `#if DETOUR_OVERSHOOT_BRAKE==1` 包裹。

## 5. 绝对不要做(红线)

1. **闸之外的逻辑一律不动**:edge_scan 选线、target_col 更新、margin 分段、effective_target、退出判据全部保持原样。本阶段只在 differ 出口加一个可关闭的衰减。
2. **绝不反向打角**:atten 必须 >0(有 FLOOR 下限),differ 只能被压小,严禁变号。这是与已废弃"航向反馈"方案的根本区别。
3. **切出段(dist<D_OUT)绝不干预**:闸只在 `dist >= DETOUR_D_OUT` 生效。
4. **不引入** FORCE/PROBE/选线否决/陀螺筛线等其它控制。
5. **不动**已标定宏(`D_OUT/D_BACK/D_EXIT/D_FORCE_EXIT`、速度、PID、`DETOUR_MARGIN`)和阶段 A/A2 诊断结构。
6. `DETOUR_DR_ENABLE` 保持 0。只加第 3 节列出的宏。
7. `DETOUR_OVERSHOOT_BRAKE=0` 时,新增代码必须被 `#if` 完全排除,行为**逐字节回到当前基线**(可编译验证)。

## 6. 交付与自检

1. 编译验证(**只编译,不要 scp 上传**):
   ```
   export PATH=/opt/ls_2k0300_env/loongson-gnu-toolchain-8.3-x86_64-loongarch64-linux-gnu-rc1.6/bin:$PATH
   cd project/out && cmake ../user && make -j$(nproc)
   ```
2. 回归自检:`DETOUR_OVERSHOOT_BRAKE=0` 时可编译且行为回到基线。
3. **符号自检(重要)**:在交付说明里说明——你如何确认"differ_is_outward"的符号对(dir=1 时压的是继续左转、dir=2 压的是继续右转)。若不确定,建议起步时把 `DETOUR_OVERSHOOT_BRAKE` 设 1 但 `DETOUR_BRAKE_FLOOR` 设 1.0(等于不衰减、纯观测 [BRAKE] 打印),让验收方先看符号对不对再调 FLOOR。**采用此保守起步**:交付时 FLOOR=1.0(观测态),并在说明里注明"验收确认符号/触发时机后,再调 FLOOR 到 0.3 启用真抑制"。
4. 交付说明含:改了哪些文件、新增宏/字段清单及位置、[BRAKE] 字段含义、编译结果、符号自检说明。

## 7. 完成后

**停止。** 交付时闸处于"观测态"(FLOOR=1.0,只打印不真压)。验收方先看 [BRAKE] 日志确认:①闸只在 HOLD/RETURN 段触发,切出段 on=0;②outward 符号对(压的确实是"继续过头转"方向);③触发时机对(冲出场景航向高位持续涨时 on=1)。确认无误后再由验收方决定把 FLOOR 调到 0.3 启用真抑制、并标定 BRAKE_HEADING/GAIN。本阶段不改闸以外任何逻辑。
