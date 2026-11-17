# Twinmeleon（孪色龙）

在同一次游戏会话中比较图形插件、版本与设置。Twinmeleon 为 A、B 分别加载独立的插件环境，可将任一路与原生画面比较，也可为 OBS 录制或直播设置独立布局。

[English](README.en.md)

## 开始之前

- 准备使用 DirectX 11 或 DirectX 12 的 Windows x64 游戏。能否使用取决于游戏接口和各插件的要求。
- 按插件作者的说明准备插件、模型和驱动。Twinmeleon 本体 ZIP 不包含游戏、图形插件、NR 模型或显卡驱动；可选插件集合包通过发布公告单独提供。
- 确认游戏规则。在具有反作弊机制的游戏中进行图形注入可能造成账号封禁；禁止注入的游戏不要安装。
- 安装或更新前关闭目标游戏。使用 Twinmeleon 不需要额外的游戏启动器、编译器或 Visual Studio。

Twinmeleon 用来比较**画面效果**。运行帧率包含比较工具的开销，不能代表插件独立安装到游戏后的性能。选择配置前请阅读[已知限制](https://github.com/author2058/Twinmeleon/blob/main/docs/known-issues.md)。

## 1. 将 Twinmeleon 安装到游戏

1. 完整解压本体压缩包，进入其中的 `Twinmeleon` 文件夹，保持 Setup.bat 与 resources 一同存放。
2. 打开 **Setup.bat**，用上下方向键选中**安装、更新或修复**，按 **Enter** 确认。**Esc** 返回上一页，在主菜单按 Esc 退出。
3. 从本机游戏列表选择目标游戏，可按名称、平台或路径搜索。没有找到时，选择游戏文件夹、EXE 或手动输入路径。也可将游戏文件夹或 EXE 拖到 Setup.bat，直接提供位置。
4. 确认安装器建议的游戏程序目录。安装后仍从原入口启动游戏。如果建议位置不对，使用[从运行中的游戏识别](https://github.com/author2058/Twinmeleon/blob/main/docs/installation-and-maintenance.zh-CN.md#寻找游戏目录)。
5. 如果检测到已有 ReShade，选择保留并尝试接入 Twinmeleon，或备份后替换为随附版本。拒绝加载附加组件的定制版本不能运行 Twinmeleon。替换定制安装前，先阅读[已有 ReShade 与其他注入工具](https://github.com/author2058/Twinmeleon/blob/main/docs/installation-and-maintenance.zh-CN.md#已有-reshade-与其他注入工具)。
6. **首次配置工作空间时**，保留建议的插件工作空间，或选择其他文件夹。插件环境及其设置保存在这里；后续安装复用已保存的位置。
7. 同一次首次配置中，阅读反作弊风险提示。接受风险后选择**已知晓风险，继续安装**，否则取消。默认选项**重新阅读风险提示**会保留提示；以后为其他游戏安装不重复此确认。
8. 等待完成提示。如果安装器报错，按显示的日志路径查找受影响的文件，不要靠删除不明 DLL 继续安装。
9. 正常启动游戏。出现菜单或游戏场景后，按 **F7** 打开 Twinmeleon；已有设置不同时，以安装完成提示中的面板键为准。

## 2. 准备插件

插件环境是保存一套插件安装及其设置的独立文件夹。A、B 使用不同的环境；比较同一插件的两套参数时，也应准备两个环境。

1. 打开 Twinmeleon 的**插件**页签。
2. 点击**新建插件环境**，输入名称，按 **Enter** 保存。
3. 鼠标移到新环境所在行，打开该环境的文件夹，或复制其路径。
4. 按作者说明将插件安装到此环境。第三方安装器要求选择游戏 EXE 时，选择环境内的 **Twinmeleon.NgxHost.exe**；它是插件安装目标，不需要将其当作游戏运行。
5. 按插件要求，将模型及其他依赖准备到该环境。Twinmeleon 不会自动下载它们，也不会自动运行第三方安装器。
6. 回到游戏。游戏重新获得焦点后会自动扫描，也可点插件工作目录旁的刷新按钮。黄问号表示此环境尚未安装可识别的插件，因此不会出现在 A/B 下拉框中；其他警告可悬停查看详情。
7. 为另一插件或版本再建一个环境。比较同一插件的不同参数时，可使用第一套环境的**创建副本**操作，并为副本起一个不同的名字。

使用可选插件集合包时，先安装 Twinmeleon，再完整解压集合包并运行其 **Install.bat**。脚本会在已保存的工作空间创建环境，不启动插件。随后继续下一节；插件仍保留首次安装时的设置。详见[准备插件环境](https://github.com/author2058/Twinmeleon/blob/main/docs/comparison-and-output.zh-CN.md#准备插件环境)。

## 3. 加载插件并开启效果

1. 在**插件**页为 **A 路**和 **B 路**分别选择环境。只测一个插件与原生画面时，另一路保持**不加载**。
2. 点击**应用更改**，等待加载完成。应用后的选择会保存，下次启动游戏自动加载。
3. 使用各插件自己的快捷键打开其面板，开启要比较的效果，例如 **Neural Rendering**。Twinmeleon 显示某路就绪，**不表示插件内的 NR 开关已经开启**。
4. 在能提供插件所需输入的游戏场景中，查看各插件的处理状态。某路显示**启动中**或**不可用**时，等待完成，或到 Twinmeleon **比较**页查看对应路的详情。

两路插件共用同一个面板键、导致一开一关时，在**比较**页将键盘发送对象临时改为**只向 A 发送**或**只向 B 发送**，调整对应插件后恢复**同时向 A、B 发送**。切换前松开已按下的键。

## 4. 开始比较

1. 打开**比较**页，将**比较来源**设为**插件双路**，用于上面的插件比较流程。
2. 选择**A 与 B**、**A 与原生**或**原生与 B**。原生指没有经过所选插件路处理的游戏画面。
3. 依次选择**只看 A**、**只看 B**，分别检查两侧。此处的 A/B 对应上一步选定的两个比较位置。
4. 选择**滑动分割**，在同一画面中比较两侧。拖动位置滑竿，或按住 **9**／**0** 移动分割线；同时按下两键回到中间。
5. 需要分开观察时，选择**完整并排**或**完整上下**。裁切布局则显示各画面的选定部分。
6. 按需编辑每路的标签，并开启**显示标签**。更换插件或比较来源会恢复默认标签名称。

**ReShade 效果前后**和**游戏管线前后（实验性）**使用不同的取源流程。标签外观、布局快捷键、截图、插件输入路由及其他比较来源，详见[比较与输出](https://github.com/author2058/Twinmeleon/blob/main/docs/comparison-and-output.zh-CN.md)。

### 默认快捷键

| 按键 | 作用 |
| --- | --- |
| F7 | 显示或隐藏 Twinmeleon |
| Ctrl+F7 | 显示或隐藏随附的 ReShade 面板 |
| Alt+Delete | 切换 Twinmeleon 面板打开时的输入透传 |
| 7／8 | 循环切换已启用的玩家／观众布局 |
| 9／0 | 左移／右移分割线；同时按下回中 |

快捷键可在面板中修改。已有 ReShade 自定义键会保留，与表格不同时以实际绑定为准。截图和标签显隐快捷键默认未设置。

## 5. 可选：向 OBS 输出比较画面

1. 关闭 OBS。打开 **Setup.bat**，选择**管理 OBS Spout2 插件**→**安装、更新或修复**。随包接收插件要求 **64 位 OBS Studio 33.0 及以上**，支持普通版与便携版。
2. 让 OBS 与游戏使用**同一显卡**，OBS 保持默认的 **Direct3D 11** 渲染器。
3. 在 Twinmeleon **输出**页开启**启用输出**。
4. 保持**跟随玩家**可输出玩家最终画面，也可另选观众布局。独立布局可能不包含游戏后续效果或 HUD，重放选项及开销见[观众输出与游戏后效](https://github.com/author2058/Twinmeleon/blob/main/docs/comparison-and-output.zh-CN.md#观众输出与游戏后效)。
5. 在 OBS 添加 **Spout2 Capture** 来源，选择 Twinmeleon 输出说明中的发送端 **Twinmeleon.Composite**。
6. 开始录制前先检查 OBS 预览。观众标签以及是否包含插件参数面板和叠层，均在 Twinmeleon **输出**页设置。

## 6. 更新或移除 Twinmeleon

### 更新已安装的程序

1. 关闭使用 Twinmeleon 的游戏，解压新版本体。
2. 打开 Setup.bat，选择**安装、更新或修复 → 仅更新 Twinmeleon**。
3. 等待完成。常规安装的游戏会使用新版程序，插件环境、模型和设置保留；单独指定程序版本的游戏保持原版本。

### 从某个游戏移除

1. 关闭游戏，打开 Setup.bat。
2. 选择**移除 Twinmeleon 及已复制的插件**，再选择游戏。
3. 查看确认内容后继续。安装器恢复已保存的原文件，并移除有记录的插件复制；工作空间中的源环境和游戏存档保留。

修复、将插件直接复制到游戏、移除 OBS Spout2、卸载公共程序，以及文件缺失或被修改后的处理，见[安装与维护](https://github.com/author2058/Twinmeleon/blob/main/docs/installation-and-maintenance.zh-CN.md)。

## 帮助与进一步阅读

- [安装与维护](https://github.com/author2058/Twinmeleon/blob/main/docs/installation-and-maintenance.zh-CN.md)：游戏目录识别、ReShade 冲突、设置保存、更新、复制、移除及日志。
- [比较与输出](https://github.com/author2058/Twinmeleon/blob/main/docs/comparison-and-output.zh-CN.md)：插件面板、处理阶段、布局、标签、截图和 OBS。
- [已知限制](https://github.com/author2058/Twinmeleon/blob/main/docs/known-issues.md)。

插件自动加载导致游戏无法启动时，在启动过程中按住 **Ctrl+Alt**，跳过本次自动加载，再进入面板调整已保存的选择。可通过 [GitHub Issues](https://github.com/author2058/Twinmeleon/issues)、[Discord](https://discord.gg/3WgrvkVuYp) 或 [QQ群](https://qm.qq.com/q/H2bL4dAsYo)（1131799709）反馈。请附游戏、DirectX 版本、显卡与驱动、插件版本、复现步骤及相关日志，分享前检查日志中的个人信息。

## 源码与许可

公开版本免费，并提供对应源码。Stable／Beta 表示稳定性，加入社区自愿。

项目自有代码采用 [Apache-2.0](resources/runtime/LICENSES/Twinmeleon.txt)，第三方组件保留各自许可。参见 [NOTICE](resources/runtime/LICENSES/Twinmeleon-NOTICE.txt)、[源码构建](https://github.com/author2058/Twinmeleon/blob/main/docs/building.md)及[贡献说明](https://github.com/author2058/Twinmeleon/blob/main/CONTRIBUTING.md)。可选的官方 OBS Spout2 插件是独立 GPL 组件，本体压缩包附带其二进制、完整对应源码和许可。
