# Known limitations

Twinmeleon is undergoing compatibility and stability testing. A successful configuration does not establish support for every game, driver, or plugin.

- DirectX 11 and DirectX 12 are the current targets. DirectX 10 and earlier, OpenGL, and Vulkan are not currently supported by this release.
- Each graphics plugin keeps its own hardware, model, input, and graphics API requirements. The tool does not make NVIDIA NR work on unsupported hardware.
- Frame generation compatibility is partial and configuration-dependent.
- Two plugin environments and independent output add substantial GPU and CPU overhead. Use direct installation of the chosen plugin when comparison is finished if performance is the priority.
- Early-stage processing may produce an audience image without later game effects or UI. The optional game-effect replay feature increases overhead and needs a game restart. Its result depends on the game's rendering pipeline.
- Rendering-runtime resets, including some menu transitions, may restart plugin hosts. Their settings remain saved, but loading can take time.
- GITC Uplift 1.7.0 has been observed to wait for an inactive larger graphics feature while a smaller feature remains active, including outside Twinmeleon. Reloading may restore processing; this is not a universal fix.
- AMD hardware has received limited basic testing. A broad hardware, driver, and game compatibility matrix is not yet established.

When reporting a problem, include the selected processing stage and layouts, plugin versions, graphics settings, and steps to reproduce it. Remove personal information before sharing logs. If automatic plugin loading prevents startup, hold **Ctrl+Alt** while starting the game to skip automatic loading, then adjust the saved selections in the panel.
