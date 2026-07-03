#include "sync_data.h"

// 双缓冲区静态分配
sync_snapshot global_sync_buffer[2];

// 初始发布索引为 0
std::atomic<int> global_publish_index{0};
