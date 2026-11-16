# OBS Spout2 插件

此目录提供 Off World Live 官方 OBS Spout2 Plugin 1.15.0，要求64位OBS Studio 33.0及以上。运行 Twinmeleon 的 Setup.bat 并选择“管理 OBS Spout2 插件”→“安装、更新或修复”，按提示选择普通安装或便携版OBS。

- portable.zip：未修改的官方插件文件包；原文件名与SHA256见component.json。Setup直接从中安装运行文件，不安装调试符号，也不运行第三方安装器。
- source.zip：该发行版本的完整对应源码，包含插件固定提交、Spout2子模块实现、必要接口及构建／安装脚本。
- LICENSE.txt：GPL v2全文及上游第三方许可声明。

插件由OBS加载。普通安装自动查找OBS，将插件放入Windows的ProgramData/obs-studio/plugins/win-spout；便携安装需要选择包含bin/64bit/obs64.exe的OBS根目录，插件放入该目录的plugins/win-spout。安装前关闭OBS；更新受保护的文件时，Setup会请求Windows管理员授权，允许后继续安装，取消则保留原插件。此授权仅用于本次OBS插件操作。安装后重新打开OBS，在来源中添加“Spout2 Capture”，选择Twinmeleon面板显示的发送名称。接收画面时，OBS使用默认Direct3D 11渲染器，并与游戏使用同一显卡。

这些独立组件可按各自许可证复制、修改和再分发。Twinmeleon的闭源条款不限制这些权利。源码不需要安装到OBS目录。卸载Twinmeleon或移除游戏接入不会删除OBS插件；如需移除，请关闭OBS，在Setup.bat选择“管理 OBS Spout2 插件”→“卸载”。OBS场景、配置和其他插件均会保留。

上游：https://github.com/Off-World-Live/obs-spout2-plugin/releases/tag/1.15.0
