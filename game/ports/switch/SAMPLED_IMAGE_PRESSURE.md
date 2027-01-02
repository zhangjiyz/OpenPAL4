# Switch 按需纹理分配失败

`allocate optimal sampled image: -2` 指最优平铺采样图像的设备内存分配失败，
不等于设备丢失，也不能仅凭此判断存在泄漏。只有 Switch 实际绘制中的这一次
`vkAllocateMemory` 返回 `VK_ERROR_OUT_OF_DEVICE_MEMORY`，才触发一次回收和
一次原参数重试。预热仍可放弃；不重放纹理上传、提交或绑定，不降低纹理分辨率、
mip 层数或采样质量。重试仍失败则保留 Vulkan 错误。

先通过 `Host::WaitIdle` 排空[延迟提交和异步呈现](SHADOW_QUEUE.md)，再清理本
raster 的已完成上传及暂存池、UI 备用图、当前槽尚未使用的缓冲页尾部和空静态页。
空闲并不代表当前录制的命令已经执行。按需缓存通过原淘汰入口移除，保留本次
录制涉及的所有图像及最近 2 或 4 槽内的绑定；未被任何绘制引用的预热图像可
提前移除。不会清空当前描述符池。重试日志中的 `cache` 只统计本 raster 的
缓存图像字节，不是整个设备的显存用量。

主机运行 `pal4-vulkan-texture-reuse-test` 检查错误分流、尝试次数、回收失败
和槽位保护。实机用完整内存模式分别测试 4 槽异步原阴影与 2 槽同步，重复读档、
转镜、切图及进出战斗；对照 `switch-resources.json`、帧分析与
`Switch sampled image OOM` 日志，检查重试结果、贴图及光照图。主机策略测试
不代表真机已复现或通过。
