# Twinmeleon

Compare graphics plugins, versions, and settings in one game session. Twinmeleon loads independent plugin environments for A and B, compares either with the original image, and can send a separate layout to OBS for recording or livestreaming.

[简体中文](README.zh-CN.md)

## Before installing

- Use a Windows x64 game running DirectX 11 or DirectX 12. Compatibility depends on the game and each plugin's interfaces and requirements.
- Prepare the plugins, models, and drivers required by their authors. The Twinmeleon program ZIP does not contain games, graphics plugins, NR models, or drivers. An optional plugin collection is distributed separately through the release announcement.
- Check the game's rules. Graphics injection in games with anti-cheat protection may result in an account ban; do not install where injection is prohibited.
- Close the target game before installing or updating. No separate game launcher, compiler, or Visual Studio installation is needed to use Twinmeleon.

Twinmeleon compares **image quality**. Its frame rate includes comparison overhead and does not represent a plugin installed directly into a game. See [known limitations](https://github.com/author2058/Twinmeleon/blob/main/docs/known-issues.md) before choosing a configuration.

## 1. Install Twinmeleon in a game

1. Extract this complete program archive and open its `Twinmeleon` folder. Keep Setup.bat and its resources together.
2. Open **Setup.bat**. Select **Install, update or repair** with the arrow keys, then press **Enter**. **Esc** returns to the previous screen and exits from the main menu.
3. Select the game from the installed-game list. Search by name, platform, or path. If it is missing, choose its folder or EXE, or enter a path. Alternatively, drag the game's folder or EXE onto Setup.bat to supply its location.
4. Confirm the game program directory suggested by setup. Keep starting the game through its usual launcher afterward. If the location is wrong, use [running-game identification](https://github.com/author2058/Twinmeleon/blob/main/docs/installation-and-maintenance.md#find-the-game-directory).
5. If setup finds an existing ReShade, choose whether to keep it and try to add Twinmeleon, or back it up and replace it with the supplied ReShade. Custom builds that reject add-ons cannot run Twinmeleon. Read [existing ReShade and other injectors](https://github.com/author2058/Twinmeleon/blob/main/docs/installation-and-maintenance.md#existing-reshade-and-other-injectors) before replacing a custom installation.
6. On the **first workspace setup**, keep the suggested plugin workspace or choose another folder. Plugin environments and their settings are stored there. Later installations reuse the saved location.
7. On that same first setup, read the anti-cheat warning. Choose **I understand the risk; continue installation** to accept and proceed, or cancel. The default **Read the risk warning again** keeps the warning open. Installing another game later does not repeat this confirmation.
8. Wait for the completion message. If setup reports an error, use its displayed log path to find the affected file; do not delete unfamiliar DLLs to continue.
9. Start the game normally. Once its menu or game scene appears, press **F7** to open Twinmeleon. Setup's completion message shows the effective panel key if it differs.

## 2. Prepare the plugins

A plugin environment is an independent folder containing one plugin installation and its settings. A and B use separate environments, even when comparing two settings of the same plugin.

1. Open Twinmeleon's **Plugins** tab.
2. Choose **New plugin environment**, enter a name, and press **Enter**.
3. Hover over the new environment's row and open its folder or copy its path.
4. Install the chosen plugin there according to its author's instructions. If the installer asks for a game EXE, select **Twinmeleon.NgxHost.exe** inside that environment. It is the plugin installation target, not another game to launch.
5. Prepare that plugin's required models and dependencies in the environment. Twinmeleon does not download them or run third-party installers automatically.
6. Return to the game. Twinmeleon scans after focus returns; the refresh button beside the workspace can also rescan. A yellow question mark means the environment has not been initialized with a recognized plugin and will not appear in the A/B selectors. Hover over other warnings for details.
7. Create a second environment for the other plugin or version. To compare two settings of one plugin, use the first environment's **Create copy** action and give the copy a distinct name.

If using the optional plugin collection, install Twinmeleon first, extract the collection, and run its **Install.bat**. It creates environments in the saved workspace without starting the plugins. Continue below; the plugins still keep their initial settings. See [plugin preparation](https://github.com/author2058/Twinmeleon/blob/main/docs/comparison-and-output.md#prepare-a-plugin-environment) for details.

## 3. Load the plugins and enable their effects

1. In **Plugins**, select an environment for **Lane A** and another for **Lane B**. To compare one plugin against the original image, leave the other lane at **None**.
2. Choose **Apply changes** and wait for loading to finish. Applied selections are saved and load on the next game launch.
3. Open each plugin's own panel using its configured shortcut. Enable the effect to compare, such as **Neural Rendering**. A ready Twinmeleon lane does **not** mean the plugin's NR switch is on.
4. Check each plugin's processing status in a game scene that supplies its required inputs. If a lane shows **Starting** or **Unavailable**, wait or open Twinmeleon's **Compare** tab to read that lane's details.

If the two plugin panels share a key and open or close together, change the keyboard destination on **Compare** to **Send to A only** or **Send to B only**, adjust that plugin, then restore **Send to both A and B**. Release held keys before switching.

## 4. Compare the images

1. Open **Compare** and set **Comparison source** to **Two plugins** for the workflow above.
2. Choose **A vs. B**, **A vs. native**, or **native vs. B**. Native is the game's image without the selected plugin lane's processing.
3. Select **Full A**, then **Full B**, to check each side separately. These refer to the two comparison positions selected in the previous step.
4. Select **Wipe** to compare both images in place. Move the divider with its position slider or hold **9** / **0**; press both to return it to the center.
5. Try **Side by side** or **Top / bottom** if separate frames are easier to inspect. Cropped variants show a selected portion of each image.
6. Edit the lane labels if needed and enable **Show labels**. Changing a plugin or comparison source restores the default label names.

**Before / after ReShade effects** and **Before / after game pipeline (experimental)** use different source setup. Label appearance, layout shortcuts, screenshots, plugin input routing, and those sources are covered in [comparison and output](https://github.com/author2058/Twinmeleon/blob/main/docs/comparison-and-output.md).

### Default shortcuts

| Key | Action |
| --- | --- |
| F7 | Show or hide Twinmeleon |
| Ctrl+F7 | Show or hide the supplied ReShade panel |
| Alt+Delete | Switch input passthrough while Twinmeleon's panel is open |
| 7 / 8 | Cycle the enabled player / audience layouts |
| 9 / 0 | Move the wipe left / right; press both to center it |

Shortcuts can be changed in the panel. Existing custom ReShade shortcuts are preserved; use the displayed bindings when they differ. Screenshot and label-toggle shortcuts start unassigned.

## 5. Optional: send a comparison to OBS

1. Close OBS. Open **Setup.bat**, select **Manage OBS Spout2 plugin**, then **Install, update or repair**. The included receiver requires **64-bit OBS Studio 33.0 or newer**; regular and portable installations are supported.
2. Start OBS and the game on the **same GPU**. Keep OBS's default **Direct3D 11** renderer.
3. In Twinmeleon's **Output** tab, turn on **Enable output**.
4. Keep **Follow player** to send the player's final image, or choose a separate audience layout. Independent layouts can omit later game effects or HUD elements; see [audience output](https://github.com/author2058/Twinmeleon/blob/main/docs/comparison-and-output.md#audience-output-and-game-effects) for the available replay option and its costs.
5. In OBS, add a **Spout2 Capture** source. Select the sender shown in Twinmeleon's output instructions, **Twinmeleon.Composite**.
6. Check the OBS preview before recording. Set audience labels and whether plugin panels and overlays are included from Twinmeleon's **Output** tab.

## 6. Update or remove Twinmeleon

### Update the installed program

1. Close games using Twinmeleon and extract the new program ZIP.
2. Open Setup.bat and select **Install, update or repair → Update Twinmeleon only**.
3. Wait for completion. Normally installed games use the updated program; plugin environments, models, and settings are kept. Games configured to use a separate program version keep that version.

### Remove it from one game

1. Close the game and open Setup.bat.
2. Select **Remove Twinmeleon and copied plugins**, then select the game.
3. Review the confirmation and continue. Setup restores saved original files and removes recorded plugin copies. The workspace's source environments and game saves are kept.

Repair, copying a plugin directly into a game, removing OBS Spout2, uninstalling the shared program, and recovery from missing or changed files are explained in [installation and maintenance](https://github.com/author2058/Twinmeleon/blob/main/docs/installation-and-maintenance.md).

## Help and further reading

- [Installation and maintenance](https://github.com/author2058/Twinmeleon/blob/main/docs/installation-and-maintenance.md): game discovery, ReShade conflicts, saved settings, updates, copying, removal, and logs.
- [Comparison and output](https://github.com/author2058/Twinmeleon/blob/main/docs/comparison-and-output.md): plugin controls, processing stages, layouts, labels, screenshots, and OBS.
- [Known limitations](https://github.com/author2058/Twinmeleon/blob/main/docs/known-issues.md).

If automatic plugin loading prevents startup, hold **Ctrl+Alt** while starting the game to skip it for that launch, then change the saved selections in the panel. Report problems through [GitHub Issues](https://github.com/author2058/Twinmeleon/issues), [Discord](https://discord.gg/3WgrvkVuYp), or the [QQ group](https://qm.qq.com/q/H2bL4dAsYo) (1131799709). Include the game, DirectX version, GPU and driver, plugin versions, reproduction steps, and relevant logs. Check logs for personal information before sharing.

## Source and license

Public releases are free and include corresponding source. Stable and beta describe maturity. Community membership is optional.

Twinmeleon's own code uses [Apache-2.0](resources/runtime/LICENSES/Twinmeleon.txt); third-party components retain their licenses. See [NOTICE](resources/runtime/LICENSES/Twinmeleon-NOTICE.txt), [building from source](https://github.com/author2058/Twinmeleon/blob/main/docs/building.md), and [contributing](https://github.com/author2058/Twinmeleon/blob/main/CONTRIBUTING.md). The optional official OBS Spout2 plugin is a separate GPL component; its binaries, complete corresponding source, and licenses are included in the program archive.
