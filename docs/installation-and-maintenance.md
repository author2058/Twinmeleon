# Installation and maintenance

[简体中文](installation-and-maintenance.zh-CN.md) · [First-time setup](../README.md)

## Find the game directory

Setup accepts a game folder or EXE and finds the directory where it needs to install. Selecting an EXE supplies a location; the game keeps its normal launch method.

The installed-game list reads local records from Steam, Epic, GOG, EA App / Origin, Ubisoft Connect, Battle.net, and Xbox / Microsoft Store. Search by name, platform, or installation path. **F5** refreshes the list; **F6** shows records that could not be read. A missing entry does not establish incompatibility: use a folder, EXE, or manual path instead.

When static discovery suggests the wrong directory:

1. Start the game normally and wait for its menu or game scene.
2. Open Setup.bat and choose the operation to perform.
3. Choose running-game identification, either directly or within the supplied game folder.
4. Select the matching game window.
5. Confirm its detected program directory.
6. Close the game when prompted, then continue setup.

Identification does not inject into or close the game. Existing connections reuse their recorded directory. If multiple connections are found under one folder, select the intended one.

## Existing ReShade and other injectors

If setup detects ReShade, it offers two installation approaches:

| Choice | Result |
| --- | --- |
| Keep the existing ReShade | Preserve its version, effects, and settings, and try to add Twinmeleon. ReShade must permit add-ons. |
| Back up and replace ReShade | Save the recognized original files and use the supplied ReShade. A custom build's built-in features may no longer be available. |

Later installations remember the choice. Changing approaches first restores the previously saved ReShade files and settings. Edits made to those files after the original installation are also replaced by that restoration; Twinmeleon settings and workspace environments are kept.

If another tool owns **dxgi.dll**, setup reports the conflicting path and stops without overwriting it. Do not rename or delete the file without checking the other tool's installation instructions.

An existing ReShade may use an add-on directory outside the game. Setup does not populate that shared directory. Select an independent per-game add-on directory in ReShade, or install Twinmeleon.addon64 there manually. A ReShade build that rejects add-ons remains unsuitable even when the file is present.

## Where settings and files are stored

| Location | Contents |
| --- | --- |
| `%LOCALAPPDATA%/Twinmeleon/Settings.ini` | Global language and workspace location, plus saved default preferences |
| `%LOCALAPPDATA%/Twinmeleon/Runtime/current` | The normally installed program files |
| `%LOCALAPPDATA%/Twinmeleon/Setup` | A retained copy of the installation and maintenance tools |
| The chosen workspace | Plugin environments, their settings and models, sessions, logs, and screenshots |
| `Twinmeleon.ini` in the game connection directory | That game's selections and overrides |
| `%LOCALAPPDATA%/Twinmeleon/Operations` | Installation, copying, and removal records, including saved originals |

The default workspace is `%LOCALAPPDATA%/Twinmeleon/Workspace`. Language is global. Ordinary preference changes override defaults for the current game; **Save all as default** changes defaults only after confirmation, and does not replace existing overrides in other games. Plugin files and their own settings belong to their environment and can be reused across games.

To move the workspace, use its change-folder control in the **Plugins** tab. It stops loaded plugins before moving the required content; same-name destination files are replaced. The original folders and historical logs remain. Review the destination before confirming.

## Update or repair

To update the shared program without choosing a game:

1. Close all games using Twinmeleon.
2. Extract a complete new program ZIP and open Setup.bat.
3. Select **Install, update or repair → Update Twinmeleon only**.
4. Wait for completion. Setup also updates its managed files in registered games; selections, environments, models, TWAB files, and preferences are kept.

A game configured to use a separate program version keeps that version. For a missing game connection or incomplete installation, use **Install, update or repair** and select that game. If the package itself is incomplete, extract it again before repairing.

Twinmeleon checks and updates its own environment host before starting a plugin. It preserves the plugin's files and configuration; this is not an automatic update of the third-party plugin or model.

Installation does not automatically elevate the whole setup or change the system execution policy. If a game directory is not writable, use a writable location or resolve the reported permission issue. Protected OBS plugin changes request Windows permission separately for that operation.

## Copy a plugin into a game

This installs a workspace environment directly into the game. The source environment is always kept.

1. Close the target game and open Setup.bat.
2. Choose **Copy a plugin environment to the game**.
3. Select the game and the source environment.
4. Read the proposed replacements. If they would replace Twinmeleon dependencies, choose the required **remove Twinmeleon, then copy** route. Otherwise removal is recommended, with a copy-only option. A game without Twinmeleon proceeds directly to copying.
5. Confirm the replacements and wait for completion.
6. Start the game normally and check the plugin's own panel and processing status.

Setup attempts to rewrite absolute environment paths in text configuration files. Unrecognized configurations remain unchanged and are reported. Copy-only does not merge Twinmeleon settings, reconnect its add-on, or remove unrelated plugin files.

Removal must succeed before copying begins. If copying then fails, setup undoes the copy changes and leaves Twinmeleon removed. Resolve the reported problem and repeat copying. The operation log contains saved files and the affected paths.

## Remove and clean up

### Remove one game's connection and copied plugins

1. Close the game and open Setup.bat.
2. Select **Remove Twinmeleon and copied plugins**, then select the game.
3. Review the removal confirmation, especially any plugin directories created by copying.
4. Confirm and wait for completion. Resolve any locked or inaccessible path reported before retrying.

Saved original files are restored. Directories created by plugin copying are deleted **in full**, including settings, caches, and logs created afterward. Preexisting shared directories remain; copied files inside them are restored or removed individually. The workspace's source environments, unmanaged plugins, and game saves remain.

Repeated plugin copies are undone in reverse order. Completed removals are not replayed against a later installation. Installing Twinmeleon again saves the then-current installation as a new restoration state.

If originals were never saved or have disappeared, setup removes files and references it can attribute to Twinmeleon, keeps files it cannot attribute, and lists what could not be restored. It does not invent missing originals. If all connection files were manually deleted, a new installation saves the current state and keeps older originals with their operation records.

### Clear logs or uninstall the shared program

- **Clear Twinmeleon logs** removes diagnostic logs, keeping logging preferences, operation records, plugin settings, models, and TWAB files.
- **Uninstall Twinmeleon from this PC** requires removing its game connections first. Settings and the workspace remain unless workspace deletion is explicitly confirmed.
- Neither operation requires selecting a game. Installation, copy, and removal records in **Operations** survive both operations.

After installation, the downloaded package may be deleted; the installed **Setup** directory retains the maintenance tools. Keep a complete program ZIP available when repairing damaged shared files.

## Remove the optional OBS receiver

1. Close OBS.
2. Open Setup.bat and choose **Manage OBS Spout2 plugin → Uninstall**.
3. Confirm the removal. Accept Windows permission if protected plugin files require it, or cancel to leave them unchanged.

Setup removes recognized Spout2 files and matching old installation registrations, preserving OBS scenes, profiles, and other plugins. The receiver is an independent Off World Live GPL v2 component. Its official binaries, complete corresponding source, and licenses are in the program ZIP's `resources/components/obs-spout2`; the source need not be installed into OBS, and its GPL rights are independent of Twinmeleon's Apache-2.0 license.

## Collect information for support

1. Note the game, DirectX version, GPU and driver, plugin versions, selected comparison source, and steps that caused the problem.
2. Open the log directory from Twinmeleon's **Plugins** tab and locate the game's **ReShade.log**.
3. For installation or removal errors, use the operation-log path shown by setup instead.
4. Check the files for personal information before sharing the relevant logs through the [support channels](../README.md#help-and-further-reading).

If automatic plugin loading prevents startup, hold **Ctrl+Alt** during game startup to skip loading for that launch. Saved selections remain available to change in the panel.
