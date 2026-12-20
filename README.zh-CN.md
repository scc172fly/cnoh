# cNoH

[English](README.md) | [简体中文](README.zh-CN.md)

cNoH 是在 NoH 基础上继续维护的开发工程，包含本地英雄机器人、中文界面改进，以及鼠标和镜头操作调整。项目用于本地对战、引擎学习和后续开发。

原始 NoH 源码作为独立的上游参考保留，日常修改在本目录进行。引擎源码、游戏资源、Beatopia 示例资源与随工程提供的 SDK 统一纳入此 Git 仓库。上游的固定版本记录在 [upstream.json](upstream.json)。

## Windows 快速开始

在 64 位 Windows 上，双击项目根目录的 [Build-Run-cNoH.cmd](Build-Run-cNoH.cmd)。脚本会补齐缺少的构建工具、编译游戏，并在 Caldavar 启动 Hammerstorm 对战 Pyromancer（火女）的本地 1v1。修改代码后再次双击同一个文件即可。重新构建前先退出正在运行的 cNoH。

首次运行需要联网。脚本根据需要下载 CMake、Ninja、vcpkg 和便携 Git，再由 vcpkg 安装 `vcpkg.json` 声明的库。缺少 MSVC v143 或 Windows SDK 时，脚本会启动微软的 Visual Studio Build Tools 安装程序。看到 Windows 管理员授权提示时确认即可。安装程序如果要求重启，重启后再次双击同一个文件。后续运行会复用已安装的工具和缓存。

| 入口 | 用途 |
| --- | --- |
| `Build-Run-cNoH.cmd` | 准备依赖、编译并启动本地 1v1 |
| `Build-cNoH.cmd` | 使用已准备的工具编译 |
| `Start-Bot-Match.cmd` | 使用上次编译结果启动本地 1v1 |
| `Start-cNoH.cmd` | 使用上次编译结果打开主菜单 |

编译后，在项目目录运行 `.\Start-Bot-Match.cmd -BotHero Hero_Hammerstorm`，即可操控火女对战锤子机器人。
也可以传入 `-BotHero Hero_Legionnaire` 或 `-BotHero Hero_Pestilence`，用锤子对战军团战士或瘟疫虫王机器人。
游戏内置的 85 位英雄均可作为本地 1v1 对手，可按英雄 ID 选择，例如 `-BotHero Hero_DwarfMagi`。
双击 `Start-Bot-Match.cmd` 或 `Build-Run-cNoH.cmd`，默认以 1 倍速开始快节奏 1v1，目标时长 25～35 分钟。金币和经验积累更快，防御塔防守强度降低，兵线更早成长，攻城兵更频繁出现。对局以摧毁敌方水晶为准，超过 35 分钟仍会继续。
5v5 保留原有经济和塔防规则，从第 30 波（约 15 分 30 秒）开始，双方兵线阵型成长加快，每 5 波出现一次攻城兵。
两个脚本都支持 `-Classic` 恢复原有节奏，5v5 使用 `-FiveVsFive -Classic`。原来的 `-Quick` 仍可显式指定快节奏 1v1。
运行 `.\Start-Bot-Match.cmd -FiveVsFive` 可开始 Caldavar 本地 5v5。默认操控锤子，四名机器人做队友，对面是五名机器人。双方开局均按边路各两人、中路一人分线。
在 `-FiveVsFive` 后加 `-Lineup melee`、`-Lineup ranged` 或 `-Lineup summons`，可分别选择近战、远程或召唤阵容，对应中路英雄为 Deadwood、Chipper 和 Defiler。`Build-Run-cNoH.cmd` 也支持这些参数。
开发时可运行 `python -X utf8 scripts/validation/validate-bot-roster.py --volume 5` 做全英雄基础回归。

在同一个工程目录里用 `git switch dev` 切到开发分支，用 `git switch main` 切回主分支。两个分支共用该目录内的 `.local`。

失败时，一键构建窗口会保留错误信息。依赖准备和启动过程记录在 `.local/logs/build-and-run.log`，CMake 配置和编译输出分别在 `.local/logs/configure.log` 和 `.local/logs/build.log`。

### 构建要求

Windows 构建脚本使用 Visual Studio C++ 工具和 MSVC v143（14.3x 或 14.4x）、Windows SDK、CMake 3.22 或更新版本、Ninja、vcpkg。随工程提供的 SDK 文件保留在 `lib/` 中。

脚本默认从项目内的 `.local/tools/` 查找工具链，并将依赖缓存放在 `.local/cache/`。也可以从 `PATH` 查找 CMake 和 Ninja，通过 `VCPKG_ROOT` 指定 vcpkg。使用其他工具目录时：

```powershell
powershell.exe -NoProfile -File .\scripts\windows\build.ps1 -ToolRoot C:\cnoh-tools
```

工具目录包含 `tools/vcpkg`，也可以包含 `tools/cmake-3.31.10-windows-x86_64` 和 `tools/ninja-1.13.2`。Visual Studio 由脚本通过 `vswhere.exe` 自动查找。

编译产物与依赖安装在 `.local/build/win64/`，日志与生成的验证报告保存在 `.local/logs/`。这些文件由 Git 忽略。复制到游戏目录的运行库也会被忽略，随工程提供的 SDK 库文件则保留在版本管理中。

内部 NoH 构建目标和游戏标识保持兼容。目前开发流程在 Windows 上验证；历史 macOS/Linux 编译说明保留在[上游 README](docs/upstream/README.md) 中。

## 当前功能

- **本地英雄对手**：火女和锤子沿中路发育，各自加点和施法，能够推进防御塔、兵营和解除保护的基地，复活后继续对线。
- **自动出装**：按四个阶段购买装备，复用已有组件、合成配方、前往秘密商店，并整理随身六格装备。死亡后保留购买进度。
- **主动装备**：跳刀用于切入或逃生，羊刀和沉默装备衔接控制，魔棒和大魔棒恢复资源。
- **补给与恢复**：吃树、血药和蓝药使用正常施法与消耗流程。前期回泉水时，在购买装备后补充药水；残血、缺蓝或攒够装备资金时可主动回泉水。
- **危险判断**：综合可见敌人的血量、魔法、等级和人数，以及附近存活友军的支援。防御塔集火、来袭塔弹、小兵围攻和近期掉血可触发撤退。
- **追击限制**：检查攻击路线上的敌方防御设施，追击超过限制后取消攻击并短暂避开同一目标。撤退后等待安全时间，再恢复对线。
- **界面与操作**：中文界面改进、菜单关闭修复、右键下令，以及镜头跟随。

机器人控制器使用原生 C++ 实现，决策参考 [honteam 的 Lua 机器人脚本](https://github.com/honteam/Heroes-of-Newerth-Bots/tree/566be1a8bcf9458c68ccae7e07380392ba948ed5/bots)。详细行为和开发测试命令见[本地机器人说明](docs/development/local-bot.md)。

火女和锤子各有自己的技能与出装策略。5v5 机器人支持转线支援、集火、跟撤、协同推塔和守塔。攻破高地塔后，队友会沿该路重新集结，基地受袭时就近回防，水晶暴露后优先在安全条件下集火。控制器用于本地练习局，回放时不运行。

## 操作方式

| 按键 | 功能 |
| --- | --- |
| 鼠标右键 | 移动或攻击 |
| 鼠标左键 | 选择单位 |
| `Y` | 开关镜头跟随 |
| `空格` / `C` | 临时将镜头居中并跟随英雄 |
| `F1` | 选择自己的英雄 |
| `F10` | 开关菜单 |
| `Escape` | 关闭菜单 |
| `Alt+空格` | 查看上一个事件 |
| `Shift+Y` | 线路语音 |

镜头默认跟随自己的英雄，不受当前选中单位影响。Windows 启动器会关闭边缘滚屏和鼠标镜头偏移。

## 原生验证

先编译，再从仓库根目录运行对应脚本：

```powershell
python -X utf8 scripts/validation/validate-bot-danger.py
python -X utf8 scripts/validation/validate-bot-items.py
python -X utf8 scripts/validation/validate-bot-sustain.py
python -X utf8 scripts/validation/validate-bot-shop.py
```

各套验证按顺序运行。脚本通过独立配置和 `11985` 端口启动真实游戏，准备显式开启的练习局测试场景，再检查原生日志和实际效果。生成的配置不纳入 Git。

| 验证套件 | 覆盖范围 |
| --- | --- |
| `roster` | 85 位英雄的原生主技能效果和共用安全行为 |
| `danger` | 威胁判断、接近防御塔、撤退恢复与追击限制 |
| `items` | 装备实际效果、冷却与魔法限制、控制衔接、鼠标和镜头回归 |
| `sustain` | 树木消耗、药水恢复、补充药水与回泉水 |
| `shop` | 组件复用、配方合成、秘密商店往返、背包与复活后继续出装 |

报告保存在 `.local/logs/`。测试命令要求在私人练习局中开启 `sv_localHeroBotTests true`，该开关默认关闭。

常用开发命令包括 `LocalBotStatus`、`LocalGameStatus` 和 `HideMenu`。

## 目录结构

| 路径 | 内容 |
| --- | --- |
| `src/` | 引擎、服务端、客户端和编辑器源码 |
| `Heroes of Newerth/` | HoN 游戏资源与运行目录 |
| `Beatopia/` | 上游示例游戏资源 |
| `lib/` | 随工程提供的第三方 SDK 和库 |
| `cmake/` | CMake 模块和 Windows 构建辅助文件 |
| `scripts/windows/` | 构建与启动脚本 |
| `scripts/validation/` | 原生机器人验证脚本 |
| `docs/` | 行为说明与保留的上游文档 |
| `.local/` | 由 Git 忽略的编译产物、缓存、日志和报告 |
| `upstream.json` | 上游地址和固定版本 |

修改构建方式或支持的功能时，请同步更新中英文 README。

## 上游与来源

cNoH 基于 [shawwn/noh](https://github.com/shawwn/noh) 及其游戏、SDK 仓库继续开发。准确版本和 Lua 机器人参考来源记录在 [upstream.json](upstream.json)。项目保留[上游原始 README](docs/upstream/README.md)、许可证说明和第三方声明。
