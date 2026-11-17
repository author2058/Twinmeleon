# Comparison and output

[简体中文](comparison-and-output.zh-CN.md) · [First-time setup](../README.md)

## Prepare a plugin environment

Install the plugin into the environment created by Twinmeleon, using its Twinmeleon.NgxHost.exe when a third-party installer asks for a game program. Keep each comparison lane's plugin, models, and configuration independent. Creating a copy is useful for comparing two settings without changing the first environment.

The optional plugin collection has its own **Install.bat**. Run it only after installing Twinmeleon. It reads the saved workspace and installed host, creates its example environments, and does not start plugins or overwrite existing environments with the same identity. Installations retain the plugins' initial settings; open their own panels to enable NR where needed. Follow the collection's README for its versions, dependencies, and reinstallation steps.

Changing a plugin's selection in Twinmeleon does not install it. Refreshing the environment list does not replace already loaded plugins. Choose **Apply changes** after selecting the desired environments.

## Operate two plugin panels

If a shared shortcut toggles the two panels into opposite states:

1. Release all held keys.
2. On **Compare**, choose **Send to A only** as the keyboard destination.
3. Use the plugin's shortcut to set A's panel to the desired state.
4. Choose **Send to B only** and do the same for B.
5. Restore **Send to both A and B** after adjusting them.

The next game launch restores sending to both lanes. This selects the plugin keyboard destination; Twinmeleon's input-passthrough setting separately controls whether the game receives input while the Twinmeleon panel is open.

**Unload all** unloads the plugins; it does not delete their installed environments. Delete an environment from the list only when its stored installation and settings are no longer needed, and read the confirmation first.

## Choose a comparison source

| Source | Use |
| --- | --- |
| Two plugins | Compare independent plugin environments, or one environment against native. Configure them on Plugins. |
| Before / after ReShade effects | Compare the image before and after ReShade effects and related add-on processing. Configure the effect through its own panel. |
| Before / after game pipeline (experimental) | Use a TWAB to find and capture a game effect's input and output. A saved comparison may need adjustment in another scene or game. |

These sources do not share the same effect setup. A game-pipeline TWAB is not required to compare two plugin environments.

### Experimental game-pipeline comparison

1. Choose the game-pipeline source on **Compare**, then open **Sources and calibration** below its guidance text.
2. To reuse a preset, choose a local **TWAB** and inspect the live Full A, Full B, and Wipe images.
3. To create one, hold the same scene and settings, turn the target effect **off**, and capture its OFF state. Wait for recording to finish.
4. Turn only that effect **on** and capture ON. Wait for recording to finish. The buttons label the state to record; they do not toggle the game's effect.
5. Generate candidates from the pair. The first candidate that can activate is previewed automatically. Inspect the actual images; select another candidate if the result is unsuitable.
6. When a preview has produced a valid A/B pair, choose confirm and save. Use the save dialog to enter a filename; the file uses the **.twab** extension.
7. Use the local-file chooser to load saved TWABs. If a later scene or setting changes the result, inspect the live candidates or capture another pair; a generated file is not a universal compatibility guarantee.

Recording temporarily suspends Twinmeleon's wipe/comparison drawing so it does not enter the captured effect data. Failure to generate candidates or preview the effect is possible. Preserve the shown error and relevant logs rather than treating a visible divider alone as proof of the desired effect.

## Layouts, labels, and shortcuts

Use **Layout settings** separately on Compare and Output to choose which layouts participate in cycling, their order, and their direct shortcuts. Saving shortcuts as defaults does not save the cycle-enabled list. The Settings page's **Save all as default** action and the layout shortcut buttons ask for confirmation.

Labels are edited beneath each lane on Compare. Switching a plugin or comparison source resets their names. Show or hide labels independently for player and audience output; set their font, size, colors, padding, margins, and layout-dependent positions in Settings. Native comparisons use a native label for the original side.

When a selected lane is starting or unavailable and falls back to native, a status label distinguishes that fallback from normal plugin output. Read its lane details on Compare when it is unavailable.

## Audience output and game effects

**Follow player** sends the player's final image. Other audience layouts use independently composed A/B images; earlier plugin processing can leave out later game post-processing or the HUD.

**Replay game post-processing (experimental)** is available for the **Two plugins** source in **DirectX 12**. It attempts to apply later game effects to the independent lane images. It can add overhead, stuttering, or crashes, and its results depend on the game's pipeline.

To try it:

1. Select Two plugins and enable the replay option on Output.
2. Restart the game to activate it.
3. Enable output and select an independent audience layout.
4. Check the OBS image while changing Full A, Full B, and Wipe on the player side.

Turning replay off stops its processing and information updates immediately. Enabling it again requires a restart. Once active at startup, disabling audience output retains some information-update cost; enabling output resumes processing.

The **Include plugin panels and overlays** option controls those overlays in audience output. Test the chosen layout and overlay settings in OBS before recording.

## Save screenshots

1. In **Settings**, assign shortcuts for saving the screen and output screenshots. Both start unassigned.
2. Arrange the player's image and panels as desired, then press the screen shortcut for one **_screen.png**.
3. Enable audience output and arrange it, then press the output shortcut for **_output.png**, **_output_A.png**, and **_output_B.png**.
4. Find the PNG files in the workspace's **screenshots** directory.

Names start with the game EXE name and `yyyymmdd-hhmmss`; an additional `_n` distinguishes repeated captures in one second. The screen and combined output contain their current visible composition. Separate A/B files contain the corresponding lane image; a plugin lane without usable output, including while starting or unavailable, is black in its separate file. A native side uses the native image. The combined output falls back to the original image for an unavailable lane.

Saving is asynchronous. Another request is ignored while the previous save is unfinished; it is not queued. See [known limitations](known-issues.md) for broader compatibility limits and [installation and maintenance](installation-and-maintenance.md#collect-information-for-support) for logs.
