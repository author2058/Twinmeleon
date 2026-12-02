# Technical overview

[简体中文](technical-overview.zh-CN.md) · [Get started](../README.md)

Twinmeleon's three comparison modes obtain A/B images at different boundaries. They share the same layout, label, player-display, and audience-output system.

| Comparison source | Where A and B come from |
| --- | --- |
| Two plugins | Two target-plugin environments processing the same source game frame |
| Before / after ReShade effects | The game image at the beginning and end of the ReShade processing interval |
| Before / after game pipeline (experimental) | Resource snapshots around a game effect, located through a TWAB |

## 1. Two plugins: game to hosts to game

One running game supplies the scene, camera, motion, and source-frame timeline. Twinmeleon starts a separate host process for each target-plugin environment. Each host loads its target plugin and keeps its own configuration, processing history, and writable resources.

At a supported input boundary, Twinmeleon supplies the game resources and calls needed by each target plugin. Image transfer stays on the GPU. Returned results retain their source-frame and processing-stage association, so the comparison uses the appropriate results for the game frame being consumed and presented.

```mermaid
flowchart LR
    G["One source game frame"] --> I["Inputs at the target plugin's stage"]
    I --> A["Host A: target plugin A"]
    I --> B["Host B: target plugin B"]
    A --> P["Matched A/B images"]
    B --> P
    P --> C["Player composition"]
    C --> R["Return to the game and continue rendering"]
    R --> D["Final player image"]
    P --> O["Independent audience composition"]
    D --> F["Follow player"]
    O --> S["Spout2 / OBS"]
    F --> S
```

### Early and late processing

Target plugins enter the rendering pipeline through their supported interfaces. **Early processing** can consume resources around super-resolution or reconstruction; its returned image goes back into the game before later effects, tone mapping, and HUD rendering. **Late processing** operates nearer presentation, after more of the game image has already been assembled.

The two lanes can use different supported stages. Twinmeleon preserves each lane's input and return boundary, and associates those stages with the source game frame. The player's chosen A, B, or wipe result is composed at the applicable boundary, then the game continues rendering.

### The same-frame, pixel-consistency goal

For a given target plugin, Twinmeleon's goal is to reproduce the output it would produce when connected directly to the game at the same processing boundary. Pixel comparisons use matching source frames, inputs, target-plugin settings, models, exposure, temporal history, output dimensions, and formats.

This makes same-source-frame comparison useful: scene, camera, and motion stay aligned while the chosen target plugins, versions, or settings create the differences under inspection. Pixel-consistency checks evaluate concrete configurations against their corresponding reference output; compatibility and processing stage remain part of that comparison.

### Player and audience images

The game continues once with the player's selected composition. Its later rendering produces the final player image. **Follow player** sends that final image to the audience output.

Independent audience layouts compose the retained A/B images separately, normalizing dimensions and formats for the requested layout. An early-stage A/B image is captured before the game's later rendering, so its content can differ from the final player image. Layout transforms and resizing also affect how pixels appear in the finished composition.

### Replaying game post-processing

**Replay game post-processing (experimental)** uses observed downstream game operations and their resource dependencies to process the lane images individually. It aims to bring the game's later treatment, such as tone mapping, into independent audience layouts.

The current option applies to **Two plugins** in **DirectX 12**, requires activation at game startup, and adds work for the separate lane images. Its coverage depends on the game's rendering and resource dependencies. See [audience output and game effects](comparison-and-output.md#audience-output-and-game-effects) for operation and performance implications.

## 2. Before / after ReShade effects

This mode captures the current game frame across the ReShade processing interval: **A** is the game backbuffer before Present processing, and **B** is the backbuffer after the relevant Present callbacks and ReShade techniques, before the ReShade UI overlay.

The interval can include `.fx` techniques and other add-on processing that actually runs within those boundaries. ReShade's scheduling and each target add-on's execution point determine which processing is included. The A/B pair then enters Twinmeleon's shared composition system; the ReShade UI remains a separate overlay above the comparison.

## 3. Before / after game pipeline

This experimental mode observes rendering commands, resource accesses, and state changes while a target game effect is recorded OFF and ON. Candidate generation uses those observations to describe a resource chain and capture boundaries in a readable **TWAB** file.

During play, Twinmeleon matches that description to the current command stream and resources. It saves the A image at the selected input boundary and the B image at the selected output boundary into independent textures. The boundaries can refer to different moments of one resource or to different resources, including resources with different dimensions and formats.

Automatic candidate selection provides an initial live preview. The selected images can be inspected and adjusted before saving the TWAB. This mode obtains its A/B pair from the game's own effect pipeline; the pair then uses the same display and audience composition as the other modes.

## Performance and fps

Resource use during comparison comes from the game, the selected target plugins, and Twinmeleon's comparison workflow. Parallel work and synchronization waits together affect the time taken by each frame.

- **Game and target-plugin processing**: the game continues rendering the scene while each host runs its selected target plugin. CPU, GPU, and video-memory use vary with game settings, target plugins, models, and processing resolution.
- **Transfer, synchronization, and composition**: Twinmeleon transfers and retains the comparison images on the GPU, coordinates progress between the game and hosts, and composes layouts, labels, and overlays. This adds CPU and GPU work and video-memory use, depending on the comparison source, image dimensions, formats, and processing stages.
- **Audience output and game-effect replay**: an independent audience layout requires additional image composition. Enabling game-effect replay also runs downstream game processing for the separate lane images. Output resolution, the selected layout, and the replayed effects determine this part of the workload.
- **Panel fps**: the panel uses the current ReShade UI's frame counter and clock, dividing the frames counted during a sample by the elapsed seconds. Each sampling interval lasts at least 0.1 seconds, and the result is displayed as a whole number.

For practical steps, see [comparison and output](comparison-and-output.md). Current support boundaries are listed in [known limitations](known-issues.md).
