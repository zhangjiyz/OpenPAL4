# 跨平台存档／读档接线

## 异常存档与读档失败

标题菜单、系统菜单、存档点和道具存档共享槽位摘要。列表只读摘要，不为打开一页而解码十份正文。

- 文件不存在才是空槽。已有文件但摘要不可读时显示「存档无法读取」，读档时提示换档，覆盖时明确警告。
- 原版地点名按首个 NUL 截止、严格解码 CP936。仅地点名损坏时按场景 ID 回查原版名称，找不到则留空。
  玩家确认后仍可尝试读档；不改写文件，也不放宽其他资源的编码检查。
- 正文预检见[角色与装备一致性检查](SAVE_PLAYER_PREFLIGHT.md)。已知异常显示具体原因及备份、换档建议；
  不能确定来源的异常不直接归因于修改器。游戏内预检失败时不退出当前进度。
- 若已结束旧场景才发生恢复失败，则回到读档列表供重新选择，不承诺恢复已结束的场景。
  数据库或媒体初始化失败有独立提示。后台恢复失败可改读手动存档。

`pal4_save_catalog_tests` 覆盖空槽与截断摘要区分、非法双字节、孤立首字节、NUL 截止、
同页有效槽和原始字节保留。正文测试不依靠摘要判断成功。

## 手动保存失败与重试

手动存档的 DAT、PNG 临时文件和备份均与正式文件同目录，避免在 Android 模拟存储上
跨目录移动旧档触发 EXDEV。先完整回读临时 DAT，再替换 PNG，最后提交 DAT。
支持覆盖重命名的平台在提交前保留原 DAT；Switch 使用同目录备份。提交失败时恢复原缩略图，
回滚失败时保留备份。两份文件不是整体原子操作，进程被杀时缩略图可能与进度不一致。
`pal4_slot_publication_contract` 覆盖新建、覆盖与提交中断回滚。

系统菜单、存档点和道具存档共用同一请求处理。缩略图生成或存档提交失败时，
提示后留在当前界面，可重试或改选槽位。已提交但列表刷新失败时，只提示重新打开列表，
不自动重写。请求日志只记录来源、槽号、阶段和系统错误码（无系统错误码时为 0），不输出路径。
`pal4-vulkan-save-point-contract` 注入截图失败、跨设备重命名错误和列表刷新失败，
验证提示框不会触发重复保存，关闭后仍可选择原槽。存档缩略图使用固定路径但内容可变，
不进入静态 UI 图集的解码缓存，覆盖后重新加载同名 PNG。

缩略图不是存档内容的有效性依据。标题和系统菜单构造列表时只读 PNG 头部，
RmlUi 首次绘制才会完整解码。若这时 `save/N.png` 已丢失、尺寸改变或数据损坏，
只将预览替换为透明像素；不改 DAT、不禁用该槽，也不忽略必要的 UI 图集错误。
`pal4-rmlui-dialog-layout-tests` 用只保留前 33 字节（完整 IHDR）的 PNG
模拟该情况，同时检查必要图集仍报截断错误、恢复预览后同一路径可重新读取。

读档列表和确认框由各自的控件接收输入。标题文档挂起时清掉尚未消费的操作，
丢弃迟到的点击、导航和确认，避免重新打开后误触。`pal4-rmlui-menu-tests`
覆盖按下后切页、挂起期间松开、恢复后再次操作，仍拒绝挂起时绘制和弃用后的输入。

## Android 后台恢复点

- 游戏线程在可控制的场景中每 15 秒、场景切换后第一次稳定时、进入事件或遭遇前缓存一份内存快照。切后台优先重新捕获当时的状态，不受迷宫存档点、系统菜单权限限制，也不消耗存档道具。缓存本身不写磁盘。
- 使用原版存档的完整序列化和预检，独立放在游戏根目录的 `.resume/save/0.dat`。先写同目录的 `0.dat.tmp`，关闭并通过完整读档预检后重命名发布；附加数据同样从同目录的 `runtime.bin.tmp` 发布，避免 Android 模拟存储跨目录重命名返回 EXDEV。不替换玩家的 `save/0.dat`，不要求 PNG，不更新最后手动存档槽。
- `.resume/runtime.bin` 是可选的版本化附加数据，保存同一帧的游戏 MT 状态和索引、CRT 随机流状态及镜头请求距离。校验覆盖完整 DAT 和附加字段。冷启动先按原流程读 DAT，再应用通过检查的附加状态；文件丢失、损坏、版本不匹配或发布中断时仍能只读 DAT。它不是进程内存镜像，不保存系统资源或指针。
- 战斗、剧情等待、跳跃中等不可由原档还原的瞬间，使用上一个安全点，不承诺恢复到当前台词、回合或动画帧。首个安全点之前没有可写快照时，保留上次已发布的恢复档。正常切换新局、读档或回标题时清除内存缓存，不把上一局的缓存写成新进度。
- `pal4_game_save_snapshot_contract GAMEDATA GAME_ROOT` 使用包含青鸾峰的现有完整存档，在临时目录验证恢复档覆盖、拒绝截断、附加状态校验及普通槽隔离；`game/tests/core/random_number_generator_tests.cpp` 检查恢复后的跨 624 次刷新序列。

## 当前验收状态与固定测试入口（2026-11-11，0.3.13复测）

青鸾峰原版存档冷加载已在 Switch 验收通过。下文按日期保留的接线与失败记录
属于过程证据；其中“尚未集成”“设备仍为0.2.28/0.3.9”等描述不代表当前状态。

后续真机测试默认先执行以下命令，直接恢复青鸾峰，不重放新游戏和开场视频：

```powershell
py tools/portable/pal4_dev_console/console.py restart-load --slot 90 --host 192.168.1.4
py tools/portable/pal4_dev_console/console.py status --host 192.168.1.4
```

第一条的 accepted 仅代表请求受理；必须继续检查状态为 world=Q01、scene=Q01、
story=10300、script_error为空、runtime_error.active=false，且debug_rate=1、
debug_paused=false。使用原版0号存档的字节一致副本，放在设备独立90号槽，
不覆盖用户存档。主菜单也可选择“加载存档”，确认90号槽进入同一场景。

证据：`H:/PAL4/artifacts/save-load-q01-20261111-device/acceptance.json`。
0.3.13再次执行重启→加载90号槽后，实机恢复Q01/Q01、story=10300，角色位置为
(-2291.62793, -114.007416, -1376.84131)，视频播放计数为0，无脚本或运行时错误，
正常倍率1且未暂停。复测证据：
`H:/PAL4/artifacts/save-load-q01-repeat-20261111/acceptance.json`及同目录`status.json`。
后续每次测试默认使用上述命令；请求accepted不是加载完成，仍须复核最终状态。

该验收覆盖原档冷加载、主菜单选槽和普通移动，不包含新建存档写入、全部场景缓存
恢复或读档列表视觉一致性。本次状态抽样约26FPS，读档通过不代表性能门槛通过；
当前流畅30FPS目标及历史性能结果见[CHAPTER_MAINLINE.md](CHAPTER_MAINLINE.md)。

## 2026-11-11：恢复读档优先级

当前要求先从主菜单完整加载青鸾峰存档，随后所有性能复测复用该入口。
`InitializeChapterGameSession` 已从 `BeginNewGame` 拆出，可建立真实的游戏、
脚本和媒体持有者而不调用 `NewGame()`。场景装载增加显式的存档入口，
不伪造或完成脚本65等待 token；仍复用原始 CPK 装载和场景 init 路径。
完整 snapshot 解码器已通过 75 个原始存档，包含三个 Q01 存档；
用于早期青鸾峰验证的是原 `save/0.dat`：Q01/Q01、diff=Q01、leader=0，
包含三个场景缓存条目。slot69/70 是后期重返青鸾峰，不作为早期验收替代。

新增的主菜单选择器复用原 `loadWindow.xml`，恢复绑定正在组合 GameData、
Inventory、PlayerManager、ArenaCache、CAM_MGR 和控制器真实持有者。
目前尚未完成从菜单到可行走 Q01 的集成验收；解析完整文件不等于读档成功。
设备已部署 0.3.9 性能候选，不能从该版本推断上述未集成源码已在真机生效。

下面 2026-11-04 的记录为历史状态，不代表当前设备版本或当前优先级。

2026-11-04优先级调整：用户决定先打通第一章主线。本模块保留已完成的归档、目录与GameData成果，暂停后续Inventory等扩展。当前主线状态见[第一章主线推进](CHAPTER_MAINLINE.md)。

## 当前状态（2026-11-04）

最新验证顺序已恢复为安卓模拟器先行，第一章通过后再编译NRO上Switch验收。
此前设备上的0.2.28已验证青鸾峰
func2006两次解锁和后续行走，存读档功能尚未接通。本轮完成共享归档层的64位迁移、
只读存档槽目录、GameData字段编解码及运行时状态接口，并完成Switch链接验证，没有生成或安装新的NRO。

| 层次 | 已完成 | 仍需完成 |
| --- | --- | --- |
| 字节归档 | 复用原文本读写、连续游标、Binary XML和现有场景缓存段编解码；移除宿主指针截断 | 完整存档各段的组合验收 |
| 槽位目录 | 10页×10槽，读取原始marker和0x34字节头，返回缺失／损坏错误 | 绑定原CEGUI读档列表、缩略图和选择确认 |
| 原存读档顺序 | GameSaveWriter／GameSaveReader已纳入共享库编译 | 为各持久化段提供便携宿主适配器 |
| GameData | PC与移动端共享整数字段遍历和教程位串编解码；运行时剧情变量、时间、教程状态捕获／恢复接口 | 绑定完整读档生命周期、头像倒计时及宠物实际持有者 |
| 其他游戏状态 | 现有运行时继续持有玩家、物品、场景和相机等状态 | 物品／玩家／场景／相机／控制器各段保存恢复、主菜单冷加载及继续游戏 |

读取摘要成功只说明存档前缀可读，不代表该存档已经能够恢复到游戏。

## 原版依据与模块

复用 `GameSaveWriter`（5CBEA0）、`GameSaveReader`（5CCAE0）、
`ArchiveTextWriter`（5EC330）、`ArchiveTextReader`（5EC380）及已有BinaryXmlConfig。
存档槽映射沿用LoadWindowSaveList（447AB0）的page×10+row。
这些不是新的JSON存档格式，也不依赖离线生成的游戏缓存。

原先NativeGameSaveArchiveBuffer／Reader把宿主字符串地址放入32位字段，且有
32位静态断言。本次保持现有PC调用接口，将私有字符串地址改为局部数值令牌。
真正的文件缓冲区通过uintptr_t传递，文本由标准容器持有；文件内容仍只写长度和字节，
令牌不写进存档。共享文本算法、字段顺序和原始CP936 marker字节保持原有行为。

CMake将通用部分整理为：

- pal4_archive_stream：原文本与流适配算法。
- pal4_binary_xml：原有XML编解码和属性转换；场景与存档共享。
- pal4_save_archive：文件游标、缓冲写入、摘要和场景缓存段编解码。
- pal4_portable_saves：只读SaveCatalog和原Save／Load调用顺序。

战斗库改为链接同一个archive_stream，场景库改为链接同一个binary_xml，
避免各模块重复编译同一份底层实现。旧的Native类名保留以兼容现有PC调用者，
它们的文件归档接口已可在32位或64位上运行；其他直接访问原生对象布局的Native宿主适配器
仍保留其32位要求，不能据此直接用于Switch。

## 已验证范围

证据目录：`H:/PAL4/artifacts/switch-save-load-20261104/`。

- archive-host-result.log、archive-win32-result.log：同一测试分别在64位Linux和32位Windows通过。
  覆盖短／512字节长／空marker、原始CP936字节、嵌入NUL后的原strlen行为、连续XML游标、
  缺文件、截断和非法长度。原版0号存档的前缀、GameData XML和Inventory XML重建字节一致。
- catalog-host-result.log、catalog-win32-result.log：两端均读取75个现有原版存档，
  每个前缀重建字节一致；覆盖分页边界、空槽、损坏槽及索引范围。
- archive-switch-build.log、save-runtime-switch-link.log：Switch归档／目录库编译和现有程序ELF链接通过。
  这不是Switch设备上的存读档验收。

原始存档来自 `I:/Games/PAL4_game/save/`。测试只读取这些原始文件，
写入夹具位于独立临时目录。未将它们打包进运行时。


## GameData接线（2026-11-04）

`game_data_save.h/.cpp`将GA_SERIALIZE_FLAG段解析为`GameDataSaveState`，
再通过同一归档层写回。它包含ElapsedTime、MVar、MovieFlag、71个dataInt和128位教程标记，
不把原XML原样缓存后冒充状态恢复。`detail/game_data_save_fields.h`由原PC
GameDataPersistence和移动端共用；教程字符串解析从原GameDataPersistence提取到
GameDataBitsetCodec::FromString，保留“最多取前128个字符，再倒序解释位”的原行为。

文件中的native record count是有符号数；正数后的DWORD放入原版局部集合后丢弃，
负数不读取元素。写出时原版临时集合为空，记录数写0。XML属性按原树的字典序排列，
读档采用原版权限缺省值；错误根节点、版本、截断或非法教程字符会使本次读取失败。
完整段校验结束前不会将半成品返回给游戏。此读取仍按原版依次消耗流，不提供整段回滚。

`game_data_state.h/.cpp`提供实际GameData持有者的捕获／恢复接口：

- 保存前按原SaveSlot顺序将47个脚本变量同步到21..25、27..68，宠物显示字段到69，
  头像倒计时的原始DWORD到70；第26项保持独立。MVar单独来自第0个脚本全局变量。
- 游戏时间写出运行秒数与读档基数之和；恢复后运行秒数归零、基数为保存值，重新开始原1秒计时周期。
- 恢复脚本变量、权限与教程标记，MovieFlag与已有解锁状态按位或，不重写设置文件。
- 教程持有者必须已退出旧脚本等待／显示生命周期，否则拒绝恢复，不丢弃活跃等待。
- 新游戏现在根据原GameSystemData的零初始化范围明确初始化0..70，再应用权限缺省值。
  其他尚无来源的条目仍保持未初始化；保存遇到未知条目会明确报错。

这些是完整加载器要调用的接口，尚未从主菜单或ChapterHost执行完整存档恢复。
宠物显示状态和头像倒计时必须绑定真实持有者；不能把`pet_stored_source`或游戏总时间代入。
IDA 4BFA40已确认entry70来自portrait窗口+0xF0，缺窗口时才为0。

新增验证记录：

- game-data-owner-host-result.log：64位主机对75个原版存档进行**字段解码后重编码**，
  前缀加GameData段字节一致，游标到Inventory marker；相同75个段也逐一恢复到实际运行时对象后重新捕获一致。变量映射、计时继续、
  教程去重／活跃等待拒绝及视频标记合并通过。
- game-data-win32-result.log：32位主机对相同75个原版存档进行字段解码后重编码，全部字节一致。
- 原GameDataPersistence的默认值、异常清理、字段顺序等既有测试同样通过。
- game-data-owner-switch-link.log：包含新GameData接口的Switch ELF编译和链接通过。

现阶段没有Switch真机上的“保存→改变状态→读回”验收，没有新的NRO安装，也没有新的
视觉对照截图。设备保留已验证的0.2.28。构建目录里的新ELF不可与旧NRO当作配套符号使用。
原版IDA导出与EXE哈希记录位于证据目录的`ida-gamedata/`，完整范围记录见`game-data-verification.json`。

## 接下来的完整接线

在已有GameData接口基础上，按原版顺序提供Inventory、四玩家、ArenaCache、ARENA、CAM_MGR、
Actor-Controller的便携适配器。保存需包含已访问场景和动态物件／事件状态；
读档需恢复玩家属性、装备、剧情变量、教程标记、小地图探索、相机和控制器状态。
应复用现有原版算法及已验证的场景缓存段结构，逐段与原版存档及原版程序对照。

场景恢复需要独立的装载原因及资源提交路径：当前脚本65装载流程还绑定脚本等待token、
世界入口脚本和新场景初始化。读档应按原版恢复路径重建相应持有者，再应用保存状态。
冷加载、游戏内保存后读回、再次切场和后续剧情继续均需实际通过。

最后绑定主菜单读档及游戏内保存／读档窗口，完成原版同输入与数据辅助画面对照。
任何截图比较同时保存绝对RGB差异图；本轮仅为文件／数据测试，没有新的画面验收结果。


## 当前完整加载接线（2026-11-11）

本节取代上文关于“尚未调用完整恢复接口”的历史状态描述。版本0.2.28的设备记录
是历史证据，不是当前设备版本。

`LoadChapterSave` 在修改实际游戏前解码验证完整原版归档；随后建立不调用 NewGame
的会话，通过既有 `GameSaveReader::LoadSlot` 执行 GameData、Inventory/ERES、
PlayerManager、ArenaCache、ARENA、CAM_MGR和Actor-Controller恢复。保留原五次
rand/srand/rand顺序。已提供主菜单loadWindow.xml和Switch网络LOAD_SLOT入口；
接线完成不代表集成或设备验收通过。

原版75个完整存档解析通过，其中3个青鸾峰场景。优先使用
`I:/Games/PAL4_game/save/0.dat`（早期Q01/Q01）；69、70不是等价的早期流程。
后续设备测试使用独立90号槽位，禁止覆盖用户原有存档。

冷加载测试host01在SceneOwners/cache阶段遇到non-dummy ClumpObject未绑定。
复核IDA59CC30与848C18+156后，确认回调解析到59CA40，仍须创建/释放特效。
旧重建接口的SetBaseVisible名称有误导性，不能据其改走GobObjectBase普通显隐。
本轮保留原store(对象+1A4)门槛，并给每个保存物件追加错误上下文，继续定位。

当前实现仍明确拒绝尚未绑定的非空怪物缓存、小地图探索掩码和LocalFloat恢复；
不会用空状态代替。其他已访问场景记录保留在会话持有者，后续切场应用和重新捕获
仍需单独验证。CameraFollow的实际数值监听器可恢复，平台spatial_output_bound
仍为false；这不是空间音频输出验收。存档pet_show独立于pet_stored_source。

验证记录目录：`H:/PAL4/artifacts/save-load-q01-20261111-host01/`。


host02已定位到effect013/014（M_011飞鹤，HY/xianhe/XH模型）。此模型特效是现有
正常进场路径也会记录的未支持渲染项。冷读档在真实GOB恢复保存可见性及待激活状态，
再进入同一ActivateInitialEffects能力检查；有能力的效果实际创建，飞鹤保留pending和
initial_effect_issue，不能声称其视觉等价通过。不得改成GobObjectBase显隐后假报播放成功。


host03完成场景/控制器恢复，但提示音错误暴露了旧接口命名问题。IDA5CCC1B调用
4AC280，实际是PALSound/wa10.wav一次性UI音效，flag1为重叠抑制，不是BGM循环。
已移除本轮错误的异步读档BGM入口，复用现有SoundServices.PlayUiSound；BGM状态仅
按原版清零。原共享GameSaveReader的PlayMusic接口名暂为兼容保留，适配器注释明确真实语义。


host06通过原版loadWindow连续两次打开/选槽/关闭、实际角色/存档字段核验、180帧
正常移动与进入M01/1入口剧情。真机0.3.10通过LOAD_SLOT90直接进入Q01/Q01，
无脚本错误，并完成60个17ms普通摇杆步、位置实际变化；随后已释放全部远程输入。
截图capture1/frame2826为800×600，文件哈希与新截图元数据核对一致。
正常运行该存档点截图约19.9FPS；固定步测试结束出现的60FPS统计不是性能验收值。
设备证据：`H:/PAL4/artifacts/save-load-q01-20261111-device/`。


0.3.11的手柄主菜单已实测打开加载窗口，并自动定位到唯一有效的90号存档页。
当前页采用原loadWindow.xml/OIRAM控件，但条目内容仍是基础文字，尚未接原版
0x208自定义存档条目的缩略图/角色/时间排版；截图可见Column2表头与较小文字，
不得列为UI视觉等价验收。功能性选槽和原格式恢复与该视觉工作分开记录。


0.3.11最终真机验收：主菜单手柄DOWN/A打开读档页并定位90号，再以A确认，
实际进入Q01/Q01，入口脚本finished、script_error为空、movies_completed=0，
debug_rate=1、debug_paused=false。正常FPS19.84，60FPS仍未通过。
后续可用`console.py restart-load --slot 90 --host 192.168.1.4`重复测试入口。
客户端14项测试通过，包含非法槽位在交接前拒绝、交接/启动/读档顺序和拒绝响应。


## 实时完整保存边界（2026-11-12）

从原版`save/0.dat`按正常输入到达`M01 / global10600 / free_control`后，
普通SDL/Linux或Switch应用目前**不能**从活的`ChapterHost`创建一个可再次加载的完整
运行时存档。完整读档已接入，不等于完整保存已接入。源代码中没有ChapterHost级
`CaptureChapterSave`/`WriteChapterSave`组合，也没有普通应用或Dev Console的`SAVE`/
`SAVE_SLOT`命令。`GameSaveWriter::SaveSlot`定义了原版写入顺序，但ports层没有调用它的
ChapterHost writer adapter。75个原档的codec解析/重编码结果不能作为生产运行时保存完成
或可再次读回的证据。

可直接复用的原版写入算法和已实现owner capture包括：

- `GameSaveWriter::SaveSlot`（`game/core/saves/game_save_writer.cpp`）及其
  `IGameSaveWriterRuntime`调用顺序；它只定义顺序，实际数据仍须由真实host adapter提供。
- `CaptureGameDataState`和`WriteGameDataSaveSection`：捕获脚本变量、游戏时间、设置和教程
  等GameData owner。调用方仍须读取真实portrait倒计时；不能从GameClock猜测。
- `WriteInventorySaveSection`：从当前`Inventory`和`EquipmentInventory` owner捕获并写出
  Inventory/ERES。
- `CapturePlayerManagerSaveSection`、`WritePlayerManagerSaveSection`和
  `WriteGameSaveAfterInventory`：复用真实玩家字段schema和存档编码。当前`PlayerRoster`、
  `ScenePlayerCombatSource`、装备owner、各玩家`PlayerRoleState`/`PlayerCollections`以及
  本次从原档恢复到`ChapterHost::player_valid_words`的状态可作为binding来源；仍未有
  ChapterHost capture adapter把它们组装成`PlayerManagerSaveBindings`。七个mine-skill字段
  （Player schema slot offsets 2796..2820）现由`PlayerSlot::mine_skill_words`持有，完整
  Player owner恢复与schema capture使用同一字段owner；值在读档/显式属性写入前保持unset，
  保存会拒绝unset，不会用0替代。IDA `0x43E6A0 PlayerManagerSlot_Constructor`没有写这些
  偏移，目前未证明新游戏路径对它们的初始化。原EMS脚本/事件运行时写入链仍未移植，因此
  不代表EMS完整行为已接通。
- `NativeGameSaveArchiveBuffer`、`NativeArenaCacheSaveSection`和
  `WriteGameSaveAfterInventory`：复用归档和已有结构的字节编码；它们不会从live host捕获
  ArenaCache、ARENA、CAM_MGR或Actor-Controller，也不负责写文件事务。

运行时捕获仍有以下缺口：

- `ChapterHost::saved_arena_cache`目前在读档时从归档赋值，在会话清理时清空；正常场景推进
  没有捕获器把当前M01对象、怪物、小地图探索等状态编码成ArenaCache，同时保留先前已访问
  场景。`SceneObjects`当前有saved-state应用入口而无完整save snapshot接口。
- CAM_MGR有`RestoreSavedCameraManager`，`GameCameraSystem`/`CameraFollow`持有实际数值，
  但没有ChapterHost capture与原CAM_MGR XML写出适配。
- ARENA部分身份信息由当前Arena owner持有，但没有host capture/原XML writer适配。
- Actor-Controller通用写出算法可复用，但还没有从ChapterHost当前控制器/玩家/输入owner
  捕获尾部节点的保存适配。
- 没有把上述capture按原`GameSaveWriter`顺序合成完整归档并原子提交到新槽位的
  ChapterHost文件写入器或开发命令。

读档侧仍有非空monster cache恢复限制。小地图探索payload已接入原
`MinimapManagerObject::RestoreGridData`及`MinimapGridState::ApplyOpaqueMask`，
按原模式和图层数量分支恢复，不清空掩码。F98原档M01/1的485个探索中心已在
真实资源图层逐点验证；BC63档Q01/N02当前场景无图层。完整读档、画面及后续剧情仍需
独立验证，不能据此认定其他未绑定的存档部分已经完成。

下一步按分阶段门槛实施：

1. 为GameData、PlayerManager、ARENA、CAM_MGR、Actor-Controller和ArenaCache添加
   只读live-owner capture；缺字段时显式失败。确认HostServer/Valid真实owner绑定，并核实
   M01所需ArenaCache对象/怪物/小地图数据的来源与原版遍历顺序。EMS通用属性访问若接入，
   必须映射到同一`PlayerSlot::mine_skill_words` owner；其原游戏逻辑写入调用仍属未移植范围。
2. 用共享`GameSaveWriter::SaveSlot`组合完整写入顺序；平台适配器在同一游戏线程、稳定帧边界
   执行，确认位于M01自由控制状态、无场景切换和待处理媒体。完整写入到新确认的空槽，先写
   临时文件，关闭成功后再原子替换；不覆盖slot 0、slot 90副本或用户已有槽。
3. 从真实slot 0以普通输入抵达`M01 / global10600 / free_control`，保存到专用新槽；记录保存
   前status及新slot哈希。用`ReadGameSaveSnapshot`完整解码并核对场景、剧情、leader、玩家
   变换、缓存及尾部文档与保存前状态一致。
4. 重启后通过现有`LoadChapterSave`/`LOAD_SLOT`冷读新槽，核对仍位于M01自由控制、无
   `script_error`/`runtime_error`，玩家和相机状态正确，再推进主线越过checkpoint。
   `SAVE`请求ACK或archive可解析都不单独视为验收通过。

在这些门槛全部通过前，第一章测试继续使用原版slot 0并通过普通输入重放；不修改原档，
不把历史slot 1或其他历史槽改作checkpoint，也不使用离线缓存替代真实runtime保存。
