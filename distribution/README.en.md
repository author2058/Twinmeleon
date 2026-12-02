# Twinmeleon

Twinmeleon is a ReShade add-on that brings two target-plugin setups into the same game session, making neural rendering and other graphics enhancements easy to compare across authors, versions, and settings. Interactive A/B views and a separate audience output help players see the details that matter and give creators a clear way to share them.

[简体中文](README.zh-CN.md)

## Features

- ✅ **Two target plugins, one scene and source frame** — compare different target plugins, versions, or settings from the same game frame, keeping the scene, camera, and motion aligned.
- ✅ **A comparison view for every detail** — move an interactive wipe, switch between full A and B, or arrange images side by side and top to bottom.
- ✅ **Independent player and audience layouts** — keep a comfortable view for play while sending a dedicated comparison to OBS through Spout2.
- ✅ **Separate target-plugin environments** — keep each installation and its settings together, create copies, and switch the selected environments from the panel.
- ✅ **Ready for screenshots and video** — add custom A/B labels, tune layout transitions, and save player, audience, and separate lane screenshots.
- ✅ **DirectX 11 and DirectX 12** — use the same comparison interface across supported Windows games.
- ✅ **Free and open source** — explore the code, contribute improvements, and build on Twinmeleon under Apache-2.0.

## Installation prerequisites

- Windows 10 or 11, 64-bit, and a game using DirectX 11 or DirectX 12.
- The target plugins to compare, their required models and dependencies, and a GPU and driver meeting their requirements.
- A game whose rules permit graphics add-ons. Close the game before setup.

> **Anti-cheat risk**: injecting graphics add-ons into a game with anti-cheat protection may result in an account ban. Read the game's rules and acknowledge the risk before installation.

## Get started

### 1. Install Twinmeleon

1. Extract the complete ZIP to a folder outside the game directory and open the extracted `Twinmeleon` folder.
2. Open **Setup.bat** and select **Install, update or repair**. Use the arrow keys to move and **Enter** to confirm.
3. Select the game from the installed-game list and confirm its program directory.
4. Follow the setup prompts to confirm the installation settings and complete installation.
5. Start the game normally and press **F7** to open Twinmeleon.

### 2. Prepare the target plugins

1. Open **Plugins**, choose **New plugin environment**, enter a name, and press **Enter**.
2. Move the pointer over the environment's row and open its folder with the folder button.
3. Follow the target plugin author's instructions to install it and its dependencies in that folder. Use the environment's **Twinmeleon.NgxHost.exe** as the installation target program.
4. Return to the game and refresh the environment list with the button beside the workspace.
5. Create another environment for the second target plugin or configuration.

### 3. Start comparing

1. Select the environments for **Lane A** and **Lane B** on **Plugins**, then choose **Apply changes** and wait for loading to finish.
2. Open each target plugin's own panel, enable the effect to compare, and set its parameters.
3. On **Compare**, select **Two plugins** as the source and **A vs. B** as the comparison.
4. Select **Wipe** and move the divider with its slider or **9** / **0**.
5. Switch to **Full A** and **Full B** to inspect each image, then edit the labels to identify the two setups.

### 4. Record or stream with OBS

1. Close OBS and open Setup.bat. Select **Manage OBS Spout2 plugin → Install, update or repair** to install the included receiver for **64-bit OBS Studio 33.0 or newer**.
2. Start OBS and the game on the same GPU, using OBS's **Direct3D 11** renderer.
3. On Twinmeleon's **Output** tab, turn on **Enable output** and choose the audience layout.
4. In OBS, add a **Spout2 Capture** source and select **Twinmeleon.Composite**.
5. Check the OBS preview, set the audience labels and overlays, and begin recording or streaming.

### Default shortcuts

| Key | Action |
| --- | --- |
| F7 | Show or hide Twinmeleon |
| Ctrl+F7 | Show or hide the supplied ReShade panel |
| Alt+Delete | Toggle input passthrough while Twinmeleon's panel is open |
| 7 / 8 | Cycle player / audience layouts |
| 9 / 0 | Move the wipe left / right; press both to center it |

Customize bindings in the panel's settings and layout controls. The panel shows the effective shortcuts for the current installation.

## Documentation and community

- [Installation and maintenance](https://github.com/author2058/Twinmeleon/blob/main/docs/installation-and-maintenance.md) — game discovery, existing ReShade, updates, repair, removal, and logs.
- [Comparison and output](https://github.com/author2058/Twinmeleon/blob/main/docs/comparison-and-output.md) — target-plugin controls, layouts, labels, screenshots, and other comparison sources.
- [Technical overview](https://github.com/author2058/Twinmeleon/blob/main/docs/technical-overview.md) — the three comparison modes, source-frame alignment, plugin hosts, audience rendering, performance costs, and fps calculation.
- [Compatibility and known limitations](https://github.com/author2058/Twinmeleon/blob/main/docs/known-issues.md) — supported configurations and current boundaries.
- [Building from source](https://github.com/author2058/Twinmeleon/blob/main/docs/building.md) and [contributing](https://github.com/author2058/Twinmeleon/blob/main/CONTRIBUTING.md).

Share results, ask questions, and help shape the next improvements through [GitHub Issues](https://github.com/author2058/Twinmeleon/issues), [Discord](https://discord.gg/3WgrvkVuYp), or the [QQ group](https://qm.qq.com/q/H2bL4dAsYo) (1131799709). For support, include the game, graphics API, GPU and driver, target-plugin versions, and reproduction steps; check logs for personal information before sharing.

## License

Twinmeleon's own code is licensed under [Apache-2.0](resources/runtime/LICENSES/Twinmeleon.txt). Third-party components retain their licenses; see [NOTICE](resources/runtime/LICENSES/Twinmeleon-NOTICE.txt) and the ZIP's license files. The included official OBS Spout2 receiver is supplied as a separate GPL component with its complete corresponding source and licenses.
