# 绕行(Detour)模块重构设计

- 日期:2026-06-30
- 分支:Thread-mx
- 范围:智能车识别赛道障碍(红色色块 + 图片)后的绕行逻辑重构
- 选定方案:方案二(显式状态机 + 咬边线绕行 + 编码器里程退出),新建独立模块 `detour.h/.cpp`

---

## 1. 背景与问题

### 1.1 场景
- 小车在**蓝布背景上的白色 PVC 赛道**行驶。二值化后:背景 = 黑(0),赛道 = 白(255)。
- 赛道**中央**会出现**红色色块**,其上方紧挨一张**图片**;红块+图片物理长度约 **17cm**。
- 一般在红块前 **10–20cm** 由模型识别出类别并给出绕行结果。
- 模型类别:`1=左绕行`,`2=右绕行`,`3=直行(Vehicle,不绕)`,`0=无`。
- 赛道含**弯道、发卡弯、环岛**等元素,**障碍也可能出现在这些弯道中**(沿切线居中摆放)。

### 1.2 当前实现的三个核心问题
1. **转出去咬不住边线、回不来**:绕行后直接转出赛道且无法绕回。
2. **扫线窜到隔壁赛道**:两赛道相邻过近,绕行时扫线跑到隔壁赛道。
3.(分析中发现)**状态机隐式且跨线程**:由 `turn_flag`/`return_flag`/`model_type` 三个 `volatile` bool 编码,转移逻辑散落在 `control.cpp`(速度线程)、`main.cpp`(模型线程)三处,存在非原子竞态。

### 1.3 现状根因(代码定位)
- 绕行段**不用**正常双边线,而是用 `boundary::detour_trail()`(`get_image.cpp:405-464`)扫**障碍物黑边**。
  - 根因 A:参照物错。障碍走出视野后即丢失反馈 → 咬不住、回不来。
  - 根因 B:只扫 `angle_line.far`(=60)附近 8 行,信息少。
- 退出判定靠**陀螺仪角度积分**(`MIN_TURN_ANGLE=15°`,`direction.cpp:233-250`)。
  - 根因 C:弯道本身在转,角度积分无法区分"绕行转"与"弯道转" → 弯道里退出判定失效。
- 退出还依赖"红块消失"(`main.cpp:381-392`)。
  - 根因 D:**红块可见性是分段的**——绕行开始能看到红块,但前进与绕回过程中看不到。红块消失 ≠ 障碍已过去 → 过早回中 → **压到图片**。
- 绕行时若用正常双边线:车贴边时视野里自己赛道占比小,**蓝布背景 + 隔壁赛道**占比大 → 双边线扫描不可靠(这正是当初引入 `detour_trail` 的原因)。

### 1.4 设计约束(用户确认)
- 绕行轨迹 = **咬住赛道边线绕**(左绕咬左线,右绕咬右线),障碍居中。
- 弯道中也要能绕行 → **不能用固定打角/角度积分**这类开环或角度退出。
- 退出主依据 = **编码器里程**(车上有编码器,但当前无取距代码);辅以双边线恢复确认。红块仅作进入触发,**不作退出依据**。
- 跟踪目标 = 边线外缘 + **固定内侧余量**(留可调参数,想压线则改小余量)。
- 绕行段可信反馈源 = **车当前贴着那一侧的赛道边缘**(离车最近、最清晰),不用正常双边线,也不用障碍黑边。

---

## 2. 设计哲学(一句话)

> 绕行时跟踪"车当前贴着的那一侧赛道边线的外缘"(从中间向贴边侧扫第一个稳定的白→黑跳变)作为唯一可信反馈源,跟踪目标 = 该边缘 + 固定内侧余量,由**显式状态机**(速度线程拥有)驱动,用**编码器里程**作退出主依据、双边线恢复作辅助确认。删除"扫障碍黑边 + 陀螺仪角度退出"这条脆弱链路。

### 痛点 → 解法对照
| 痛点 | 根因 | 解法 |
|---|---|---|
| 转出去咬不住、回不来 | 扫障碍黑边(走出视野即丢);角度退出在弯道失效 | 跟踪"贴着的边线外缘"(全程可见);里程退出(与弯道转角无关) |
| 扫线窜到隔壁赛道 | 绕行用正常双边线,视野被蓝布/隔壁污染 | 绕行段只扫贴边那侧单条边缘,从中间向外扫第一个跳变,隔壁在更外侧扫不到 |
| 状态机散乱/竞态 | 3 个 volatile bool 散在三文件三线程 | 单一 enum,速度线程独占推进;模型线程只上报输入 |

---

## 3. 状态机

### 3.1 状态定义
```
        红块出现              模型出类别              里程≥阈值 且 双边线恢复稳定 N 帧
NORMAL ─────────► SLOW_DOWN ─────────► DETOURING ──────────────────────────────► NORMAL
  ▲                  │  type==3(直行)        │
  │                  └───────────────────────┘ (Vehicle:减速通过后回 NORMAL,不绕)
  └─────────────────────────────────────────┘
```

| 状态 | 含义 | 进入条件 | 退出条件 |
|---|---|---|---|
| `DETOUR_NORMAL` | 正常双边线循迹 | 初始 / 绕行完成 | 检测到红块 → SLOW_DOWN |
| `DETOUR_SLOW_DOWN` | 见红块,减速并等待模型结果(轻量) | `detect_RGB_red` | 模型=1/2 → DETOURING;模型=3 → **直接恢复原速通过**回 NORMAL;超时兜底 |
| `DETOUR_DETOURING` | 咬单侧边线绕行 | 模型=1(左)或 2(右) | 里程 ≥ `DETOUR_D_EXIT` **且** 双边线恢复稳定 `RECOVER_FRAMES` 帧 → NORMAL |

- `SLOW_DOWN` 保持**轻量**:只做(1)降到绕行速度;(2)等模型结果;(3)`SLOWDOWN_TIMEOUT_FRAMES` 超时兜底。不塞其他逻辑。其价值:避免高速时突然切入绕行打角(诱发"转出赛道")。
- `type==3`(Vehicle 直行):**不减速**,直接以原速通过并回 NORMAL(保留现有 misjudge 抑制逻辑,仅用于抑制"驶出赛道"误急停)。注:见红块进 SLOW_DOWN 会先减速,若随后判定为直行,应立即恢复原速,不停留减速。

### 3.2 归属与线程模型(消除竞态)
- **状态机拥有者 = 速度线程(5ms,`speed_control` 链路)**。里程累加、控制律都在此,转移也在此推进。
- **模型线程(`thread_model`)只写输入量**:红块在/不在、模型类别。不再直接翻任何状态/`return_flag`。
- 所有状态收进单一结构体 `DetourCtrl`(见 §5.1),`calculate_far_differ()` 内现有的 `static` 隐藏状态(`detour_target` 等)全部提升进该结构体。

---

## 4. 绕行段控制律

### 4.1 边缘扫描 `detour_edge_scan(dir)`(替代 `detour_trail`)
扫"车贴着那侧赛道边线的外缘"。相对现状的关键修改:

| 项 | 现状 `detour_trail` | 本设计 |
|---|---|---|
| 扫描对象 | 障碍物黑边(走出视野即丢) | 车贴着那侧的**赛道边缘**(全程可见) |
| 扫描行 | 仅 `far`(60)附近 8 行 | 从近(`WANT_START_ROW`)到中段多行,**近处优先**(近处最可信) |
| 扫描方向 | 全行找跳变 | **从中间向贴边侧扫第一个稳定白→黑跳变**(隔壁在更外侧,天然扫不到) |
| 跳变判据 | 3白2黑/2黑2白 | 白→黑跳变,且**外侧持续黑 `DETOUR_BLACK_CONFIRM` 像素**(否决障碍内部孤立黑块) |
| 有效性 | 返回 0(兼表"丢"与"列0",歧义) | 返回**列号 + 独立 `edge_valid` 标志**(进 `DetourCtrl`) |
| 起点 | 正中(列 80) | **起点偏置** `DETOUR_SCAN_START_BIAS`,越过障碍中央区,跳过障碍内部黑块 |

**可信度门限**(强化现有思路):多行中至少 `DETOUR_MIN_ROWS` 行命中、且 ≥`MIN_STREAK` 行连续、各行跳变列彼此接近(列差阈值内)才算 `edge_valid`;否则本帧标记丢线,保持上一帧目标。

**防障碍内部黑块干扰的三道防线:**
1. 扫描起点偏置(越过障碍中央区)。
2. 多行一致性(孤立黑块跨行不连续、列不稳定,过不了门限)。
3. 外侧持续黑确认(障碍内部黑块外侧很快又是白,持续黑长度不够 → 否决;真边缘外侧是蓝布黑区,持续黑)。

### 4.2 跟踪目标 = 边缘 + 内侧余量
```
左绕(dir=1): target_col = edge_col + DETOUR_MARGIN
右绕(dir=2): target_col = edge_col - DETOUR_MARGIN
differ = target_col - START_MIDDLE_COLUMN   // 喂给现有外环→内环 PID 级联
```
- `DETOUR_MARGIN`:内侧余量列数,单一可调宏(想压线改小)。
- 误差喂入**现有 PID 级联**(`differ_outer_pid`→`dir_inner_pid`),不另起控制器。
- 保留现有绕行机制:外环积分冻结、内环输出上限放大 `LIMIT_TURN_MAX`。
- 平滑:低通(α)+ 每帧限幅(slew),`target_col` 状态提进 `DetourCtrl`。

### 4.3 切出 / 切回平滑(用里程分段,不单列子状态)
DETOURING 内部按里程分三段,只调 margin 与速度,控制律不变:
```
里程 [0, D_OUT)        切出段:margin 由 0 平滑增至 DETOUR_MARGIN  → 斜插贴边,不硬拐
里程 [D_OUT, D_BACK)   保持段:margin = DETOUR_MARGIN,稳定贴边
里程 [D_BACK, D_EXIT)  切回段:margin 平滑减至 0,并混入恢复的中线误差 → 自然回中
里程 ≥ D_EXIT 且双边线恢复稳定 RECOVER_FRAMES 帧 → NORMAL
```
- 切出渐增 margin:解决"猛打角直接转出赛道"。
- 切回渐减 margin + 混中线:平滑回中,不压图片(里程到位后才回,而非红块一消失就回)。
- `D_OUT/D_BACK/D_EXIT` 按障碍物 17cm 长度推算,均为可调标定宏。

### 4.4 丢线兜底(里程前馈)
边缘扫描标 `edge_valid=false` 时:
- 保持上一帧 `target_col`(不乱动);
- 连续丢 > `LOST_MAX` 帧 → 退化为"按当前里程段预期 margin 缓慢趋向"(里程前馈兜底);
- 全程有里程兜底:即便某段完全扫不到边缘,也能靠里程把绕行走完。这是对"贴边时扫线不可靠"的最强保险。

---

## 5. 数据结构与里程

### 5.1 集中状态结构 `DetourCtrl`(放新建 `detour.h`)
```cpp
enum DetourState { DETOUR_NORMAL, DETOUR_SLOW_DOWN, DETOUR_DETOURING };

struct DetourCtrl {
    volatile DetourState state;   // 状态机当前态
    uint8_t  dir;                 // 1=左绕(咬左线) 2=右绕(咬右线)

    int32_t  encoder_dist;        // 绕行里程累加(脉冲,左+右);进入 DETOURING 清零
    int16_t  slowdown_frames;     // SLOW_DOWN 计帧,超时兜底

    float    target_col;          // 跟踪目标列(低通+限幅后)
    uint8_t  edge_col;            // 本帧扫到的边缘列
    bool     edge_valid;          // 本帧边缘是否可信(替代返回 0 的歧义)
    uint8_t  lost_count;          // 连续丢线帧数 → 触发里程前馈兜底
    uint8_t  recover_count;       // 双边线恢复稳定帧计数(退出确认)
};
extern DetourCtrl detour;
```
- `dir` 由模型类别一次性定下(消除现状两处各自从 `last_model_type` 推导的不一致)。

### 5.2 里程累加(精确版,放 5ms 速度线程)
在 `speed_control()` 内 `clear_count()` 之后(与脉冲读取同步,不漏采样):
```cpp
if (detour.state == DETOUR_DETOURING)
    detour.encoder_dist += (int32_t)encoder.left + (int32_t)encoder.right;
```
- 比现有 `judge_roadblock`(放 15ms 图像线程,会漏采样)更准。
- 进入 DETOURING 时 `encoder_dist = 0`。
- 累加器用 `int32_t`(`encoder.left/right` 为 int16,长距离累加防溢出)。

---

## 6. 删 / 改 / 加 清单

### 删除(脆弱链路)
- `boundary::detour_trail()` —— `get_image.cpp:405-464`
- 陀螺仪绕行角度退出:`model_turn_angle`/`model_return_angle`/`MIN_TURN_ANGLE` 相关 —— `direction.cpp:233-250` 及 `control.cpp`/`main.cpp` 中用角度判退出的分支
- `calculate_far_differ()` 内基于 `detour_trail` 的绕行分支与 `RETURN_DEVIATION`/multiplier 那套 —— `get_image.cpp:675-770`
- 模型线程翻 `return_flag` 的跨线程逻辑 —— `main.cpp:381-392`
- **原方案的调试输出全部清除**:
  - `control.cpp` 中 `printf("[DETOUR]...")`(进入阶段、200ms 周期状态、绕行结束三处)—— `control.cpp:185-186, 198-204, 238-239`
  - `main.cpp` 中 `printf("[DETOUR]...")`(进入回赛道阶段)—— `main.cpp:388-389`
  - `get_image.cpp` 中绕行循迹线绘制(基于 `detour_trail` 结果)—— `get_image.cpp:101-106, 722-731`

### 新增
- 新模块 `project/code/detour.h` / `detour.cpp`
- `enum DetourState` + `struct DetourCtrl`(§5.1)
- `detour_edge_scan(dir)`:贴边侧边缘扫描(起点偏置 + 外侧持续黑确认 + 多行一致性)(§4.1)
- `detour_state_update()`:速度线程推进状态机(§3)
- `detour_differ()`:按里程分段算 margin → target_col → differ(§4.2/4.3/4.4)
- 里程累加(§5.2)
- 集中标定宏(§7)
- **重构调试输出**(§8.1):统一的绕行调试输出,替代散落的 `[DETOUR]` printf,集中在 `detour.cpp`,由单一开关宏 `DETOUR_DEBUG` 控制开关

### 修改
- `speed_calculate_dir()`(control.cpp):绕行分支改为读 `DetourCtrl`、调 `detour_differ()`
- 状态机进入点:红块→SLOW_DOWN;模型→DETOURING/直行
- 保留:绕行速度因子(`TURN_SPEED`/`DETECT_DECREASE_SPEED`)、内环输出放大 `LIMIT_TURN_MAX`、misjudge 抑制、type==3 直行

---

## 7. 集中标定宏(均为实车标定值,当前值不一定可靠)

```cpp
// —— 里程(脉冲;障碍物长 17cm;需实车标定)——
#define ENC_PULSE_PER_CM        (150)   // 脉冲/cm,实测标定(工程旧经验值 100~190 不一致)
#define DETOUR_D_OUT            (...)   // 切出段终点(里程)
#define DETOUR_D_BACK           (...)   // 切回段起点(里程)
#define DETOUR_D_EXIT           (...)   // 退出里程

// —— 横向 ——
#define DETOUR_MARGIN           (...)   // 内侧余量列数(想压线改小)
#define DETOUR_SCAN_START_BIAS  (...)   // 扫描起点偏置(防扫到障碍内部黑块)
#define DETOUR_BLACK_CONFIRM    (...)   // 白→黑后外侧持续黑像素数

// —— 可信度 / 退出 ——
#define DETOUR_MIN_ROWS         (...)   // 多行命中下限
#define DETOUR_MIN_STREAK       (...)   // 连续命中行数下限
#define DETOUR_LOST_MAX         (...)   // 连续丢线帧数 → 里程前馈兜底
#define DETOUR_RECOVER_FRAMES   (...)   // 双边线恢复稳定帧数(退出确认)
#define SLOWDOWN_TIMEOUT_FRAMES (...)   // SLOW_DOWN 超时兜底帧数
```

实车已知量(供标定起点):识别距离红块前 10–20cm;障碍物长 17cm。

---

## 8. 调试输出(重构)

### 8.1 统一调试输出
原方案的 `[DETOUR]` printf 散落在 control.cpp/main.cpp 三处、绘制在 get_image.cpp,全部清除后,在 `detour.cpp` 重构为**单一调试函数** `detour_debug_print()`,由开关宏控制:

```cpp
#define DETOUR_DEBUG  (1)   // 0=关闭所有绕行调试输出
```

- **状态转移日志**(事件触发,非周期):NORMAL→SLOW_DOWN→DETOURING→NORMAL 每次转移打印一行,含触发原因(红块/模型类别/里程到位)。
- **周期状态日志**(节流,如每 200ms 一次,沿用现有节流计数思路):打印
  `state | dir | encoder_dist | edge_col | edge_valid | lost_count | target_col | differ | speed`。
- **可视化**(可选,沿用现有 IPS 绘制框架):在二值图上画出当前 `edge_col` 与 `target_col` 两条线,替代原 `detour_trail` 循迹线绘制。
- 所有输出集中在 detour 模块,`DETOUR_DEBUG=0` 时编译期关闭,不影响运行性能。

## 9. 测试方法

嵌入式项目,无法纯单元测试,采用分层验证:

1. **离线图像回放(优先,不上车)**:抓取若干二值帧——贴左/右边线、障碍居中、障碍内含黑块、弯道——喂给 `detour_edge_scan`,验证:扫到的列正确、障碍内部黑块不干扰、弯道不丢线。
2. **里程标定**:定速直行已知距离(如 50cm),读 `encoder_dist`,反算 `ENC_PULSE_PER_CM`。
3. **状态机日志**:绕行全程打印 `state / dir / encoder_dist / edge_col / edge_valid / target_col`,逐段核对转移点。
4. **实车分段调参**:切出(不冲出线)→ 保持(稳定贴边)→ 切回(不压图片、平滑回中);先过直道,再上弯道/发卡/环岛。

---

## 10. 风险与缓解

| 风险 | 缓解 |
|---|---|
| 里程标定漂移(打滑/滤波)致早退/晚退 | 退出 = 里程 + 双边线恢复双确认;参数集中可调;先离线后实车 |
| 切出初期误扫障碍内部黑块 | 起点偏置 + 多行一致性 + 外侧持续黑确认三道防线 |
| 绕行某段完全扫不到边缘 | 里程前馈兜底(`LOST_MAX` 后按里程走完) |
| 弯道中绕行 | 咬边线天然跟弯;退出靠里程不靠角度 |
| 重构引入回归 | 保留现有 PID 级联/速度因子/misjudge;分阶段实现,旧逻辑删除前先验证新链路 |
