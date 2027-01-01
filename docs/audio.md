# Audio

Link `nwb_audio` for the C++ APIs in `core/audio/`. The core ADHD prelude exposes the same types, including `IAudioEffect` for project processors. Link `nwb_audio_effects` to use the built-in ADHD effects in `impl/audio/`. Output is 48 kHz interleaved stereo `f32`. A frame contains one left sample and one right sample.

| Type | Responsibility |
|---|---|
| `AudioClip` | Owns immutable mono or stereo PCM. Copies share the same sample storage. |
| `IAudioStreamSource` | Opens a separate decoder in each voice's `AudioDecoderSlot`. |
| `IAudioDecoder` | Reports the decoded format and reads a requested range of source frames. |
| `AudioClipStreamSource` | Opens cooked PCM or compressed clips from a mounted filesystem using `readRange`. |
| `AudioMixer` | Accepts voice and bus controls, compiles DSP graphs and publishes voice snapshots. Access it through `mixer()` on a renderer, stream or runtime. |
| `AudioEventAsset` | Describes clip choices and normalized parameter mappings shared by a named event. |
| `AudioEventInstance` | Changes the parameters of one direct play and exposes its voice handle. |
| `AudioSnapshotAsset` | Stores a set of relative bus gains and a fade duration. |
| `AudioDspGraph` | Describes bus parents, post-fader sends and ordered effects. |
| `IAudioEffect` | Processes one stereo block. The mixer owns a separate instance for each active insert. |
| `AudioRenderer` | Renders into a caller-owned span. Offline use needs no device, worker or game loop. |
| `AudioStream` | Runs the renderer on an NWBLot thread and feeds one output consumer from a ring buffer. |
| `AudioRuntime` | Owns the playback device. `Frame::audio()` and `RuntimeContext::audio` refer to the same instance. |

## Choose a playback path

| Goal | Entry point | What to check first |
| --- | --- | --- |
| Validate an imported recording | [Offline preview](../utilities/audio_tool/README.md#check-a-source-and-create-its-clip) | Check the rendered frame count, channel levels and clipping report before cooking. |
| Play a sound from a scene | [Audio emitter](#author-an-entity) | The scene enables `"audio"` and the emitter selects one clip or event. |
| Reuse a short effect | [Resident clip](#play-a-clip-from-memory) or [event](#audio-events) | A resident clip shares PCM storage. Each play has its own cursor. |
| Play long material | [Streaming](#stream-cooked-audio) or [adaptive music](#adaptive-music) | Check decoder capacity, lead time and refill diagnostics. |
| Debug silence after an output change | [Device recovery](#output-devices-and-recovery) | Check `active()` and `running()` separately. |

The [clip cooker](../impl/assets_audio/cook/clip.adhd) validates the source. The [ECS system](../impl/ecs_audio/system.adhd) sends controls to the [mixer](../core/audio/mixer.h), and the [runtime](../core/audio/runtime.h) owns the playback device.

## Authoring and preview

The [audio tool](../utilities/audio_tool/README.md) creates metadata templates, checks source recordings and previews clips, events and music from packed volumes. It uses the engine decoders and offline mixer. No output device is required for preview.

Run these commands from the repository root, substituting your recording and a new output filename.

```bash
python -m launcher audio-tool --working-directory . -- --source assets/audio/impact.wav --report impact.svg --json impact.json
python -m launcher audio-tool --working-directory . -- --init clip --output assets/audio/impact.nwb
```

## Audio assets and scenes

Pair `assets/audio/impact.nwb` with exactly one same-stem source, such as `assets/audio/impact.flac`. The metadata file contains one declaration.

```text
audio_clip asset;
```

Use one of these mono or stereo source formats.

| Extension | Encoded content | Cooked payload | Source-frame rate |
|---|---|---|---|
| `.wav` | RIFF/WAVE | Interleaved `f32` PCM | WAV sample rate |
| `.flac` | Native FLAC with a known frame count | Original FLAC bytes | FLAC sample rate |
| `.ogg` | Ogg Vorbis or Ogg Opus | Original Ogg bytes | Vorbis sample rate or 48 kHz for Opus |
| `.opus` | Ogg Opus | Original Ogg bytes | 48 kHz |

The cooker validates compressed clips by decoding bounded batches. Ogg files must contain a single complete logical stream with valid page order, checksums and an end marker. The cooker rejects ambiguous sidecars, unsupported channel counts and missing or empty sources.

For WAV files, the cooker reads little-endian [RIFF/WAVE](https://learn.microsoft.com/en-us/windows/win32/xaudio2/resource-interchange-file-format--riff-) with one or two channels. Supported encodings are 8-bit unsigned PCM, 16/24/32-bit signed PCM and normalized 32-bit IEEE float. For [WAVE_FORMAT_EXTENSIBLE](https://learn.microsoft.com/en-us/windows/win32/api/mmreg/ns-mmreg-waveformatextensible), the channel mask can be unspecified, front center for mono, or front left and right for stereo. Integer samples with fewer valid bits must have zero padding in their low bits. Integer samples convert to float during cooking. The original sample rate and interleaving are preserved. File decoding and asset loading stay off the audio processing thread.

The asset pipeline tracks all four extensions. Replacing or removing a paired source invalidates the cache even when its metadata stays unchanged. A typed `AssetRef<AudioClipAsset>` pulls the clip into the dependency list.

A version 2 clip contains a 32-byte header followed by its payload. The header stores the magic, version, sample rate, channel count, source frame count, encoding and 64-bit payload size. The runtime checks the exact payload length and compares decoder metadata with the header. A failed resident load leaves the previously loaded clip intact.

### Author an entity

For example, save this entity as `assets/entities/door.nwb`.

```text
entity asset;

audio_emitter_component impact;
impact.clip = "project/audio/impact";
impact.volume = 0.7;
impact.pan = 0.0;
impact.pitch = 1.0;
impact.bus = 1;
impact.streaming = 0;
impact.looping = 0;
impact.play_on_start = 1;
impact.paused = 0;

audio_listener_component listener;
listener.volume = 1.0;
listener.enabled = 1;
listener.muted = 0;

asset.components = [impact, listener];
```

Set exactly one source on each emitter. Use `clip` for a single recording or `event` for a [reusable audio event](#audio-events). Other fields are optional. Defaults are volume 1, pan 0, pitch 1, bus 0, resident playback on startup, no looping, no pause and 2D balance. The cooker accepts integer bus IDs from 0 to 31. At runtime the ID must be below the configured `busCount`. An invalid route stops the emitter. An entity can hold multiple emitters. Use `ComponentInstanceId` to address each one independently.

A listener can live on a different entity. Its volume multiplies emitter volume. With no enabled listener, the gain is 1. If several listeners are enabled, the valid listener with the lowest entity ID wins. Muting preserves cursor movement. Cooked component payloads are 112 bytes at version 7 for emitters and 80 bytes at version 3 for listeners.

### Enable playback

Include `"audio"` in the scene's subsystem list. For a minimal scene using the entity above, use the following metadata.

```text
scene asset;
asset.subsystems = ["audio"];
asset.entities = ["project/entities/door"];
```

Testbed links the audio registrations. Other projects should link `nwb_assets_audio` and `nwb_subsystem_audio` with `nwb_target_link_libraries_whole_archive` alongside the scene assets, and include `impl/subsystems` in the pipeline subsystem roots. A scene without the audio subsystem does not open a device. The subsystem borrows an existing active runtime. It stops only a runtime it started. If there is no playback device, the scene still loads and the [runtime retries playback](#output-devices-and-recovery).

The ECS system publishes on the main thread. For resident playback it loads the entire clip synchronously on first use and caches it by virtual path until shutdown. To prepare a clip in advance, call `AudioSystem::loadClip` with a typed reference from the control thread. The resident clip cache uses `core/audio/clip` memory outside the mixer budget. Plan for four bytes per sample per channel.

Use `play()` on an emitter to start or restart from frame zero. Call `seek(sourceFrame)` to move its cursor while keeping its pause state. The ECS system retries a seek if the command queue is full or the stream is still opening. `pause()` holds its cursor, `resume()` releases the pause and `stop()` cancels the voice. The system reflects natural completion in `playing` on the next tick. Volume, pan, pitch, priority, bus and looping changes take effect on subsequent ticks. Changing the clip, event or `streaming` mode restarts a playing emitter. If the command queue fills, the next tick starts with the first blocked emitter and wraps around. Accepted controls stay applied. Blocked playback controls on that emitter get priority over continuous parameter updates on its next retry. When the voice, streaming or timeline pool fills, pending starts retry with their original [playback window](#sample-accurate-scheduling).

Removing an emitter, destroying an entity or detaching the system cancels its voices even when the command queue is full. An independent mixer voice continues playing. Shutdown releases cached clips, events and snapshots, and clears the listener mix. For offline ECS use, start an `AudioRenderer`, add `AudioSystem` to the world with its asset manager and `renderer.mixer()`, then tick the world and render into your output span. Keep both services alive until the system has shut down.

## Audio events

An event selects a clip at playback time. Save this example as `assets/audio/engine.nwb`. Each entry in `clips` names a separate `audio_clip` asset. The dependency scanner includes every variant when a scene references the event.

```text
audio_event asset;
asset.clips = ["project/audio/soft", "project/audio/loud"];
asset.ramp_frames = 480;
asset.priority = 160;
asset.max_instances = 3;
asset.overflow = "replace_quietest";
asset.parameters = [
    {"name": "speed", "target": "volume", "low": 0.2, "high": 1.0, "initial": 0.5},
    {"name": "speed", "target": "pitch", "low": 0.5, "high": 1.5, "initial": 0.5},
    {"name": "direction", "target": "pan", "low": -1.0, "high": 1.0, "initial": 0.5},
];
```

List 1 to 32 distinct clips in playback order. Each `AudioSystem` keeps one round-robin cursor per event. A successful start advances the cursor. A rejected start, seek or loop leaves it in place. Direct plays and scene emitters share the sequence and have independent parameter values.

The event's `priority` defaults to 128. Higher values win. Set `priority` on an emitter or in `AudioVoiceParams` to override it for one play. An unconfigured emitter inherits the event priority or uses 128 for a clip. The cooker stores the [voice policy](#voice-management) with the event at version 2.

Each optional binding reads a named value in [0, 1] and linearly interpolates from `low` to `high`. Reversing the endpoints inverts the response. A target can appear once. Several targets can share a parameter if their `initial` values agree. The initial input defaults to zero.

| Target | Endpoint limits | Combination with the voice |
|---|---|---|
| `volume` | 0 to 1 | Multiplies volume. |
| `pan` | −1 to 1 | Adds a balance offset and clamps to [−1, 1]. |
| `pitch` | Positive and finite | Multiplies playback speed before Doppler. |

### Bind an event to an emitter

```text
entity asset;
audio_emitter_component engine;
engine.event = "project/audio/engine";
engine.bus = 3;
engine.priority = 190;
engine.looping = 1;
engine.streaming = 1;
asset.components = [engine];
```

Use `emitter.setParameter("speed", 0.8f)` to change a normalized input. Each emitter can store three named overrides. Only names bound by the current event affect its mix. `resetParameters()` restores the event defaults. Calling `play()` selects the next variant with the current inputs. A parameter change updates the existing voice on the next tick without restarting it. Bus, loop, spatial, seek and streaming controls work as they do for a clip.

### Play from ADHD

Include [system.adhd](../impl/ecs_audio/system.adhd) and link `nwb_ecs_audio`. Use `playEvent` on the mixer control thread. Its arguments select the typed event, base voice settings, streaming mode and initial inputs. Direct playback uses the supplied mix and spatial settings. The ECS listener gain applies to emitter components. Both paths feed the same buses.

```cpp
#include <impl/ecs_audio/system.adhd>

Expected<AudioEventInstance, AudioError> StartEngine(mut AudioSystem system){
    AudioVoiceParams params;
    params.bus = 3u;
    params.looping = true;
    AudioEventParameters inputs;
    if(!inputs.set("speed", 0.25f))
        return MakeUnexpected(AudioError::InvalidParameter);
    return system.playEvent(AssetRef<AudioEventAsset>("project/audio/engine"), params, false, inputs);
}

Expected<void, AudioError> ChangeEngineSpeed(mut AudioMixer mixer, mut AudioEventInstance engine, const f32 value){
    return engine.setParameter(mixer, "speed", value);
}
```

Direct play rejects unknown inputs before advancing the clip sequence. Keep one mutable instance per direct play. Use `engine.voice()` with `pause`, `seek`, `stop` and the other mixer commands. Dropping the instance does not stop the voice. A rejected parameter update preserves the last accepted inputs. Direct resident voices retain their clips independently. Streamed event voices use the system's filesystem and are canceled when it detaches.

### Automate a voice

`ramp_frames` is the number of output frames used to reach changed mix targets. At 48 kHz, 480 frames take 10 ms. The default of zero applies the target at the next render boundary. The initial values apply to the first frame.

To automate a voice without an event, fill `AudioVoiceMix` and call `mixer.setMix(handle, mix, frames)`. Volume, pan and pitch enter the queue in one command. The worker interpolates left and right gains and playback speed from the last rendered values, reaching the targets on frame `frames`. A repeated nonzero-duration target keeps the current ramp. Pause and stream starvation hold the ramp. A seek preserves it. Use zero frames for an immediate change.

## Adaptive music

Use `audio_music` to describe a track and `audio_music_player_component` to control it from a scene. Music uses the existing clip codecs, stream pool, timeline, bus routing and device. The [transport](../impl/audio/music.adhd) and [transition player](../impl/audio/music_player.adhd) are ADHD modules. Projects can link `nwb_audio_music` for the beat grid alone or `nwb_audio_music_player` for prepared voice groups.

### Author a track

Save this as `assets/music/drive.nwb`. Each string in a layer is a typed `audio_clip` reference. The dependency scanner follows the intro, loop and outro references automatically.

```text
audio_music asset;
asset.bpm = 120.0;
asset.beats_per_bar = 4;
asset.beat_unit = 4;
asset.intro_bars = 1;
asset.bus = 2;
asset.priority = 200;
asset.streaming = 1;
asset.layers = [
    {"intro": "project/music/intro_a", "loop": "project/music/bed", "outro": "project/music/end_a", "low_gain": 1.0, "high_gain": 0.65},
    {"intro": "project/music/intro_b", "loop": "project/music/pulse", "outro": "project/music/end_b", "low_gain": 0.0, "high_gain": 1.0},
];
```

A track has 1 to 8 layers. Each needs a loop. A positive `intro_bars` requires an intro for every layer. Intros must cover the requested bars and are cut at the loop boundary. Omit both the intro references and `intro_bars` to start in the loop. Provide outros on all layers or none. Within each section, prepare clips with identical frame counts and sample rates. The loop repeats the complete clip, so edit the loop endpoints to fit the musical grid.

BPM counts quarter notes per minute from 1 to 1000, stored to the nearest 0.001 BPM. The meter defaults to 4/4. The numerator accepts 1 to 32 beats and the denominator accepts powers of two from 1 to 32. Beat positions are rounded up to output frames from the original start each time. A tempo change takes effect at the incoming track's first frame. Playback uses the original clip speed.

### Control from a scene

```text
entity asset;
audio_music_player_component player;
player.track = "project/music/drive";
player.play_on_start = 1;
player.intensity = 0.25;
player.quantize = "bar";
player.fade_frames = 4800;
player.lead_frames = 512;
asset.components = [player];
```

The lowest entity ID with a music player controls the scene. Use a single player for a continuous score. Set `player.intensity` in [0, 1] to interpolate each layer's `low_gain` and `high_gain`, both in [0, 1] and defaulting to 1. Silent loops keep their playback positions. Call `player.play(track)` for a new typed track or a restart and `player.finish()` to transition to the outro or fade to silence. Removing the owner stops the scene music.

`quantize` selects `immediate`, `beat` or `bar`. Transitions use the outgoing track's grid and start no sooner than its loop boundary. The first track starts when ready plus the requested lead. `lead_frames` defaults to one audio block. `fade_frames` defaults to zero and controls linear gain ramps in 48 kHz output frames. Keep the fade within any incoming intro. Intensity changes during a committed crossfade are applied after it completes.

### Direct music control

```cpp
#include <impl/ecs_audio/system.adhd>

Expected<void, AudioError> StartDrive(mut AudioSystem system){
    AudioMusicOptions options;
    options.quantize = AudioMusicQuantization::Bar;
    options.fadeFrames = 4800u;
    options.leadFrames = 512u;
    options.intensity = 0.25f;
    return system.playMusic(AssetRef<AudioMusicAsset>("project/music/drive"), options);
}
```

Use `system.setMusicIntensity(value, frames)`, `system.finishMusic(options)` and `system.stopMusic()` on the control thread. Check `musicStatus()` for the current section, intensity, origin, loop start, next boundary, preparation state and last preparation error. Tick the world to service pending work. A second transition request while one is active returns `TransitionPending`.

The player reserves incoming voices paused, without stealing current voices. It waits for each stream's initial buffer and checks the decoded formats. A missed boundary moves to the next eligible beat or bar while the old loop continues. Reserve enough voices and stream lanes for the old loop plus both incoming intro and loop groups. For example, switching from two streaming loop layers to a two-layer streaming track with an intro requires six lanes. Configure `prepareStreaming` and its budget before the first play. Refills must keep up once playback begins.

For custom transitions, `mixer.scheduleGains(Span<AudioGainChange>(changes))` submits up to 64 changes atomically. Each entry supplies a voice, an absolute output time (zero means next boundary), a ramp length and a multiplier in [0, 1]. `fadeIn` releases a paused voice from zero. `stopAfter` retires a voice upon reaching zero. Each change needs one command and one timeline entry, held through its ramp. These gains multiply the normal voice mix independently of spatial and event controls.

## Mixer snapshots

A snapshot multiplies the current bus faders. For example, save this file as `assets/audio/duck.nwb` to fade bus 3 to half its current gain over 100 ms.

```text
audio_snapshot asset;
asset.fade_frames = 4800;
asset.levels = [{"bus": 3, "gain": 0.5}];
```

Set `listener.snapshot = "project/audio/duck";` on an `audio_listener_component`. The selected listener controls the snapshot. Assign a different reference to crossfade over the incoming duration. Clearing the reference or disabling the last listener with a snapshot restores unity over the outgoing duration. Omitted buses target unity, and `fade_frames` defaults to zero. List each configured bus at most once, including the master if needed. Gains must be finite and in [0, 4].

For manual control, call `snapshot.apply(mixer)` with a loaded `AudioSnapshotAsset` or `mixer.setSnapshot(Span<AudioBusLevel>(levels), frames)` with a list of bus and gain pairs. Pass an empty span to fade back to unity. There is one snapshot layer per mixer. Coordinate manual changes with listener ownership. The mixer copies the entire set in one command. Retry `SnapshotPending` or `CommandQueueFull` after the next rendered block. `cancelSnapshot()` clears the layer for teardown even when the command queue is full.

Fades advance in mixer output frames, including silent and muted buses. Snapshots apply before post-fader effects, parent routing and sends. Changing `setBusGain` or replacing the DSP graph preserves the snapshot multiplier. Clearing it reveals the latest underlying fader settings. `reset()` clears active and queued snapshots.

## Spatial playback

Set `spatial = 1` on a point source. Give it a world transform and attach a listener to the player or camera. The following entity places a source four units to the right of a listener at the origin.

```text
entity asset;
transform_component pose;
pose.position = [4.0, 0.0, 0.0];

audio_emitter_component impact;
impact.clip = "project/audio/impact";
impact.spatial = 1;
impact.min_distance = 2.0;
impact.max_distance = 6.0;
impact.doppler_scale = 1.0;
asset.components = [pose, impact];
```

| Setting | Default | Meaning |
|---|---:|---|
| Emitter `spatial` | 0 | Set to 1 for listener-relative stereo. Leave off for UI and other sounds independent of world position. |
| Emitter `min_distance` | 1 | Positive radius of the full-gain region, in world units. |
| Emitter `max_distance` | 100 | Silence at and beyond this distance. Must exceed `min_distance`. |
| Emitter `doppler_scale` | 1 | Nonnegative multiplier for radial velocity. Zero disables Doppler. |
| Listener `speed_of_sound` | 343 | Positive speed in world units per second. The default assumes meters. Use 34300 for centimeters. |

The main thread reads world-space `TransformComponent` values on each tick. The listener uses local +X for right, +Y for up and +Z for forward. A listener without a transform, or a scene without an enabled listener, uses the origin and identity orientation. A missing emitter transform or invalid pose silences the point source while its cursor continues to advance.

Between the two radii, gain is `(min_distance / distance) × (max_distance − distance) / (max_distance − min_distance)`. The example has a gain of 0.25 at four units. Direction projected onto listener right gives pan. Sources directly ahead, behind, overhead or at the listener are centered. A stereo point source uses the average of its channels. Equal-power panning then applies left and right gains of `sqrt((1 − pan) / 2)` and `sqrt((1 + pan) / 2)`.

The system estimates velocity from successive positions and tick duration in seconds. With both radial velocities measured along the listener-to-source direction and scaled by `doppler_scale`, the pitch ratio is `(c + listenerVelocity) / (c + emitterVelocity)`, where `c` is `speed_of_sound`. Each velocity is limited to ±0.9c and the ratio to 0.5–2. The first sample of a pose, listener handoff, coincident positions and nonpositive tick durations use a ratio of 1.

### Control a point source directly

Link `nwb_audio_spatial` and include [spatial.adhd](../impl/audio/spatial.adhd) to resolve a listener and emitter without an ECS world. Set world positions, the listener quaternion and velocities in units per second. Resolve before `play` or `playStream` and assign the result to `params.spatial`. To update an existing voice, use the same helper on the mixer control thread.

```cpp
#include <impl/audio/spatial.adhd>

Expected<void, AudioError> MoveSource(mut AudioMixer mixer, const AudioVoiceHandle voice, const AudioListenerPose listener, const AudioEmitterPose source){
    const auto mix = ResolveAudioSpatialMix(listener, source);
    if(!mix.has_value())
        return MakeUnexpected(mix.error());
    return mixer.setSpatial(voice, mix.value());
}
```

Projects can also construct `AudioSpatialMix` directly. Set `enabled = true`, supply gain in [0, 1], pan in [−1, 1] and a finite positive `doppler` ratio. Each update occupies one command. If the queue is full, retry with the latest values. Spatial gain multiplies volume, spatial pan adds to authored pan with clamping, and Doppler multiplies pitch. Pass a default `AudioSpatialMix()` to restore the current 2D controls without restarting playback.

The worker applies initial settings immediately. Subsequent gain and pan changes on a playing point source ramp over 64 output frames, about 1.33 ms at 48 kHz. A new target starts from the current gains. Pausing and stream starvation hold the ramp. Playback speed changes at the block boundary. Spatial processing runs before bus routing and effects.

## Acoustic environments

Spatial emitters can send sound to a shared room effect and lose volume and high frequencies behind walls. The audio system evaluates the selected listener and world transforms once per tick. A listener with a transform is required. Ordinary stereo voices stay dry. Link `nwb_audio_acoustics` for the [geometry helpers and effect setup](../impl/audio/acoustics.adhd) outside ECS.

### Reverb zones

Place a zone at the center of a room. The radius and fade distance are in world units and independent of transform scale.

```text
entity asset;
transform_component pose;
pose.position = [3.0, 0.0, 2.0];

audio_reverb_zone_component room;
room.radius = 8.0;
room.fade_distance = 2.0;
room.wet = 0.35;
room.priority = 10;
asset.components = [pose, room];
```

The listener receives the full send inside six units in this example. The send falls linearly to zero over the outer two units. A zero fade distance gives a hard boundary. The highest priority zone containing the listener wins. Ties use the strongest current send. A higher priority dry zone can suppress the room send. Reflections already in flight continue after exit.

### Occluders

An occluder is a unit box centered on its transform. Each scale component sets one full side length in world units. Rotate the transform to align the wall. This example places a thin wall across the path from the origin to a source four units along +X.

```text
entity asset;
transform_component wall_pose;
wall_pose.position = [2.0, 0.0, 0.0];
wall_pose.scale = [0.2, 3.0, 6.0];

audio_occluder_component wall;
wall.transmission = 0.5;
wall.occlusion = 0.8;
asset.components = [wall_pose, wall];
```

For each box intersecting the listener-to-emitter segment, `transmission` multiplies the spatial gain and `occlusion` sets the low-pass blend. Two walls with 0.5 transmission and 0.5 occlusion each leave 25% gain and a 75% low-pass blend. Degenerate boxes are ignored. The ECS system reuses an emitter’s occlusion and transmitted gain while both endpoints, distance gain and all valid boxes stay unchanged. Rotating the listener still updates pan. Reverb zones are evaluated independently. The system tests four walls together and applies their material values in scene order. It tests any remaining walls individually. Use simple acoustic shapes for significant obstructions.

| Component field | Default | Valid values |
|---|---:|---|
| Zone `radius` | 10 | Positive |
| Zone `fade_distance` | 2 | 0 through radius |
| Zone `wet` | 0.35 | 0 through 1 |
| Zone `priority` | 0 | Integer from 0 through 255 |
| Wall `transmission` | 0.5 | 0 through 1 |
| Wall `occlusion` | 0.8 | 0 through 1 |
| Both `enabled` | 1 | 0 or 1 |

### Processing and memory

The first active environment prepares one 1 kHz low-pass filter per mixer slot and one shared reverb. The control thread allocates a separate `core/audio/acoustics` persistent arena. `AudioAcousticsConfig` defaults to a 64 KiB budget and 4,096 history samples. Use `mixer.requiredAcousticsBytes(config)` after startup to size a larger voice pool. If automatic preparation fails, the scene continues dry. An explicit preparation can be retried.

For a custom return, call `mixer.prepareAcoustics(filter, room, config)` with two `AudioEffectDesc` values before the first environment tick. The per-voice processor uses internal state and must request zero history. Its `reset` runs on the audio thread when filtering begins and must be nonblocking. The room processor should emit only reflections. Set `room.bus` to route the return to a project bus. Keep both descriptors enabled and pre-fader. This setup preserves the current bus graph.

For direct playback, call `PrepareAudioAcoustics(mixer)` for the defaults, then set `params.acoustics.occlusion` and `params.acoustics.reverb` in [0, 1] on a clip or stream. Update live voices with `mixer.setAcoustics(handle, mix)`. Changes ramp over 64 output frames. The per-voice filter stops at the last output frame produced by the clip or stream, including when it ends partway through a block. The room send taps the filtered voice before its bus fader. Shared room and bus effects continue through their own tails. Muting a source bus leaves the independent return audible. Mute the return bus or master to silence it. A renderer reset clears the history and retains the allocation.

## Stream cooked audio

Set `impact.streaming = 1;` to stream an emitter. The same cooked asset works in both playback modes. Resident playback decodes the whole clip into shared PCM. Streaming opens one decoder per voice and fills a window of source frames through filesystem range reads. Two voices can loop and seek through the same file independently.

The scene audio subsystem supplies the runtime filesystem. When creating an `AudioSystem` manually, call `system.enableStreaming(filesystem)` before its first tick. An emitter requesting streaming without a filesystem stops with a warning. Keep the filesystem mounted until the system shuts down.

### Manual playback

Link `nwb_audio_streams` and include [clip_stream.adhd](../impl/audio/clip_stream.adhd). Construct `AudioClipStreamSource source(filesystem);` in a long-lived owner. This ADHD example accepts an existing provider and starts a looping voice.

```cpp
#include <impl/audio/clip_stream.adhd>

Expected<AudioVoiceHandle, AudioError> PlayStream(mut AudioMixer mixer, const borrow AudioClipStreamSource source, const AssetRef<AudioClipAsset> clip){
    AudioVoiceParams params;
    params.looping = true;
    params.bus = 1u;
    return mixer.playStream(source, clip.name(), params);
}
```

The mixer borrows the provider. Call `mixer.detachStreamSource(source)` on the control thread before destroying it or unmounting its filesystem. Detachment cancels all voices using that provider, revokes queued reads and waits only for reads already executing for that provider. Renderer reset and shutdown also drain reads. Stopping a voice or collecting its handle alone does not join outstanding reads.

### Refills and timing

1. `playStream` reserves a voice and a source ring. The voice can prebuffer while `Scheduled`. After its start time it stays `Pending` until its first successful refill. Invalid metadata or a start frame beyond the clip can be detected only after opening the stream.
2. `Frame` and the ECS audio system service streams on the control thread. For standalone playback call `mixer.serviceStreams(scheduler)` with the control thread's borrowed `CpuTaskScheduler` after starting voices and regularly during playback. It returns the number of refills started. Each stream has at most one read in flight. At half capacity or below, a background task fills available space. These tasks run independently of the frame task scope.
3. A scheduler configured with zero workers fills buffers synchronously during `serviceStreams`. This is useful for deterministic offline rendering. With workers, wait for the refill to finish before rendering an offline block if exact sample placement matters.
4. A refill can reuse a complete loop already decoded in the ring, including consumed frames that have yet to be overwritten. An unbuffered seek or a gap in the decoded range starts a new cache. Playback still consumes only published frames.
5. Decoding and codec seeks run inside the refill task. The dedicated audio thread consumes published frames through the voice's normal resampling, pan, volume and DSP route. File access, range validation and task submission stay off the rendering thread. On starvation, the affected voice contributes silence and holds its source position. Other voices, effects and the output clock keep advancing.

Inspect `mixer.streamSnapshot(handle)` before collection or slot reuse. `ready` reports successful initial buffering, `bufferedFrames` counts available source frames, and `starvedFrames` counts missing output frames after initial buffering. `error` is `AudioError::None` until a terminal failure. A failed stream stops at the next render boundary. `stream.outputStats().underrunFrames` measures shortages in the separate device output ring.

### Streaming budget

The first streamed play lazily prepares the pool. To choose its size, call `mixer.prepareStreaming(config)` once after startup and before the first stream. Query `AudioMixerRequiredStreamingBytes(config)` in ADHD or `AudioMixer::RequiredStreamingBytes(config)` in C++. A zero result means the capacities are invalid.

| `AudioStreamingConfig` field | Default | Limit |
|---|---:|---|
| `maxStreams` | 4 | 1 to 64, also subject to `maxVoices` |
| `bufferFrames` | 8,192 | 2 to 1,048,576 source frames per voice |
| `prebufferFrames` | 0 | Initial and post-seek fill size in source frames. Zero requests the full ring. A positive value must fit `bufferFrames`. |
| `memoryBudgetBytes` | 272 KiB | Ceiling for the separate `core/audio/streaming` persistent arena |

The pool reserves eight bytes per frame per stream for stereo-capable rings plus per-voice decoder slots and arena overhead. The decoder object has 2,048 bytes of inline storage with 16-byte alignment. Native codec workspaces and packet buffers are separate from this budget. A small reference-counted cancellation token per slot can outlive the arena while a canceled task remains queued. No new token is allocated on refill. Reset keeps the reservation. Shutdown releases it.

At 48 kHz and pitch 1 the default ring holds about 171 ms of audio. The half-full threshold leaves about 85 ms for control updates, task scheduling and I/O. Higher source rates, pitches and approaching sources consume that margin faster. Budget for up to twice the authored pitch with the built-in Doppler model. Allow at least one extra source frame for interpolation when sizing the half-ring for the longest interval between refills.

### Seeking and prebuffering

Call `mixer.seek(handle, sourceFrame)` on the control thread. Frames are zero-based and strictly below the decoded frame count. Use the source rate for time conversion. For example, one second is frame 44,100 on a 44.1 kHz FLAC clip. Playback pitch does not change this unit.

A seek takes effect at a render boundary. It preserves pause, volume, pitch, looping and bus routing, and clears the fractional resampling position. Already queued device output and existing bus effect tails remain intact. Resident playback and seeks within unread buffered samples can continue immediately. An unbuffered seek sets the voice to `Pending` until a refill publishes the new position. The audio thread ignores obsolete refills. The newest queued seek wins.

Use `AudioVoiceParams.startFrame` for an initial offset. A seek submitted before a stream opens returns `StreamNotReady`. For offline streaming, render to apply a queued seek, call `serviceStreams` and wait for the requested data before consuming subsequent output. A smaller `prebufferFrames` reduces the first read at the cost of less protection against early starvation.

### Project stream sources

Implement `IAudioStreamSource.open(path, decoder)` and call `decoder.open<MyDecoder>(settings)`. The source can be shared across voices. Each `IAudioDecoder` owns one independent cursor. The following ADHD example streams a window from a resident clip to illustrate the source and decoder contracts.

```cpp
class ProjectDecoder : IAudioDecoder{
    private AudioClip m_clip;


    public ProjectDecoder(const AudioClip clip){ this.m_clip = clip; }

    public Expected<AudioStreamInfo, AudioError> open()override{
        AudioStreamInfo format;
        format.sampleRate = this.m_clip.sampleRate();
        format.channels = this.m_clip.channels();
        format.frameCount = this.m_clip.frameCount();
        return format;
    }

    public Expected<usize, AudioError> readFrames(const u32 firstFrame, mut Span<f32> output)override{
        const usize offset = cast<usize>(firstFrame) * this.m_clip.channels();
        const Span<f32> samples = this.m_clip.samples();
        for(usize i = 0u; i < output.size(); ++i)
            output[i] = samples[offset + i];
        return output.size() / this.m_clip.channels();
    }
}

class ProjectSource : IAudioStreamSource{
    private AudioClip m_clip;


    public ProjectSource(const AudioClip clip){ this.m_clip = clip; }

    public Expected<void, AudioError> open(const Name path, mut AudioDecoderSlot decoder)const override{
        return decoder.open<ProjectDecoder>(this.m_clip);
    }
}
```

`open()` reports a positive sample rate and frame count with one or two channels. `readFrames` receives an absolute frame index and an interleaved `f32` destination. Return the number of complete frames written. The slot checks the range and destination shape before the call, then checks the returned count and sample values. Samples must be finite and within `[-1, 1]`. A short read or corrupt sample rejects the refill. Requests can move backward, wrap or skip ahead.

`AudioDecoderInput` provides bounded reads and seeks over borrowed memory or a filesystem subrange. Keep its backing data alive and immutable until the decoder closes. On an open slot, `format()` returns the source format, `validate()` decodes in batches, and `decodeClip()` returns a resident `AudioClip`. Keep decoding off the rendering thread. Never retain a destination span or call mixer controls from a decoder.

## Play a clip from memory

For client playback without the scene subsystem, call `runtime.audio.startWithRecovery()` once on the frame thread and check the result. This starts the mixer even if there is no output. The following ADHD example copies a mono buffer into a clip and starts a voice.

```cpp
Expected<AudioVoiceHandle, AudioError> PlayMono(mut RuntimeContext runtime, const Span<f32> samples, const u32 rate){
    const auto clip = CreateAudioClip(samples, rate, 1u);
    if(!clip.has_value())
        return MakeUnexpected(clip.error());

    AudioVoiceParams params;
    params.volume = 0.5f;
    params.pan = -0.25f;
    return runtime.audio.mixer().play(clip.value(), params);
}
```

Use `AudioClip::Create(samples, rate, channels)` in C++. The source must contain complete, nonempty frames at a positive integer sample rate. Pass one channel for mono or two for interleaved stereo. Every sample must be finite and in `[-1, 1]`. The maximum length is 4,294,967,295 source frames. Invalid input returns `InvalidClip`.

Create each clip once on a loading or control thread, then reuse it for repeated playback. The input span can be discarded after creation. The read-only view returned by `clip.samples()` borrows the clip's storage. Each successful `play` retains its own reference, so the original clip can go out of scope while voices are active.

To decode a WAV already in memory, use `AudioClip::DecodeWave(fileBytes)` in C++ or `DecodeWaveClip(fileBytes)` in ADHD. The input span can be discarded when decoding completes.

## Voice management

The mixer has a hard limit on active voices and an optional smaller limit on voices that contribute samples to a block. Use the first for source ownership and the second for mixing cost.

### Priority and replacement

Priorities are integers from 0 to 255. When the voice pool fills, a new play can replace a voice with a strictly lower priority. The mixer chooses the lowest priority first, then the oldest play. Equal priorities keep the existing voices. A slot already being stopped or canceled takes precedence over displacing a live sound. If all decoder lanes are busy, a streamed play can take over only an eligible stream. One play displaces at most one voice, even when several limits apply.

Set `max_instances` on an event to limit simultaneous plays across emitters and direct calls to the same `AudioSystem`. The default of 0 disables this limit. Positive values up to 4096 count scheduled, pending, playing, paused and virtual voices. At the cap, `overflow` controls which instance of the event may be replaced.

| `overflow` | Behavior at the cap |
|---|---|
| `reject` | Reject the new trigger. This is the default. |
| `replace_oldest` | Among the lowest eligible priorities, replace the oldest play. |
| `replace_quietest` | Among the lowest eligible priorities, replace the smallest requested volume multiplied by spatial attenuation. Break ties by age. |

Both replacement policies require a positive cap and allow equal-priority replacement within the event. A higher-priority instance is always protected. The quietest policy uses submitted controls, so the choice is independent of instantaneous PCM, bus faders and effects. An event rejected at its cap leaves the clip sequence unchanged. An ECS emitter clears `playing` for a rejected trigger or a displaced voice. Call `play()` to request another start.

A successful replacement invalidates the displaced handle immediately. The worker switches voices at a block boundary. Already buffered output stays intact. A stream taking over a lane stays `Pending` until the previous voice retires, its outstanding read finishes and `serviceStreams` primes the new source. Keep servicing streams during the handoff. The audio worker never waits for the decoder.

### Render budget

Set `AudioMixerConfig.maxRenderedVoices` below `maxVoices` to virtualize lower-ranked sounds. Zero or a value equal to `maxVoices` leaves all voices eligible. With a smaller budget, the worker selects at most that many voices at each render boundary. Higher priority wins, followed by larger target channel gain, then older play order. Paused voices, silent targets without a ramp and streams without enough data for the first frame do not consume a render slot.

The worker reuses a selection while eligibility and ranking are stable. It checks selected voices for cancellation on every range and refreshes stream readiness, including the extra sample needed for fractional playback. A change in readiness forces a new selection. Pitch-only or routing changes can reuse the current ranking. A voice fading to silence releases its render slot at the next range after its ramp ends.

A `Virtual` voice advances through loops, playback-speed changes and gain ramps without contributing samples. When promoted it resumes from the current cursor. A virtual one-shot can reach `Stopped` without ever becoming audible. Virtual streams retain their decoder lanes and consume available source frames, so their refill and I/O costs remain. A starved stream holds its position and ramps until data arrives.

```cpp
Expected<void, AudioError> StartGameAudio(mut AudioStream stream){
    AudioMixerConfig config;
    config.maxVoices = 64u;
    config.maxRenderedVoices = 24u;
    config.memoryBudgetBytes = AudioStreamRequiredMixerBytes(config);
    return stream.start(config);
}

Expected<AudioVoiceHandle, AudioError> PlayImpact(mut AudioMixer mixer, const AudioClip clip, const u64 impactGroup){
    AudioVoiceParams params;
    params.priority = 140u;
    params.group = impactGroup;
    params.maxInstances = 4u;
    params.overflow = AudioVoiceOverflow::ReplaceOldest;
    return mixer.play(clip, params);
}
```

For direct mixer groups, allocate a nonzero ID once with `AllocateServiceIdentity()` and share it across the related starts. Use the same cap and policy for all group members. An event with an authored limit supplies the group itself. Use `mixer.setPriority(handle, value)` to adjust an active play. Subsequent play requests see the new priority as soon as the command is accepted. Render selection uses it at the next block.

Call `mixer.stats()` on the control thread for counts of `scheduled`, `pending`, `playing`, `paused` and `virtualized` voices. `timelineEntries` counts outstanding playback windows and timed controls. The counters are assembled from individual voice snapshots and may span a render boundary. `replacements` counts successful displacements since startup or reset. Reusing a retiring slot leaves that count unchanged. Treat the handle index as opaque. It can refer to a staging slot during and after replacement.

## Sample-accurate scheduling

Use `mixer.sampleClock()` to schedule work in **output frames**. Each frame carries one stereo pair at 48 kHz. A delay of 480 frames is 10 ms regardless of source sample rate or pitch. `startFrame` and seek positions remain **source frames**.

Read the mixer clock once to synchronize several starts. It reports the first output frame the worker has yet to claim. On a live device it can lead the published stream clock and the sound at the speakers. Allow time for the control thread to submit all commands, especially when opening streams. Each call reports its own admission result.

### Schedule a playback window

Set `AudioVoiceParams.startTime` to the absolute first frame and `stopTime` to the first excluded frame. Zero selects an immediate start or no timed stop, respectively. The same parameters work with `play`, `playStream` and `AudioSystem.playEvent`. A finite window stops a looping voice automatically.

This ADHD example plays a clip for half a second. It reserves two blocks of lead time, pauses for 50 ms and finishes at the original deadline.

```cpp
Expected<AudioVoiceHandle, AudioError> ScheduleCue(mut AudioMixer mixer, const AudioClip clip){
    AudioVoiceParams params;
    params.looping = true;
    params.startTime = mixer.sampleClock() + 2ul * s_AudioBlockFrames;
    params.stopTime = params.startTime + 24000ul;
    const auto voice = mixer.play(clip, params);
    if(!voice.has_value())
        return MakeUnexpected(voice.error());

    auto scheduled = mixer.pauseAt(voice.value(), params.startTime + 9600ul);
    if(scheduled.has_value())
        scheduled = mixer.resumeAt(voice.value(), params.startTime + 12000ul);
    if(!scheduled.has_value()){
        const auto cancelled = mixer.cancel(voice.value());
        if(!cancelled.has_value())
            return MakeUnexpected(cancelled.error());
        return MakeUnexpected(scheduled.error());
    }
    return voice.value();
}
```

An accepted future play holds a logical voice, its clip or decoder lane, and any event instance limit. It needs available capacity and cannot steal an active sound in advance. An immediate higher-priority play can displace the reservation. A scheduled voice consumes no render slot and holds its source cursor and automation until its start. Spatial updates before onset use the latest position.

Keep calling `serviceStreams` to fill scheduled streams. A late buffer holds the cursor while the output clock continues. Pauses, seeks and starvation never extend an absolute stop deadline. A stream may expire silently if its data never arrives. Bus effects can continue to produce tails after a source stops.

### Time controls and cancellation

| Operation | Effect at output frame `time` |
|---|---|
| `pauseAt(handle, time)`, `resumeAt(handle, time)` | Hold or release the voice cursor. An early resume cannot bypass a future start. |
| `seekAt(handle, sourceFrame, time)` | Seek to a validated frame. A stream must already be open. An unbuffered seek may require a refill. |
| `stopAt(handle, time)` | End the voice before mixing that frame. |
| `setBusGainAt(bus, gain, time)`, `setBusMutedAt(bus, muted, time)` | Change the fader or mute at that frame. Snapshot multipliers still apply. |

Submit times in any order. Actions with the same timestamp run in submission order. The renderer consumes new commands at a block boundary and splits the block at scheduled frames. It recomputes the render budget for each span. A late start or control takes effect at the next available boundary. An expired or reversed playback window is rejected. Already buffered audio stays intact.

Use `cancel(handle)` for a single voice even when the command queue is full. Retirement discards that generation's remaining actions. `clearTimeline()` queues a mixer-wide clear. It cancels waiting starts and discards future controls, including timed stops on playing voices. Current playback continues. A renderer reset clears the timeline, invalidates handles and returns the clock to zero.

### Schedule scene emitters

```text
entity asset;
audio_emitter_component engine;
engine.event = "project/audio/engine";
engine.delay_frames = 4800;
engine.duration_frames = 24000;
engine.looping = 1;
asset.components = [engine];
```

Both fields accept nonnegative integers and default to zero. `delay_frames` is relative to the first audio tick for each play. `duration_frames` runs from the requested start, with zero allowing natural completion or looping. `emitter.playAt(outputFrame)` restarts the emitter at an absolute frame, overriding its delay for that play. `emitter.play()` uses the authored delay. The system captures one clock value per tick and preserves the requested window across retries. A missed window does not consume the next event variant.

### Timeline storage

The first timed request lazily reserves a separate `core/audio/timeline` persistent arena. To preallocate, call `mixer.prepareTimeline(config)` after startup. `AudioTimelineConfig` defaults to 256 entries and a 16 KiB ceiling. The capacity range is 1 to 4096. Use `AudioMixerRequiredTimelineBytes(config)` in ADHD or `AudioMixer::RequiredTimelineBytes(config)` in C++ to size the budget.

A playback window takes one command and one timeline entry, including both endpoints. A future control also takes one of each. The worker reuses the window entry for the stop and releases it when the last action runs or the voice retires. A start without a timed stop releases its entry at onset. Reset retains the arena for reuse. Stopping the renderer releases it. Untimed playback requires no timeline allocation.

## Control a voice

`play(clip)` uses the defaults below. `play(clip, params)` selects initial values. Keep the returned handle to change an individual voice.

| Parameter | Default | Behavior |
|---|---:|---|
| `volume` | 1 | Linear gain from 0 to 1. Muting still advances the cursor. |
| `pan` | 0 | In 2D, linear balance from −1 (left) to +1 (right). Center passes stereo through and sends mono to both channels at full gain. |
| `pitch` | 1 | Positive, finite playback speed multiplier. Doubling speed also doubles pitch. |
| `startFrame` | 0 | Initial source frame, strictly below `clip.frameCount()`. |
| `startTime` | 0 | Absolute output frame for a [scheduled start](#sample-accurate-scheduling). Zero starts at the next render boundary. |
| `stopTime` | 0 | Exclusive output-frame deadline. Zero disables timed stopping. |
| `bus` | 0 | Destination bus. The ID must be less than `busCount`. |
| `looping` | false | Wraps to the beginning of the clip, including fractional positions across the seam. |
| `paused` | false | Starts with the source cursor held at `startFrame`. |
| `priority` | `s_AudioInheritPriority` | Inherit the event default or use 128 for a direct clip. Explicit values range from 0 to 255. |
| `group` | 0 | Shared identity for direct plays with a concurrency limit. |
| `maxInstances` | 0 | Set this and `group` together to enable an instance limit. |
| `overflow` | `Reject` | Use `ReplaceOldest` or `ReplaceQuietest` to allow [replacement within a group](#priority-and-replacement). |
| `spatial` | disabled | Optional [point-source mix](#spatial-playback) applied on top of volume, pan and pitch. |

Call `pause(handle)`, `resume(handle)`, `stop(handle)`, `seek(handle, sourceFrame)`, `setVolume(handle, value)`, `setPan(handle, value)`, `setPitch(handle, ratio)`, `setSpatial(handle, mix)`, `setLooping(handle, enabled)` or `setBus(handle, bus)` on the mixer. Check each result. Commands take effect in FIFO order at the next render boundary. Already queued output remains unchanged. A paused voice keeps its slot. Stopping a voice frees the slot once the renderer processes the command. For ownership teardown, `cancel(handle)` marks the voice for retirement at the next block independently of the command queue. Further commands on that voice are rejected.

`snapshot(handle)` returns a coherent state and the whole source frame at the next playback position. A future voice starts `Scheduled`. At onset it can be `Pending` until its first render or refill. Voices may move between `Playing`, `Virtual` and `Paused` before reaching `Stopped`. Natural completion reports the clip length. A stopped snapshot remains readable until slot reuse, reset or shutdown. Every play receives a unique generation. Stale or foreign handles cannot control another voice.

The mixer uses a single-producer, single-consumer command queue. Submit commands, inspect snapshots and collect completed clips on the thread that called `start`. Stage requests from other threads on that thread. The worker takes a bounded snapshot of pending commands once per block. Mixing, control dispatch on the worker and output reads require no allocation, destruction of clip storage, task submission or lock acquisition.

| Error | How to handle it |
|---|---|
| `InvalidSchedule` | Use a stop frame after the requested start and the mixer clock. |
| `InvalidTimelineConfig` | Choose a timeline capacity from 1 to 4096. |
| `TimelineBudgetExceeded` | Use the required timeline byte count or reduce capacity. |
| `TimelineFull` | Wait for actions to run or cancel unused reservations before retrying. |
| `InvalidSeek` | Choose a source frame within the clip. |
| `StreamNotReady` | Wait for the decoder to open or supply `startFrame` on play. |
| `DecodeFailed` | Check that the compressed bitstream is intact and supported. |
| `InvalidStreamingConfig` | Check the stream pool capacities. |
| `StreamingBudgetExceeded` | Increase the separate streaming budget or reduce the ring count or length. |
| `StreamLimitReached` | Wait for a voice to stop and its outstanding read to finish. |
| `InvalidStream` | Use a valid path, a configured source or an uncollected streaming handle. |
| `StreamReadFailed` | Check the mounted volume and the requested byte range. |
| `StreamTaskRejected` | Check scheduler availability and retry service on the control thread. |
| `VoiceLimitReached` | The hard limit is full and no lower-priority voice can be displaced. Wait for a voice to finish. |
| `InstanceLimitReached` | The group has reached its cap and its policy protects the current voices. Drop this trigger or issue a new one later. |
| `CommandQueueFull` | Retry after the next block. The rejected command consumes no slot and changes no playback state. |
| `InvalidMusic` | Verify the track, meter, layer lengths, and section references. |
| `TransitionPending` | Wait for the current music transition to finish or explicitly stop the player. |
| `InvalidGainBatch` | Check target gains, stop flags and batch size against the timeline and command capacities. |
| `InvalidEvent` | Check that the event reference resolves to a valid cooked event. |
| `InvalidParameter` | Use a bound parameter name and a finite value in [0, 1]. |
| `InvalidSnapshot` | Check bus uniqueness, levels and the snapshot asset type. |
| `SnapshotPending` | Wait for the renderer to consume the pending snapshot or teardown request. |
| `InvalidVoiceParameters` | Check the parameter ranges, initial frame, pose and combined playback speed. |
| `InvalidBus` | Use a bus ID below `busCount`. |
| `InvalidDspGraph` | Check for duplicate or cyclic routes and out-of-range gains, insert settings or limiter parameters. |
| `DspCapacityExceeded` | Reduce sends, inserts or delay history, or start with larger capacities. |
| `GraphPending` | One graph is already queued. Retry after the worker activates it. |
| `InvalidVoice` | The handle belongs to another play or the target can no longer accept commands. |
| `WrongThread` | Send the request from the owning control thread. |
| `NotRunning` | Start the renderer, stream or device before using the mixer. |

## Route and process audio

Every mixer has `busCount` fixed bus IDs. Bus 0 (`s_AudioMasterBus`) is the master. The other buses initially feed the master at unity gain. An emitter can target any configured bus before a graph is installed. Set `AudioVoiceParams.bus` for manual playback or `bus` in emitter metadata.

Call `mixer.setGraph(graph)` on the control thread. The mixer borrows the descriptor spans only during this call. It validates the routes, orders sources before their destinations, prepares the processors and queues the compiled plan. A rejected graph leaves playback unchanged.

This ADHD example filters bus 1 and sends a quieter copy to a fully wet reverb on bus 2. The limiter goes after the master gain. All three processors fit the default mixer budget.

```cpp
#include <impl/audio/filter.adhd>
#include <impl/audio/reverb.adhd>
#include <impl/audio/limiter.adhd>

Expected<void, AudioError> ConfigureRoom(mut AudioMixer mixer){
    Array<AudioBusDesc, 1u> buses;
    buses[0u].bus = 1u;
    buses[0u].gain = 0.8f;

    Array<AudioBusSend, 1u> sends;
    sends[0u].source = 1u;
    sends[0u].destination = 2u;
    sends[0u].gain = 0.25f;

    Array<AudioEffectDesc, 3u> effects;
    AudioFilterParams filter;
    filter.cutoffHz = 8000.0f;
    effects[0u].bus = 1u;
    effects[0u].set<AudioLowPass>(filter);

    AudioReverbParams room;
    room.feedback = 0.65f;
    effects[1u].bus = 2u;
    effects[1u].set<AudioReverb>(room);

    AudioLimiterParams limiter;
    limiter.ceiling = 0.95f;
    effects[2u].postFader = true;
    effects[2u].set<AudioLimiter>(limiter);

    AudioDspGraph graph;
    graph.buses = Span<AudioBusDesc>(buses);
    graph.sends = Span<AudioBusSend>(sends);
    graph.effects = Span<AudioEffectDesc>(effects);
    return mixer.setGraph(graph);
}
```

### Signal flow

1. The worker resamples each voice at its current automated speed, applies stereo balance or point-source gains, and mixes it into the assigned bus.
2. Each bus sums its voices, child buses and incoming sends. It applies the default inserts, the fader and snapshot gains, the inserts with `postFader = true`, then mute. Within each stage the processors run in declaration order. Muting silences both the parent route and sends. Cursors and effect histories keep advancing. Voices on an effect-free submix can skip sample generation while mute or zero gain silences that bus. Voices with active acoustic processing still feed their filters and room sends.
3. Each non-master bus adds its output to its `parent` and independently to each post-fader send destination, scaled by the send gain. Intermediate buses retain headroom above full scale.
4. The master runs last. Place a stereo-linked limiter at the end of its post-fader chain to reduce both channels together. A final per-channel clamp keeps samples in `[-1, 1]`.

`AudioBusDesc` overrides one bus. Omitted buses use the initial routing. The master's parent must remain 0 and the master cannot send. A destination can receive from many sources. A single source cannot route to the same destination twice, including its parent. Self routes and cycles are rejected. Bus and send gains are linear from 0 to 4.

Use `setBus(handle, bus)`, `setBusGain(bus, gain)` and `setBusMuted(bus, muted)` for live changes. All controls share the playback queue. They apply at block boundaries without a ramp. A graph replacement keeps voice positions and bus IDs, restores the faders and mutes from the new description and starts with empty effect histories. For example, a gain command submitted after a graph overrides that graph's gain. A gain command submitted before it is superseded. An empty graph restores the initial mix.

### Built-in effects

Set the destination `bus` on each `AudioEffectDesc`. Calling `set<Processor>(settings)` captures the settings by value. `bypass` skips construction, processing and history allocation. Bypassed descriptors still count toward `effectCapacity`. A bus continues to process silence after a voice finishes so tails can outlive clips.

| ADHD source | Processor and settings | Parameters | History in stereo frames |
|---|---|---|---:|
| [filter.adhd](../impl/audio/filter.adhd) | `AudioLowPass` or `AudioHighPass` with `AudioFilterParams` | First-order filter with independent channel state. `cutoffHz` ranges from 1 Hz up to, but excluding, 24 kHz. | 0 |
| [delay.adhd](../impl/audio/delay.adhd) | `AudioDelay` with `AudioDelayParams` | `delayFrames` is a positive integer at the output rate. | `delayFrames` |
| [reverb.adhd](../impl/audio/reverb.adhd) | `AudioReverb` with `AudioReverbParams` | Four unequal delay lines with an orthogonal feedback matrix. Increasing `damping` from 0 to 1 smooths the feedback. | 1,804 |
| [limiter.adhd](../impl/audio/limiter.adhd) | `AudioLimiter` with `AudioLimiterParams` | The louder channel sets the gain for both channels. `ceiling` is a linear peak in `(0, 1]`. | 0 |

The filters, delay and reverb accept `wet` from 0 for dry to 1 for fully processed. Delay and reverb accept `feedback` from 0 to 0.99. The limiter attacks immediately, adds no lookahead latency and releases exponentially toward unity. `releaseMs` is its time constant from 0 to 10,000 ms, default 50 ms. Zero releases immediately.

### Write a project effect

Add a normal `.adhd` file to your project's `nwb_target_adhd_sources` and link `nwb_audio`. Implement `IAudioEffect` and use the class as the type argument to `set`. The class can live entirely in the project. This example feeds a fraction of each channel into the other.

```cpp
class Crossfeed : IAudioEffect{
    private f32 m_amount;


    public Crossfeed(const f32 amount){ this.m_amount = amount; }

    public Expected<u32, AudioError> prepare()override{
        if(!IsFinite(VectorSingle(this.m_amount)) || this.m_amount < 0.0f || this.m_amount > 1.0f)
            return MakeUnexpected(AudioError::InvalidDspGraph);
        return 0u;
    }

    public void process(mut Span<f32> samples, mut AudioEffectHistory history)override{
        const VectorSingle amount = VectorSingle(this.m_amount);
        for(usize i = 0u; i < samples.size(); i += s_AudioChannels){
            const VectorSingle pair = VectorSingle(samples[i], samples[i + 1u], 0.0f, 0.0f);
            const VectorSingle mixed = VectorMultiplyAdd(VectorSingle(pair.yxwz), amount, pair);
            samples[i] = mixed.x;
            samples[i + 1u] = mixed.y;
        }
    }
}

Expected<void, AudioError> ConfigureMonitor(mut AudioMixer mixer){
    Array<AudioEffectDesc, 1u> effects;
    effects[0u].set<Crossfeed>(0.25f);
    AudioDspGraph graph;
    graph.effects = Span<AudioEffectDesc>(effects);
    return mixer.setGraph(graph);
}
```

The same descriptor accepts `set<MyProcessor>()` for a default constructor or a small settings class such as `set<AudioDelay>(delay)`. Each processor has a 128-byte slot with 16-byte alignment, including its virtual table pointer and fields. Its constructor must be non-throwing. Use self-contained, trivially copyable settings that fit the descriptor's 128-byte capture. Copy values into the processor. Never retain references to settings, caller buffers or the history view.

| Method | Thread and contract |
|---|---|
| `prepare()` | Optional. The control thread validates settings and computes coefficients. Return the number of individual `f32` history samples needed, or an error to reject the graph. The default is zero. |
| `reset()` | Optional. Runs on the control thread after successful preparation and on offline reset. Rewind cursors and clear local state. History starts empty automatically. |
| `canSkipSilence() const` | Optional. The default is `false`. Return `true` only when zero input would produce silence and skipping it preserves all future output. Pending echoes, release envelopes and autonomous generators must continue processing. The worker can skip an untouched bus when all its inserts agree. |
| `process(samples, history)` | Required. Runs in place on the rendering thread with 1 to 256 interleaved stereo frames. Process the entire span, including short blocks. No allocation, locks, waits, task submission, logging or I/O. Clang checks the inherited nonblocking contract where supported. |

Use `history.size()`, `history.read(index)` and `history.write(index, value)` for state larger than the processor slot. Indexing is local to the insert. Unwritten or out-of-range reads return zero and out-of-range writes are ignored. `readFour(index)` and `writeFour(index, values)` transfer four consecutive samples as a `VectorSingle`. The full group must fit in the history. An out-of-range group reads as four zeros or leaves the history untouched. Within a valid group each unwritten sample reads as zero. Processors on the same bus see the preceding processor's output with nonfinite samples silenced. The control thread destroys retired instances when it reuses their plan, resets the renderer or shuts down.

## Profiling and diagnostics

Call `mixer.enableDiagnostics()` on the control thread. It allocates `core/audio/diagnostics` once, with a default ceiling of 16 KiB. Use `AudioMixerRequiredDiagnosticsBytes()` in ADHD or `AudioMixer::RequiredDiagnosticsBytes()` in C++ for the exact reservation. Pass a byte budget to the enable call to enforce your own limit. The audio thread publishes complete readings through three fixed buffers. The control thread reads the most recent completed block and can skip intermediate reports.

```cpp
Expected<AudioBusMeter, AudioError> ReadMasterMeter(mut AudioMixer mixer){
    const auto report = mixer.diagnostics();
    if(!report.has_value())
        return MakeUnexpected(report.error());
    return report.value().meter(s_AudioMasterBus);
}
```

Check `report.measuredFrames` before using the first reading. `resetDiagnostics()` starts a new measurement session without changing any playback. `disableDiagnostics()` turns off metering and retains the reservation until shutdown. Re-enabling starts with empty meters. Renderer reset clears the readings.

### Reading a bus

`report.meter(bus)` validates the bus index. Levels are linear full-scale amplitudes, measured after effects, fades and mute, before routing to parents or clamping the master. A silent bus contributes zero for every frame. Time boundaries inside a block contribute to the same reading.

| Reading | Interpretation |
|---|---|
| `peakLeft`, `peakRight` | Maximum absolute sample on each channel during the latest block |
| `rmsLeft`, `rmsRight` | Root mean square of the latest block |
| `heldLeft`, `heldRight` | Maximum peaks since the start of the session |
| `integratedRmsLeft`, `integratedRmsRight` | RMS over all measured frames, weighted by frame count |
| `overFrames` | Count of stereo frames with either channel above 1 in magnitude. On the master these frames require clamping. On other buses they may still be attenuated downstream. |

### Finding dropouts

* `firstFrame`, `measuredFrames`, `blockFrames` and `blocks` describe the measurement interval. `commands` and `peakCommands` track total commands and the largest batch consumed in one render block. `peakTimeline` records peak scheduled occupancy. `lateActions` counts nonzero timestamps received after their target.
* `voices` returns live mixer statistics. `queuedCommands`, `commandOverflows` and `timelineOverflows` are sampled on the control thread when reading the report. Overflows count rejected submissions. Increasing a pool can help if the corresponding counter rises.
* `starvedFrames` sums missing decoded audio across active stream voices. `streamErrors` counts voices retired because a stream failed. Inspect `mixer.streamSnapshot(handle)` before collection to identify a failing decoder. Check the refill schedule and stream buffer size if starvation rises.
* `audio.outputStats()` is available on `AudioRuntime` and `AudioStream` independently of mixer metering. The counters restart with the stream. `writtenFrames` counts rendered frames, `consumedFrames` counts frames read by an output consumer and `discardedFrames` counts frames drained by the silent clock during an outage. `queuedFrames` counts the remaining buffered frames. `underruns` counts reads that needed silence and `underrunFrames` counts the frames padded.
* `refills`, `busyNs`, `lastRefillNs` and `peakRefillNs` measure worker refills, including the initial priming operation. One refill can render several blocks. `missedDeadlines` counts refills that took longer than the duration of their rendered frames. The worker measures elapsed wall time around rendering. Scheduling delays before a refill can still cause an underrun even when the processing times look healthy.

### Measure CPU time per block

Build the opt-in benchmark from the repository root on Linux x64. Run all cases or pass a single case name.

```bash
python -m launcher build nwb_audio_benchmark --config fin
__exec/linux/x64/full/fin/audio_benchmark
__exec/linux/x64/full/fin/audio_benchmark stream441
```

Each JSON line gives the case name, a checksum of the first 41 warmup blocks, the number of blocks per timed sample and the median nanoseconds per 256-frame stereo block. The benchmark doubles the batch size until a batch takes at least 12 ms, then times nine batches at that size.

Compare builds on the same machine with the same configuration. Alternate the executables and check matching cases for equal warmup checksums before comparing medians.

* `mono`, `stereo`, `spatial`, `silent`, `upsample` and `downsample` mix 64 looping voices. `muted` advances 64 voices at 44.1 kHz on a muted submix. `tiny` and `shortLoop` exercise frequent wraps. `idle`, `single` and `dense` use zero, one and 512 voices respectively. `ramp`, `envelope` and `pitch` include submitting controls for all 64 voices each block.
* `stream`, `streamMono` and `stream441` include synchronous refills of eight in-memory decoder rings. These cases measure mixing and refill CPU time without disk access or a device. Their 4,093-frame loops fit in a 4,099-frame ring. `streamLong` uses a 2,048-frame ring so the decoder must keep supplying fresh frames. `mixedStreams` combines eight streams with 504 resident voices and a 32-voice render budget.
* `sparse` keeps four voices in a 4,096-voice mixer. `collect` adds collection each block. `fragmented` keeps the last four slots occupied after the other voices finish. `churn` starts and collects 32 short sounds per block. `burst` fills the mixer with 4,096 one-frame sounds per block. `limited` selects 32 of 512 voices.
* `ramp441` retargets gain and pan over the first 64 frames of each output block using 44.1 kHz sources. `shortPitch` retargets all 64 voices over 17 frames. `limitedPitch` changes the pitch of 512 voices with 32 render slots. `streamPitch` changes eight 44.1 kHz streams with one render slot. These exercise pitch automation before and after a ramp ends, including virtual voices.
* `snapshot` fades all 32 active buses over a block. `timeline` splits each block at 63 bus automation points. `buses`, `meters`, `acoustic` and the individual effects exercise routing, diagnostics and processing. `limiter` drives gain reduction while `limiterQuiet` stays below the ceiling. `idleReverb` leaves a prepared reverb on a bus with no input.

Use live output statistics to check device underruns, scheduling and refill deadlines.

## Offline rendering

This C++ example renders two simultaneous plays of a clip with independent gains and cursors. Pass a stereo output span with an even number of samples.

```cpp
#include <core/audio/renderer.h>

Expected<void, NWB::Core::AudioError::Enum> RenderPair(const NWB::Core::AudioClip& clip, Span<f32> output){
    NWB::Core::AudioRenderer renderer;
    if(const auto started = renderer.start(); !started)
        return MakeUnexpected(started.error());

    NWB::Core::AudioVoiceParams params;
    params.pan = -1.0f;
    if(const auto left = renderer.mixer().play(clip, params); !left)
        return MakeUnexpected(left.error());

    params.pan = 1.0f;
    params.pitch = 0.5f;
    params.volume = 0.5f;
    if(const auto right = renderer.mixer().play(clip, params); !right)
        return MakeUnexpected(right.error());
    return renderer.render(output);
}
```

Call `start()` before rendering. A render before startup or after `stop()` returns `NotRunning` without modifying the destination. Keep the renderer alive across calls to continue playback. An empty span consumes no commands. An odd sample count returns `IncompleteFrame` without changing the destination or advancing playback. `reset()` clears pending commands and voices, invalidates handles and rewinds the mixer clock. It discards a pending graph and clears filter, delay, reverb and limiter history. It retains the allocation, the active graph and fader settings. Serialize offline rendering, reset and shutdown.

Resident clips and streams share a SIMD mixer. When a short resident clip would wrap repeatedly within one block, the worker builds a bounded window of repeated samples on its stack. The playback cursor still wraps at the original clip length. Streamed voices only read published frames.

The mixer uses a fixed-point source cursor. When the source cursor stays on whole frames, the mixer can read samples directly. Fractional playback uses linear interpolation. One source frame spans `48000 × 65536` units. Each output frame advances by the nearest integer to `sourceRate × pitch × doppler × 65536`. The Doppler multiplier is 1 for 2D playback. The unrounded step must be at least 1 and below 2⁶⁴. Non-looping playback holds the last sample until its frame ends. A looping voice interpolates from the final frame back to the first. The resampled output enters the assigned bus at 48 kHz.

## Memory and ownership

| `AudioMixerConfig` field | Default | Limit |
|---|---:|---|
| `maxVoices` | 64 | 1 to 4,096 logical voices |
| `maxRenderedVoices` | 0 | 0 to `maxVoices`. Zero disables the render limit. |
| `commandCapacity` | 256 | 1 to 65,536 |
| `busCount` | 8 | 1 to 32, including the master |
| `sendCapacity` | 16 | 0 to 128 |
| `effectCapacity` | 8 | 0 to 64 |
| `delayFrameCapacity` | 2,048 | 0 to 2,880,000 stereo frames shared by all processors |
| `memoryBudgetBytes` | 64 KiB | Per-mixer ceiling including arena overhead and padding |

The control thread creates one `Alloc::PersistentArena` named `core/audio/mixer` at startup. It reserves the configured voice pool including ramp state, snapshot levels, clip references, command queue, two compiled plans, a block buffer per non-master bus and a shared delay pool. The inactive plan can be compiled while the worker renders the active plan. The worker switches plans at a block boundary. Each plan has its own bit per history sample to track which values are valid. The control thread clears these bits when preparing a plan, so the worker can reuse the same sample storage immediately.

The command queue uses 32 bytes per entry. Up to eight additional slots, bounded by `commandCapacity`, keep displaced clips alive until the worker consumes the replacement command. These slots never raise `maxVoices`. A burst that exhausts the staging space returns `CommandQueueFull` and can retry after a block. A smaller render budget also reserves a fixed heap of 16-bit voice indices for selection. No ranking or replacement storage is allocated during mixing.

The control thread tracks retained sources and stream slots in two bitsets. The render thread tracks live voices in a third. They share one arena reservation, with one 64-bit word per set for each group of up to 64 slots including replacements. Refills visit only stream slots. The worker mixes in ascending slot order even after reuse.

The worker publishes the retirement count and the most recently stopped slot. With no retirements to collect, the control thread skips the scan. It can reclaim a single finished voice directly, and checks the retained slots when several voices finish, a retirement is in progress or a slot was reused.

Each non-master bus needs 2 KiB of sample storage. The history pool costs eight bytes per stereo frame plus two validity bitmaps rounded up to whole 64-bit words. Each processor requests individual samples, so the total request must fit twice the frame capacity. A 250 ms delay and one reverb need `12000 + 1804` frames. Set `delayFrameCapacity` to at least that sum and recalculate the budget. For a master-only mixer without inserts, set `busCount` to 1 and the send, effect and delay capacities to zero.

Live playback also reserves a 64-byte-aligned output ring holding 1,024 frames (8 KiB). Offline playback omits the ring. Miniaudio device allocations use the separate `core/audio/device` global arena. PCM storage is tracked under `core/audio/clip` outside the mixer budget.

Query `AudioRenderer::RequiredMixerBytes(config)` for offline rendering or `AudioStream::RequiredMixerBytes(config)` for live output. Both return zero for invalid capacities. Startup reports `InvalidMixerConfig` for those values or `MixerBudgetExceeded` for insufficient memory before opening the device or launching a worker. This ADHD example sets the live budget to the requirement for a larger pool.

```cpp
Expected<void, AudioError> StartAudio(mut RuntimeContext runtime){
    AudioMixerConfig config;
    config.maxVoices = 128u;
    config.commandCapacity = 512u;
    config.memoryBudgetBytes = AudioStreamRequiredMixerBytes(config);
    return runtime.audio.startWithRecovery(config);
}
```

The worker marks a completed voice as stopped after its last sample access. The control thread releases the retained clip on collection, slot reuse, reset or shutdown. `Frame` collects finished voices automatically when it owns the control thread. For standalone playback or an independent control thread, call `mixer().collectFinished()` periodically to release unused references. It also reclaims stopped stream slots and returns the total number collected. Rendered samples in the output ring remain valid after collection.

## Output devices and recovery

The scene subsystem uses `startWithRecovery()`. A client can launch and keep playing with no audio output. Use `start()` when startup requires a working output. Both calls reject invalid mixer settings and insufficient memory. Make explicit device requests from the control thread.

Check `active()` before submitting audio commands. It stays true while the runtime recovers or is suspended. Check `running()` for device playback. A silent client can have an active mixer while `running()` is false.

| Event | Playback behavior |
| --- | --- |
| No output at startup or the last output disappears | The mixer advances silently in `Recovering`. The device worker retries automatically. |
| First output connects | Playback starts on the selected endpoint if available, otherwise the system default. |
| The system default changes | The default route follows it. An available explicit selection stays selected. |
| A selected output disappears | The runtime keeps the preference and uses the system default when available. |
| The selected output returns | The runtime switches back automatically, even when the fallback is still playing. |
| An unrelated output connects | Playback stays on its current route unless the system changes the default. |
| The application calls `suspendDevice()` | Playback stays suspended through device changes until `resumeDevice()`. |

### Choose an output

Call `refreshDevices()` to scan playback devices. It returns the number of entries. Read `deviceInfo(index)` for an owned copy containing the endpoint ID, the system-default flag and a display name. Keep that copy alive while using its `name()` view. The same endpoint keeps its ID across refreshes while present. IDs are local to this runtime and expire at shutdown. Pass 0 to `selectDevice` to follow the system default.

```cpp
Expected<void, AudioError> ChooseOutput(mut AudioRuntime audio, const u32 index){
    const auto count = audio.refreshDevices();
    if(!count.has_value())
        return MakeUnexpected(count.error());
    const auto endpoint = audio.deviceInfo(index);
    if(!endpoint.has_value())
        return MakeUnexpected(endpoint.error());
    return audio.selectDevice(endpoint.value().id);
}
```

Selecting before startup or while suspended stores a preference. A live switch opens the candidate in silence and gives it the output ring only after the old callbacks have stopped. A failed explicit switch leaves the working output and preference in place. For exclusive devices that cannot open concurrently, call `suspendDevice()`, select, then `resumeDevice()`. Selecting 0 during fallback clears the old preference.

Read `deviceStatus()` for the state, last error, requested and active route IDs, failure, recovery and reroute counts. During playback a nonzero `requestedDevice` and an `activeDevice` of 0 mean that the system default is serving as the fallback. The runtime recognizes a returning preference by its backend and native endpoint ID. Refresh the device list before presenting a new choice to the user.

### Handle interruption

A device worker owns the live backend. It checks for stopped or stalled playback, reacts to route notifications and scans for endpoint changes every half second during playback. Failed reopen attempts back off from 250 ms to four seconds. `Frame` calls `serviceDevice()` to collect an outage report once per loss. Automatic recovery continues independently of frame updates. Explicit requests such as `selectDevice()` and `reopenDevice()` wait for their result.

While there is no output, the mixing thread wakes at the next block deadline and drains the ring according to elapsed time. Voice cursors, effects, fades and scheduled actions continue. When the graph has no inserts and diagnostics are off, the worker skips sample generation for voices without acoustic processing. Short sounds can finish while disconnected. Buffered outage audio is cleared before playback resumes. Keep servicing streamed sources and collecting finished voices as usual.

Use `suspendDevice()` to pause deliberately. It releases the device and retains the mixer, voices, stream lanes and effects. The worker fills any complete blocks freed by the last callback and stops the render clock before the call returns. The worker waits without polling until resume or shutdown. A failed resume returns to silent recovery. `resumeDevice()` tries the selected endpoint and then the default. `reopenDevice()` explicitly closes and reopens the current route.

## Timing and shutdown

The 64-bit `sampleClock()` counts rendered stereo frames. Each live block spans 256 frames, about 5.33 ms. The worker primes four blocks before playback, then checks for released space every 2 ms while a device or custom consumer reads the ring. Queued samples can lead device consumption by up to 21.33 ms. The device and OS add their own latency.

The miniaudio callback copies ready frames, publishes the read position and fills any shortfall with silence. `outputStats().underrunFrames` counts missing frames separately. A custom output consumer can use `AudioStream::read()`, which returns the number of frames copied before silence padding. Only one consumer may read at a time. An overlapping caller receives `ConcurrentRead`.

Call `runtime.audio.stop()` to close the device. Repeated stops are safe. Use the device controls above to retain playback through a disconnection. The stream prevents new reads and waits for its worker and any active read before releasing the arena. Complete any external reads before restarting or destroying the stream. Starting again clears the stream counters, queued commands and voice handles. Frame cleanup and runtime destruction also stop playback.

## Verification

On Linux x64, run the focused tests from the repository root. The [integration registrations](../tests/integration/assets_audio/CMakeLists.txt) select the pipeline binaries and volume probe for the active build.

```bash
python3 -m launcher build nwb_pipeline nwb_audio_tool nwb_audio_tests nwb_ecs_audio_tests nwb_assets_audio_tests nwb_audio_volume_probe nwb_audio_device_smoke --config dbg
ctest --preset linux-clang-dbg -R '^nwb_(audio_(tests|device_smoke|device_recovery|pipeline_integration|tool_integration)|(ecs|assets)_audio_tests)$' --output-on-failure
```

The unit suites and the pipeline integration test need no device. They check graph validation, block-boundary changes, effect impulse responses, limiter gain, pool sizing, independent project processors, emitter routing, listener orientation, distance, Doppler and gain ramps. The integration test cooks and packs a scene, streams WAV-derived PCM through a two-frame buffer, then switches to resident playback. It checks byte preservation and compares two simultaneous streamed plays with resident playback for FLAC, Vorbis and Opus across loops and seeks. It checks whole-clip reads and stereo output through a project-defined crossfeed processor, then compares streamed and resident point-source playback using two world transforms. The timeline tests cover exact start and stop frames, equal-time ordering, queue pressure, prebuffering and cancellation. The scene also tests timed event playback, event dependencies, round-robin selection, linked parameter ramps, listener snapshot fades and priority overrides. Voice management tests cover queue saturation, virtual cursor advancement, in-flight decoder handoffs and full-pool rendering. Streaming tests exercise stalled reads, cancellation, short reads, ring wrap, resampling, starvation recovery and exact budgets. The default smoke test routes a looping PCM clip through a low-pass filter and a post-fader limiter with the master muted. It stops the voice, reopens the default device and skips when no device is available. The audible invocation requires a playback device and plays the clip for about a second.

```bash
NWB_AUDIO_SMOKE_TONE=1 ctest --preset linux-clang-dbg -R '^nwb_audio_device_smoke$' --output-on-failure
```

On Linux, `nwb_audio_device_recovery` runs its own PipeWire session inside a temporary runtime directory with policy-only WirePlumber. It tests startup without a server and with zero outputs, individual device removal and return, default changes, preference restoration, suspension and server loss. It checks the actual output stream destination with automatic stream migration disabled. Run it with `ctest --preset linux-clang-dbg -R '^nwb_audio_device_recovery$' --output-on-failure`. It skips if the PipeWire server, PulseAudio clients, `dbus-run-session` or WirePlumber profile support is unavailable.

For a silent switch test with two available playback endpoints, set `NWB_AUDIO_SMOKE_SWITCH=1` and run `audio_device_smoke`. The test uses both endpoints and then the default. Run `AudioDevice.DeviceChanges*` with `NWB_AUDIO_SMOKE_RECOVERY=1` to check recovery by interrupting and restoring a test audio server within 15 seconds. Run `AudioDevice.RecoverableStartup*` with `NWB_AUDIO_SMOKE_STARTUP=1` to start without a device and make one available within ten seconds. Use a private audio server for these outage checks. Keep `NWB_AUDIO_SMOKE_TONE` unset.
