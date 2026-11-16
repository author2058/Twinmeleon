# OBS Spout2 plugin

This folder provides the official OBS Spout2 Plugin 1.15.0 by Off World Live. It requires 64-bit OBS Studio 33.0 or newer. Run Twinmeleon's Setup.bat and select "Manage OBS Spout2 plugin" > "Install, update or repair", then choose a regular or portable OBS installation.

- portable.zip: the unmodified official plugin archive. Its original filename and SHA256 are listed in component.json. Setup installs the runtime files directly, without debug symbols or a separate installer.
- source.zip: the complete corresponding source for this release, including the pinned plugin commit, Spout2 implementation, required interfaces and build/installation scripts.
- LICENSE.txt: GPL v2 and upstream third-party notices.

For a regular installation, Setup finds OBS automatically and installs the plugin into Windows's ProgramData/obs-studio/plugins/win-spout. For portable OBS, select the folder containing bin/64bit/obs64.exe; the plugin goes into plugins/win-spout inside that folder. Close OBS before installation. When protected files need updating, Setup requests Windows administrator permission. Approve it to continue, or cancel to keep the existing plugin. This permission applies only to this OBS plugin operation. Reopen OBS and add a "Spout2 Capture" source, then select the sender name shown in Twinmeleon. Receiving uses OBS's default Direct3D 11 renderer, with OBS and the game running on the same GPU.

These independent components may be copied, modified and redistributed under their respective licenses. Twinmeleon's proprietary terms do not restrict those rights. Source files do not need to be installed into OBS. Uninstalling Twinmeleon does not remove this plugin. To remove it, close OBS and choose "Manage OBS Spout2 plugin" > "Uninstall" in Setup.bat. OBS scenes, profiles and other plugins are kept.

Upstream: https://github.com/Off-World-Live/obs-spout2-plugin/releases/tag/1.15.0
