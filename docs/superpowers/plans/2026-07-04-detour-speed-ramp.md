# 绕行切出段速度爬坡修复方案(根治 hdg 过冲窜道)

- 日期:2026-07-04
- 分支:Thread-mx
- 触发:实车测试,降低 `TURN_SPEED` 从 0.7→0.4 反而使窜道更频繁,hdg 峰值从 71° 冲到 88°
- 前置:经多轮诊断,最终锁定根因——切出段速度突变(0.2→0.7)导致起步瞬间前进速度极低但转向满力,hRate(°/脉冲)爆高,hdg 飞速积累冲过头
- 改动范围:仅 `control.h`(+1 宏)和 `control.cpp`(改 1 行逻辑),其余不动

---

## 1. 根因

**hRate = 角速度 / 前进速度。** 前进速度越低,同样转向指令下 hRate 越大。

进入 DETOURING 瞬间速度从 0.2 突跳到目标值,起步瞬间 spd 极低:

```
dist=90  spd=5   hRate=0.180°/脉冲
dist=97  spd=14  hRate=0.232°/脉冲
dist=104 spd=23  hRate=0.688°/脉冲  ← 极高
```

这几帧 hdg 飞速积累,等车速上来已来不及,最终 hdg 冲到 71-88°。**降 TURN_SPEED 反而更糟**——前进更慢、hRate 更大,hdg 反而更高。

对比成功绕行:早期 `hRate=-0.005~0.004`(极低),因为那次速度过渡相对平稳。

---

## 2. 修法:切出段速度线性爬坡

进入 DETOURING 后头 `DETOUR_SPEED_RAMP_DIST` 脉冲内,速度系数从 `DETECT_DECREASE_SPEED(0.2)` 线性增加到 `TURN_SPEED(0.7)`,不再突变。

速度系数计算:
```
t = encoder_dist / DETOUR_SPEED_RAMP_DIST  (0~1)
speed_factor = DETECT_DECREASE_SPEED + (TURN_SPEED - DETECT_DECREASE_SPEED) * t
```

---

## 3. 改动清单

### control.h
- 恢复 `TURN_SPEED = 0.7f`(若已改为 0.4,还原)
- 新增:
  ```c
  #define DETOUR_SPEED_RAMP_DIST  (600)  // 切出爬坡里程(脉冲),0→600内从0.2线性升到0.7
  ```

### control.cpp(仅改 182 行附近,速度系数计算)
原代码:
```c
float speed_factor = detour_active ? TURN_SPEED : DETECT_DECREASE_SPEED;
```
改为:
```c
float speed_factor;
if (slow_active)
{
    speed_factor = DETECT_DECREASE_SPEED;
}
else if (detour_active && detour.encoder_dist < DETOUR_SPEED_RAMP_DIST)
{
    float t = (float)detour.encoder_dist / (float)DETOUR_SPEED_RAMP_DIST;
    speed_factor = DETECT_DECREASE_SPEED + (TURN_SPEED - DETECT_DECREASE_SPEED) * t;
}
else
{
    speed_factor = TURN_SPEED;
}
```

---

## 4. 标定参数

| 宏 | 起步 | 调参方向 |
|----|------|---------|
| `DETOUR_SPEED_RAMP_DIST` | 600 脉冲 | 大了切出感觉迟钝但更平稳;小了尖峰仍存在。看早期 hRate 是否还有 >0.1 的尖峰 |

---

## 5. 验收

看 `[CUTOUT]` 日志:
- 早期 `spd` 不再是个位数(应从 ~20 开始平滑增大)
- 早期 `hRate` 不再有 0.2+ 尖峰(应 ≤0.05 全程)
- `hdg` 峰值从 83-88° 回落到 40-50° 以内(对标成功绕行)
- 窜道频率明显下降

---

## 6. 不做 / 风险
- 不改速度之外任何逻辑(选线/退出/PID/里程均不动)
- 爬坡过长可能使切出段"横向拉不开"——若出现压图片,缩短 RAMP_DIST 或提高起始速度
- 爬坡过短效果不足——若 hdg 仍冲高,增大 RAMP_DIST 或降低 TURN_SPEED 到 0.6
