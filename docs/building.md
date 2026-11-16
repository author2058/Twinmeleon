# Building from source

The program targets Windows x64. Ordinary users should use the prebuilt program archive; no compiler is required to install or run it.

## Requirements

- Git and Windows PowerShell 5.1 or PowerShell 7.
- Visual Studio 2022 Build Tools with Desktop development with C++ and MSVC v143. The host build script currently uses MSVC 14.44.35207 under the standard Build Tools path.
- Windows SDK 10.0.26100.0.
- The pinned ReShade, Spout2, and spdlog submodules. Initialize them using `git submodule update --init --recursive`.

From the repository root, run:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools/dual-nr/ngx-probe/build.ps1
```

The script builds the add-on at `build/bin/Twinmeleon.addon64` and the host at `build/dual-nr-environment/ngx-probe/Twinmeleon.NgxHost.exe`. Their sources, generated routing code, resource effects, and shared transport code are included. `-HostOnly` builds only the host. Build outputs and compiler intermediates remain in `build` and `Temp`.

The add-on can also be built directly with MSBuild using `src/backends/reshade/Twinmeleon.ReShade.vcxproj`, `Configuration=Release`, and `Platform=x64`.

## Supplied ReShade runtime

The program archive uses ReShade 6.8.0 with the input patch at `tools/reshade-runtime/packaged-desktop-input.patch`. The pinned upstream source and patch are provided; the patch prevents duplicate text from packaged Win32 desktop input paths. Building this separate runtime also requires Python with Jinja2 3.x and MarkupSafe. Run `tools/build-reshade-runtime.ps1`; the script does not install Python packages. Its output is `build/reshade-runtime/Twinmeleon.ReShade.dll`.

## Tests and packaging

CPU/unit tests use `tests/Twinmeleon.UnitTests.vcxproj`. Runtime/GPU test options on the host build script need suitable local hardware. Do not run game-dependent tests without preparing their required environment.

`tools/build-release-package.ps1` assembles the installer after the add-on, host, supplied ReShade runtime, and optional OBS component are available. Use `-ObsComponentDirectory <directory>` with the `resources/components/obs-spout2` directory from a program archive. It contains `portable.zip`, `source.zip`, and `LICENSE.txt`; each must match the hashes in `component.json`. This component is not linked into Twinmeleon. Its complete source and licenses are included in the program archive.

No game, NR model, graphics driver, proprietary NVIDIA SDK, or private development history is required or included in the project source. Runtime dependencies installed by a plugin remain governed by that plugin and its suppliers.
