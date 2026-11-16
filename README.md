# Twinmeleon

Twinmeleon compares the visual results of graphics plugins, versions, and settings in one game session. Load two plugin environments, compare either with the original image, and use a separate output layout for recordings or livestreams.

[简体中文](README.zh-CN.md)

## Download and install

Download a program archive from [Releases](https://github.com/author2058/Twinmeleon/releases), extract it, and open `Twinmeleon/Setup.bat`. Select the game and follow the instructions. Start the game normally and press **F7** to open Twinmeleon. **Ctrl+F7** opens the supplied ReShade panel; existing custom shortcuts are preserved.

Install the desired graphics plugins and their dependencies into environments created in the Plugins tab. The program package does not contain games, graphics plugins, NR models, or graphics drivers. A separate plugin collection is offered through the download link in the release announcement; it is not hosted in this repository.

For OBS, setup includes an optional official OBS Spout2 plugin. Its binaries, corresponding source, and licenses are supplied as a separate component in the program archive. See the archive's README for installation and removal instructions.

## Support and limitations

- Windows x64 with DirectX 11 or DirectX 12 is the current target. Support depends on the game's interfaces and each plugin's requirements; this is not a guarantee for every game or plugin combination.
- The tool compares **image quality**. Its frame rate includes Twinmeleon's overhead and is not a benchmark of a plugin installed directly into the game.
- Games with anti-cheat or rules prohibiting graphics injection may reject the tool or penalize accounts. Check the game's rules before installing.
- See [known limitations](docs/known-issues.md). Report the game, graphics API, GPU and driver, plugin versions, and reproduction steps. Review logs for personal information before sharing.

## Community

Feedback is welcome through [GitHub Issues](https://github.com/author2058/Twinmeleon/issues), [Discord](https://discord.gg/3WgrvkVuYp), or the [QQ group](https://qm.qq.com/q/H2bL4dAsYo) (1131799709). Community membership is optional and does not affect downloads or use.

## Source and license

Public releases are free, and each public release has corresponding source. Stable and beta indicate maturity. See [building from source](docs/building.md) and [contributing](CONTRIBUTING.md).

Twinmeleon's own code is licensed under [Apache-2.0](LICENSE). Third-party dependencies retain their own licenses. See [NOTICE](NOTICE), the submodules, and the program archive's third-party notices. The license does not grant trademark rights beyond its section 6.
