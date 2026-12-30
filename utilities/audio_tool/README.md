# Audio tool

Use `audio_tool` to create project metadata, check a recording, inspect a packed mix or export a preview. Rendering runs on the [engine's offline mixer](../../docs/audio.md#offline-rendering). Only `--devices` queries the playback backend. All exports require unused filenames in existing directories.

From the repository root, use the directory launcher. `--working-directory .` keeps paths relative to the repository root. Pass tool options after `--`.

```bash
python -m launcher audio-tool --build-only
python -m launcher audio-tool --working-directory . -- --help
python -m launcher audio-tool --working-directory . -- --devices
```

## Check a source and create its clip

Place your recording in the project asset tree. For example, suppose the file is `CoolStuff/MyGame/assets/audio/engine.wav`. Check the decoded output and create the same-stem metadata file.

```bash
python -m launcher audio-tool --working-directory . -- --source CoolStuff/MyGame/assets/audio/engine.wav --report engine.svg --json engine.json
python -m launcher audio-tool --working-directory . -- --init clip --output CoolStuff/MyGame/assets/audio/engine.nwb
```

`--source` accepts the same lowercase `.wav`, `.flac`, `.ogg` and `.opus` sidecars as the cooker. A clip requires exactly one sidecar. The tool validates the recording and renders it at the mixer rate. Inputs are decoded into memory. The preview length limit applies to the output.

## Author metadata

`--init` writes one editable `.nwb` file. Give `--reference` a virtual asset path without an extension. Use forward slashes. Keep project references independent of the directory that holds the files.

| Template | Generated asset | Required reference |
|---|---|---|
| `clip` | Audio clip | None |
| `event` | Event with a single variation | Clip |
| `snapshot` | Snapshot that attenuates bus 1 | None |
| `music` | Track with one loop layer at 120 BPM | Clip |
| `emitter` | Spatial emitter entity | Clip |
| `player` | Music player entity | Music track |
| `listener` | Listener entity | None |
| `zone` | Spherical reverb zone entity | None |
| `occluder` | Box occluder entity | None |

```bash
python -m launcher audio-tool --working-directory . -- --init event --reference project/audio/engine --output CoolStuff/MyGame/assets/audio/accelerate.nwb
python -m launcher audio-tool --working-directory . -- --init emitter --reference project/audio/engine --output CoolStuff/MyGame/assets/motor.nwb
```

Add the generated entities to a scene with the `audio` subsystem. Edit the templates to set [parameters](../../docs/audio.md#audio-events), [music layers](../../docs/audio.md#adaptive-music) or [acoustic properties](../../docs/audio.md#acoustic-environments). The normal project asset build resolves and checks references.

The `event` template sets `clips` and `ramp_frames`. To use the `speed` preview below, add this binding to `accelerate.nwb` before [cooking the project](../../pipeline/readme.md). The [event schema](../../docs/audio.md#audio-events) lists the supported targets and ranges.

```text
asset.parameters = [
    {"name": "speed", "target": "pitch", "low": 0.5, "high": 1.5, "initial": 0.5},
];
```

At `--value 0.75` the binding produces a pitch multiplier of `1.25`. To preview the template as generated, omit both `--parameter` and `--value`.

## Preview a packed asset

Point `--volume` at the project runtime directory containing the gathered `graphics` volume. Select exactly one virtual path with `--clip`, `--event` or `--music`. These examples assume the referenced assets exist in `build/res`.

```bash
python -m launcher audio-tool --working-directory . -- --volume build/res --clip project/audio/engine --wave engine-preview.wav
python -m launcher audio-tool --working-directory . -- --volume build/res --event project/audio/accelerate --parameter speed --value 0.75 --frames 48000 --report engine-speed.svg
python -m launcher audio-tool --working-directory . -- --volume build/res --music project/music/drive --intensity 0.5 --snapshot project/audio/duck --frames 480000 --outro-at 384000 --fade-frames 4800 --wave drive.wav --json drive.json
```

An event starts from its first variation. Supply one normalized binding with `--parameter` and `--value` together. `--intensity` selects a normalized music blend. Both accept 0 through 1. A music preview starts at the intro or loop and services streamed layers to completion for each render block. A missing layer, decoder error or buffer shortage fails the export.

Use `--outro-at` with `--music` to start the ending at an exact output frame. Choose a positive frame at or after the loop starts and before the preview ends. `--fade-frames` controls the crossfade length and must fit in the remaining preview. A track without an outro fades to silence. The example above starts the outro eight seconds into a ten-second preview with a 100 ms crossfade.

An optional `--snapshot` starts its authored fade at frame zero. The offline mixer uses all 32 buses with their default connections. Spatial transforms, scene entities and project-specific bus inserts require the project runtime.

## Read the results

Every preview prints a summary. Combine these options as needed.

| Option | Effect |
|---|---|
| `--gain` | Linear master gain in [0, 4], default 1 |
| `--frames` | Number of stereo frames at 48 kHz, from 1 to 28,800,000. Default is the resampled clip length or five seconds for events and music. |
| `--wave` | Interleaved stereo 16-bit PCM WAV, after master clamping |
| `--report` | Standalone SVG with left and right output envelopes, peak levels, RMS and the number of frames above full scale |
| `--json` | Machine-readable sample rate, frame and block counts, command counts, timeline usage, stream health and all bus meters |

Requesting more frames than a one-shot clip supplies pads the output with silence. Choose a shorter interval to inspect a transient. The SVG envelopes show the maximum absolute output per time bin, with up to 960 bins per channel. The numeric meters use the [unclamped bus readings](../../docs/audio.md#reading-a-bus). A peak of 1 is full scale. `over_frames` counts a stereo frame once if either channel exceeds full scale.

To see what a gain increase would clip, run the same preview twice with different `--gain` values and separate output filenames. The original recording stays untouched.

## Verify the tool without a playback device

From the repository root on Linux, build the tool and its integration fixtures, then run the offline check.

```sh
python3 -m launcher build nwb_pipeline nwb_audio_tool --config dbg
ctest --preset linux-clang-dbg -R '^nwb_audio_tool_integration$' --output-on-failure
```

The [integration test](../../tests/integration/audio_pipeline_cli_tests.py) exercises the tool against cooked assets. For endpoint selection and device loss, use the separate [playback checks](../../docs/audio.md#verification).
