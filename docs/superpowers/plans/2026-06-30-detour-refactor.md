# 绕行模块重构 实现计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 重构绕行逻辑为"咬赛道边线 + 编码器里程退出 + 显式状态机",新建 `detour.h/.cpp` 模块,解决转出赛道、扫线窜隔壁赛道、状态机跨线程竞态三问题。

**Architecture:** 绕行时扫描"车贴着那侧赛道边线的外缘"(从中间向贴边侧扫第一个稳定白→黑跳变)作为唯一可信反馈,跟踪目标=边缘+固定内侧余量,喂给现有 PID 级联;状态机(NORMAL/SLOW_DOWN/DETOURING)由速度线程(5ms)独占推进,模型线程只上报输入;退出靠编码器里程为主、双边线恢复为辅。删除旧的 `detour_trail`(扫障碍黑边)+ 陀螺仪角度退出链路。

**Tech Stack:** C++(LoongArch 交叉编译)、CMake(`aux_source_directory` 自动收录 `code/` 下 .cpp,新文件无需改 CMakeLists)、二值图 `image_buffer[ROW=120][COL=160]`(背景黑=0,赛道白=255,行0在顶部、行号大=近车)。

**对应 spec:** `docs/superpowers/specs/2026-06-30-detour-refactor-design.md`

---

## 重要约定(每个任务都适用)

### 验证方式(本项目无单元测试框架)
本工程是纯硬件嵌入式 C++,无单测框架,交叉工具链在 `/opt/ls_2k0300_env/...`。每个任务的"验证"= **编译通过**:
```bash
cd /home/mx/桌面/YUYU_LS2K0300/project/user && bash build.sh
```
> 注意:`build.sh` 末尾会 `scp` 上传到远程设备 `192.168.43.25`。若设备不在线,**编译成功后上传失败属正常**,以"`make` 编译无报错"为准。若只想编译不上传,可单独执行:
> ```bash
> cd /home/mx/桌面/YUYU_LS2K0300/project/out && cmake ../user && make -j$(nproc)
> ```
> 期望:`[100%] Built target ...`,无 error。

最终行为验证(扫线正确性、绕行轨迹、不压图片)按 spec §9 在实车/离线图像回放上做,**不在本计划的逐任务验证里**。

### 提交约定
- 每个任务结束提交一次,信息前缀 `refactor(detour):` 或 `feat(detour):`。
- commit message 末尾加:
  ```
  Co-Authored-By: Claude Opus 4.8 <noreply@anthropic.com>
  ```

### 坐标与常量速查
- `ROW=120 COL=160`,`START_MIDDLE_COLUMN=COL/2=80`,`WHITE=255 BLACK=0`。
- `WANT_START_ROW=100`(近/底),`WANT_END_ROW=40`(远/顶);行号越大越近车。
- `LEFT_BOUNDARY_COLUMN=32 RIGHT_BOUNDARY_COLUMN=128`。
- `angle_line.far`(远端前瞻行,运行时约 60)。
- `image_buffer[row][col]` 全局二值图(`get_image.h:14`)。
- `encoder.left/right`(`control.h`):每 5ms 的脉冲增量(已 4 点滤波)。

---

## 文件结构

| 文件 | 责任 | 操作 |
|---|---|---|
| `project/code/detour.h` | 绕行状态机枚举、`DetourCtrl` 结构、标定宏、对外函数声明、`DETOUR_DEBUG` 开关 | 新建 |
| `project/code/detour.cpp` | 边缘扫描、状态机推进、里程分段误差、里程累加接口、统一调试输出 | 新建 |
| `project/code/control.cpp` | `speed_control` 里加里程累加;`speed_calculate_dir` 绕行分支改为读 `DetourCtrl`;删旧 printf | 修改 |
| `project/code/get_image.cpp` | 删 `detour_trail` 实现、删 `calculate_far_differ` 旧绕行分支、删绕行循迹绘制 | 修改 |
| `project/code/get_image.h` | 删 `detour_trail` 声明、删 `detour_column/detour_valid` 字段(改由 detour 模块持有) | 修改 |
| `project/code/direction.cpp` | 删 `gyroscope_deal_element` 里 `model_turn_angle/model_return_angle` 积分 | 修改 |
| `project/code/direction.h` | 删 `MIN_TURN_ANGLE`、`model_turn_angle/model_return_angle` 字段 | 修改 |
| `project/user/main.cpp` | 模型线程删翻 `return_flag`+printf;模型结果只写输入;状态机进入由速度线程做 | 修改 |

> 实现顺序:**先新建模块并接通(Task 1–6),编译跑通确认新链路存在 → 再删旧逻辑(Task 7–10)**。这样旧逻辑删除前新链路已编译验证,避免中途不可编译。

---

## Task 1: 新建 detour.h —— 枚举、结构体、标定宏、声明

**Files:**
- Create: `project/code/detour.h`

- [ ] **Step 1: 创建 detour.h**

```cpp
#ifndef __DETOUR_H__
#define __DETOUR_H__

#include "zf_common_headfile.hpp"

//=================================================== 调试开关 =================================================
#define DETOUR_DEBUG                (1)     // 1=开启绕行调试输出, 0=编译期关闭

//=================================================== 绕行状态机 =================================================
enum DetourState
{
    DETOUR_NORMAL = 0,      // 正常双边线循迹
    DETOUR_SLOW_DOWN,       // 见红块,减速等模型结果(轻量)
    DETOUR_DETOURING        // 咬单侧边线绕行
};

//=================================================== 标定宏(均需实车标定,当前值不可靠) =================================================
// —— 里程(脉冲;障碍物长17cm;工程旧经验值 100~190 脉冲/cm 不一致,必须重标)——
#define ENC_PULSE_PER_CM            (150)   // 脉冲/cm,实测标定
#define DETOUR_D_OUT                (1500)  // 切出段终点(里程,脉冲) ~10cm
#define DETOUR_D_BACK               (3000)  // 切回段起点(里程,脉冲) ~20cm
#define DETOUR_D_EXIT               (4500)  // 退出里程(脉冲) ~30cm
// —— 横向 ——
#define DETOUR_MARGIN               (12)    // 内侧余量列数(想压线改小)
#define DETOUR_SCAN_START_BIAS      (16)    // 扫描起点偏置(从中间向贴边侧偏多少列起扫,防扫障碍内部黑块)
#define DETOUR_BLACK_CONFIRM        (3)     // 白→黑跳变后外侧需连续黑的像素数
// —— 可信度/退出 ——
#define DETOUR_SCAN_ROWS            (8)     // 边缘扫描行数(从近往远)
#define DETOUR_MIN_ROWS             (5)     // 多行命中下限
#define DETOUR_MIN_STREAK           (3)     // 连续命中行数下限
#define DETOUR_LOST_MAX             (20)    // 连续丢线帧数 → 里程前馈兜底
#define DETOUR_RECOVER_FRAMES       (8)     // 双边线恢复稳定帧数(退出确认)
#define DETOUR_RECOVER_DEVIATION    (10.0f) // 退出确认:中线偏差阈值(列)
#define SLOWDOWN_TIMEOUT_FRAMES     (400)   // SLOW_DOWN 超时兜底帧数(5ms*400=2s)
// —— 误差平滑 ——
#define DETOUR_FILTER_ALPHA         (0.5f)  // 目标列低通新值权重
#define DETOUR_MAX_DELTA            (8.0f)  // 目标列单帧最大跳变(列)

//=================================================== 绕行控制结构体 =================================================
struct DetourCtrl
{
    volatile DetourState state;     // 状态机当前态(速度线程写,模型线程读)
    uint8_t  dir;                   // 1=左绕(咬左线) 2=右绕(咬右线)

    int32_t  encoder_dist;          // 绕行里程累加(脉冲,左+右);进入 DETOURING 清零
    int16_t  slowdown_frames;       // SLOW_DOWN 计帧,超时兜底

    float    target_col;            // 跟踪目标列(低通+限幅后)
    uint8_t  edge_col;              // 本帧扫到的边缘列
    bool     edge_valid;            // 本帧边缘是否可信
    uint8_t  lost_count;            // 连续丢线帧数 → 里程前馈兜底
    uint8_t  recover_count;         // 双边线恢复稳定帧计数(退出确认)

    DetourCtrl()
        : state(DETOUR_NORMAL), dir(0), encoder_dist(0), slowdown_frames(0),
          target_col(0), edge_col(0), edge_valid(false), lost_count(0), recover_count(0) {}
};
extern DetourCtrl detour;

//=================================================== 对外接口 =================================================
uint8_t detour_edge_scan(uint8_t dir);   // 扫贴边侧边缘外缘,返回列号;edge_valid 经 detour.edge_valid 输出
void    detour_state_update(void);       // 速度线程推进状态机
float   detour_differ(void);             // 按里程分段算误差(喂给外环PID),返回 differ
void    detour_accumulate_distance(void);// 速度线程里累加里程(DETOURING 时)
void    detour_debug_print(void);        // 统一调试输出(节流+事件)

#endif
```

- [ ] **Step 2: 验证编译(此时 detour.cpp 尚未建,只验证头文件语法 —— 暂不单独编译,留到 Task 2 一起)**

跳过单独编译。仅人工核对:无语法错误、宏无重复定义(`DETOUR_FILTER_ALPHA`/`DETOUR_MAX_DELTA`/`DETOUR_LOST_MAX` 旧定义在 get_image.cpp 内部,Task 8 会删,届时不冲突;本头文件用同名宏但作用域独立,Task 8 删除旧的后唯一)。

- [ ] **Step 3: 提交**

```bash
cd /home/mx/桌面/YUYU_LS2K0300
git add project/code/detour.h
git commit -m "$(cat <<'EOF'
feat(detour): 新建 detour.h — 状态机枚举/DetourCtrl/标定宏/接口声明

Co-Authored-By: Claude Opus 4.8 <noreply@anthropic.com>
EOF
)"
```

---

## Task 2: 新建 detour.cpp 骨架 + 全局实例,接通编译

**Files:**
- Create: `project/code/detour.cpp`

- [ ] **Step 1: 创建 detour.cpp 骨架(函数先留空实现,保证可编译)**

```cpp
#include "zf_common_headfile.hpp"

DetourCtrl detour;

// 扫贴边侧边缘外缘(实现见 Task 3)
uint8_t detour_edge_scan(uint8_t dir)
{
    (void)dir;
    detour.edge_valid = false;
    return 0;
}

// 按里程分段算误差(实现见 Task 4)
float detour_differ(void)
{
    return 0.0f;
}

// 速度线程推进状态机(实现见 Task 5)
void detour_state_update(void)
{
}

// 里程累加(实现见 Task 6)
void detour_accumulate_distance(void)
{
}

// 统一调试输出(实现见 Task 9)
void detour_debug_print(void)
{
}
```

- [ ] **Step 2: 验证编译(detour.cpp 会被 CMake 自动收录)**

Run:
```bash
cd /home/mx/桌面/YUYU_LS2K0300/project/out && cmake ../user && make -j$(nproc)
```
Expected: `[100%] Built target ...`,无 error。(此时新函数未被调用,只验证模块本身编译进得去。)

- [ ] **Step 3: 提交**

```bash
cd /home/mx/桌面/YUYU_LS2K0300
git add project/code/detour.cpp
git commit -m "$(cat <<'EOF'
feat(detour): 新建 detour.cpp 骨架,接通编译

Co-Authored-By: Claude Opus 4.8 <noreply@anthropic.com>
EOF
)"
```

---

## Task 3: 实现 detour_edge_scan —— 贴边侧边缘扫描

**Files:**
- Modify: `project/code/detour.cpp`(替换 `detour_edge_scan` 空实现)

**算法说明:**
- `dir==1`(左绕,咬左线):从 `START_MIDDLE_COLUMN - DETOUR_SCAN_START_BIAS`(即 80-16=64)起,**向左**扫,找第一个"白→黑"跳变(左侧白赛道→外侧黑),且外侧连续黑 `DETOUR_BLACK_CONFIRM` 像素。返回白侧列(跳变点)。
- `dir==2`(右绕,咬右线):从 `START_MIDDLE_COLUMN + DETOUR_SCAN_START_BIAS`(96)起,**向右**扫,找第一个"白→黑"跳变(右侧白赛道→外侧黑)。
- 扫 `DETOUR_SCAN_ROWS`(8)行,从近(`WANT_START_ROW`)往远;每行命中记录列与行号。
- 门限:命中行数 ≥ `DETOUR_MIN_ROWS`,且有 ≥ `DETOUR_MIN_STREAK` 连续行;否则 `edge_valid=false`。
- 输出:`detour.edge_valid`(本帧是否可信),返回值 = 命中行列均值(无效时返回 0)。

- [ ] **Step 1: 替换 detour_edge_scan 实现**

```cpp
// 扫贴边侧边缘外缘:从中间向贴边侧扫第一个稳定白→黑跳变。
// dir=1 左绕咬左线(向左扫); dir=2 右绕咬右线(向右扫)。
// 命中:detour.edge_valid=true,返回命中行列均值;否则 edge_valid=false 返回0。
uint8_t detour_edge_scan(uint8_t dir)
{
    uint8_t scan_start_row = WANT_START_ROW;                 // 近(底)
    uint8_t scan_end_row   = (WANT_START_ROW >= (WANT_END_ROW + DETOUR_SCAN_ROWS - 1))
                             ? (WANT_START_ROW - (DETOUR_SCAN_ROWS - 1)) : WANT_END_ROW;
    uint8_t valid_count = 0;
    uint16_t col_sum = 0;
    uint8_t valid_rows[DETOUR_SCAN_ROWS];

    for (uint8_t row = scan_start_row; row >= scan_end_row && row < ROW; row--)
    {
        bool hit = false;
        uint8_t hit_col = 0;
        if (dir == 1) // 左绕:从中间偏左起点向左扫,白→黑(白在右/内,黑在左/外)
        {
            uint8_t start_col = (START_MIDDLE_COLUMN > DETOUR_SCAN_START_BIAS)
                                ? (START_MIDDLE_COLUMN - DETOUR_SCAN_START_BIAS) : (LEFT_BOUNDARY_COLUMN + 1);
            for (uint8_t col = start_col; col > (LEFT_BOUNDARY_COLUMN); col--)
            {
                if (col < (DETOUR_BLACK_CONFIRM + 1)) break;
                // 跳变点:col 处白,col-1 起连续黑 DETOUR_BLACK_CONFIRM 像素
                if (image_buffer[row][col] == WHITE)
                {
                    bool all_black = true;
                    for (uint8_t k = 1; k <= DETOUR_BLACK_CONFIRM; k++)
                        if (image_buffer[row][col - k] != BLACK) { all_black = false; break; }
                    if (all_black) { hit = true; hit_col = col; break; }
                }
            }
        }
        else // 右绕:从中间偏右起点向右扫,白→黑(白在左/内,黑在右/外)
        {
            uint8_t start_col = START_MIDDLE_COLUMN + DETOUR_SCAN_START_BIAS;
            if (start_col >= RIGHT_BOUNDARY_COLUMN) start_col = RIGHT_BOUNDARY_COLUMN - 1;
            for (uint8_t col = start_col; col < RIGHT_BOUNDARY_COLUMN; col++)
            {
                if (col + DETOUR_BLACK_CONFIRM >= COL) break;
                if (image_buffer[row][col] == WHITE)
                {
                    bool all_black = true;
                    for (uint8_t k = 1; k <= DETOUR_BLACK_CONFIRM; k++)
                        if (image_buffer[row][col + k] != BLACK) { all_black = false; break; }
                    if (all_black) { hit = true; hit_col = col; break; }
                }
            }
        }
        if (hit)
        {
            col_sum += hit_col;
            valid_rows[valid_count] = row;
            valid_count++;
        }
    }

    // 门限1:命中行数 ≥ DETOUR_MIN_ROWS
    if (valid_count < DETOUR_MIN_ROWS)
    {
        detour.edge_valid = false;
        return 0;
    }
    // 门限2:≥ DETOUR_MIN_STREAK 连续行(行号从大到小递减视为连续)
    uint8_t max_streak = 1, streak = 1;
    for (uint8_t i = 1; i < valid_count; i++)
    {
        if (valid_rows[i] == (uint8_t)(valid_rows[i - 1] - 1)) streak++;
        else streak = 1;
        if (streak > max_streak) max_streak = streak;
    }
    if (max_streak < DETOUR_MIN_STREAK)
    {
        detour.edge_valid = false;
        return 0;
    }
    detour.edge_valid = true;
    return (uint8_t)(col_sum / valid_count);
}
```

- [ ] **Step 2: 验证编译**

Run:
```bash
cd /home/mx/桌面/YUYU_LS2K0300/project/out && make -j$(nproc)
```
Expected: `Built target`,无 error。

- [ ] **Step 3: 提交**

```bash
cd /home/mx/桌面/YUYU_LS2K0300
git add project/code/detour.cpp
git commit -m "$(cat <<'EOF'
feat(detour): 实现 detour_edge_scan 贴边侧边缘扫描

起点偏置+外侧持续黑确认+多行一致性,替代扫障碍黑边

Co-Authored-By: Claude Opus 4.8 <noreply@anthropic.com>
EOF
)"
```

---

## Task 4: 实现 detour_differ —— 边缘扫描 + 低通限幅 + 里程分段误差

**Files:**
- Modify: `project/code/detour.cpp`(替换 `detour_differ` 空实现)

**说明:**
- 调 `detour_edge_scan(detour.dir)` 取边缘列。
- 有效:低通(α)+ 单帧限幅(±`DETOUR_MAX_DELTA`)更新 `detour.target_col`;`lost_count=0`。
- 无效:`lost_count++`;超过 `DETOUR_LOST_MAX` 后按里程前馈兜底(目标向"中线+预期margin方向"缓慢趋近),否则保持上一帧。
- 里程分段算 margin(切出渐增 / 保持 / 切回渐减)。
- 误差 = `(target_col ± margin) - START_MIDDLE_COLUMN` 的符号化结果。左绕 target 在左(<80,误差为正使车右修? —— 按现有约定:`differ = START_MIDDLE_COLUMN - col`,故此处统一用 `START_MIDDLE_COLUMN - effective_target`)。

> 误差符号约定:沿用工程现有 `angle_line.differ_far = START_MIDDLE_COLUMN - column`(列偏左→differ为正)。本函数返回同口径 differ,由 Task 7 直接赋给 `angle_line.differ_far`。

- [ ] **Step 1: 替换 detour_differ 实现**

```cpp
// 按里程分段计算绕行误差(口径同 angle_line.differ_far = START_MIDDLE_COLUMN - 目标列)
float detour_differ(void)
{
    uint8_t found = detour_edge_scan(detour.dir);

    if (detour.edge_valid)
    {
        detour.lost_count = 0;
        float fcol = (float)found;
        if (detour.target_col == 0.0f)
        {
            detour.target_col = fcol; // 首帧直接采用
        }
        else
        {
            float filtered = DETOUR_FILTER_ALPHA * fcol + (1.0f - DETOUR_FILTER_ALPHA) * detour.target_col;
            float delta = filtered - detour.target_col;
            if (delta >  DETOUR_MAX_DELTA) filtered = detour.target_col + DETOUR_MAX_DELTA;
            if (delta < -DETOUR_MAX_DELTA) filtered = detour.target_col - DETOUR_MAX_DELTA;
            detour.target_col = filtered;
        }
        detour.edge_col = (uint8_t)(detour.target_col + 0.5f);
    }
    else
    {
        if (detour.lost_count < 255) detour.lost_count++;
        // 连续丢线过多:里程前馈兜底 —— 目标列向"贴边方向的预期位置"缓慢趋近
        if (detour.lost_count > DETOUR_LOST_MAX && detour.target_col != 0.0f)
        {
            // 左绕预期目标偏左(列小),右绕预期偏右(列大);每帧挪0.5列
            float expect = (detour.dir == 1)
                           ? (float)(LEFT_BOUNDARY_COLUMN + DETOUR_MARGIN)
                           : (float)(RIGHT_BOUNDARY_COLUMN - DETOUR_MARGIN);
            float s = (detour.target_col < expect) ? 1.0f : -1.0f;
            detour.target_col += s * 0.5f;
        }
        // 否则保持上一帧 target_col 不动
    }

    if (detour.target_col == 0.0f)
        return 0.0f;

    // 里程分段:margin 切出渐增 → 保持 → 切回渐减
    float margin;
    int32_t d = detour.encoder_dist;
    if (d < DETOUR_D_OUT)
        margin = (float)DETOUR_MARGIN * ((float)d / (float)DETOUR_D_OUT);          // 0 → MARGIN
    else if (d < DETOUR_D_BACK)
        margin = (float)DETOUR_MARGIN;                                              // 保持
    else
    {
        float t = (float)(d - DETOUR_D_BACK) / (float)(DETOUR_D_EXIT - DETOUR_D_BACK);
        if (t > 1.0f) t = 1.0f;
        margin = (float)DETOUR_MARGIN * (1.0f - t);                                 // MARGIN → 0
    }

    // 有效跟踪列 = 边缘列 ± 内侧余量(左绕咬左线:目标在边缘内侧即列+margin;右绕:列-margin)
    float effective_target = (detour.dir == 1)
                             ? (detour.target_col + margin)
                             : (detour.target_col - margin);

    float differ = (float)START_MIDDLE_COLUMN - effective_target;
    return differ;
}
```

- [ ] **Step 2: 验证编译**

Run:
```bash
cd /home/mx/桌面/YUYU_LS2K0300/project/out && make -j$(nproc)
```
Expected: `Built target`,无 error。

- [ ] **Step 3: 提交**

```bash
cd /home/mx/桌面/YUYU_LS2K0300
git add project/code/detour.cpp
git commit -m "$(cat <<'EOF'
feat(detour): 实现 detour_differ — 低通限幅+里程分段margin+误差

Co-Authored-By: Claude Opus 4.8 <noreply@anthropic.com>
EOF
)"
```

---

## Task 5: 实现 detour_state_update —— 显式状态机推进(速度线程)

**Files:**
- Modify: `project/code/detour.cpp`(替换 `detour_state_update` 空实现)

**说明(状态机,运行在 5ms 速度线程):**
- 读输入:`stop.detect_RGB_red`、`model_type`(模型线程写)。
- `NORMAL`:`detect_RGB_red==true` → `SLOW_DOWN`(`slowdown_frames=0`)。
- `SLOW_DOWN`:
  - `model_type==1/2` → `DETOURING`,`dir=model_type`,`encoder_dist=0`,清 `target_col/lost_count/recover_count`,并设 `stop.misjudge_flag=true`(抑制出赛道误判)。
  - `model_type==3` → 直行:回 `NORMAL`,**不改速度系数(由 control 的 misjudge 分支保持原速)**,`stop.misjudge_flag=true`(沿用旧 1s 复位)。
  - 超时:`slowdown_frames++ > SLOWDOWN_TIMEOUT_FRAMES` 且仍无模型结果 且红块已消失 → 回 `NORMAL`(放弃)。
- `DETOURING`:退出条件 = `encoder_dist >= DETOUR_D_EXIT` 且双边线在 `far` 行均有效 且中线偏差 < `DETOUR_RECOVER_DEVIATION`,稳定 `DETOUR_RECOVER_FRAMES` 帧 → 回 `NORMAL`,复位 `model_type/last_model_type=0`、清绕行状态。

> 依赖的外部符号:`stop`(motor_stop,control.h)、`model_type`/`last_model_type`(deal_model.h)、`verge`(get_image.h)、`center`(get_image.h)、`angle_line`(get_image.h)。这些头文件经 `zf_common_headfile.hpp` 间接包含;若编译报未声明,在 detour.cpp 顶部补 `#include "control.h"` `#include "deal_model.h"` `#include "get_image.h"`。

- [ ] **Step 1: 替换 detour_state_update 实现**

```cpp
// 显式状态机推进,运行在 5ms 速度线程
void detour_state_update(void)
{
    switch (detour.state)
    {
    case DETOUR_NORMAL:
        if (stop.detect_RGB_red)
        {
            detour.state = DETOUR_SLOW_DOWN;
            detour.slowdown_frames = 0;
        }
        break;

    case DETOUR_SLOW_DOWN:
        detour.slowdown_frames++;
        if (model_type == 1 || model_type == 2)
        {
            detour.state = DETOUR_DETOURING;
            detour.dir = model_type;
            last_model_type = model_type;
            detour.encoder_dist = 0;
            detour.target_col = 0;
            detour.lost_count = 0;
            detour.recover_count = 0;
            stop.misjudge_flag = true;           // 绕行期间屏蔽出赛道误判停车
        }
        else if (model_type == 3)
        {
            // 直行:不减速,直接恢复原速通过(misjudge 抑制 + 1s 后由 main 复位)
            last_model_type = model_type;
            stop.misjudge_flag = true;
            detour.state = DETOUR_NORMAL;
        }
        else if (detour.slowdown_frames > SLOWDOWN_TIMEOUT_FRAMES && !stop.detect_RGB_red)
        {
            detour.state = DETOUR_NORMAL;        // 超时且红块消失:放弃
        }
        break;

    case DETOUR_DETOURING:
    {
        bool both_edge_valid = (verge.left[angle_line.far].flag == 1 && verge.right[angle_line.far].flag == 1);
        float deviation = (float)fabs((float)START_MIDDLE_COLUMN - (float)center.middle[angle_line.far].column);
        if (detour.encoder_dist >= DETOUR_D_EXIT && both_edge_valid && deviation < DETOUR_RECOVER_DEVIATION)
        {
            detour.recover_count++;
            if (detour.recover_count >= DETOUR_RECOVER_FRAMES)
            {
                detour.state = DETOUR_NORMAL;
                detour.dir = 0;
                detour.target_col = 0;
                detour.lost_count = 0;
                detour.recover_count = 0;
                model_type = 0;
                last_model_type = 0;
            }
        }
        else
        {
            detour.recover_count = 0;
        }
        break;
    }
    }
}
```

- [ ] **Step 2: 验证编译**

Run:
```bash
cd /home/mx/桌面/YUYU_LS2K0300/project/out && make -j$(nproc)
```
Expected: `Built target`,无 error。若报 `stop`/`model_type`/`verge` 未声明,在 detour.cpp 顶部加对应 `#include`(见上方说明)后重编。

- [ ] **Step 3: 提交**

```bash
cd /home/mx/桌面/YUYU_LS2K0300
git add project/code/detour.cpp
git commit -m "$(cat <<'EOF'
feat(detour): 实现 detour_state_update 显式状态机

NORMAL/SLOW_DOWN/DETOURING,退出靠里程+双边线恢复;直行不减速

Co-Authored-By: Claude Opus 4.8 <noreply@anthropic.com>
EOF
)"
```

---

## Task 6: 实现 detour_accumulate_distance —— 里程累加

**Files:**
- Modify: `project/code/detour.cpp`(替换 `detour_accumulate_distance` 空实现)

- [ ] **Step 1: 替换实现**

```cpp
// 绕行里程累加(DETOURING 时),由 speed_control 在 5ms 节拍调用,与 encoder 刷新同步
void detour_accumulate_distance(void)
{
    if (detour.state == DETOUR_DETOURING)
        detour.encoder_dist += (int32_t)encoder.left + (int32_t)encoder.right;
}
```

- [ ] **Step 2: 验证编译**

Run:
```bash
cd /home/mx/桌面/YUYU_LS2K0300/project/out && make -j$(nproc)
```
Expected: `Built target`,无 error。

- [ ] **Step 3: 提交**

```bash
cd /home/mx/桌面/YUYU_LS2K0300
git add project/code/detour.cpp
git commit -m "$(cat <<'EOF'
feat(detour): 实现 detour_accumulate_distance 里程累加

Co-Authored-By: Claude Opus 4.8 <noreply@anthropic.com>
EOF
)"
```

---

## Task 7: 接通 control.cpp —— 调状态机/里程/误差,替换旧绕行分支

**Files:**
- Modify: `project/code/control.cpp`(`speed_control` 加里程累加;`speed_calculate_dir` 绕行分支改为读 `DetourCtrl`)

**说明:** 这是新链路真正取代旧链路的关键任务。先接通新逻辑(本任务),Task 8–10 再删旧死代码。

- [ ] **Step 1: 在 speed_control 里接入状态机推进与里程累加**

打开 `project/code/control.cpp`,找到 `speed_control`(约 59 行)中这段:

```cpp
    encoder.left = filter_left.calculate(left);
    encoder.right = filter_right.calculate(right);
    if (!integral_limit_flag)
```

改为(在两行 `encoder.* =` 之后、`if (!integral_limit_flag)` 之前插入两行):

```cpp
    encoder.left = filter_left.calculate(left);
    encoder.right = filter_right.calculate(right);
    detour_accumulate_distance(); // 绕行里程累加(与编码器同步,不漏采样)
    detour_state_update();        // 推进绕行状态机(速度线程独占)
    if (!integral_limit_flag)
```

- [ ] **Step 2: 改 speed_calculate_dir 的绕行分支为读 DetourCtrl**

在 `speed_calculate_dir`(约 150 行起的 `else` 分支)中,把当前这段(`control.cpp:155-189`,从 `bool red_block_phase = ...` 到 `if(model_type != last_model_type && model_type != 0){...}` 结束的整块):

```cpp
        // 红色色块减速 + 模型转向 + 回赛道
        bool red_block_phase = (stop.detect_RGB_red || model_control.turn_flag || model_control.return_flag) && model_type != 3;
        if (model_type != last_model_type && model_type == 3)
        {
            last_model_type = model_type;
            stop.misjudge_flag = true;
        }
        if(red_block_phase)
        {
            // 识别红色色块阶段及转向/回赛道阶段使用不同的速度系数
            float speed_factor = (model_control.turn_flag || model_control.return_flag) ? TURN_SPEED : DETECT_DECREASE_SPEED;
            float left_pulse = set_speed * speed_factor;
            float right_pulse = set_speed * speed_factor;
            // 绕行期间差速钳位到 set_speed * speed_factor，内轮最低到 0
            float speed_differ_out = gyro_dir_inner.actual_out;
            float max_speed_differ_out = set_speed * speed_factor;
            speed_differ_out = limit_value(speed_differ_out, max_speed_differ_out, -max_speed_differ_out);
            left_speed.set  = (speed_differ_out > 0) ? left_pulse - speed_differ_out : left_pulse;
            right_speed.set = (speed_differ_out < 0) ? right_pulse + speed_differ_out : right_pulse;
            // 模型识别刷新后进入转向状态，同时屏蔽出赛道误判停车
            if(model_type != last_model_type && model_type != 0)
            {
                last_model_type = model_type;
                model_control.turn_flag = true;
                model_control.return_flag = false;
                stop.misjudge_flag = true;

                const char* dir_str = (model_type == 1) ? "左绕行" : "右绕行";
                const char* type_str = (model_type == 1) ? "Weapon" : "Supplies";
                printf("\n========================================\n");
                printf("[DETOUR] >>> 进入%s阶段 <<<\n", dir_str);
                printf("[DETOUR] 模型类型: %s(%d) | 当前速度: %d\n", type_str, model_type, set_speed);
                printf("========================================\n\n");
            }
        }
        else
        {
            left_speed.set  = (gyro_dir_inner.actual_out > 0) ? set_speed - gyro_dir_inner.actual_out : set_speed;
            right_speed.set = (gyro_dir_inner.actual_out < 0) ? set_speed + gyro_dir_inner.actual_out : set_speed;
        }
```

整块替换为(用 `detour.state` 驱动速度系数与差速):

```cpp
        // 绕行阶段速度/差速:由显式状态机驱动
        bool detour_active = (detour.state == DETOUR_DETOURING);
        bool slow_active   = (detour.state == DETOUR_SLOW_DOWN);
        if (detour_active || slow_active)
        {
            // DETOURING 用转弯速度系数;SLOW_DOWN 用减速系数
            float speed_factor = detour_active ? TURN_SPEED : DETECT_DECREASE_SPEED;
            float left_pulse  = set_speed * speed_factor;
            float right_pulse = set_speed * speed_factor;
            // 绕行期间差速钳位到 set_speed * speed_factor,内轮最低到 0
            float speed_differ_out = gyro_dir_inner.actual_out;
            float max_speed_differ_out = set_speed * speed_factor;
            speed_differ_out = limit_value(speed_differ_out, max_speed_differ_out, -max_speed_differ_out);
            left_speed.set  = (speed_differ_out > 0) ? left_pulse - speed_differ_out : left_pulse;
            right_speed.set = (speed_differ_out < 0) ? right_pulse + speed_differ_out : right_pulse;
        }
        else
        {
            left_speed.set  = (gyro_dir_inner.actual_out > 0) ? set_speed - gyro_dir_inner.actual_out : set_speed;
            right_speed.set = (gyro_dir_inner.actual_out < 0) ? set_speed + gyro_dir_inner.actual_out : set_speed;
        }
        detour_debug_print(); // 统一绕行调试输出(DETOUR_DEBUG=0 时空函数)
```

- [ ] **Step 3: 删除旧的周期 printf 块与回赛道退出块**

继续在同一函数内,删除紧随其后的两块(`control.cpp:194-246`):
- "绕行/回赛道期间周期性状态打印" 整个 `if (model_control.turn_flag || model_control.return_flag) {...} else {...}` 块
- "回赛道阶段:两侧边界可见..." 整个 `if (model_control.return_flag) {...}` 块

删除后,`speed_calculate_dir` 的这个 `else` 分支应以上面 Step 2 的 `detour_debug_print();` 行结束(后接原有的 `}` 闭合)。

- [ ] **Step 4: 误差注入 —— 让 calculate_far_differ 使用 detour_differ(改 get_image.cpp)**

> 误差最终写入 `angle_line.differ_far`。Task 8 会删 `calculate_far_differ` 内旧绕行分支;此处先确认接入点。在 Task 8 的新版 `calculate_far_differ` 里,绕行分支将调用 `detour_differ()`。本步无需改 control.cpp,占位说明,实际改动在 Task 8。

(本步无代码改动,仅标记依赖关系。)

- [ ] **Step 5: 验证编译**

Run:
```bash
cd /home/mx/桌面/YUYU_LS2K0300/project/out && make -j$(nproc)
```
Expected: `Built target`,无 error。
> 此时 `model_control.turn_flag/return_flag` 仍被其他文件(get_image.cpp/direction.cpp/main.cpp)引用,尚未删除,故仍可编译。新状态机已接管 control 的速度决策。

- [ ] **Step 6: 提交**

```bash
cd /home/mx/桌面/YUYU_LS2K0300
git add project/code/control.cpp
git commit -m "$(cat <<'EOF'
refactor(detour): control 改用 DetourCtrl 状态机驱动速度/差速

speed_control 接入里程累加+状态机推进;删除旧 [DETOUR] printf 与回赛道退出块

Co-Authored-By: Claude Opus 4.8 <noreply@anthropic.com>
EOF
)"
```

---

## Task 8: 重写 calculate_far_differ 绕行分支 + 删 detour_trail

**Files:**
- Modify: `project/code/get_image.cpp`(`calculate_far_differ` 绕行分支改用 `detour_differ`;删 `detour_trail` 实现;删绕行循迹绘制)
- Modify: `project/code/get_image.h`(删 `detour_trail` 声明、`detour_column`/`detour_valid` 字段)

- [ ] **Step 1: 替换 calculate_far_differ 的绕行逻辑**

打开 `project/code/get_image.cpp`,在 `calculate_far_differ`(654 行起)的 `else` 分支里:

删除从 `#define DETOUR_FILTER_ALPHA ...`(约 675 行)到 `verge.detour_valid = false;` 闭合(约 731 行)的**整段绕行滤波+存储块**,以及下方 `for (i = far_line; ...)` 循环内所有 `if (detour_target != 0)` / `else if (model_control.return_flag)` 绕行分支,改为:在循环前判断绕行状态,绕行时直接用 `detour_differ()` 的结果。

具体:把 `else` 分支(`get_image.cpp:670` 起的大 `else`)内部重写为:

```cpp
    else
    {
        // 绕行阶段:误差由 detour 模块统一计算
        if (detour.state == DETOUR_DETOURING)
        {
            angle_line.differ_far = detour_differ();
            float far_differ_max = MODEL_FAR_DIFFER_MAX;
            angle_line.differ_far = limit_value(angle_line.differ_far, far_differ_max, -far_differ_max);
            angle_line.last_differ_far = angle_line.differ_far;
        }
        else
        {
            int16_t i = 0;
            uint8_t far_count = 0;
            float far_sum_differ = 0.0;
            // 从 far_line 开始查找远端误差(正常循迹)
            for (i = far_line; i >= (far_line - 4); i--) // 连续五行计算偏差
            {
                far_count++;
                if (i <= center.middle_end_row)
                    far_sum_differ += (START_MIDDLE_COLUMN - center.middle[center.middle_end_row].column);
                else
                    far_sum_differ += (START_MIDDLE_COLUMN - center.middle[i].column);
            }
            float now_differ = far_sum_differ / far_count;
            angle_line.differ_far = 0.8 * now_differ + 0.2 * angle_line.last_differ_far; // 互补滤波
            if (judge_island.left_island_type == 2 || judge_island.left_island_type == 3 || judge_island.left_island_type == 4)
                angle_line.differ_far = angle_line.differ_far > 16 ? angle_line.differ_far : 16;
            else if (judge_island.right_island_type == 2 || judge_island.right_island_type == 3 || judge_island.right_island_type == 4)
                angle_line.differ_far = angle_line.differ_far < -16 ? angle_line.differ_far : -16;
            angle_line.differ_far = limit_value(angle_line.differ_far, FAR_DIFFER_MAX, -FAR_DIFFER_MAX);
            angle_line.last_differ_far = angle_line.differ_far;
        }
    }
```

> 注意:保留 `judge_ramp.flag` 坡道分支(在此 `else` 之前的 `if`)不动。上面的 `else` 替换的是原坡道 `if` 对应的那个大 `else`。

- [ ] **Step 2: 删除 detour_trail 实现**

删除 `project/code/get_image.cpp` 中整个 `uint8_t boundary::detour_trail(uint8_t type) {...}` 函数(405–464 行)。

- [ ] **Step 3: 删除绕行循迹线绘制**

在 `project/code/get_image.cpp` 约 101–106 行,删除:

```cpp
    // 绕行循迹线：在图像中心黑白跳变处绘制，从 WANT_END_ROW 到 far 行，虚线便于区分
    if (verge.detour_valid)
    {
        for (uint8_t i = WANT_END_ROW; i <= angle_line.far; i += 2)
            image_buffer[i][verge.detour_column] = WHITE;
    }
```

- [ ] **Step 4: 删 get_image.h 中 detour_trail 声明与字段**

在 `project/code/get_image.h`:
- 删第 62–63 行:
  ```cpp
      uint8_t detour_column;                    // 绕行循迹线列坐标（图像中心黑白跳变线）
      bool detour_valid;                        // 绕行循迹线是否有效
  ```
- 删第 71 行:
  ```cpp
      uint8_t detour_trail(uint8_t type); // 绕行循迹：...
  ```

- [ ] **Step 5: 验证编译**

Run:
```bash
cd /home/mx/桌面/YUYU_LS2K0300/project/out && make -j$(nproc)
```
Expected: `Built target`,无 error。若报 `detour_target`/`RETURN_DEVIATION`/`DETOUR_FILTER_ALPHA` 未定义,说明 Step 1 残留了对旧静态变量的引用 —— 确认旧绕行块已整段删净。

- [ ] **Step 6: 提交**

```bash
cd /home/mx/桌面/YUYU_LS2K0300
git add project/code/get_image.cpp project/code/get_image.h
git commit -m "$(cat <<'EOF'
refactor(detour): calculate_far_differ 绕行改用 detour_differ;删 detour_trail 与循迹绘制

Co-Authored-By: Claude Opus 4.8 <noreply@anthropic.com>
EOF
)"
```

---

## Task 9: 实现统一调试输出 detour_debug_print + 删 main.cpp 模型线程旧逻辑

**Files:**
- Modify: `project/code/detour.cpp`(实现 `detour_debug_print`)
- Modify: `project/user/main.cpp`(模型线程删翻 `return_flag`+printf;红块检测 ROI 改读 `detour.state`)

- [ ] **Step 1: 实现 detour_debug_print(detour.cpp)**

替换 detour.cpp 中 `detour_debug_print` 空实现:

```cpp
// 统一绕行调试输出:状态转移事件 + 节流周期状态
void detour_debug_print(void)
{
#if DETOUR_DEBUG == 1
    static DetourState last_state = DETOUR_NORMAL;
    if (detour.state != last_state)
    {
        const char* names[] = {"NORMAL", "SLOW_DOWN", "DETOURING"};
        printf("[DETOUR] 状态: %s -> %s | dir=%d dist=%d\n",
               names[last_state], names[detour.state], detour.dir, detour.encoder_dist);
        last_state = detour.state;
    }
    if (detour.state == DETOUR_DETOURING)
    {
        static uint8_t cnt = 0;
        if (++cnt >= 40) // 5ms*40=200ms
        {
            cnt = 0;
            printf("[DETOUR] dir=%d dist=%d edge=%d valid=%d lost=%d tgt=%.1f differ=%.1f\n",
                   detour.dir, detour.encoder_dist, detour.edge_col, detour.edge_valid,
                   detour.lost_count, detour.target_col, angle_line.differ_far);
        }
    }
#endif
}
```

- [ ] **Step 2: 改 main.cpp 模型线程 —— ROI 改读 detour.state,删翻 return_flag 与 printf**

在 `project/user/main.cpp` 的 `thread_model`(329 行起):

(a) 把 `if (model_control.turn_flag)`(约 345 行)改为 `if (detour.state == DETOUR_DETOURING)`:

```cpp
            if (detour.state == DETOUR_DETOURING)
            {
                // 绕行阶段:扩大检测区域到图像边界,以准确判断红色块是否真正消失
                red_max_row = DETOUR_DETECT_MAX_ROW;
                red_min_col = DETOUR_DETECT_MIN_COL;
                red_max_col = DETOUR_DETECT_MAX_COL;
            }
```

(b) 把检测频率判断 `if (stop.detect_RGB_red == true || model_control.turn_flag == true)`(约 368 行)改为:

```cpp
            if (stop.detect_RGB_red == true || detour.state == DETOUR_DETOURING)
```

(c) 删除整个"转向阶段色块消失且转向角度足够 → 进入回赛道阶段"块(约 381–392 行):

```cpp
                if (model_control.turn_flag == true && stop.detect_RGB_red == false
                    && fabs(gyro_element.model_turn_angle) > MIN_TURN_ANGLE)
                {
                    model_control.turn_flag = false;
                    model_control.return_flag = true;
                    printf(...);
                    ...
                }
```

整段删除(退出现在由 Task 5 的状态机靠里程判定,模型线程不再翻标志)。

- [ ] **Step 3: 验证编译**

Run:
```bash
cd /home/mx/桌面/YUYU_LS2K0300/project/out && make -j$(nproc)
```
Expected: `Built target`,无 error。
> 此时 `model_control.turn_flag/return_flag`、`gyro_element.model_turn_angle`、`MIN_TURN_ANGLE` 可能仅剩 direction.cpp/direction.h 引用,Task 10 清理。

- [ ] **Step 4: 提交**

```bash
cd /home/mx/桌面/YUYU_LS2K0300
git add project/code/detour.cpp project/user/main.cpp
git commit -m "$(cat <<'EOF'
refactor(detour): 实现统一调试输出;main 模型线程改读 detour.state,删翻 return_flag

Co-Authored-By: Claude Opus 4.8 <noreply@anthropic.com>
EOF
)"
```

---

## Task 10: 清理 direction 陀螺仪角度退出 + 移除 model_control 死字段

**Files:**
- Modify: `project/code/direction.cpp`(删 `gyroscope_deal_element` 里绕行角度积分)
- Modify: `project/code/direction.h`(删 `MIN_TURN_ANGLE`、`model_turn_angle`/`model_return_angle` 字段)
- Modify: `project/code/control.h`(删 `model_control_speed` 的 `turn_flag`/`return_flag` 字段 —— 若已无引用)

- [ ] **Step 1: 删 direction.cpp 绕行角度积分**

在 `project/code/direction.cpp` 的 `gyroscope_deal_element`(约 245–248 行),删除:

```cpp
    // 转向积分
    if (model_control.turn_flag)
        gyro_element.model_turn_angle += gyro.angular_velocity.yaw * 0.01f;
    else if (model_control.return_flag)
        gyro_element.model_return_angle += gyro.angular_velocity.yaw * 0.01f;
```

(保留环岛积分块不动。)

- [ ] **Step 2: 删 direction.h 相关定义**

在 `project/code/direction.h`:
- 删第 77 行 `#define MIN_TURN_ANGLE (15.0f) ...`
- 删 `gyro_deal_element` 结构体里的 `float model_turn_angle;` 与 `float model_return_angle;`(第 60–61 行)。
- `LIMIT_TURN_MAX`(第 76 行)**保留**(内环输出放大仍用,见 direction.cpp:326)。

- [ ] **Step 3: 确认 model_control.turn_flag/return_flag 已无引用,删字段**

Run(确认无残留引用):
```bash
cd /home/mx/桌面/YUYU_LS2K0300 && grep -rn "turn_flag\|return_flag\|model_turn_angle\|model_return_angle\|MIN_TURN_ANGLE" project/code project/user
```
Expected: 仅剩 `LIMIT_TURN_MAX` 相关(不含上列符号)。若仍有引用,先处理该引用。

确认无引用后,在 `project/code/control.h` 的 `model_control_speed` 结构体里删除:
```cpp
    volatile bool turn_flag;    // 转向（跨核共享）
    volatile bool return_flag;  // 回到赛道（跨核共享）
```
并相应修正构造函数初始化列表(去掉 `turn_flag(false), return_flag(false)`)。

> 若 `model_control` 结构体删空后无其他用途,可整体保留(其余字段 `block_x` 等可能仍被引用);只删两个 flag 字段即可,不强制删整个结构。

- [ ] **Step 4: 验证编译**

Run:
```bash
cd /home/mx/桌面/YUYU_LS2K0300/project/out && make -j$(nproc)
```
Expected: `Built target`,无 error。

- [ ] **Step 5: 全量构建(含上传脚本,确认整体可发布)**

Run:
```bash
cd /home/mx/桌面/YUYU_LS2K0300/project/user && bash build.sh
```
Expected: 编译段 `Built target` 无 error(若设备离线,scp 上传失败可忽略)。

- [ ] **Step 6: 提交**

```bash
cd /home/mx/桌面/YUYU_LS2K0300
git add project/code/direction.cpp project/code/direction.h project/code/control.h
git commit -m "$(cat <<'EOF'
refactor(detour): 删除陀螺仪角度退出链路与 model_control 绕行死字段

退出改由编码器里程判定;清理 MIN_TURN_ANGLE/model_turn_angle/turn_flag/return_flag

Co-Authored-By: Claude Opus 4.8 <noreply@anthropic.com>
EOF
)"
```

---

## 实车标定与验证(实现完成后,按 spec §9)

> 这些不在逐任务编译验证内,实现完成后在实车/离线图像上做。

1. **里程标定**:定速直行 50cm,读 `detour.encoder_dist`(临时打印),反算 `ENC_PULSE_PER_CM`,据此回填 `DETOUR_D_OUT/D_BACK/D_EXIT`(障碍 17cm + 切出切回余量)。
2. **边缘扫描离线验证**:抓贴左/右边线、障碍居中含黑块、弯道的二值帧,核对 `detour_edge_scan` 返回列正确、黑块不干扰。
3. **分段实车调参**:切出(不冲出线)→ 保持(稳定贴边)→ 切回(不压图片、平滑回中);直道先过,再上弯道/发卡/环岛。
4. **调试输出**:`DETOUR_DEBUG=1` 观察状态转移与周期日志;定稿后置 0。

---

## Self-Review 记录

- **Spec 覆盖**:状态机(§3)→Task5;边缘扫描(§4.1)→Task3;咬边线+余量+里程分段(§4.2/4.3/4.4)→Task4;数据结构(§5.1)→Task1;里程累加(§5.2)→Task6;删改加清单(§6)→Task7-10;标定宏(§7)→Task1;调试输出(§8)→Task9;直行不减速(§3.1 修订)→Task5。全覆盖。
- **类型一致性**:`DetourCtrl`/`DetourState`/`detour` 全局名、各函数签名(`detour_edge_scan(uint8_t)`/`detour_differ(void)`/`detour_state_update(void)`/`detour_accumulate_distance(void)`/`detour_debug_print(void)`)在 Task1 声明与 Task2-9 实现处一致。
- **占位符**:无 TBD/TODO;所有代码步给出完整代码。
- **编译顺序**:先建模块接通(1-7)再删旧逻辑(8-10),每步均可编译。
