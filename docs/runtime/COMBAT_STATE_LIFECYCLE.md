# PALIV_COMBAT 状态桥接

## 2026-11-12：Scene HUD 交接

共享 `WorldState::Leave` 发送 `0x8a80a4` 事件 0；从 Combat 返回的
`WorldState::Enter` 在角色控制器存在时发送事件 1。Chapter Scene state 现将
这两个事件映射到真实 SceneUi owner，Combat 的共享 CEGUI 渲染前同步 HUD
窗口可见性，避免探索布局继续出现在战斗中。受控应用状态合同覆盖从真实
Scene owner 进入 Combat 时的关闭；双端返回画面
仍需验证。

战斗音频由 System `+420` 的订阅 owner 驱动：`combat_prepare` 调用
原 579BD0，使用 `music.csb` 的 `<world>_COMBAT_MUSIC` 或 System 的
自定义曲目，并通过独立 PALSound owner 播放 WA14；`combat_over` 调用
579D00 选择 wa16/wa15。事件结果从同一个 ObjectMemory 读取，销毁时解除
订阅并清除 `+420`。音乐命令只操作音乐流，不停止其他样本。新增事件 owner
合同与原资源音乐合同，尚未运行，双端听音与返回仍待验证。

## 2026-11-11：Entry与异步Start失败清理

Entry在尚未取得普通Leave义务前抛异常时，桥接调用可选
`ICombatSceneEntryRollback`。`CombatRuntimeOwner`的服务包装器转发此能力；
SDL平台逐项恢复已保存的GameRenderState标志、撤销选择回调并恢复对白显示。
Entry成功后异步选择触发Start失败则置生命周期为Faulted，保留NeedsLeave和
已保存标志，阻止继续Render/Update，再由普通Leave执行一次清理。
异步回调只撤销prompt，不能提前清除saved mask。

部分Entry异常回滚、异步失败后Leave、正常与快速相机消费者合同均已通过。
证据：`H:/PAL4/artifacts/combat-platform-contracts-20261111/`。生产正常遇敌仍需
完整UI与帧处理owner，不能据这些受控合同声称首战可玩。

`portable::CombatStateLifecycleBridge` 为 PALIV_COMBAT state ID 3 提供 ChapterHost 可拥有的 Entry/Render/Update/Leave 组合。它直接调用共享原逻辑 `CombatSceneCoordinator`、`CombatSceneFrame`、`CombatSceneUpdate`，不另写战斗流程：Entry 复制请求 XML 并执行原 UI/标志/相机/选择分支；Render 保留 state 0/非活动时先绘制底层场景的顺序；Update 保留 Combat、UI、结果文档和 state transition 次序。

`portable::CombatRuntimeOwner` 把该 state bridge、`CombatSystemService`、`CombatSystemColdRuntimeAdapter` 与 `CombatWorldResources` 放入同一可调用 owner。宿主为 PALIV_COMBAT 注册 state ID 3、分配 generation 并绑定下述真实 typed services 后，调用 owner 的 Entry/Render/Update/Leave/Retire；Entry 中 `BeginCombat` 会经共享 `CombatSystemStart::StartWithServices` 调用 CombatSystem Start，Start 的 `LoadWorld(scene, area)` 先从原 `PALWorld/CombatWorld/<area>.cpk` 解析 BSP，再同步调用宿主 `LoadWorld`。组合层持有 CombatWorld lease 到 Leave 完成；renderer 在活动期通过 `BorrowWorld` 取得临时 lease，并必须在 Leave 前归还。Leave 完成后组合层归还自己的 lease 并 reset world。若宿主仍持有 lease，reset 会显式失败；Leave 已完成后可归还宿主 lease，再重试 `ReleaseWorldResources`，然后才 Retire。`Retire` 要求 dispatcher 已解除绑定且 World 已释放。

Entry 复制的请求 XML 由 PALIV_COMBAT state owner 持有。传给 `CombatRuntimeOwner` 的 `RequestConfigResolver` 必须在 `AssignRequest` 后返回该 state-owned XML 的逻辑句柄，不能返回即将销毁的调用参数，也不能把 Android 指针截断为 x86 地址。原 Quick/选择对话框的 UI 回调仍由 `ICombatSceneServices` 负责；选择确认后可调用 `StartAssignedRequest(selection)`，它复用共享相机选择和 Start 分支。

`CombatRuntimeOwner` 的 `ChapterCombatRuntime&` 构造重载直接连接这个所有权：Entry 的 AssignRequest 深拷贝到 state-owned XML，Start 的 child、string、integer 查询使用 `ChapterCombatRequestConfig` 读取该副本，等待选择后也使用同一逻辑句柄。其余 UI、相机、怪物创建、玩家创建及状态服务仍由真实宿主提供，readiness 校验不变。宿主在 Leave 成功且所有 XML 消费者停止后调用 `ClearAssignedRequest`；异常留下的部分副作用也须按其实际 owner 清理。此重载不注册或实现 PALGameIV 路由，不表示 ChapterHost 已接入战斗。

owner 不伪造平台操作。宿主必须提供并在 readiness verifier 中核验：`ICombatSystemColdRuntime` 的 logger、SkillSystem、translator 之外的 console/event、MatFX 和 CombatSystem cold 标记映射；`ICombatSystemStartServices` 的真实 XML child/attribute 读取、collection 与 roster 清理、console、inactive 判断、game manager/UI、怪物创建、玩家创建/检查及 ready tail；`ICombatSceneServices` 的 UI、游戏标志、请求 XML 复制、相机、选择框和 Combat UI；`ICombatSceneFrameRuntime` 的状态/inactive/arena frame、完整 Combat renderer；`ICombatSceneUpdateServices` 的 Combat 与 UI 更新、结果 XML、状态路由；以及精确绑定当前 PALGameIV ID 3 owner 的 `ICombatStateReadiness`。Start 的 world callback 负责加载以外的宿主 world/game-manager owners，并可通过 owner 借用已加载 `Scene`。缺少任一真实绑定都应在 readiness 或调用处失败，不得把空操作解释成可玩。

cold translator 由 `CombatSystemColdRuntimeAdapter` 持有，并在共享 5754C0 的冷提交之前加载。若 Start 异常且平台 cold 标记仍为 0，组合层释放 translator catalog；提交标记后抛错则保留 catalog，因为系统已完成冷启动。world CPK 加载或宿主 `LoadWorld` 回调失败时组合层尽力释放自身 lease/reset 已解析 world，并原样重抛原异常；其它宿主 Start 副作用遵循现有 Entry 异常合同，不承诺整体回滚。translator 只能在 owner 已 Retire 且所有消费者停止后调用 `ReleaseTranslator`。

桥接对象借用同一个已注册 state owner 的 `generation`、四个服务面和 readiness verifier。verifier 必须确认 generation 对应的仍是当前 PALGameIV state ID 3，并检查 Entry/UI/camera/Combat Start、底层场景帧、Combat renderer、Combat/UI update、结果文档和状态切换服务已绑定；它还要在 dispatcher 解除绑定时报告 owner 已不再注册。verifier 在构造与每个回调前运行；缺失服务在进入共享算法前失败。请求 XML 和 frame 是 ChapterHost 的逻辑句柄，不编码宿主指针。

生命周期阶段为 Ready、Active、Faulted、Retired。Entry 返回值只代表原 PALIV_COMBAT Entry 接收了状态：原算法即使 Combat Start 回调返回 0 仍会返回 1，不能把 Active 当作 Start 成功。Update 的返回值原样保留共享实现的 XML destructor 返回值，也不能解释为战斗结果。IDA 0x58AFD0 先推进 Combat 和 UI、再读取状态508；仅 state 7 分支构造结果文档并同步调用 PALGameIV 状态/UI 路由。因此桥接只允许这段 Transition 回调内同步派发的 Leave；Combat 或 UI 更新期间其他回调若尝试 Leave 会在改动标志/UI 前被拒绝。Update 以外的宿主状态路由仍可直接 Leave。共享算法异常后桥接进入 Faulted，阻止继续 Render/Update/Entry；若 owner 已成功进入，仍允许一次原 Leave 清理已保存标志和 UI。只有确认无待 Leave 且 owner 已从 registry 移除后才可 Retire。Entry 抛错时，ChapterHost 的 Entry adapter 仍须按原服务所有权处理部分副作用，不可假设桥接回滚。

portable runtime 现提供 `portable::CombatSystemService`，把宿主绑定的 `ICombatSystemColdRuntime` 与 `ICombatSystemStartServices` 组合起来：它在原 Start 算法请求冷启动时调用 `CombatSystemSession::Initialize`，其余操作继续经宿主服务执行 `CombatSystemStart::StartWithServices`。这复用 5754C0 冷初始化和 5756D0 Start 的共享原顺序，不创建占位角色、怪物、世界或结果。传入的 system owner 是逻辑句柄；Android 宿主必须由真实服务映射它，不能把 64 位宿主指针截断成句柄。`Start` 的 `true` 仅表示原 ready tail 完成输入回调、state 1、prepare 事件和音频原点复位；`false` 仍是原 Start 拒绝，异常仍向上传播，均不能解释为胜利或已进入可玩战斗。

共享 `portable::CombatTranslationCatalog`：`ReadFromGameData(<game root>/gamedata)` 由原 `PackageReader` 从 `database.cpk` 读取 `combatDb.db`，再调用共享 `GameDataFileLoader::Load`、`GameDbArchiveReader::ReadPropertyRecord` 与 `ReadTable` 解析链。只接受精确 `CombatTranslation` 表及 `English`/`Translation` 两个字符串字段，复制各行原始字节并维持原行序，`Find` 保持大小写敏感且不伪造 fallback。它不使用 NativeGameDatabase 的 32 位地址模型，也不保留包文件或流；返回的 `string_view` 在 catalog 销毁后失效。原安装包校验为 229 行，`EASI_NONE` 对应原 GBK 字节 `CE DE D2 EC B3 A3 20`。

`Pal4db.db`、`shopdb.db`、`combatDb.db` 均通过 `database_package.h` 解析磁盘文件名。
在大小写敏感的设备上，复用已有的 `DataBase.CPK` 不需要改名。启动器确认非空不代表
运行时仍可打开它；包缺失、打开失败、成员读取或格式错误通过 `DatabaseRecordError`
报告，不据此判断存档损坏。系统菜单首次打开仙术、存读档或使用存档道具时，如果
读库失败，留在原菜单并允许重试；不消耗道具，不让异常越过状态切换边界。

回归：`pal4_portable_combat_translation_catalog_tests` 在临时目录中模拟缺包、截断、
缺成员、无效数据库和恢复后的混合大小写文件。另可用独立数据副本进入场景，
临时移走 `database.cpk`，首次尝试打开上述子页，确认出现资源提示、关闭后能回场景；
还原文件后重试。不要修改玩家目录或存档。

`portable::CombatSystemColdRuntimeAdapter` 现把 catalog 接入真实共享 `CombatSystemSession::Initialize`：它验证原 translator 子对象 `owner+380` 与 `combatDb.db` 路径，在 `LoadTranslator` 中加载并持有 catalog；SkillSystem、console、MatFX、日志和冷标记写入仍由平台 owner 执行。适配器只在 catalog 已成功加载后允许 `owner+517=1` 冷提交；加载失败时共享冷初始化会抛错，且不会写 cold 标记。平台 Combat UI 可通过该 adapter 的 `FindTranslation` 使用同一份原表。`ResetTranslator` 只能在 Combat session 已结束且消费者都停止后调用；它释放表并使已返回的视图失效。

`CombatRuntimeOwner` 只组合已重建算法与平台 typed service 面，不注册 PALGameIV owner、不实现这些服务，也不会单凭 Start ready 标记证明用户可进行战斗。攻击输入、技能/目标选择、伤害与角色状态推进、敌方 AI、行动次序、战斗结束与奖励仍须各自接入真实 CombatSystem owner；这些功能没有由本组合层补造。

## 接线边界

- PALGameIV 初始化必须创建并注册唯一 ID 3 owner，并为其分配单调 generation；readiness verifier 检查 registry 仍指向该 owner。
- ChapterHost 或等价宿主持有真实平台 service adapters 和 CombatRuntimeOwner；所有借用对象必须比 owner 活得久。
- ChapterHost 的状态路由须把 Entry/Render/Update/Leave 四个 PALIV_COMBAT 回调派发给该实例；结果 XML 的 `Transition` 回调须在文档释放前按值捕获结果，但 `ChapterApplicationStates` 不能在 state registry 的 Update 派发中重入状态切换。
- `CombatRuntimeOwner` 的宿主服务须由真实 XML、CombatWorld 后续 owners、game manager、UI、怪物和玩家 owners 组成；只在 readiness 已核验后启用。任何缺少的操作都必须显式失败，不能用空回调或测试替身标记 ready。
- 离开时完成 Leave 后解除 registry dispatcher，再退役桥接和各服务；重入 Combat 创建新 generation。
- 构建系统需将 `src/combat_state_lifecycle.cpp`、`src/combat_system_service.cpp`、`src/combat_system_cold_runtime.cpp`、`src/combat_translation_catalog.cpp` 和共享 `combat_system_session.cpp` / `combat_system_start.cpp` / database archive parser 加入 Android portable runtime；将专属合同 `tests/combat_state_lifecycle_tests.cpp`、`tests/combat_system_service_tests.cpp`、`tests/combat_translation_catalog_tests.cpp` 加入测试目标。数据库合同验证损坏/截断输入和原包读取；cold-init/service 合同可通过 `pal4_portable_combat_system_service_tests I:/Games/original/gamedata` 验证 catalog 在原冷初始化序列中加载。

`ChapterApplicationStates` 的外层状态注册表不能在 Combat `Update` 尚未返回时重入 `Transition`。XML 中写入的是归一化的 `CombatResult` 布尔值；Scene 后续读取的是 CombatSystem `+504` 原始结果，`58F0B0` 区分 `0/1/2`。结果交接用 `ChapterSceneResultSnapshot` 按值保存这个原始字，update owner 在共享 58AFD0 的 `Transition(Scene, document)` 回调里捕获它，不能保留临时 XML handle。`DeferSceneResult` 只接受活动 state 3 的同步 Update 调用，并要求真实 `IChapterSceneResultConsumer` 已绑定。共享算法和临时 XML 完成后，外层 Update 才进入 registry 的 Scene 转换。转换先完成 Combat Leave，再由 `ChapterSceneState::Enter` 调用结果 consumer，最后才发布 Scene 为当前 state；pending payload 在调用 consumer 前移出，异常不会自动重放已有副作用。`ChapterCombatEndServices` 绑定共享 `WorldState::ApplyCombatReturn`、实际场景怪物、无敌计时及 `music.csb` 场景初始化；音乐命令由 SDL 音频泵异步消费，保留名称集合在初始化成功后清除。平台须保证该 owner 在 application states 销毁前解除绑定。该桥接不宣称存档、玩家成长、完整战斗结束或完整战果处理已接通。

低层 `CombatStateLifecycleBridge` 仍保留共享函数 Transition 回调内 Leave 的原行为合同；上层 `ChapterApplicationStates` 使用上述已拥有快照并在 Update 返回后路由，以满足 `ChapterStateRegistry` 的非重入约束。现有 bridge 合同仍只验证算法服务调用次序与异常边界；结果快照/延迟 Scene 转换合同另由 `application_states_tests.cpp` 覆盖。Combat service 合同验证冷初始化仍调用共享 `CombatSystemSession`，Start 仍通过共享 `CombatSystemStart`，缺少玩家时不提交 ready，且原 package translator 通过 cold-init adapter 在 `cold+517` 提交前加载，database 缺失不会写冷标记。翻译合同验证原解析算法、原包 229 行/GBK 字节语义、截断和 schema 错误及 catalog 重建。ChapterHost 的完整战斗服务仍在接线；这些合同不证明完整战斗可玩。

原始 `script.cpk` 的 `Music.csb` 合同已在 Host 运行通过：M07 的区域 9 和区域 1 分别选择 P04 和 P09，非等待播放队列按停止、播放顺序输出。返回 owner 已通过 Host 编译，真实战斗结束后的 Scene 返回尚未运行验证。SDL 当前单音乐流不能重叠旧曲淡出与新曲淡入。

HOST 原始 M01 战斗合同正在接入真实 Ready：准备事件、AoE、技能随机数与调度共用 `ChapterCombatSystemOwner::Frame()`；SDL 目标输入在 Ready 安装并由结束流程复用，空间监听器借用 OpenAL 设备。准备特效使用实际组和 Dialog 身份绑定 librw 相机工厂，并等待特效完成派发 `combat_start`。此接线尚待完整重编和原始资源运行验证；HOST 不拥有先前 Scene 的输入回调，不能据此证明迷宫返回或完整战斗可玩。

Start 初始化将 phase 写为 7，但角色初始化期间的原事件仍可修改同一帧状态；Ready 按原顺序安装输入后发布 phase 1，不要求中间状态始终为 7。怪物状态事件使用 System `+444` 的真实目标 ID，不能将测试怪物 ID 当作该字段的默认值。

`ChapterCombatUi` 的 Console 事件接口可借用活动的 `ICombatSystemStartConsoleRuntime`；SDL 使用 `ChapterCombatStartConsoleServices` 和实际 cold owner，退订时校验 Console 身份，重复退订由 cold owner 幂等处理。UI 的绑定须在服务销毁前解除。这只接通 Console 身份和订阅生命周期，不能替代其他尚未实现的 Console 事件处理。
