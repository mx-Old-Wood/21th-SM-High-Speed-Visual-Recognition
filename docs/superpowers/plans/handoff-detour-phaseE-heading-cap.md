# 施工任务书:绕行阶段 E —— 移除跳变否决(D) + 航向封顶闸(温和版)

> 给执行 agent 的独立施工说明,按本文施工即可,无需了解历史对话。含两步:先删 D 方案,再加航向封顶闸。完成后**停止**,由验收方检查。

## 0. 背景(必读)

LoongArch 智能车竞赛固件,视觉循迹,遇赛道中央障碍(约17cm)绕行。逻辑在 `project/code/detour.cpp`/`detour.h`。绕行状态机 NORMAL→SLOW_DOWN→DETOURING→NORMAL;DETOURING 按里程分段:
- CUT_OUT 切出段:`dist < DETOUR_D_OUT`(=2240)  车斜切避障
- HOLD 保持段:`DETOUR_D_OUT ≤ dist < DETOUR_D_BACK`
- RETURN 切回段:`dist ≥ DETOUR_D_BACK`

**已用实车数据锁定的病根**:绕行"冲出赛道跑向邻道"的原因是——车体航向 `detour.dr_heading`(进入 DETOURING 从 0 积分的航向,度)在切出后**持续朝绕行方向单调增大、不回落**,冲到 67~78°,车头越来越偏,最终物理冲进邻道。对比:成功绕行时 dr_heading 涨到 ~40° 就基本停住/回落。

**关键区分判据**:失败=dr_heading 持续增大不回落;成功=涨到某峰值就停。**核心思路**:切出段车主动转向避障(dr_heading 该涨),记录其峰值;切出完成(进入 HOLD)后 dr_heading **不应再超过该峰值**(超过=在往邻道继续冲,不是避障需要)。用这个封顶。

**符号说明**:`dr_heading` 符号随左右绕不同,不要假设正负。dir=1 左绕时车持续左转,dr_heading 朝某固定方向单调增大(其绝对值 `fabsf(dr_heading)` 增大);dir=2 对称。判据统一用 `fabsf(dr_heading)`。

## 第一步:移除跳变否决(D 方案,已验证无效)

D 方案(选线跳变否决)实测未改善(失败时 hit 是平滑爬升,单帧跳变均 < 阈值,否决从不触发),移除:

1. **detour.h** 删除两个宏:
   - `DETOUR_JUMP_REJECT_ENABLE`(约 58 行)
   - `DETOUR_JUMP_REJECT_BAND`(约 59 行)
2. **detour.cpp** `detour_pick_lane_segment`(约 226-236 行):删除 `#if DETOUR_JUMP_REJECT_ENABLE` 那段"候选跳变则 continue"的否决逻辑,恢复为无该否决的打分循环。
3. **detour.cpp** 诊断(约 303-311 行):`near_c1_reject` 的计算原本复用了 JUMP_REJECT_BAND。**保留 `near_c1_reject` 诊断字段与打印**(它是有用的观测量),但把其判据里的 `DETOUR_JUMP_REJECT_BAND` 改用一个诊断本地常量(如 `static const float DIAG_C1_BAND = 22.0f;`),使删宏后仍可编译、诊断含义不变。
4. 确认删除后 `detour_pick_lane_segment` 的选线行为**逐字节回到 D 之前的基线**(打分选最近+最宽-错误侧惩罚)。

## 第二步:航向封顶闸(温和版)

### 2.1 新增结构体字段(DetourCtrl,detour.h)

```c
float   heading_peak;   // 切出段记录的 |dr_heading| 峰值(进入DETOURING清零,只增)
```
构造函数初始化列表补 `heading_peak(0)`;进入 DETOURING 时(见 detour_state_update 里 dr_heading=0.0f 处)同步 `detour.heading_peak = 0.0f;`。

### 2.2 峰值跟踪(在 detour_dead_reckon_update 或速度线程每帧处)

每帧(DETOURING 期间)更新峰值,**仅切出段允许峰值增长**:
```c
float ah = fabsf(detour.dr_heading);
if (detour.encoder_dist < DETOUR_D_OUT)   // 切出段:记录避障所需的最大偏转
{
    if (ah > detour.heading_peak) detour.heading_peak = ah;
}
```
> 注意:只在切出段更新峰值。切出完成后 heading_peak 冻结为"避障所需偏转",作为后续封顶基准。这样弯道的切出转角也被包含进基准,不会误伤弯道。

### 2.3 温和封顶(在 detour_differ 出口,约 575 行 `float differ = START_MIDDLE_COLUMN - effective_target;` 之后)

**温和版定义**:保持/切回段,当 `|dr_heading|` 超过切出峰值(+裕度)且仍在朝外增大时,**只抑制"继续外转"的 differ 分量(压向0,软压),不反向打角**。让车停止继续外转,靠循迹自然把航向带回。绝不施加反向 differ。

```c
#if DETOUR_HEADING_CAP_ENABLE == 1
if (detour.encoder_dist >= DETOUR_D_OUT && detour.heading_peak > 0.0f)
{
    float ah = fabsf(detour.dr_heading);
    float over = ah - (detour.heading_peak + DETOUR_HEADING_CAP_MARGIN);
    // 判断 differ 是否在推动"继续外转"(与切出方向同向):
    //   dir==1 左绕外转对应 differ>0(继续左);dir==2 对应 differ<0(继续右)
    bool differ_outward = (detour.dir == 1 && differ > 0.0f) ||
                          (detour.dir == 2 && differ < 0.0f);
    if (over > 0.0f && differ_outward)
    {
        float atten = 1.0f - over * DETOUR_HEADING_CAP_GAIN;   // 超越峰值越多压得越狠
        if (atten < DETOUR_HEADING_CAP_FLOOR) atten = DETOUR_HEADING_CAP_FLOOR;
        differ *= atten;   // 只压小外转分量,不反号(FLOOR>0)
    }
}
#endif
```

判据说明:
- `differ_outward` 只在 differ 仍推动**继续外转**时压;若 differ 已是回正方向(反号),不干预,让它自由回正。
- **绝不反号**:atten 有下限 FLOOR(>0),differ 只被压小,不变号。这是"温和版"与"反打"的根本区别。
- 触发只用 `|dr_heading|` 超峰值 + differ 外转,**不看别的**。

### 2.4 新增宏(detour.h)

```c
#define DETOUR_HEADING_CAP_ENABLE   (1)     // 1=启用航向封顶闸, 0=编译期完全排除(一键回退)
#define DETOUR_HEADING_CAP_MARGIN   (5.0f)  // 超切出峰值多少度才开始抑制(留裕度防抖)
#define DETOUR_HEADING_CAP_GAIN     (0.03f) // 软压增益:超峰值每度衰减比例
#define DETOUR_HEADING_CAP_FLOOR    (0.3f)  // 衰减下限:外转differ最多压到30%,不清零不反向
```

### 2.5 诊断打印(detour_debug_print 节流块内,便于验收)

```
[HCAP] on=%d hdg=%.1f peak=%.1f over=%.1f outward=%d atten=%.2f differ_raw=%.1f differ_out=%.1f
```
用 `#if DETOUR_HEADING_CAP_ENABLE == 1` 包裹。记录:on=是否踩闸、hdg=当前dr_heading、peak=切出峰值、over=超越量、outward=differ是否外转、atten=衰减系数、differ前后值。

## 绝对不要做(红线)

1. **温和版绝不反向打角**:atten 必须 >0(有 FLOOR 下限),differ 只能被压小,严禁变号/施加反向量。
2. **切出段(dist<D_OUT)不封顶**:闸只在 `dist >= D_OUT` 生效(切出该转,不能限)。
3. **峰值只在切出段增长**:HOLD/RETURN 段不更新 heading_peak(否则封顶基准会跟着涨,失去意义)。
4. **闸之外逻辑不动**:edge_scan 选线、target_col、margin 分段、退出判据全部保持;只在 differ 出口加可关闭的衰减。
5. **不引入** FORCE/PROBE/陀螺选线预测/反馈打角等其它控制。
6. **不动**已标定宏(D_OUT/D_BACK/D_EXIT/D_FORCE_EXIT、速度、PID、DETOUR_MARGIN)。`DETOUR_DR_ENABLE` 保持 0。
7. 只加第二步 2.4 的宏 + 2.1 的字段;第一步只删 D 的宏与逻辑。
8. `DETOUR_HEADING_CAP_ENABLE=0` 时,新增代码被 #if 完全排除,行为回到"仅删了D的基线"。

## 交付与自检

1. 编译验证(**只编译,不要 scp 上传**):
   ```
   export PATH=/opt/ls_2k0300_env/loongson-gnu-toolchain-8.3-x86_64-loongarch64-linux-gnu-rc1.6/bin:$PATH
   cd project/out && cmake ../user && make -j$(nproc)
   ```
2. 回退自检:`DETOUR_HEADING_CAP_ENABLE=0` 可编译且封顶逻辑完全排除。
3. **符号自检(重要)**:在交付说明里说明如何确认 `differ_outward` 符号对(dir=1 压的是继续左转即 differ>0;dir=2 压的是 differ<0)。若不确定,起步时把 `DETOUR_HEADING_CAP_FLOOR` 设为 1.0(观测态,不真压),让验收方先看 [HCAP] 打印确认 on/outward/peak 是否正确,再调 FLOOR 到 0.3 启用真抑制。**采用此保守起步:交付时 FLOOR=1.0。**
4. 交付说明:改了哪些文件、删了什么、新增字段/宏清单及位置、[HCAP] 字段含义、编译结果、符号自检说明。

## 完成后

**停止。** 交付时闸处于观测态(FLOOR=1.0,只打印不真压)。验收方先看 [HCAP] 确认:①闸只在 HOLD/RETURN 触发(切出段 on=0);②peak 记录的是切出段航向峰值(合理值,如 40~60);③outward 符号对;④失败场景里 hdg 超 peak 持续外冲时 on=1。确认无误后由验收方把 FLOOR 调到 0.3 启用真抑制、并标定 MARGIN/GAIN。本阶段不改闸以外逻辑。
