# Twinmeleon（孪色龙）

Twinmeleon 用来在同一次游戏会话中比较图形插件、版本和设置的显示效果。可以加载两路插件环境，与原生画面比较，并为录制或直播设置独立的输出布局。

[English](README.md)

## 下载与安装

从[Releases](https://github.com/author2058/Twinmeleon/releases)下载本体，解压后打开 `Twinmeleon/Setup.bat`，选择游戏并按提示安装。正常启动游戏，按 **F7** 打开 Twinmeleon。随附 ReShade 面板默认使用 **Ctrl+F7**；已有自定义快捷键会保留。

在插件页新建环境，将所需插件及其依赖安装到该环境。本体不包含游戏、图形插件、NR 模型或显卡驱动。独立插件集合包通过发布公告中的网盘入口提供，不在本仓库托管。

需要 OBS 输出时，Setup 提供可选的官方 OBS Spout2 插件。该独立组件的二进制、对应源码及许可随本体 ZIP 提供；安装和移除方法见包内说明。

## 支持范围与限制

- 当前目标为使用 DirectX 11 或 DirectX 12 的 Windows x64 游戏。具体能力取决于游戏接口和各插件要求，不保证所有游戏与插件组合均可用。
- 本工具比较**画面效果**。运行帧率包含 Twinmeleon 开销，不能直接作为插件独立安装到游戏后的性能结论。
- 有反作弊机制或禁止图形注入的游戏可能拒绝加载或处罚账号。安装前请确认游戏规则。
- 参见[已知限制](docs/known-issues.md)。反馈时附游戏、图形 API、显卡及驱动、插件版本和复现步骤；分享日志前检查个人信息。

## 社区

可通过[GitHub Issues](https://github.com/author2058/Twinmeleon/issues)、[Discord](https://discord.gg/3WgrvkVuYp)或[QQ群](https://qm.qq.com/q/H2bL4dAsYo)（1131799709）反馈。加入社区自愿，不影响下载和使用。

## 源码与许可

公开版本免费，每次公开发行提供对应源码。Stable 和 Beta 表示稳定性。参见[源码构建](docs/building.md)与[贡献说明](CONTRIBUTING.md)。

项目自有代码采用[Apache-2.0](LICENSE)，第三方依赖保留各自许可，见[NOTICE](NOTICE)、子模块及发行包内第三方声明。品牌权限按 Apache-2.0 第6条处理，不额外要求在显眼位置展示品牌。
