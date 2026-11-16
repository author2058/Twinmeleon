# Twinmeleon

Twinmeleon compares two graphics results in real time and can send a separate comparison layout to OBS. This package supports Windows x64 games using DirectX 11 or DirectX 12. It includes an optional official OBS Spout2 plugin with its complete corresponding source and licenses. Games, OptiScaler, RenoDX, NR models and graphics drivers are not included. Do not install it into games that prohibit graphics injection or use incompatible anti-cheat protection.

## Installation

1. Extract the complete archive and open the `Twinmeleon` folder.
2. Drag a game's folder or EXE onto `Setup.bat`. You can also double-click it, choose "Install, update or repair", then choose from the installed-game list. Search by name, platform or installation path. The list reads local installation records from Steam, Epic, GOG, EA App / Origin, Ubisoft Connect, Battle.net and Xbox / Microsoft Store. Press F5 to refresh or F6 to view records that could not be read. If a game is missing, select its folder or EXE, or enter a path manually. The installer then helps find the actual game program directory and keeps the game's normal launch method.
3. Use the arrow keys to select an option, Enter to confirm and Esc to go back; Esc exits from the main menu. The path at the top shows the current operation. After an operation, press Enter to return to the main menu or Esc to exit. On the first installation, accept the suggested plugin workspace or choose another location. Later installations and updates reuse your saved location. Programs and shared settings are stored in `%LOCALAPPDATA%/Twinmeleon`; the default workspace is its `Workspace` folder. The anti-cheat warning appears only during initial workspace setup, after choosing its location. Installing Twinmeleon in a game with an anti-cheat system may result in an account ban. Installation starts only after explicit acknowledgement; the default option is "Read the risk warning again". Enter keeps the warning open. Select the next option to acknowledge and continue, or choose Cancel. Once the workspace is saved, installing Twinmeleon in another game, repairing, updating or reinstalling a game connection does not repeat this confirmation.
4. Start the game normally through Steam, Epic or its usual shortcut. No separate game launcher, Visual Studio or compilation is required.
5. The default Twinmeleon panel key is F7. Alt+Delete switches input passthrough. The completion message shows the current panel key. A newly installed ReShade panel uses Ctrl+F7; an existing ReShade shortcut is preserved. Twinmeleon shortcuts can be changed in Settings.

To update an existing Twinmeleon installation without selecting a game, choose "Install, update or repair" > "Update Twinmeleon only". This also updates installer-managed files in registered games while preserving settings, plugins and models. Games with a separately selected version keep that version. Close games using Twinmeleon first.

When choosing a game folder, you can select a discovered location, identify a game running inside that folder, or choose a location manually. You can also choose running-game identification directly. Start the game normally, wait for its menu or game scene, then return to the installer and begin detection. Select the matching window and close the game when prompted. Detection does not inject into or close the game. Existing installations reuse their recorded locations.

If the game already has ReShade, choose whether to keep it and try to add Twinmeleon, or back it up and replace it with the supplied ReShade. Builds that reject add-ons cannot run Twinmeleon. Replacing a custom ReShade may disable its built-in features. Later installations remember the previous choice. Switching first restores the saved ReShade files and settings, undoing later changes to those files while keeping Twinmeleon settings and plugin environments. After installation, create plugin environments and install plugins from the in-game panel as needed.

If another tool owns `dxgi.dll`, the installer shows the conflicting path and stops without overwriting it. If an existing ReShade uses a shared add-on directory outside the game folder, select an independent per-game add-on directory or install `Twinmeleon.addon64` there manually.

## Plugin environments

1. In Twinmeleon's Plugins tab, choose "New plugin environment", enter a name and press Enter.
2. Open that environment's folder or copy its path. Select its `Twinmeleon.NgxHost.exe` in your plugin installer, or follow the plugin author's installation instructions. This EXE is the plugin installation target, not another game.
3. Return to the game to trigger a scan, or use the refresh button next to the plugin workspace. An environment without an installed plugin shows a yellow question mark and installation guidance; it does not appear in the A/B selectors.
4. Select environments for A and B, then choose "Apply changes". To compare different settings of one plugin, create an environment copy first.
5. Enable the desired effect in each plugin's own panel. A ready plugin can still have its NR effect turned off.

Twinmeleon updates its host before starting a plugin and preserves your installed plugins, models and configuration. It does not automatically download models or run third-party installers. Follow each plugin author's instructions for its models and dependencies.

## Settings, repair and updates

Language is shared across games. Other supported settings can be saved as defaults from Settings; game-specific overrides are preserved. Plugin environments and TWAB files remain in your workspace.

Close games using Twinmeleon before updating. Run `Setup.bat` and choose "Install, update or repair" to restore missing files or update the shared programs. Existing plugin selections, TWAB files and preferences are preserved. If the downloaded package is incomplete or installed program files are damaged, extract a complete package and run setup again.

You may delete the downloaded package after installation. A copy of the installation and cleanup tools remains in `%LOCALAPPDATA%/Twinmeleon/Setup`.

If a directory is not writable or a file is still in use, close the program using it and retry. Connecting a game does not automatically elevate privileges or change the system execution policy; changing protected OBS plugin files requests permission separately. Do not delete unfamiliar DLLs indiscriminately while troubleshooting.

## Cleanup

Drag the same game folder or EXE onto `Setup.bat`, or open setup, choose an operation, then select the game from the installed-game list, choose a folder or EXE, or enter a path. Cleanup uses installation records to locate the game's connection. If several connections exist under the selected folder, choose the one to remove. Log cleanup and uninstalling Twinmeleon do not require a game selection.

- "Remove Twinmeleon and copied plugins" removes the recorded Twinmeleon connection and plugins copied by this tool, restoring saved original files. Folders created during copying are deleted in full, including settings, caches and logs generated later. Preexisting shared folders remain; copied files inside them are restored or removed individually. Multiple copies are undone in reverse order, and completed removals are not replayed. Source environments in the workspace, other unmanaged plugins and game saves are kept.
- Copying a plugin environment into a game always preserves the source environment. Setup attempts to update absolute paths in text configuration files and reports configurations it cannot recognize. If copying would replace current Twinmeleon dependencies, Twinmeleon must be removed first. Otherwise removal is recommended, with an option to copy only and leave Twinmeleon unchanged. A game without Twinmeleon goes directly to copying. Replacements are listed for confirmation; overwritten originals are saved with the operation log.
- Log cleanup removes Twinmeleon diagnostic logs from the workspace and program directories. Logging settings, operation records, plugin settings, models and TWAB files are preserved.
- Uninstalling Twinmeleon requires removing its game connections first. Settings and the workspace are kept unless you explicitly confirm workspace deletion.

Cleanup reports the exact path of a locked, inaccessible or remaining file. Resolve the reported issue and run cleanup again.

Installation, copying and cleanup records are stored in `%LOCALAPPDATA%/Twinmeleon/Operations`. The log path is shown after completion or failure. Originals saved before overwriting are in the corresponding operation directory. These records survive game-log cleanup and Twinmeleon uninstallation.

Updates and repairs keep the original saved state. After removal, repeating removal does not touch a plugin installed later. Installing Twinmeleon again saves the current plugin installation as a new restoration state. If original files were not saved or are now missing, setup removes identifiable Twinmeleon files and references, keeps files it cannot attribute, and lists what could not be restored. Reinstalling after all connection files were manually deleted saves the current state and keeps any older originals with the operation log.

When removal is selected, it finishes before copying. A failed removal stops copying. If copying then fails, only the copy changes are undone; Twinmeleon stays removed. Resolve the error and retry copying. Copying only does not merge Twinmeleon settings or reconnect its add-on, and does not remove unrelated plugin files.

## OBS and support

For independent audience output, open `Setup.bat` and choose "Manage OBS Spout2 plugin" > "Install, update or repair". The included plugin is version 1.15.0 and requires 64-bit OBS Studio 33.0 or newer. Regular and portable OBS installations are supported. Setup installs the plugin files directly without a separate installation wizard and skips files that are already current. In OBS, add a "Spout2 Capture" source and choose the sender name displayed by Twinmeleon. Use OBS's default Direct3D 11 renderer, with OBS and the game on the same GPU.

To remove the plugin, choose "Uninstall" from the same management menu, close OBS and confirm. Setup removes known Spout2 files and matching old installation registrations while keeping OBS scenes, profiles and other plugins. Changing protected files requests Windows administrator permission for that OBS plugin operation only. Cancelling permission leaves the plugin unchanged.

The plugin is provided by Off World Live under GPL v2. Its official binaries, complete corresponding source and licenses are in `resources/components/obs-spout2`. The source does not need to be installed into OBS. You may copy, modify and redistribute that independent component under its licenses; Its GPL rights are independent of the Apache-2.0 license used for Twinmeleon code. You may also use an already installed compatible plugin.

When reporting a problem, include the game, DirectX version, graphics driver version, selected plugins and reproduction steps, plus the logs in the directory shown by Twinmeleon's Plugins tab and `ReShade.log` from the game folder. If the panel does not appear, also include the setup error.

If automatic plugin loading prevents the game from starting normally, hold Ctrl+Alt during startup to skip automatic loading. Saved plugin selections are preserved so you can adjust them in the panel.

## Source and license

Twinmeleon's own code is licensed under Apache-2.0. The license and attribution notice are in resources/runtime/LICENSES. Source and public releases: https://github.com/author2058/Twinmeleon. Third-party components retain their licenses. Public releases are free; community membership is optional.
