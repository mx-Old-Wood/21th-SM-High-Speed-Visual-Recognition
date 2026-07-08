# 绕行(Detour)子系统 背景摘要

> 目的:让零上下文的读者(新对话/队友)快速理解绕行子系统的设计意图、关键约束和当前状态。
> 关联文档:设计 spec [specs/2026-06-30-detour-refactor-design.md](specs/2026-06-30-detour-refactor-design.md);实现记录 [plans/2026-06-30-detour-refactor.md](plans/2026-06-30-detour-refactor.md)。

---

## 1. 项目是什么

LoongArch LS2K0300 智能车竞赛固件,C++17,多线程实时(SCHED_FIFO)。视觉循迹跑白色 PVC 赛道(蓝布背景),**二值化后:赛道=白(255),背景=黑(0)**。赛道含直道、弯道、发卡弯、环岛。

赛道**中央**会摆红色色块 + 其上方紧挨一张图片(整体长约 **17cm**),小车需识别图片类别后**绕行**通过。模型输出:`1=左绕`、`2=右绕`、`3=直行(不绕)`、`0=无`。

**坐标约定(重要):** 二值图 `image_buffer[ROW=120][COL=160]`,**行 0 在顶部,行号越大越靠近车(图像底部)**。`WANT_START_ROW=100`(近)、`WANT_END_ROW=40`(远);`START_MIDDLE_COLUMN=80`、`LEFT_BOUNDARY_COLUMN=32`、`RIGHT_BOUNDARY_COLUMN=128`。

**线程/数据流:** 图像线程(15ms,CPU1)产出赛道状态,速度线程(5ms,CPU0)消费。绕行状态机运行在速度线程。编码器 `encoder.left/right` 每 5ms 刷新,是脉冲增量。

---

## 2. 绕行子系统现在怎么设计(方案)

**一句话:** 绕行时跟踪"车当前贴着的那一侧赛道边线的外缘 + 内侧余量",由显式状态机驱动,用编码器里程作退出主依据。

- **独立模块** `project/code/detour.{h,cpp}`,全局 `DetourCtrl detour`。
- **显式状态机**(速度线程独占):`NORMAL → SLOW_DOWN → DETOURING → NORMAL`。
  - NORMAL:正常双边线循迹;见红块 → SLOW_DOWN。
  - SLOW_DOWN:减速等模型结果;model 1/2 → DETOURING;model 3 → 直行(不减速)回 NORMAL;超时兜底。
  - DETOURING:咬单侧边线绕行;退出靠里程(见下)。
- **绕行段扫描** `detour_edge_scan`:从图像中间**向贴边侧**扫第一个稳定"白→黑"跳变(左绕向左/右绕向右)。多行一致性 + 外侧持续黑确认 + 起点偏置三道门限。
- **跟踪目标** = 边缘列 ± `DETOUR_MARGIN`(内侧余量),误差喂给现有外环→内环 PID 级联。
- **切出/切回**:DETOURING 内按里程分三段调余量(渐增→保持→渐减),平滑不硬拐。
- **退出**:里程 ≥ `DETOUR_D_EXIT` **且**双边线恢复 + 中线居中 稳定 N 帧 → NORMAL;另有 `DETOUR_D_FORCE_EXIT` 里程强制退出兜底。

---

## 3. 为什么这么设计(关键洞察 —— 最值得先读)

这些是踩过坑、反复澄清后才定下的,直接决定了方案形态:

1. **红块可见性是分段的**:绕行开始能看到红块,但前进和绕回过程中看不到。
   → **红块消失 ≠ 障碍已过去**。所以红块只能作"进入绕行"的触发,**绝不能用红块消失判退出**(否则车在障碍旁就回中,压到图片)。退出必须用**编码器里程**。

2. **绕行贴边时,正常双边线扫线不可靠**:车贴边时视野里自己赛道占比小,蓝布背景和隔壁赛道占比大,双边线容易扫错、窜到隔壁赛道。
   → 绕行段**不用**正常双边线,单独扫"贴边那侧的边缘";且**从中间向外扫第一个跳变**,隔壁赛道在更外侧,天然扫不到。

3. **障碍在赛道中央,弯道里也会出现障碍(沿切线居中)**。
   → 退出**不能用陀螺仪转角积分**(弯道本身在转,无法区分"绕行转"和"弯道转")。用里程,不受弯道转角干扰;咬边线也天然跟弯。

4. **旧实现的问题**(重构前):扫障碍黑边(障碍走出视野即丢反馈→咬不住、转出赛道)、角度积分退出(弯道失效)、状态机是散在三文件三线程的隐式三 bool(`turn_flag/return_flag/model_type`,volatile 非原子,有竞态)。重构逐一解决。

---

## 4. 关键约束与标定值

- **障碍物长 17cm**;一般在红块前 **10–20cm** 识别出类别。
- **左绕咬左线,右绕咬右线**(`dir`:1=左/2=右);内侧余量 `DETOUR_MARGIN` 想压线就改小。
- **障碍二值化后内部可能有黑块** —— 靠"起点偏置越过中央 + 多行一致性 + 外侧持续黑确认"避免误扫。
- **实车标定值(占位,必须实测)**,都在 `detour.h`:
  - `ENC_PULSE_PER_CM`(脉冲/cm,工程旧经验 100~190 不一致,必重标)
  - `DETOUR_D_OUT / D_BACK / D_EXIT / D_FORCE_EXIT`(里程分段点,按 17cm 推算)
  - `DETOUR_MARGIN`、`DETOUR_SCAN_START_BIAS`、`DETOUR_BLACK_CONFIRM`
- **调试**:`DETOUR_DEBUG` 开关控制 `detour_debug_print`(状态转移事件 + DETOURING 200ms 节流日志)。

---

## 5. 当前状态

- **重构已完成并编译通过**(分支 Thread-mx,commit `f6532d1e2`→`6240853de`)。已含首帧播种、里程强制退出、SLOW_DOWN 超时不卡三项鲁棒性修复。
- **未上车、未标定** —— 上面的标定值都是占位。建议标定顺序:离线回放验证 `detour_edge_scan` → 里程标定 → 实车分段调(切出不冲线→稳定贴边→切回不压图)→ 直道先过再上弯道/发卡/环岛。
- **工作树有未提交的预存改动**(与绕行无关,会话前就在):`deal_model.cpp/.h`(model_index_categorize 签名重构、last_model_type volatile)、`direction.h`(SET_DIFFER_TYPE 5→2)、`system_initialization.h`(TCP/显示/IP 配置)。由项目负责人决定何时提交。

---

## 6. 想深入时看哪里

- 设计动机、方案细节、风险 → spec 文档。
- 逐任务改了什么、对应 commit → plan 文档。
- 代码:`project/code/detour.{h,cpp}`(核心);集成点 `control.cpp`(状态机接入速度/差速)、`get_image.cpp`(calculate_far_differ 绕行分支)、`main.cpp`(模型线程 ROI/触发)、`direction.cpp`(PID anti-windup 门控)。
