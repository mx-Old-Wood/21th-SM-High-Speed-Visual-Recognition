#ifndef __SYNC_DATA_H__
#define __SYNC_DATA_H__

#include <atomic>
#include "get_image.h"
#include "deal_image.h"

//-------------------------------------------------------------------------------------------------------------------
// 双缓冲快照：图像线程(CPU1)写入后发布，速度/陀螺仪线程(CPU0)读取
// 图像线程每帧将工作全局变量的值拷贝到非活跃缓冲区，然后原子交换索引
// 速度/陀螺仪线程每周期捕获一次索引，整个周期使用同一快照
//-------------------------------------------------------------------------------------------------------------------
struct sync_snapshot
{
    boundary      verge_copy;              // 边界数据
    middle_line   center_copy;             // 中线数据
    image_differ  angle_line_copy;         // 偏差数据
    island        judge_island_copy;       // 环岛状态
    crossroad     judge_crossroad_copy;    // 十字路口状态
    zebra_line    judge_zebra_line_copy;   // 斑马线状态
    roadblock     judge_roadblock_copy;    // 避障状态
    ramp          judge_ramp_copy;         // 坡道状态
    cooldown      element_cooldown_copy;   // 元素冷却
};

// 编译期检查快照大小
static_assert(sizeof(sync_snapshot) < 2048, "Snapshot too large for efficient double-buffering");

// 双缓冲区
extern sync_snapshot global_sync_buffer[2];

// 已发布的缓冲区索引（0 或 1），图像线程写入，速度/陀螺仪线程读取
extern std::atomic<int> global_publish_index;

// 获取当前已发布快照的只读引用
inline const sync_snapshot& sync_snapshot_get_published(void)
{
    return global_sync_buffer[global_publish_index.load(std::memory_order_acquire)];
}

#endif
