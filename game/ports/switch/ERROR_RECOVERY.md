# Switch VK 崩溃记录与开发探针

## 集成启动器

主 NRO 的启动器在打开游戏前读取 `sdmc:/switch/pal4-test/logs/last-recovery.bin`，
随后才启用游戏的原生异常处理器。HOME 入口现在会直接转发到同一个 NRO，
所以主程序不会预设交接到这个入口。正常退出沿原清理流程返回，不重复启动。
主动请求开发交接、安装更新后的重启仍由各自的正常控制流处理。

`std::terminate`、SIGABRT 和 libnx 可投递的 CPU 异常会尝试通过预打开的独立
FS 句柄写入定长记录；CPU 处理器使用单独的 64 KiB 异常栈。致命路径不执行游戏
析构、atexit 或联网，不调用 loader 配置 API。记录写入失败不阻塞 loader 返回。
返回码 0 仅为避免 loader 把错误当作待确认的装载错误，不能用来认定测试通过。

下次进入启动器时，只有有效的上述异常记录，且尚无对应报告编号的本地回执，
才显示「上传崩溃记录」。正常退出不会生成或消除待提交记录。预分配空文件、
截断记录、主动应用错误、启动错误和专用恢复探针不触发提示。这里只保留最近一份
记录，新崩溃可能覆盖旧记录；不采集系统崩溃目录，不推断上次进程的退出原因。

点按或选择入口后显示说明，再次确认才由工作线程向
`https://pal4.pal4funs.top/openpal4/launcher/vk/crash-report` 发送共享 JSON 报告。
报告包括平台、版本、文件修改时间（毫秒，不可用时 0）、异常类型、错误消息、
设备 tick、可用的构建摘要、loader 状态与 CPU 寄存器，不发送截图、存档或序列号。
报告编号取记录 JSON 的 SHA-256 前 32 个十六进制字符。仅 HTTP 200 且报告编号
与回执一致时写入 `last-recovery.bin.sent`；保留原记录，通信或回执失败可重试。

## 独立开发探针与旧版 P4Dev

独立 `tests/recovery_probe` 使用开发路径：`userAppInit` 在静态构造前安装处理器，
并在 loader 支持且旧版 `sdmc:/switch/pal4-dev/pal4_dev_launcher.nro` 存在时
预设交接。这与集成启动器的正常退出策略不同。

旧版 Dev Launcher 支持 UDP 控制命令 `LAST_ERROR`，用 JSON 返回同一记录。
```powershell
py -3 tools/portable/pal4_dev_console/console.py errors --host 192.168.1.4
```

## 已运行的验证与边界

宿主进程测试现有 11 个场景，包括集成模式正常退出不预设 HOME 交接、不产生崩溃记录。
开发模式编译并调用实际 `error_recovery.cpp`，在子进程中覆盖应用错误、terminate、
SIGABRT、带寄存器的CPU处理器调用、不支持loader的分支和长UTF-8消息。检查进程及时以0退出、
不运行析构/atexit、精确交接到Dev Launcher路径、持久记录、NRO身份及JSON消息转义。
2026-11-12 复跑并扩展至十个子进程场景，全部通过：额外覆盖工作线程未捕获异常、
启动器文件缺失及loader拒绝交接。后两种情况保留非零handoff_result，不能宣称已回到
启动器；首次启动不存在游戏目录时也由恢复模块创建完整记录目录。
上述场景还验证了游戏初始化前已预设返回路径、loader拒绝时可恢复状态为false、
重复初始化不改写版本，以及故障发生后不再调用loader配置API。
这些测试的FS/loader API为边界替身，不模拟Horizon实际CPU异常投递或服务关闭。
新增的SD写入失败场景验证：即使记录写入失败，进程仍及时以0退出、返回路径已预设、
不运行析构/atexit；空记录返回 `available:false`，不能当作已取得故障证据。

```sh
g++ -std=c++20 -O2 -Wall -Wextra -Werror -pthread \
  -Igame/ports/switch/tests/recovery_host \
  game/ports/switch/error_recovery.cpp \
  game/ports/switch/tests/error_recovery_tests.cpp -o /tmp/pal4-error-recovery-tests
/tmp/pal4-error-recovery-tests
```

Switch工具链已编译并链接独立 `tests/recovery_probe` ELF；符号表确认用户异常处理器、
异常栈和userAppInit为实际定义。游戏main和启动器也通过Switch编译检查。
控制台15项测试与启动器原有上传事务测试通过。本轮未生成NRO或更新真机。

2026-11-12 本轮复核：十项恢复进程测试、控制台15项测试通过，独立Switch恢复探针ELF
重新链接通过。192.168.1.4设备STATUS实际返回 `role:launcher / version:1.0 / ready:true`，
尚不是源码中的1.1启动器。故不能把源码与宿主测试的通过视为设备已经具备完整恢复能力；
后续明确要求生成NRO时，需要同时更新游戏和启动器，再执行下列四种真机故障验收。

独立探针接受 `application`、`terminate`、`abort`、`cpu` 四种显式故障参数，默认无参数
正常退出；最后一种执行真正的CPU trap。后续真机验收必须对四种故障分别确认：
设备自动回到启动器、没有系统确认框、控制口恢复、`LAST_ERROR`与注入类型对应，
随后仍可再次启动/更新。完成这些实测前，不能宣称Switch所有崩溃均已恢复。

内核强制终止、系统/驱动fatal、恢复前损坏loader环境，以及进程完全卡死且不再执行
任何恢复代码，不在当前进程内处理器的保证范围；这些情况需要另外的系统级监督机制。
