# Twinmeleon（孪色龙）

孪色龙 Twinmeleon 是一款基于 ReShade 的游戏画面对比插件，让两套目标插件在同一次游戏会话中运行，直接比较不同作者、版本与参数下的神经渲染等画面效果。借助可交互的 A/B 布局和独立观众输出，玩家可以看清值得关注的细节，创作者也能把差异清楚地录下、直播和分享。

[English](README.en.md)

## 功能亮点

- ✅ **两路目标插件，同场景同源帧直接比较**——将同一来源的游戏帧交给两路目标插件处理，在一致的场景、镜头与动作下比较不同作者、版本或参数组合的画面差异。
- ✅ **细节看得清，比较方式自由选**——拖动滑动分割线，切换只看 A／B，或用并排、上下布局逐处检查。
- ✅ **玩家与观众各有合适的画面**——玩家保留舒适的游玩布局，观众通过 Spout2 在 OBS 中看到独立的比较布局。
- ✅ **独立环境，轻松管理目标插件**——每套安装与设置单独保存，支持创建副本，并在面板内切换所选环境。
- ✅ **为截图、录制与直播准备好**——自定义 A/B 标签与布局动画，保存玩家画面、观众画面及独立两路截图。
- ✅ **覆盖 DirectX 11 与 DirectX 12**——在受支持的 Windows 游戏中使用统一的比较界面。
- ✅ **免费开源，共同打磨**——以 Apache-2.0 开放项目自有代码，欢迎体验、反馈、贡献和二次开发。

## 安装前的准备

- 64 位 Windows 10／11，以及使用 DirectX 11 或 DirectX 12 的游戏。
- 要比较的目标插件、相应模型与运行依赖，以及满足其要求的显卡和驱动。
- 允许使用图形插件的游戏环境；安装前关闭游戏。

> **反作弊风险**：向具有反作弊机制的游戏注入图形插件，可能造成账号封禁。安装前请阅读游戏规则并知晓风险。

## 快速开始

### 1. 安装 Twinmeleon

1. 将 ZIP 完整解压到游戏目录之外的位置，进入解压后的 `Twinmeleon` 文件夹。
2. 打开 **Setup.bat**，选择**安装、更新或修复**；用方向键移动，按 **Enter** 确认。
3. 从本机游戏列表选择游戏，确认其程序目录。
4. 按安装向导确认安装设置，完成接入。
5. 正常启动游戏，按 **F7** 打开 Twinmeleon。

### 2. 准备目标插件

1. 打开**插件**页，点击**新建插件环境**，输入名称并按 **Enter**。
2. 将鼠标移到环境所在行，点击文件夹按钮打开该环境。
3. 按目标插件作者的说明，将目标插件及依赖安装到此文件夹，使用其中的 **Twinmeleon.NgxHost.exe** 作为安装目标程序。
4. 回到游戏，点击工作目录旁的刷新按钮，更新环境列表。
5. 为第二套目标插件或参数配置创建另一个环境。

### 3. 开始比较

1. 在**插件**页为 **A 路**和 **B 路**选择环境，点击**应用更改**，等待加载完成。
2. 打开两路目标插件自己的面板，分别开启要比较的效果并设置参数。
3. 在**比较**页选择**插件双路**来源，将比较对象设为 **A 与 B**。
4. 选择**滑动分割**，用位置滑竿或 **9**／**0** 移动分割线。
5. 切换**只看 A**和**只看 B**检查各路画面，编辑标签以标明两套配置。

### 4. 用 OBS 录制或直播

1. 关闭 OBS，打开 Setup.bat，选择**管理 OBS Spout2 插件 → 安装、更新或修复**，为 **64 位 OBS Studio 33.0 及以上**安装随附接收插件。
2. 让 OBS 与游戏使用同一显卡，OBS 使用 **Direct3D 11** 渲染器。
3. 在 Twinmeleon **输出**页打开**启用输出**，选择观众布局。
4. 在 OBS 添加 **Spout2 Capture** 来源，选择 **Twinmeleon.Composite**。
5. 检查 OBS 预览，设置观众标签和叠层，开始录制或直播。

### 默认快捷键

| 按键 | 作用 |
| --- | --- |
| F7 | 显示或隐藏 Twinmeleon |
| Ctrl+F7 | 显示或隐藏随附的 ReShade 面板 |
| Alt+Delete | 切换 Twinmeleon 面板打开时的输入透传 |
| 7／8 | 循环切换玩家／观众布局 |
| 9／0 | 左移／右移分割线；同时按下回中 |

可在面板设置和布局控件中自定义按键，当前安装的实际快捷键以面板显示为准。

## 文档与社区

- [安装与维护](https://github.com/author2058/Twinmeleon/blob/main/docs/installation-and-maintenance.zh-CN.md)：游戏目录识别、已有 ReShade、更新、修复、移除和日志。
- [比较与输出](https://github.com/author2058/Twinmeleon/blob/main/docs/comparison-and-output.zh-CN.md)：目标插件操作、布局、标签、截图及其他比较来源。
- [技术概要](https://github.com/author2058/Twinmeleon/blob/main/docs/technical-overview.zh-CN.md)：三个比较模式、同源帧、目标插件宿主、观众画面的处理原理，以及性能开销与 fps 统计方式。
- [兼容性与已知限制](https://github.com/author2058/Twinmeleon/blob/main/docs/known-issues.md)：适用配置与当前能力边界。
- [源码构建](https://github.com/author2058/Twinmeleon/blob/main/docs/building.md)及[贡献说明](https://github.com/author2058/Twinmeleon/blob/main/CONTRIBUTING.md)。

欢迎通过 [GitHub Issues](https://github.com/author2058/Twinmeleon/issues)、[Discord](https://discord.gg/3WgrvkVuYp) 或 [QQ群](https://qm.qq.com/q/H2bL4dAsYo)（1131799709）分享效果、交流使用方法，共同推动下一步改进。反馈问题时请附游戏、图形 API、显卡与驱动、目标插件版本和复现步骤，分享日志前检查个人信息。

## 许可

项目自有代码采用 [Apache-2.0](resources/runtime/LICENSES/Twinmeleon.txt)，第三方组件保留各自许可，参见 [NOTICE](resources/runtime/LICENSES/Twinmeleon-NOTICE.txt) 及 ZIP 内许可文件。随附的官方 OBS Spout2 接收插件作为独立 GPL 组件提供，附带完整对应源码和许可。
