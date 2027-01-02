# Combat角色附件与实时目标

`CombatActorEffectOwner` 适配已有共享 `ActorManagerEffectAttachment::Create`
和 `ActorManagerEffectCleanup`，使用当前战斗的实际 `EffectPlayback`、角色注册表、
事件路由和对象内存。它不另写资源格式、特效任务或RenderWare算法。

生产启动工厂通过 `Setup(actor, image)` 读取当前子模型名称、创建底部及具名特效；
`Cleanup` 给共享离场流程提供真实句柄和动态记录。`image` 来自本次会话的
`CombatActorStartMotion`，禁止为同一角色重绑定另一份图像或让两个角色共享图像。

创建使用实际特效组，保留hook_area/hook_ef_pos分支、变换、任务启动和
`ae_attach_effect`同步事件。事件使用共享十二字节记录构造函数，typed载荷只在同步
派发期间有效。动画hook每帧由当前ActorPlayback姿势与实例变换计算；应在特效
Advance前调用 `SyncAttachments()`，不可在未刷新附件时更换模型。

`BindLiveTarget(actor, effect, group)` 复用附件的T1 facet语义，供FinalHit等已有
特效消费者使用。只接受本组活动句柄，捕获实际角色lease，每次查询读取当前模型位置。
没有子模型时返回零向量，与 `native/renderware/combat_actor_effects_native.cpp`
的ChildPosition/ReadPositionFacet一致；无角色、错误组或失效句柄仍明确拒绝。
特效进入缓存或销毁时释放reader及lease。重复绑定同一T1替换旧reader。

结束时先释放实际战斗特效组及其T1引用，清除附件句柄，再走共享角色离场／动态记录
清理，最后 `RetireAll()` 释放owner记录。不能在仍有动态目标引用时退休角色。
`ClearOwnedEffects`用于完整组拆除，不代表任意外部创建的组内特效都归附件owner持有。

## 验证

原版 `0x52DE40` 先读角色 `+840` 的树头，只有首节点不是树头自身时才释放
节点 `+16` 的特效。共享实现中，合成角色地址和对象内存地址可能重合。
`pal4_combat_skill_execution_contract <gamedata>` 将空树头分别放在会与角色字段
冲突的位置，先按上述顺序检查退场首节点，再验证树头、根和大小。0.1.29 之前，
若树头与 `+808` 或 `+848` 重合，子模型或计数字段会被误认为节点，触发
`foreign Combat dynamic effect`。这可复现一条确切抛错路径；没有调用栈或地址的
同文报错不能据此排除注册时传入失效句柄的另一处检查。

2026-11-11，Linux O2原始资源 `pal4_combat_physical_original_contract` 退出码0。
经过真实启动与Physical命中后，从原包创建HW_TH03.1，核对十二字节typed载荷、
真实角色移动后的T1位置变化、释放到缓存后的借用计数，以及7/-2两条动态记录的
共享离场清理。此结果不覆盖完整Combat End或Switch设备运行。

后续同一合同再次退出码0，覆盖公开BindLiveTarget重绑定保持一次借用、错误组回归不
改变借用，以及两次实际攻击（第二次暴击致死）后的附件创建与清理。日志为
`H:/PAL4/artifacts/combat-mainline-20261111/physical-fatal-native-renderer.log`。
缺失模型T1分支尚无实际运行回执，未运行部分不能计为通过。主要测试源为
`tests/combat_actor_effect_owner_original.cpp`。
