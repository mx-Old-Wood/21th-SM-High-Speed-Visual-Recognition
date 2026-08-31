# 项目交接：红块模型与通用绕行链路

更新时间：2026-07-17（最长白色深度带回程恢复）

本文只记录当前代码基线、已经过实车验证的结论、遗留问题和踩过的坑。若聊天历史或旧日志与本文冲突，以当前代码和本文为准。

## 0. 2026-07-17 当前唯一有效基线：最长白色深度带回程恢复

当前代码基于提交 `03b041165`，仍使用：

```text
CUT_OUT -> PASS -> RETURN
```

没有恢复PIVOT、按峰值比例回绕或第二套yaw-rate源。上一轮入口/LIVE弯向分类、
外绕分级角、-15deg EDGE限制、35000脉冲晚到走廊和停止逻辑已经完整删除；
原有EDGE扫描、连续确认、走廊和十字退出保持提交基线行为。

2026-07-17实车日志中两次绕行的`route`始终UNKNOWN，外绕强化没有起作用；
最长白列也始终为0。当前恢复重心改为最长白色“主导深度带”，控制优先级为：

```text
已确认的基线返回EDGE
-> 已确认的唯一白色深度带
-> 严格十字位姿HEADING
-> 原-18deg/横向guard逻辑
```

不再使用“左右各一条最长列且终止行差<=8”的双列等深门槛。图像线程从近端
每个白色连通段内每2列计算一次纵向可通行深度，将距离本段最深列不超过10行的
连续列合并成深度带。深度带至少6列宽、最深端到66行以内；近端白域允许为入口
宽度0.35..1.45倍。目标列取主导带按深度加权的中心。

若存在两个得分相差不足6的深度带，按十字多分支歧义拒绝。首次确认仍必须在
预期返回侧，连续3个独立图像帧且帧间目标移动不超过12列；短丢失2帧撤销。
`straight_cross_candidate`不再屏蔽白路径，因此十字入口的唯一纵深方向可以预热；
进入宽开阔区后`open_region_candidate`仍会屏蔽，避免追入左右支路。

白路径在PASS只预热，`body_clear`后才可通过现有图像外环控制。它不参与NORMAL
交接条件。外向归一化航向限制在约`[-22deg,0deg]`，角速度不超过40deg/s。
RETURN既无确认EDGE也无确认走廊时速度因子不超过0.24，包括白路径控制期间。

关键日志：

```text
[DETOUR] run ... white=候选/确认计数/丢失计数/已确认/列/最深行/近端宽度/是否控制
[DETOUR] run ... band=主导带左列-右列 score=最优/次优 wrej=拒绝位掩码
[DETOUR WHITE] confirmed ... band=... score=...
```

`wrej`：bit0宽度，bit1无近端白域，bit2纵深不足，bit3深度带过窄，bit4多路径
歧义，bit5不在预期返回侧，bit6尚未front_clear/红块未清/处于宽开阔区。

静态验证：

```text
cmake --build /tmp/YUYU_LS2K0300-codex-build --clean-first -j4
[100%] Built target project
git diff --check
```

实车尚未验证。第一轮先看PASS中的`band/score/wrej`：有效唯一带应累计到3并输出
`[DETOUR WHITE] confirmed`；进入RETURN且基线EDGE缺失时应出现`mode=EDGE`且
`white`最后一位为1。若仍为0，按`wrej`只调整对应门槛，不再恢复弯向分类。

## 0A. 2026-07-17 历史方案：比例HEADING回绕（已回退）

以下为已回退方案的原始记录，只用于解释对应历史日志，不得视作当前代码行为。

当前绕行仍只有三个阶段：

```text
CUT_OUT -> PASS -> RETURN
```

控制所有权保持单一：

```text
CUT_OUT：HEADING或稳定EDGE二选一；近障碍始终HEADING
PASS：安全航向带内可使用稳定EDGE，否则HEADING
RETURN：始终HEADING；EDGE和走廊只做NORMAL交接观测
```

RETURN不再寻线回赛道。进入RETURN时冻结：

```text
return_start_heading = PASS结束时的外向航向
return_request = clamp(0.50 * cutout_peak, 14deg, 18deg)
return_target = clamp(return_start_heading - return_request, -6deg, +2deg)
return_applied = return_start_heading - return_target
```

`cutout_peak`只在CUT_OUT累计，PASS中的航向变化不能放大回绕请求。
`[-6deg,+2deg]`是最终目标的安全边界，因此极端起始航向下`return_applied`
可能不同于`return_request`；日志必须同时观察两者，不能只看比例值。
RETURN由原有HEADING闭环直接拉到`return_target`，不创建PIVOT、REC、HOLD、
曲率辅助或第二套yaw-rate源。实际航向进入目标0.5deg后锁存`target_reached`；
若此时仍没有NORMAL交接证据，目标每5ms向0deg回退0.10deg，速度限制0.24，
只回正等待，不继续向赛道内侧横穿。

PASS不得直接退出。车身清障后必须先进入RETURN并完成比例回绕，之后才允许交接。

NORMAL交接使用两级图像证据：

```text
强证据：车身近端连通走廊连续3个独立图像帧；
         入口宽度比0.55..1.35、至少5行/4连续、近端覆盖车身中心、
         不允许近端分支，中点/宽度步长和局部拟合均合格。

后备证据：返回侧同一边线连续4个独立图像帧；
           首次获取必须在冻结入口宽度给出的返回侧带内，
           路径至少5行/4连续、宽度比0.45..1.35、帧间移动不超过12列，
           且当前边线目标距冻结入口中线不超过14列。
```

两级证据都必须同时满足：

```text
NORMAL中线当前有效且偏差<=12列
body_clear
red_clear
return_target_reached
外向归一化航向位于[-6deg,+4deg]
```

满足后锁存8个5ms速度周期，再调用普通`detour_finish()`交给NORMAL。
锁存期间图像短时丢失不撤销，但车身、红块或航向条件失效会清零。
里程、单帧边线、纯开阔白域和影子横向位置均不能授权退出。

绕行专用十字方案已经清除：

```text
无障碍后十字TTL
无open-region十字确认
无十字一级/二级搜索
无cross_pose/cross_handoff
无绕行结束后主动启动CROSS_STRAIGHT
```

正常元素链中的`probe_straight_cross()`和`search_cross_road()`仍保留；绕行只按普通
元素冻结/恢复接口保存现场状态，不再为十字设置特殊恢复语义。NORMAL入口快照也不再
依赖额外的`probe_straight_cross()`门控；正常十字运行态仍阻止合成补线写入HISTORY，
十字状态清除后，稳定双边线/宽度测量合格即可让出口新快照覆盖十字前旧HISTORY。

关键日志：

```text
[DETOUR RETURN] peak/start/ratio/request/applied/target
[DETOUR RETURN] target_reached dist/heading/target
run.return=start/request/applied/frozen_target/target_reached
run.normal=track_ready/heading_aligned
handoff_latch corr/... single/... normal/dev
done reason=normal_handoff
```

已完成静态验证：

```text
cmake --build /tmp/YUYU_LS2K0300-codex-build --clean-first -j 4
[100%] Built target project
git diff --check
```

实车尚未验证。首轮只调整`DETOUR_RETURN_PEAK_RATIO`，建议范围0.45..0.55；
不要同时改sweep/target限幅，否则无法区分比例误差与边线交接证据误差。

## 0X. 2026-07-17 历史基线：旧RETURN边线/十字/曲率方案（已失效）

本节对应已经删除的旧实现，只用于解释历史日志，不得按此恢复代码。

当前绕行只有三个阶段：

```text
CUT_OUT -> PASS -> RETURN
```

转向时刻只有一个模式取得控制权：

```text
NONE / EDGE / HEADING
```

控制边界：

```text
图像线程：更新NORMAL入口快照，发布EDGE/走廊/曲率观测和本次绕行的严格十字/车身连通开阔区候选。
5ms速度线程：唯一拥有phase、steer_mode、清障、图像确认和退出状态。
方向10ms内环：将当前唯一模式转成最终yaw-rate set，模式切换清积分并限制每次10deg/s跳变。
电机层：只做前进速度+角速度环差速混合和轮速非负限制。
```

禁止恢复以下并行链路：

```text
PIVOT / BRAKE / RECOVER等额外CUT_OUT状态
内轮反转或负轮速目标
为滚动切出单独重置速度PID/方向PID
红框、十字元素或影子航位直接生成另一套yaw-rate/目标列
```

滚动切出不是新阶段。它只是在原有 `CUT_OUT + HEADING` 内临时收紧电机差速混合，
退出后仍回到同一个CUT_OUT控制器，不存在第二套阶段推进和恢复逻辑。

阶段行为：

```text
SLOW_DOWN：方向未分类时继续使用NORMAL的边线、元素和角速度闭环；
           绕行状态机将前进速度限制5%，差速限制为该低速基准的35%。
           红块本身不能越过状态机修改电机设定；方向确定后立即进入CUT_OUT。
           已删除模型确认后的轮速停稳等待：实车证明110ms等待会使rbm从57推进到68，
           起绕距离由42.5cm缩到27cm，直接造成APPROACH MISS。
CUT_OUT：模型方向确定后立即进入原有CUT_OUT并开始滚动建角，不再等待停稳。
         近障碍或红框底边可有效标定距离时，横向安全前由HEADING唯一持权，
         目标至少30deg；剩余距离<=18cm且安全余量仍为负时有界提高到32deg。
         横向安全前最大滚动差速系数为0.30，内轮最低只能到0，不允许反转；
         滚动差速与速度包络共用approach_lateral_safe，前角达到统一横向安全线后退出，
         不再用固定航向阈值提前释放。
         EDGE在HEADING持权时只预热。只有无有效估距且非近障碍的普通入口，
         才沿用+26deg建角、10deg后允许稳定EDGE接管的通用路径。
         速度因子从5%重置并逐步升高；近障碍或有效估距入口在横向安全前
         共用同一保护条件：航向距本次30/32deg目标仍超过2deg时保持5%，
         接近目标后才逐步升高且仍限制0.24；
         近障碍在横向安全后到front_clear前仍不超过0.32。
         bottom/area的near阈值不再独占基础安全速度，避免55/56行抖动改变控制行为。
         横向安全线统一由障碍半宽6.0cm + 基础余量4.5cm + 必需余量2.0cm计算，
         不允许控制、PASS安全带和MISS诊断各自使用不同安全距离。
         左绕只偏好图像中心左侧边线，右绕只偏好右侧，中心+/-6列为无惩罚带。
         HEADING持权期间仍计算EDGE外环误差用于预热，但最终转向只服从HEADING。
         外向yaw-rate最大120deg/s，航向18~28deg线性收紧，28deg后禁止继续外打。
PASS：每5ms根据影子位姿和车头内侧角计算最小安全外向航向，每帧最多下调2deg；
     开始观察切出反侧的原赛道边线：左绕偏好图像右侧，右绕偏好左侧。
     只在连续链、局部拟合和入场宽度0.45~1.35倍均合格的候选中，
     轻度偏好更靠返回侧的一条，拒绝窄碎片和十字合并宽白域。
     EDGE只在[安全下限, 下限+4deg]内接管，外打在上限收紧为0，内打在下限收紧为0。
     EDGE越界或丢失时由HEADING回到安全带中心，避免长时保持大外向角。
     PASS同时保留一条普通循迹交接证据：当前返回边线已确认、EDGE请求不再外推、
     NORMAL中线有效且偏中心不超过12列、目标距冻结入口参考不超过14列。
     合格证据保留40个5ms周期（约200ms），用于跨越视觉证据与body_clear的时序差；
     body_clear且red_clear时直接reason=pass_track_handoff退出并恢复普通循迹，
     不恢复CROSS_STRAIGHT。这是十字出口/短直道接U弯的首选交接路径。
     front_clear进入PASS后，同时从车身近端连通白域计算近端/远端中线斜率差，
     提前积累后续弯道证据；PASS中的曲率只观测，不改变安全带、EDGE或退出。
RETURN：进入时冻结入场参考，并根据影子位姿计算剩余外偏。
        沿用PASS的反侧候选策略，丢线后从图像中心反侧带重新搜索，
        不再用CUT_OUT旧边线引导扫线。
        PASS/RETURN共用返回边线身份确认：首次获取使用返回侧位置与入口宽度约束，
        连续3帧确认后只按帧间连续性跟踪，允许同一边线跨过图像中心。
        当前确认边线有效且图像外环请求为内向时EDGE取得回程控制；若请求为外向，
        保留边线身份但立即由HEADING兜底，禁止“EDGE持权但安全层输出钳为0”造成长时直行；
        单帧丢失立即由HEADING兜底，
        连丢两帧才撤销边线身份。无确认边线且guard未到时HEADING基础目标为-18deg。
        PASS/RETURN曲率使用5个独立图像帧的滑动窗口：同号弯道至少3/5帧且
        平均幅值>=0.20才确认，直道要求最近4帧至少3帧；单个UNKNOWN不会清空，
        相反符号弯道、严格十字或开阔区证据会立即撤销通用曲率确认。
        已确认弯道只在RETURN、body_clear、guard未到、无当前确认EDGE、无严格十字/
        开阔区且走廊未确认时，给现有HEADING目标叠加有符号的+/-3deg。
        POS表示图像远端路径向物理左弯，NEG表示向物理右弯；换算到绕行外向坐标后，
        左绕POS/右绕NEG使用-15deg，左绕NEG/右绕POS使用-21deg。
        该偏置不创建第二个yaw-rate源，仍由原HEADING闭环和斜率限制输出；
        曲率确认、支持数或辅助状态均不得进入recover_count和任何退出授权。
        当前完整车身连通走廊连续3个图像帧确认后，若当前返回边线也已确认且
        外向航向不超过+10deg，即可将控制交回NORMAL；没有当前确认返回边线时，
        航向不再外向(<=0deg)或已经进入11.75cm guard即可开始交接。
        交接一旦开始锁存到8个速度周期完成，走廊随后短时丢失不再清零；
        body_clear、red_clear或return_intent失效仍会立即取消。
        guard后未获得完整走廊时用HEADING 0deg
        防止继续横穿。视觉交接退出不再要求走廊与11.75cm guard必须同时出现。
        走廊交接每帧仍要求绕行侧边界接近入口中线+/-14列、入场宽度、
        车身近端播种和分支/连续性几何校验。
        完整走廊已确认时不再要求影子横向窗口；实车已证明视觉走廊和NORMAL
        均可接管时，影子横向误差会额外拖延13cm以上并触发不必要的弯道预跟随。
        非十字直角弯的走廊例外仍只在RETURN前9000脉冲、仅ENTRY_BAND失败、
        无分支且NORMAL中线有效时作为bend corridor候选；宽度比、连通、分支和
        局部拟合门槛不放宽。它与普通完整走廊使用相同的3帧确认和退出授权，
        不再存在独立anchor/guide/hold/acq控制子系统。
        返回边线的初次候选与冻结入口参考比较，容差为入口宽度25%并限幅14~20列；
        确认期间允许预热图像目标，但只有连续3帧后EDGE才取得最终控制权。
        它在十字场景中同时授权二级有界搜索，但仍不能授权退出。
        RETURN仍保持外向航向时速度因子上限为0.24，跨过0deg后恢复RETURN的0.40。
        进入11.75cm保护带后一次性锁存guard；无视觉时HEADING改拉0deg，不再持续横穿赛道。
        车身连通走廊独立从近端两行的中心+/-4列白段播种，不复用咬线评分最高链；
        逐行跟踪与上一行重叠的同一白段，远端不再强制覆盖固定图像中心。
        验证多行连续、近端中心带、近端分支、中点/宽度逐行变化、
        入场宽度0.55~1.35倍和近端局部切线，连续3个新图像帧后确认。
        走廊从进入RETURN开始累计；当前确认返回边线允许走廊在+10deg内及时交接，
        guard仍是无当前返回边线时-10deg回归意图的替代证据，不是视觉交接必选项。
        走廊确认不要求普通左右boundary同时恢复，也不要求整段近似直线；
        因此可用于直道后接弯。容忍丢一帧，连丢两帧撤销。
        十字按相对障碍的时间顺序处理，不按“最近见过十字”处理：
        十字->障碍表示十字已经在车后，必须忽略；障碍->十字才可能需要回中补线。
        严格双侧十字拐点只有在front_clear后且阶段为PASS/RETURN时才启动20个图像帧
        （约400ms）的现场TTL；TTL之外的历史十字、NORMAL/SLOW_DOWN十字状态均无效。
        真正锁存十字还要求进入RETURN、body_clear、TTL仍有效，并且车身近端连通开阔区
        连续3个独立图像帧合格。纯开阔区不能独立确认十字，不能把U弯、宽弯或邻道
        白域标成十字；确认来源只允许source=1（障碍后严格拐点+连通开阔区）。
        元素冻结快照不得跨越绕行恢复旧CROSS_STRAIGHT。
        十字证据锁存后，当前无确认返回边线时使用HEADING，
        基础目标为atan2(-lateral,30cm)并限幅+/-18deg。
        在原赛道走廊未确认时，一级搜索至少保持-12deg内向航向，直到lateral=-2.5cm。
        只有严格单EDGE已连续3帧确认，才从该位置开始二级搜索：至少-8deg、速度不超过0.28，
        并以lateral=-8cm或新增9000脉冲为硬上限；没有该证据或达到任一上限时归零等待。
        一级/二级只在当前确认边线丢失时使用HEADING兜底；
        边线重现后按同一条链的连续性重新交给EDGE。
        严格障碍后十字不再被“必须重新获得有界走廊”卡死：
        |lateral|<=8cm且|heading|<=8deg构成十字位姿交接证据；它仍需RETURN、body_clear、
        red_clear、return_intent，并连续8个5ms周期才reason=cross_handoff退出。
        只有已严格确认的障碍后十字交接（走廊或pose路径）调用detour_finish(true)，
        将CROSS_STRAIGHT交给NORMAL补线直行通过十字。未确认十字的普通走廊交接和
        PASS普通循迹交接均调用detour_finish(false)，不得启动十字补线。
        RETURN全局9000脉冲仍只打印return_wait诊断；另一个独立的9000脉冲上限只约束
        已确认十字且单EDGE已确认后的二级搜索，达到后回正等待，仍不退出绕行。
```

红色与清障的权限：

```text
红块：只负责触发、短时观测锁存和退出时red_clear证据。
负压：红块对应的BLDC增量只在SLOW_DOWN生效；进入CUT_OUT后恢复普通BLDC模式判定。
红框局部mask：只排除紧贴红框的伪边缘，不生成安全列或转向目标。
物理清障：只使CUT_OUT->PASS、PASS->RETURN；障碍前沿截止只诊断MISS，不生成额外打角。
元素状态：进入DETOURING时冻结，正常退出时恢复；十字姿态交接只复用CROSS_STRAIGHT。
入口参考：NORMAL无红块时连续3个稳定图像帧，缓存远端中点+近端车身白段宽度。
          触发优先级是HISTORY -> 无历史时的合格CURRENT -> CENTER。
          HISTORY同时播种近端扫线和RETURN宽度校验；触发后冻结，不用元素类型改写。
          如果连合格CURRENT宽度都不存在，按赛题失败策略记entry_invalid并直接恢复循迹，
          不进入一个无法安全退出的RETURN。
          红块帧、已有十字状态或只读正入十字候选帧不得更新CURRENT/HISTORY，
          必须保留更早的干净双边线快照，防止十字合成边界污染entry_mid_col。
```

退出规则：

```text
普通PASS交接：body_clear + red_clear + 200ms内存在稳定返回边线/NORMAL中线证据，
              立即reason=pass_track_handoff，恢复NORMAL但不恢复CROSS_STRAIGHT。
普通RETURN交接：body_clear + red_clear + 当前完整走廊或bend corridor连续3帧确认
                  + return_intent，再连续8个5ms控制帧退出。
严格十字交接：障碍后严格拐点+连通开阔区已锁存，再由普通完整走廊交接，
              或由|lateral|<=8cm且|heading|<=8deg的十字位姿并行授权；
              两者都要求body_clear + red_clear + return_intent，连续8个5ms控制帧后
              reason=cross_handoff退出并恢复CROSS_STRAIGHT。
纯开阔区、历史十字、普通both=1、单EDGE、里程和影子清障均不能单独授权退出。
不再强制lateral必须位于[-2.5,11.75]cm；该窗口仅保留日志诊断。
```

当前关键参数：

```text
SLOW_DOWN speed / diff ratio    0.05 / 0.35
CUT_OUT entry/ramp target       valid z/near: 0.05 until heading target-2deg -> 0.24 until lateral safe
CUT_OUT near after safe         0.32 until front_clear
CUT_OUT calibrated heading     30deg; <=18cm且余量为负时32deg
CUT_OUT rolling diff / exit    0.30 / approach_lateral_safe
CUT_OUT protected build speed   hold 0.05 until outward heading reaches current target-2deg
CUT_OUT fallback heading       +26deg outward
CUT_OUT lateral safety limit   6.0 + 4.5 + 2.0 = 12.5cm from obstacle center
CUT_OUT near steering           HEADING owns entire CUT_OUT; EDGE only preheats
PASS normal handoff evidence    middle<=12col / entry<=14col / TTL 40x5ms
RETURN confirmed edge           inward request -> EDGE; outward request/loss -> HEADING
RETURN before guard/no edge     HEADING -18deg inward
curve observation window        PASS/RETURN 5 image frames; curve 3/5, straight 3/4
RETURN curve HEADING assist     signed +/-3deg before guard; never exit authority
RETURN positive heading speed   0.24 until heading crosses 0deg
RETURN after guard/no vision     0deg
RETURN straight-cross target    atan2(-lateral,30cm), clamp +/-18deg
straight-cross strict TTL       front_clear后20 image frames, about 400ms
straight-cross confirmation     strict TTL + RETURN/body_clear/open region, 3 image frames
straight-cross source           1=post-obstacle strict probe + connected open region; no source=2
open-region width / window      >=1.20 * entry width / RETURN <=12000 pulses
straight-cross primary search   >=-12deg inward until lateral=-2.5cm
straight-cross secondary cue    entry-side edge +/- clamp(0.25*width,14,20), 3 frames, cross-only
straight-cross secondary ctrl   >=-8deg to -8cm/9000 pulses; speed<=0.28
straight-cross pose handoff     |lateral|<=8cm / |heading|<=8deg, with common exit guards
RETURN lateral guard             11.75cm remaining outward offset
heading Kp / max rate           4.0 / 80deg/s
CUT_OUT max outward rate        120deg/s
CUT_OUT legacy near diff cap   0.32; rolling window overrides it with 0.30
CUT_OUT max inward rate         40deg/s before body_clear
CUT_OUT taper                   18..28deg
PASS safe band                  geometry lower..lower+4deg
PASS safe lower slew            2deg per 5ms
RETURN current lateral window  -2.5..11.75cm
normal/safety command slew      10/30deg/s per 10ms
RETURN diagnostic distance      9000 pulses, no control authority
EDGE takeover confirmation      3 image frames
CUT_OUT EDGE enable heading     +10deg outward
RETURN corridor entry band      14 half-resolution columns every candidate frame
RETURN bend corridor exception   only ENTRY_BAND fail / no branch / NORMAL valid / <=9000 pulses
corridor confirmation/revoke    3 image frames / 2 losses
corridor center band           +/-4 half-resolution columns at near rows
corridor width ratio           0.55..1.35 of entry width, absolute 20..90
entry lateral clearance margin  4.5cm base + 2.0cm required
rear body release margin        +2.0cm only for rear lateral body_clear
normal exit dwell               8 speed frames
```

已完成的静态验证：

```text
cmake --build /tmp/YUYU_LS2K0300-codex-build --clean-first -j 4
[100%] Built target project
ctest --test-dir /tmp/YUYU_LS2K0300-codex-build --output-on-failure
No tests were found（当前工程未注册CTest）
git diff --check
```

`detour_logic` 辅助逻辑已并入 `detour.cpp` 的“绕行内部计算辅助”分区，
不再维护独立头文件和脱离主链路的单测；相关验证统一通过主工程交叉编译完成。

实车尚未验证，必须按以下顺序：

```text
1. 架起驱动轮，左/右绕各触发一次，确认HEADING的gyro.set符号左正右负。
2. 速度80的长直道，同一障碍位置左/右各至少5次。
3. 速度140重复直道测试，确认CUT_OUT/PASS不超过28deg持续外打，RETURN必须跨过0并建立内向航向。
4. 直道稳定后再测短直道接十字/直角弯，最后才测发卡和环岛。
```

新日志必看：

```text
phase=CUT_OUT/PASS/RETURN
mode=EDGE/HEADING
pref=OUT/RET，分别表示切出侧/返回侧候选策略
heading=原始积分/归一化外向航向  ht=航向目标
pass=几何安全下限/安全带中心/车头内角安全余量  rev=RETURN正外向航向限速
single_conf=当前返回边线候选/连续确认帧/丢失帧/已锁存；可控制回程但不授权退出
single_ref=入口侧边界参考/动态容差/当前严格边线偏差
corr=当前候选/确认数/丢失数/已确认  guard=横向保护带锁存
shape=入口快照分类/曲率，live=当前现场分类/曲率
curve=滑窗确认分类/平均曲率/支持数/窗口帧数，assist=是否生效/有符号3deg偏置
[DETOUR CURVE] confirm/revoke=曲率确认或撤销事件，包含phase/dist/class/support/window
corrgeo=有效行/连续行/包含车身行/近端包含行/近端分支行/中点跳变/宽度跳变/宽度/宽度误差/局部斜率/局部残差
corrfail=0x位掩码: bit0..11依次为phase/seed/rows/streak/near/branch/midstep/widthstep/range/ratio/local/entry
widthrej=评分最高的RETURN宽度失败候选：平均宽度/入口宽度比/近端边线列；仅reason=6时有效
cross=严格候选/开阔候选/连续帧/已锁存/来源/严格证据TTL；来源只允许0或1
open=车身连通白域宽度比/RETURN局部里程
xsearch=十字一级搜索/二级搜索/已停止，xsd=二级搜索累计脉冲(-1表示未开始)
poseok=严格十字的8cm/8deg位姿交接条件；普通场景不授权退出
DETOUR ENTRY=近障碍CUT_OUT前5000脉冲的20ms瞬态日志，sf/df为速度/差速权限，
             approach=危险角前向位置/距障碍前沿/横向余量/已安全/MISS
DETOUR start中的ht=30且roll=1表示标定入口已立即启用滚动HEADING建角
mix=速度因子/差速系数/滚动切出激活；激活时第三项为1、差速系数为0.30
DETOUR APPROACH MISS=危险角到达前沿预留1.5cm时仍未满足12.5cm横向安全线
DETOUR handoff_latch=完整走廊或严格十字pose已启动8周期交接锁存，查看corr/cross_pose
ctrl=图像外环/唯一模式目标/斜率后set/实际yaw-rate/内环输出
front/body=物理清障事件
body事件的rear_limit/rear_margin=车尾横向释放门槛/相对该门槛余量；横向门槛当前为14.5cm
pass字段第4项为PASS稳定赛道证据TTL；命中后应reason=pass_track_handoff
exit=handoff/corr/intent/red/lat + rc连续退出帧，严格十字可由poseok使handoff成立
```

预期的新日志签名：

```text
十字出口/短直道接弯：cross来源=0，pass TTL>0，done reason=pass_track_handoff。
真正障碍后十字：cross确认=1/source=1，poseok=1或corr=1，done reason=cross_handoff。
标定CUT_OUT初段：start ht=30 roll=1；approach安全前mix第三项=1且差速系数=0.30，
                 安全后应变为0并恢复原CUT_OUT混合。
```

立即停止当轮高速测试的条件：

```text
左绕HEADING输出负号，或右绕HEADING输出正号（符号错）。
CUT_OUT/PASS归一化外向航向>=28deg后唯一模式目标仍持续外向。
body=1后既未reason=pass_track_handoff也未进入RETURN，或RETURN仍有旧REC/YAW_RETURN日志。
RETURN guard=0时航向长时间不向-18deg收敛，但轮速已给出。
RETURN中single_conf未确认时出现mode=EDGE，或EDGE外向请求被钳为0时仍长期保持mode=EDGE。
非严格十字场景中single已确认但corr=0时handoff/rc增长。
普通RETURN无corr确认时出现handoff退出，或single直接使exit成立。
pass_track_handoff发生时PASS稳定赛道TTL为0，或中线/入口偏差明显超限。
front_clear前十字TTL非0，或cross来源出现2（说明历史/纯开阔区再次获得了错误权限）。
cross_handoff发生时cross未确认、poseok=0且corr=0，或没有连续8个速度周期。
走廊未确认时，RETURN的归一化yaw-rate仍出现外向正值。
assist在PASS、guard=1、single_conf当前有效、严格十字/开阔区或corr确认后仍为1。
exit的handoff=0或intent=0时rc仍增长。lat=0仅为诊断，不应阻止rc。
```

已知风险/遗留问题：

```text
1. 影子物理清障依赖约233.7 pulse/cm、红框底边距离表和轮子不打滑，需要实车日志再核对。
   阶段里程仍使用原滤波编码器；影子航位使用本周期左右轮有符号脉冲和，
   避免滤波相位滞后，也避免把制动回滚或原地差速误算成前进。
   它只允许发布front_clear/body_clear阶段事件，不得生成目标列、yaw-rate或取代EDGE/HEADING。
2. PASS的安全带依赖影子横向位移和车身尺寸；外侧空间过小时需重点核对
   `pass=下限/中心/余量`，余量不得持续为负。
3. 11.75cm guard和-2.5cm内限都依赖编码器影子位姿；滑移可能提前回正或使lat退出窗口失配，
   需用新日志核对guard、lateral、exit lat和corr确认的先后顺序。
4. 车身连通走廊收窄比0.55是基于直道失败日志中49.2/47.0/43.9对入口77.2的首版边界；
   十字/U弯若corr仍无法确认，先根据corrfail+corrgeo定位具体失败项，
   不能直接恢复both=1或单EDGE退出。全图白域连通不能单独作为退出证据，因为十字支路也可能同属一个连通域。
5. 当前只通过主工程交叉编译，还不能宣称实车绕行闭环已验证。
6. 车身连通开阔区的1.20宽度比和12000脉冲窗仍需更多实车样本；当前它必须与障碍后
   严格拐点的20帧TTL同时成立，不能单独锁存十字。新日志必须覆盖普通直道/U弯负样本。
7. 十字8cm/8deg位姿交接依赖影子航位；滑移可能提前交接。它只能在严格障碍后十字
   已确认时生效，不能推广为普通RETURN的stable/lost兜底退出。
8. 十字一级/二级搜索仍使用影子横向位置的-2.5cm/-8cm边界；滑移可能使二级搜索过早或过晚停止。
   下轮必须核对single_conf、xsearch、xsd、poseok和corr先后；若搜索已将车带回但corr仍失败，
   先查corrfail，不放宽entry+/-14，也不得让单EDGE取得转向或退出权限。
9. 曲率符号和0.20阈值来自现有图像几何及两批日志，尚未经过左右绕、左右弯的完整实车矩阵；
   首轮必须核对curve确认方向、assist偏置和实际gyro.set方向，符号不符立即停止高速测试。
```

2026-07-15 历史实车根因记录（旧RETURN，当前不再生效）：

```text
CUT_OUT在dist=541时首个EDGE观测立即接管，但20ms图像外环尚未产生指令，
出现ctrl=0/0/0并向前推障碍；约2.3cm后才真正开始外切。
  -> CUT_OUT先由HEADING建角到10deg，同时要求EDGE连续3帧；图像外环在HEADING期间预热。

四帧Explosive置信度0.477/0.492/0.404/0.231全部低于全局0.5门槛，旧逻辑将其当Vehicle直行。
  -> 不降低全局门槛；仅在4帧超时时启用一致兜底：至少3帧同类、均值>=0.35、峰值>=0.45。
     真正类别冲突或无结果仍按Vehicle直行，符合识别失败后不继续绕行的赛题策略。

Vehicle直行后红块短暂丢一帧会对同一障碍再次触发减速/识别。
  -> Vehicle分支复用既有600ms rearm冷却，不新增触发状态。

RETURN曾扫到几何合格但远离entry_mid_col的外侧/邻道EDGE，延迟回归失败处理。
  -> RETURN只接受距entry_mid_col不超过14列的候选；只有这种候选才累计3帧接管确认，
     9000脉冲盲区判断同样要求连续3帧“无可信回归EDGE”。HEADING仍是唯一盲区回拉源。
```

2026-07-15 十字入口历史根因（旧failed/STRAIGHT链路）：

```text
第三次绕行在CUT_OUT将十字白域边缘当作有效EDGE，目标55->81->109列，产生约-187deg/s内向反打，
航向从+28deg提前拉到-4.8deg；随后CUT_OUT的+26deg HEADING再次外拉，清障里程被显著拖长。
  -> body_clear前所有EDGE内向请求统一限幅为40deg/s，左右绕在归一化外向坐标中对称生效。

EDGE在11545脉冲后持续失效，PASS把+21.6deg锁存到21232脉冲，RETURN虽将姿态拉到-8.2deg，
但横向位置已离开原赛道，9000脉冲后以浅角STRAIGHT继续窜道。
  -> PASS盲航上限18deg；RETURN连续3帧无rejoin时使用-18deg目标；failed至少-14deg才STRAIGHT。

该次入口entry_mid_col=95，前两次为76/81，说明十字合成中线污染入口参考。
  -> 入口只取当前可信双边线中点，否则复用NORMAL阶段最近一次可信双边线中点，再否则用图像中心。

日志在return_failed后最终仍reason=single_edge，证明failed状态能重新ready并走正常单边退出。
  -> normal_return显式要求!return_failed；failed不再累计ready，只接受双边线居中连续8帧退出。
```

2026-07-15 首轮三阶段历史根因（旧RETURN命令）：

```text
PASS中有效EDGE绕过CUT_OUT限幅，将航向从22deg推到97deg
  -> PASS与CUT_OUT共用同一最终外向航向包络。

PASS->RETURN时保留约+310deg/s旧指令，10deg/s慢斜率使车继续外转
  -> 进入RETURN清旧指令，前4个10ms内环用30deg/s安全斜率建立新方向。

RETURN的EDGE将已到-5.3deg的内向姿态重新推到+11deg，导致退出反复失效
  -> RETURN EDGE外向请求在-4..0deg收紧，跨过0deg撤销ready并重回HEADING。

RETURN超时时航向仍为+92deg，旧STRAIGHT将该姿态冻结到54742脉冲后才退出
  -> failed先用HEADING target=0回正，姿态非外向后才进STRAIGHT和失败退出。

历史方案曾在等待模型时将yaw-rate set强制为0，实车风险是弯道中主动拉直。
该方案已废弃；当前SLOW_DOWN继续使用正常循迹方向，仅在电机层限速和限差速。
```

## 0A. 历史基线（2026-07-14，仅供排错）

当前代码从 `081f49fd1`（`140直线稳定绕行,开始后续元素绕行`）继续修改，
已不再是该提交的原始行为。本文后续旧章节只作为历史排错记录，不得直接视为当前实现。

当前控制边界：

```text
横向主源只有 EDGE / HOLD / REC
EDGE = 从近端锚点逐行重叠得到的同一白域边线
HOLD = 短丢线保持最后一次 EDGE 目标
REC  = 连通边线持续丢失后的入口参考线恢复

红框不再生成全局安全列，不再否决整条EDGE，不再裁剪走廊或触发风险降速。
红框只负责触发/观测，并逐行排除紧邻当前红框的局部伪边缘。
CORRIDOR 控制源、red_safe_boundary、reason=红区/白域均已删除。
```

2026-07-14 最新实车日志进一步证明，来源枚举精简后仍有旧函数覆盖最终目标：

```text
detour_apply_pre_body_heading_cap() 在 front_clear && !body_clear 时把有效EDGE向外改写
detour_apply_force_return_assist() 在 body_clear 后生成独立回拉目标
阶段硬限幅使日志 src=EDGE 但最终 target 并不是EDGE
force_exit 在无双边线且大航向时仍直接交还普通循迹
```

上述旧目标控制现已实际删除，不是降权保留。当前唯一提交入口是
`detour_commit_target()`：

```text
EDGE -> 车身清障前方向保护 -> 连续滤波 -> 图像边界 -> final
HOLD -> 保持最后EDGE -> 图像边界 -> final
REC  -> 单一恢复目标 -> 车身清障前方向保护 -> 连续滤波 -> 图像边界 -> final
```

2026-07-15 最新控制约束：

```text
入场首目标：相对图像中心至少向绕行侧外切12列；entry跳变16列只在两者兼容时生效，
            发生冲突时最低外切量优先。
front_clear=0：左绕目标不得越过中心向右，右绕目标不得越过中心向左，禁止提前回绕。
front_clear=1 && body_clear=0：EDGE禁止继续外打且最多越过中心6列；EDGE丢失时REC主动取该6列目标，
                                   不再保持最后的外侧目标继续向邻道行驶。
body_clear=1：EDGE/HOLD正常控制；EDGE丢失时REC以固定entry_mid_col为基准向原赛道内收12列，
              不再使用动态ref_mid_col或随速度变化的6~10列弱回收。
```

2026-07-15 对比实车日志确认：失败样本在 `front_clear -> body_clear` 之间丢EDGE约6500脉冲，
旧REC保持外侧目标；body_clear后又只内收7列，航向停在外向3~4度。成功样本在相同阶段
由EDGE获得中心内侧约6列、entry内侧约17列的目标并成功回正。因此上述REC调整是对
现有单一REC源的阶段目标修正，不是恢复force_return、CORRIDOR或其他并行控制源。

2026-07-15 后续日志显示两次CUT_OUT外向航向分别冲到约48/55度。第二次在
`yaw=-8.7deg, yawrate=-203deg/s` 时外轮限速已经按旧8度门槛释放，外轮目标从约80升至
113；到旧28度差速禁止门槛时惯性已经无法及时收住。当前只做参数收紧：

```text
DETOUR_CUT_OUT_EARLY_YAW: 10 -> 12deg
DETOUR_CUT_OUT_LAG_YAW: 8 -> 14deg（该次试验值，已再次回调）
DETOUR_PRE_BODY_YAW_RATE_LIMIT_HEADING: 28 -> 18deg（该次试验值，已再次回调）
```

没有新增航向阶段、目标源或扫线补丁。SLOW_DOWN目标已经是正常速度的10%；该日志模型
前几帧类别互相冲突，确实需要3~4帧、约60~85ms才能可靠决策，不能通过降低模型门槛
强行提前输出。`[DETOUR] slow` 已追加 `wh=左右目标/编码器`，下次先用真实轮速判断是否
制动不足，再决定是否调前馈；当前没有修改模型阈值、减速系数或红色前馈。

随后两次实车日志中CUT_OUT峰值降到约37/40度，但横向清障建立过慢，`front_clear`
推迟到约13900/15900脉冲。车辆以约15~18度浅角度长距离向外斜行，在REC真正回拉前
已撞外部障碍；撞住后仍可见单轮编码器增长和yawrate归零，证明日志中的后续RETURN
只是轮胎空转下的航位推算。当前折中参数为：

```text
DETOUR_CUT_OUT_EARLY_YAW = 12deg（保持）
DETOUR_CUT_OUT_LAG_YAW = 12deg
DETOUR_PRE_BODY_YAW_RATE_LIMIT_HEADING = 22deg
```

本次仍只回调参数，不修改REC、EDGE、退出、模型或堵转逻辑。目标是将CUT_OUT峰值控制
在旧50度以上与试验37~40度之间，并让front_clear比13900~15900脉冲更早建立。

物理清障从 false 变 true 不切换到另一套目标生成器。恢复超时常量、判断函数及
“超时后无双边线否决退出”的旧机制已经彻底删除，不能以兼容名义重新加入。

退出只有两条路径，二者均需连续8个控制周期，并共同要求 `body_clear`、红块退出确认
和外向航向不大于12度：

```text
dual_boundary：里程到位 + 正常循迹左右边界同时有效 + 中线偏差小于10列
single_edge：里程到位 + EDGE有效 + 连续重捕至少3帧 + target距固定entry_mid_col小于10列
```

不再使用动态 `ref_mid_col` 作为单边退出基准，也没有独立的中心列宽松退出。

已恢复的 shadow 仅为物理清障估计：

```text
233.7 双轮和脉冲/cm
镜头到车头/车尾 6.2/21.7cm
车辆/障碍半宽 9.25/6cm
障碍纵深17cm，横向/纵向安全余量2.5/3cm
```

它只积分 `forward/lateral` 并写 `front_clear/body_clear`，不包含
`return_safe/motion_ready/force_hold`，不修改目标列、差速、速度或退出条件。

新日志：

```text
chain=guide/rows/streak/runs/mean_width/masked/max_step/slope/rms
clear=distance_valid/z pos=forward/lateral corner=front/rear long=front/rear
safe=front_frames/body_frames reason=front/body
```

`edge=raw/reason`：`0`通过、`1`无近端锚点、`2`连通失败、
`3`链行数/连续行不足、`4`拟合残差过大。新行为已通过干净完整构建，尚待实车验证。

`path=base/guarded/filtered/limited/final`。正常情况下 `limited == final`；
`body=0` 时若基础目标违反上述“清障前不内收/车头清障后不外打且最多内收6列”规则，
`guarded` 才允许与 `base` 不同。日志中的 `exit=dual/single/red/heading` 与 `rc`
分别表示四项退出子条件和连续确认计数。

## 1. 项目与工作方式

项目路径：

```text
/home/mx/桌面/YUYU_LS2K0300
```

主要文件：

```text
project/user/main.cpp        图像/模型/速度线程，模型门控与周期
project/code/deal_model.cpp  红块检测、透视 ROI、模型多帧决策
project/code/deal_model.h    红块与模型阈值
project/code/detour.cpp      绕行状态机、连通边线与单一恢复目标
project/code/detour.h        绕行参数和 DetourCtrl
project/code/control.cpp     绕行速度、差速和左右轮目标分配
project/code/control.h       速度与转向权限参数
project/code/debug.cpp/.h    MODEL CHAIN、MODEL PATH、DETOUR CHAIN
```

验证命令：

```bash
cmake --build /tmp/YUYU_LS2K0300-codex-build -j 4
git diff --check
```

当前工作树包含多轮未提交修改，不要使用 `git reset --hard`、`git checkout --` 等破坏性命令。`agent.md` 已在 `.gitignore` 中，仅作本地交接，不上传。

## 2. 用户明确偏好和设计约束

- 中文、直接、以日志证据为准。
- 修改前说明依据，修改后编译验证。
- 不要再增加直道/普通弯/发卡/十字/环岛等大量元素分类。
- 主方向是通用边界和可通行区域约束，元素状态只允许作为冻结上下文，不应主导一套套独立绕行参数。
- `freeze_element_state_for_detour()` / `restore_element_state_after_detour(bool)` 应保留：绕行期间冻结正常元素状态，结束后恢复；布尔参数只授权现有CROSS_STRAIGHT交接。
- 模型周期保持 `20ms`。改成 `15ms` 会明显提高 CPU，占用可能影响循迹。
- 不使用内轮反转作为当前阶段的切出方案。允许内轮目标降到 `0`，但不下发负目标。
- 不要为了单次碰撞直接扩大最终外偏上限；这很容易把正撞变成窜道或撞外侧障碍。
- 模型识别失败后按 Vehicle/直行处理是用户明确保留的赛题策略：失败已经吃罚时，
  不再强行绕行。不得修改该默认行为、模型阈值、红块丢失超时或识别链路。
- 后续直道参数修改不能以元素分类为条件，也不能破坏元素中的通用绕行。

## 3. 当前链路

### 3.1 红块与模型

常态流程：

```text
RGB565 快速粗检
  -> 命中后执行严格红块检测
  -> stop.detect_RGB_red 触发 SLOW_DOWN
  -> Red.found 且 60 < Red.area < 1000
  -> 生成透视 ROI
  -> 模型推理/多帧决策
  -> model_type=1 左绕，2 右绕，3 直行
```

关键参数：

```cpp
THREAD_MODEL_PERIOD_MS = 20
DEAL_MODEL_AREA        = 60.0
MAX_MODEL_AREA         = 1000.0

SingleShotConf = 0.90f
AccumThreshold = 1.20f
SoftMaxFrames  = 3
SoftScore      = 1.00f
SoftMargin     = 0.35f
MaxFrames      = 4
```

宽松红块直接早减速已关闭，原因是赛道外红色干扰曾频繁误触发。模型已有结果后保留轻量红检测，用于维护绕行中的红块状态。

### 3.2 绕行

外部状态：

```text
NORMAL -> SLOW_DOWN -> DETOURING -> NORMAL
```

内部子阶段：

```text
CUT_OUT_FAST
FRONT_CLEAR_HOLD
SIDE_PARALLEL
YAW_RETURN
RETURN_HOME
```

目标来源日志：

```text
src=EDGE  接受了绕行侧边线候选
src=HOLD  EDGE短丢不超过3帧，保持最后目标
src=REC   EDGE未通过，使用唯一恢复目标
```

边线字段：

```text
edge=<raw_col>/<reject_reason>
reject_reason=0 通过
reject_reason=1 无近端锚点
reject_reason=2 连通链失败
reject_reason=3 链行数或连续行数不足
reject_reason=4 线性拟合残差过大
```

绕行主要依靠 `detour_edge_scan()` 找绕行侧连通边线。不存在走廊或强制回拉目标；
`REC` 只在EDGE失效时接管，切出阶段给固定方向偏置，车头清障后不继续外推，
车尾清障后才向原赛道参考线连续恢复。

## 4. 模型链路已经完成的关键修正

### 4.1 统一计时与门控统计

调试集中在 `debug.cpp/.h`：

```text
[MODEL CHAIN] loop/det/cap/roi/run/infer/dec
[MODEL PATH]  fast/no_red/hold/rearm/formal/area/ready/cap/roi_fail
[DETOUR CHAIN] red->slow->model->detour->done
```

`DETOUR CHAIN` 已修复残留红块污染：`mark_red()` 先写 `red_pending`，进入 `SLOW_DOWN` 时才正式开启本次链路。

### 4.2 `warp_h` 长尾修复

`warp_h` 是 ROI 失败原因，不是某个耗时为几百毫秒的函数。它表示透视源四边形有效高度小于 `10px`。

旧问题样本：

```text
ready=25 cap=2/23 cap_fail≈0.49ms roi_fail={warp_h:23}
first_red->model=886.9ms
```

单次失败只有约 `0.49ms`，但模型线程每 `20ms` 才重试一次；连续失败 23 次产生约 `460ms` 周期等待，再叠加面积门控、丢红和多帧决策，形成数百毫秒长尾。

随后的补充日志确认，三次绕行全部 `reason=force`，第一次的物理通过
也只是外侧空间掩盖了未回正。旧主动回收还存在三个结构问题：

```text
1. ri未安全时允许8deg/s内转，会减少继续横移，低航向样本迟迟达不到门槛。
2. ri安全后只把外向航向拉到10deg附近，没有建立朝原赛道的内向航向。
3. body_clear后停止EDGE扫描，回程没有真实边线重新接管。
```

当前修正后的完整回程：

```cpp
kModelRoiMinSourceHeight    = 11.0f
kModelRoiTrackingResetGapMs = 120
```

- 同时限制测量高度和平滑高度不低于 `11px`。
- 精确向上扩展原图源四边形，保证左右侧边都具有真实有效高度，不是只扩大输出画布。
- ROI 调用间隔超过 `120ms` 时重置几何平滑，避免前一个目标污染下一个目标。

最新直道日志均为：

```text
cap_fail=0
roi_fail={-}
ROI 约 0.9~1.3ms
推理约 4.4~5.0ms
```

不要继续把源高度门槛降到 `10px` 以下。源图细节不足时强行拉伸会影响分类精度。后续若体感仍慢，先看面积门控和决策帧数，不要继续改 `warp_h`。

### 4.3 模型延迟的正确理解

NCNN/TFLite 输出的约 `4ms` 只是一次 `Invoke()`，完整链路还包括：

```text
首次红块 -> 面积超过60 -> 20ms线程相位 -> ROI -> 推理1~4帧 -> 状态机接收
```

正常 `red->detour` 常见 `60~150ms`；`model->detour` 通常 `0.6~5ms`。若首次面积小于 60，红块已经触发减速但不会立即推理。

## 5. 第一阶段切出保护：当前实现

### 5.1 初段低速保护不再按里程释放

当前条件：

```text
state=DETOURING
sub_phase=CUT_OUT_FAST
front_clear=0
body_clear=0
outward_yaw < 10°
```

满足时速度因子上限为：

```cpp
DETOUR_CUT_OUT_EARLY_SPEED_FACTOR = 0.24f
```

保护只在 `yaw >= 10°`、阶段改变或清障后解除，不再因为超过旧的 `3000` 脉冲自动解除。里程计仍然必需：它负责滞后判断、front/body clear、子阶段推进和恢复超时诊断；恢复超时不再强制退出。

当前转向权限：

```cpp
DETOUR_CUT_OUT_EARLY_STEER_FACTOR_MIN = 0.85f
```

旧文档中的 `steer=1.00` 已失效，不要按旧值分析。

### 5.2 不反转外轮限速

触发条件：

```text
CUT_OUT_FAST
front_clear=0
body_clear=0
encoder_dist >= 1500
outward_yaw < 8°
```

参数：

```cpp
DETOUR_CUT_OUT_LAG_DIST = 1500
DETOUR_CUT_OUT_LAG_YAW  = 8.0f
DETOUR_STEER_FACTOR_MIN = 0.60f
```

控制行为：

```text
外轮目标上限 = set_speed * 0.60
内轮只做 >=0 裁剪，不反转
dir=1 左绕：限制右外轮
dir=2 右绕：限制左外轮
```

日志：

```text
[DETOUR CTRL] ... lag=0/1 outercap=... base=... wheel=set/encoder,set/encoder
```

注意：`wheel=0/-19` 表示内轮目标为 0、编码器实测为 -19，不等于软件下发了反转。外轮实测也可能因惯性/PID短时高于目标上限。

### 5.3 `front_clear` 航向门槛

常规清障：

```text
encoder_dist >= front_clear_dist
AND outward_yaw >= 18°
```

短丢红清障：

```text
encoder_dist >= max(front_clear_dist, 1800)
AND red_guard_lost >= 2
AND outward_yaw >= 10°
```

`front_clear_dist` 常规为 `2240`；近端红块提高到 `5600`。持续丢红确认还需 `RED_PASS_MIN_DIST=5600`、`RED_PASS_LOST_FRAMES=16`，车身确认最小里程为 `6800`；`11200` 保留长距离兜底。

设计依据：里程只能证明车向前走了，不能证明已经横向绕开。旧日志曾出现 `dist≈1900, yaw≈5.6°`，此时不能允许提前回绕。

### 5.4 大航向未清障仍保留余量

当 outward yaw 达到 `40°` 且尚未清障时，不再把入口外侧余量压到 0，至少保留：

```cpp
DETOUR_PRE_BODY_CRITICAL_MARGIN = 4.0f
```

控制层在 outward yaw 达到 `28°` 后会禁止继续下发外向差速。当前安全壳不会主动反转内轮；旧文档中“36°主动反打/反转”的实现已经回退。

## 6. 2026-07-13 两次运行日志验证

日志：

```text
/home/mx/.codex/attachments/4132895c-32c7-4c26-b86c-dc58171a33f1/pasted-text.txt
/home/mx/.codex/attachments/6139af80-5904-43c0-bceb-89fa7741068f/pasted-text.txt
```

两次运行共记录四次 `dir=1` 左绕事件；用户现场确认本轮直道绕行均正常绕过，没有正面撞障碍。不要仅凭日志把未明确标注的事件进一步分类为某种元素。

关键结果：

| 样本 | first_red->detour | 外轮限速 | front_clear(dist/yaw) | 退出(dist/yaw) |
|---|---:|---|---|---|
| R1-1 | 190.4ms | 未触发，924脉冲已29.4° | 6341 / 49.2° | 18075 / 39.8° force |
| R1-2 | 66.7ms | 1973 / 6.2°，外轮106降到80 | 6480 / 39.2° | 14530 / 11.2° force |
| R2-1 | 69.7ms | 2403 / 3.4°，外轮113降到80 | 6313 / 56.1° | 18037 / 47.9° force |
| R2-2 | 86.0ms | 1610 / 4.4°，外轮113降到80 | 5836 / 42.6° | 15602 / 11.8° force |

结论：

- 三个低 yaw 样本均出现 `lag=1 outercap=79.8 base=133`，外轮限速实际生效。
- R1-1 很早就建立 29.4° 航向，因此不触发限速是正确行为。
- 四次 `front_clear` 都在 `dist=5836~6480`、`yaw=39.2~56.1°`，没有低 yaw 提前清障。
- ROI 全部成功，模型窗口最大约 `12.65ms`，低于 `20ms` 周期，`timeout=0`。
- R1-1 的 190.4ms 主要来自首次红块面积小、丢失后约 138.7ms 才更新，不是 ROI/推理卡顿。
- `model->detour=0.9~5.1ms`，状态机接收模型结果正常。

## 7. 当前进度判断

### 已达到

- 快速粗检降低常态模型线程开销。
- 宽松红块直接减速误触发已关闭。
- `warp_h` 连续失败造成的数百毫秒长尾已消除。
- 模型 20ms 周期下无明显超期，模型输出到绕行状态切换很快。
- 第一阶段“不反转外轮限速”已被三次实车样本验证。
- 新 `front_clear` 门槛没有再发生低航向提前回绕。
- 当前直道样本均能绕过，正面撞问题暂时放缓。

### 已确认的物理标定

```text
车辆长度：27.5cm（摄像头前后实测包络合计27.9cm）
车辆宽度：18.5cm
绕行障碍：纵向17cm、横向12cm、垫高2cm
2cm垫块俯视完全位于12×17cm内，无额外突出
镜片前表面中央到车头：6.2cm
镜片前表面中央到车尾：21.7cm
镜片前表面中央离地：29.5cm
绕行障碍表面相对镜片的有效高度差：27.5cm
```

若视觉距离以镜片到障碍前沿的地面水平距离 `Z_entry` 表示，初步纵向清障需求为：

```text
S_body_clear = Z_entry + 21.7 + 17 + 2~3cm安全余量
             = Z_entry + 40.7~41.7cm
```

编码器机械标定已完成。手推 `100/150/200cm` 三组结果的双轮和分别为
`233.64/233.12/234.20 脉冲/cm`，按总距离加权后为：

```text
ENCODER_SUM_PULSES_PER_CM = 233.7
```

该结果与速度80实跑的 `234.17 脉冲/cm` 一致；速度140实跑的
`242.72 脉冲/cm` 高约 `3.85%`，属于滑移/循迹轨迹等动态误差，不作为机械系数。

临时的 `[ENC CAL]` 累计、停车补采、宏和调用已于 `2026-07-14` 从工程中完整删除。
该公式尚未接管代码中的 `body_clear`；下一步是标定严格红框底边行到
`Z_entry`的关系，并用局部前向位移而非总弧长验证 `body_clear`。

### 尚未闭环

1. 四次直道绕行全部 `reason=force`，没有正常恢复退出。
2. R1-1、R2-1 强退时残余 yaw 仍为 `39.8°/47.9°`，大姿态交还正常循迹有隐患。
3. 大部分过程为 `src=REC`，`lost_count` 持续上升；物理成功掩盖了边线没有稳定接管的问题。
4. 边线候选经常出现 `edge=xx/1` 或 `edge=xx/2`，分别被红块约束或白域校验拒绝。后续应先查拒绝是否合理，而不是继续堆新目标补丁。
5. 两份最新日志全部是 `dir=1` 左绕；`dir=2` 右绕的外轮限速对称逻辑尚无本轮实车证据。
6. 元素内（发卡、环岛、十字/U形/Ω弯等）的通用绕行尚未重新验证。

## 8. 下一阶段：转向元素绕行

当前应冻结以下直道基线，不要边测元素边随意修改：

```text
模型周期 20ms
ROI 最小源高度 11px / 120ms平滑重置
CUT_OUT yaw<10° 的 0.24 速度保护
1500脉冲且yaw<8°的外轮0.60限速
front_clear 的 18°/10°航向门槛
不反转内轮
```

元素测试重点不是先分类元素，而是验证通用感知/控制：

```text
1. CUT_OUT 初段是否仍能在 1500~3000 脉冲建立 yaw。
2. src=EDGE 能否持续；若转 REC，查看 edge 拒绝原因 1/2。
3. 红块遮挡或单边线丢失时，扫描是否咬到邻道/障碍边缘。
4. front_clear/body_clear 是否在正确时机切换。
5. yaw 峰值、YAW_RETURN 回减量、退出时 yaw。
6. 是否仍全部 reason=force。
```

推荐按场景分批采集日志，但不要据此建立独立控制器：

```text
发卡内绕/外绕
小环岛内绕/外绕
十字入口及进入后的弯道
普通 U/Ω 弯
```

第一优先级是解决“边线候选被拒绝后长期 `src=REC`”以及“大 yaw 强退”，然后再谈目标外扩、保持距离或回绕比例。

## 9. 日志定责速查

### 模型是否晚

```text
first_red->model   包含首次小红块、面积门控和重新检测
latest_red->model  更接近最近一次有效红块后的模型响应
model->detour      模型结果到状态机接收
```

`model->detour <5ms` 时不要再怀疑状态机接收。若 `first_red` 大而 `ready` 连续、`roi_fail={-}`，但仍很慢，再看决策用了几帧。

### ROI 是否是问题

```text
[MODEL PATH] cap=成功/失败 cap_ok=均值/最大 cap_fail=均值/最大 roi_fail={...}
```

`warp_h:N` 表示 N 个周期因几何高度失败，不表示一次耗时 N 或几百毫秒。

### 切出是否迟钝

```text
[DETOUR CTRL] dist yaw yawrate gyro diff lag outercap wheel
```

- `lag=1`：低 yaw 外轮限速已经介入。
- 目标/差速很大但 yaw 仍不起：优先检查抓地、电机和机械响应。
- 目标很大、yaw 已很大：不要再加外偏，检查航向保护和回收。

### 边线是否真正接管

```text
src=EDGE + edge=xx/0   正常
src=REC  + edge=xx/1   候选被红块约束拒绝
src=REC  + edge=xx/2   候选被白域校验拒绝
src=REC  + lost持续增加  长期依赖恢复目标
```

### 是否正常结束

```text
[DETOUR] abort ... reason=force
[DETOUR CHAIN] done ... dist ...
```

实车绕过去不代表状态机正常结束。必须同时看退出原因和退出 yaw。

## 10. 已确认的坑

1. 不要把单帧约 4ms 推理当完整模型链路。
2. 不要把模型周期从 20ms 压到 15ms；CPU 上升会影响循迹。
3. 不要让宽松红检测直接触发减速，赛道外红色干扰曾造成误触发。
4. 不要只靠里程判定 `front_clear`；车辆可能前进很多但 yaw 尚未建立。
5. 不要把 `warp_h` 当单次几百毫秒计算；真正问题是失败后跨 20ms 周期反复重试。
6. 不要只放大透视输出画布来修复源高度不足；必须扩展原图真实源区域。
7. 不要直接扩大 CUT_OUT 最终目标/禁区余量来解决正撞，容易引发窜道和外侧碰撞。
8. 不要因 `wheel` 日志中的编码器负值误判软件下发了反转，要看斜杠前的目标值。
9. 不要用内轮反转作为当前阶段方案；反转冲击、速度 PID、里程累计和状态切换风险都较大。
10. 不要看到现场绕过就忽略 `src=REC`、`lost` 和 `reason=force`；这些问题在元素中会放大。
11. 轮胎沾灰、赛道灰尘和小杂物会造成差速已给满但 yaw 不建立，伪装成软件策略失败。先清理后做同位置重复测试。
12. 不要重新引入大量元素分类。此前场景专用目标和宏快速膨胀，链路难以解释且效果不稳定。

## 11. 历史记录：`ri` 门控主动回收（当前已删除）

本节记录曾经的失败链路，仅供解释旧日志。`return_safe`、`motion_ready`、
`REC BRAKE`、`force_hold` 和独立主动回收目标均不在当前代码中，不得直接恢复。

最新三组实车日志确认：旧 `body_clear` 在 `ri=-9.8~3.8cm`
时就会触发，而车尾内侧角安全门槛为 `8.5cm`。旧 `REC BRAKE`
把图像环要求的约 `27~287deg/s` 内向指令也限制为 `8deg/s`，
能防止继续外摆，但无法在剩余里程内回正。

当前修正：

```text
ri < 8.5cm
  -> 角速度设定为0，保持当前航向继续横移

ri >= 8.5cm 连续8个5ms速度帧
  或 shadow_forward_cm >= shadow_required_cm
  -> return_safe=1
  -> 日志分别标记 mode=LATERAL / mode=METRIC
  -> 朝原赛道建立-12deg归一化内向航向
  -> rate = clamp(2.0 * (outward_heading + 12), 24, 120)deg/s
  -> 每个控制周期最多变化10deg/s

ri < 7.5cm
  -> 释放return_safe，暂停继续改变航向

return_safe + EDGE连续3帧
  -> 记为边线重捕证据，输出 edge_reacquired

outward_heading <= -4deg
  + 连续8个5ms速度帧
  -> return_motion_ready=1

return_motion_ready + EDGE连续3帧
  -> 图像环通过同一斜率限制平滑接管
```

主动回收不修改目标列，不重新引入跨中心硬跳变。
边线扫描已重新开放到 `body_clear` 后，但稳定内向航向建立前EDGE只作为
视觉候选。航向达到至少 `-4deg` 内向并连续稳定后才允许EDGE累计和取得
控制权。`rimax-ri` 继续输出用于诊断，不再作为硬门槛；实车证明车尾角会
在车辆中心已内移后仍继续外扫，旧 `2cm` 门槛会把 `motion_ready` 推迟到
四万脉冲以后。

`body_clear` 后不再按固定 `18000/22000` 脉冲强退。故障退出上限为：

```text
max(26000, return_safe_start_dist + 18000)，并封顶32000脉冲
```

安全门槛、真实回移和EDGE恢复条件满足时仍可正常提前退出。达到故障上限
但条件未满足时不再清空绕行状态，而是输出 `force_hold` 并保持低速主动回收，
避免把仍朝外的车辆危险地交还普通循迹。

CUT_OUT 与回程问题分开处理：未 `body_clear` 时只把外向角速度设定限制在
`120deg/s`，内向指令不受影响，不增加元素分类，也不允许车轮反转。

新日志：

```text
rbk=brake/active
rr=safe_frames/return_safe/first_safe_dist
[CLEAR SHADOW] return_safe=1 ...
[DETOUR RETURN] edge_reacquired ...
yr=实际角速度
```

下轮实车首先验证：CUT_OUT 外向 `rset` 调整值不超过 `120deg/s`；
`return_safe=1` 后 `rbk=1/1` 且航向应跨过0达到内向；随后 `rm` 连续帧
达到8并输出 `[DETOUR RETURN] motion_ready`；只有此后才允许出现
`[DETOUR RETURN] edge_reacquired`。正常退出时必须保持外向归一化航向
不大于 `-4deg`。若出现 `force_hold`，绕行状态必须继续保持。

近障碍（入口 `rbm>=60` 或已有紧急入口标记）的 CUT_OUT 低速不再只按
`5600` 脉冲释放。当前使用 `0.24` 速度系数，直到同时满足最小里程并且
绕行方向横向位移达到 `9.25+6+2.5=17.75cm`；`body_clear` 后立即退出该
近障碍限速。此规则左右对称，不依赖直道/弯道/元素分类。

2026-07-14 后续实车确认一个确定性退出错误：达到 `force_exit` 后，即使
`exit_ready` 已成立，旧分支仍会在每个5ms周期把刚增加的 `recover_count`
清零，因此永远无法累计到8帧。当前 `force_hold` 只在 `exit_ready=false`
时执行，不再影响有效退出累计。

回程退出现在分为两条通用路径：

```text
双边线强证据：
body_clear + 当前return_safe + red_clear
  + 双边线有效 + 中线偏差<10
  -> 连续8个速度周期后退出，不要求自定义EDGE或motion_ready

单边线严格路径：
body_clear + return_safe + red_clear
  + motion_ready(-4deg稳定) + EDGE连续3帧
  + relaxed/center视觉条件
  -> 连续8个速度周期后退出
```

双边线不再要求相对入口航向回到绝对 `0deg`，也不再要求峰值回收量。
实车证明双边线恢复发生在主动回收刚开始、`heading_drop=0` 的窄暂窗口；
等待任何航向进度都会错过该窗口并穿过赛道。`hd` 仅保留为诊断量。

退出事件日志：

```text
[DETOUR RETURN] exit_candidate path=DUAL/EDGE ...
[DETOUR RETURN] exit_confirm path=DUAL/EDGE ...
[DETOUR RETURN] exit_cancel count=... body/safe/red/normal/...
```

`xp=dual_ready/single_ready/recover_count` 继续用于周期状态。完整双边线居中时
必须直接取得退出控制权；只有双边线不完整时才等待严格单边EDGE路径。

## 12. 当前修改文件

截至本文更新，当前未提交工作树只包含：

```text
project/code/detour.cpp
project/code/detour.h
```

这些修改属于当前调试基线，不要回退或覆盖。遇到新的用户修改时，以工作树内容为准重新检查。

## 13. 2026-07-15 减速碰撞与回压EDGE误控修复

模型等待阶段只调整纵向制动参数：`DETECT_DECREASE_SPEED` 从 `0.10` 降为
`0.05`，`RED_SPEED_FEEDFORWARD_PIN` 从 `12` 提高到 `16`。不降低模型判定
阈值；模型失败后继续按既定规则直行，不新增识别或场景分支。

`YAW_RETURN` 仍是原有回压阶段，不增加新阶段或新控制源。车身已经清障后，
该阶段暂停 EDGE 控制，统一使用现有 REC 源完成姿态回压：

```text
左绕：target_col = START_MIDDLE_COLUMN + 6（当前为86）
右绕：target_col = START_MIDDLE_COLUMN - 6（当前为74）
```

原因是车辆大角度旋转时，画面中仍可能出现形式上有效但方向错误的 EDGE；
它不能在 `YAW_RETURN` 中继续取得横向控制权。航向回压完成、状态切到
`RETURN` 后才重新扫描 EDGE，并沿用已有连续3帧重捕确认后接管。

本次没有修改边线扫描阈值、模型链路、物理清障估计、退出条件、元素冻结，
也没有让红框或清障估计生成目标列。下轮日志应看到 `phase=YAW_RETURN`
期间 `src=REC`、目标列接近上述固定值；随后进入 `phase=RETURN`，EDGE满足
连续3帧确认后才恢复为 `src=EDGE`。同时关注 SLOW_DOWN 中实际轮速是否比
此前更快下降。

## 14. 2026-07-15 CUT_OUT角速度与RETURN盲回收修复

实车日志确认两处仍在产生开环转向：CUT_OUT在外向航向已经达到35度时，
外环仍可给出约312deg/s的外向角速度设定；RETURN丢EDGE后固定跨入口中线
12列，车辆已经形成内向航向后仍继续旋转。后者最终表现为一侧目标轮速为0、
另一侧编码器仍转而陀螺角速度为0，即车身顶住障碍但编码里程继续虚增。

当前只替换上述两处控制权：

```text
CUT_OUT未清障：
外向yaw set最大120deg/s
外向航向12~22deg之间线性降到0
达到22deg后禁止继续给出外向yaw set
内向纠偏不限制

RETURN_HOME丢EDGE：
目标内向航向6deg
REC列偏移 = clamp((outward_heading + 6) * 0.5, 0, 6)
达到6deg内向航向后REC目标回到图像中心，不再继续增加回绕角
```

CUT_OUT限幅位于 `gyro_dir_inner.set` 之前，旧的电机差速末端方向保护已删除，
因此不存在前后两套航向保护。RETURN航向闭环仅在既有 `RETURN_HOME` 阶段
生效，仍使用REC源；EDGE连续3帧重捕逻辑保持不变。

本次仍未增加堵转状态或停车变量，也未修改EDGE扫描、模型、清障几何、退出
条件和元素逻辑。新日志中 `ctrl` 第一项是原始外环请求，第二项是前置限幅后
的 `gyro.set`：CUT_OUT外向第二项不得超过120；RETURN在内向航向接近6度后
应逐渐接近0，`tgt`应向中心80收敛，不能再固定在入口中线内侧12列。
