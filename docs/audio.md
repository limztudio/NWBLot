# Audio

Link `nwb_audio` for the C++ APIs in `core/audio/`. The core ADHD prelude exposes the same types. Output is 48 kHz interleaved stereo `f32`. A frame contains one left sample and one right sample.

| Type | Responsibility |
|---|---|
| `AudioClip` | Owns immutable mono or stereo PCM. Copies share the same sample storage. |
| `AudioMixer` | Accepts playback commands and publishes voice snapshots. Access it through `mixer()` on a renderer, stream or runtime. |
| `AudioRenderer` | Renders into a caller-owned span. Offline use needs no device, worker or game loop. |
| `AudioStream` | Runs the renderer on an NWBLot thread and feeds one output consumer from a ring buffer. |
| `AudioRuntime` | Owns the playback device. `Frame::audio()` and `RuntimeContext::audio` refer to the same instance. |

## Play a clip

Creating a frame leaves playback closed. Call `runtime.audio.start()` once on the frame thread and check the result. The initial output is silent. The following ADHD example copies a mono buffer into a clip and plays it on a running device.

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

## Control a voice

`play(clip)` uses the defaults below. `play(clip, params)` selects initial values. Keep the returned handle to change an individual voice.

| Parameter | Default | Behavior |
|---|---:|---|
| `volume` | 1 | Linear gain from 0 to 1. Muting still advances the cursor. |
| `pan` | 0 | Linear balance from −1 (left) to +1 (right). Center passes stereo through and sends mono to both channels at full gain. |
| `pitch` | 1 | Positive, finite playback speed multiplier. Doubling speed also doubles pitch. |
| `startFrame` | 0 | Initial source frame, strictly below `clip.frameCount()`. |
| `looping` | false | Wraps to the beginning of the clip, including fractional positions across the seam. |
| `paused` | false | Starts with the source cursor held at `startFrame`. |

Call `pause(handle)`, `resume(handle)`, `stop(handle)`, `setVolume(handle, value)`, `setPan(handle, value)`, `setPitch(handle, ratio)` or `setLooping(handle, enabled)` on the mixer. Check each result. Commands take effect in FIFO order at the next render boundary. Already queued output remains unchanged. A paused voice keeps its slot. Stopping a voice frees the slot once the renderer processes the command.

`snapshot(handle)` returns a coherent state and the whole source frame at the next playback position. The state transitions from `Pending` to `Playing` or `Paused`, then to `Stopped`. Natural completion reports the clip length. A stopped snapshot remains readable until slot reuse, reset or shutdown. Every play receives a unique generation. Stale or foreign handles cannot control another voice.

The mixer uses a single-producer, single-consumer command queue. Submit commands, inspect snapshots and collect completed clips on the thread that called `start`. Stage requests from other threads on that thread. The worker takes a bounded snapshot of pending commands once per block. Mixing, control dispatch on the worker and output reads require no allocation, destruction of clip storage, task submission or lock acquisition.

| Error | How to handle it |
|---|---|
| `VoiceLimitReached` | All slots are reserved. Wait for a voice to finish or request a stop and let the renderer process it. |
| `CommandQueueFull` | Retry after the next block. The rejected command consumes no slot and changes no playback state. |
| `InvalidVoiceParameters` | Check the parameter ranges and initial frame. |
| `InvalidVoice` | The handle belongs to another play or the target can no longer accept commands. |
| `WrongThread` | Send the request from the owning control thread. |
| `NotRunning` | Start the renderer, stream or device before using the mixer. |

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

Keep the renderer alive across calls to continue playback. An empty span consumes no commands. An odd sample count returns `IncompleteFrame` without changing the destination or advancing playback. `reset()` clears pending commands and voices, invalidates handles and rewinds the sample clock and oscillator. It retains the mixer allocation and the selected test tone. Serialize offline rendering, reset and shutdown.

Normal-speed PCM at the output rate can mix directly in stereo pairs. Other rates and pitches use linear interpolation with an integer cursor. One source frame spans `48000 × 65536` units. Each output frame advances by the nearest integer to `sourceRate × pitch × 65536`. The unrounded step must be at least 1 and below 2⁶⁴. Non-looping playback holds the last sample until its frame ends. A looping voice interpolates from the final frame back to the first. The mixer sums all voices and the diagnostic tone before clamping each channel to `[-1, 1]`.

For a diagnostic sine wave, `setTestTone(frequencyHz, amplitude)` accepts a finite frequency strictly between 0 and 24,000 Hz and a finite amplitude from 0 to 1. Zero amplitude mutes the oscillator while preserving phase progression. An offline renderer can render the tone alone without calling `start()` or reserving an arena.

## Memory and ownership

| `AudioMixerConfig` field | Default | Limit |
|---|---:|---|
| `maxVoices` | 64 | 1 to 4,096 |
| `commandCapacity` | 256 | 1 to 65,536 |
| `memoryBudgetBytes` | 64 KiB | Per-mixer ceiling including arena overhead and padding |

The control thread creates one `Alloc::PersistentArena` named `core/audio/mixer` at startup. It reserves only the space required by the configured voice pool, clip references and command queue. Live playback also reserves a 64-byte-aligned output ring holding 1,024 frames (8 KiB). Offline playback omits the ring. Miniaudio device allocations use the separate `core/audio/device` global arena. PCM storage is tracked under `core/audio/clip` outside the mixer budget.

Query `AudioRenderer::RequiredMixerBytes(config)` for offline rendering or `AudioStream::RequiredMixerBytes(config)` for live output. Both return zero for invalid capacities. Startup reports `InvalidMixerConfig` for those values or `MixerBudgetExceeded` for insufficient memory before opening the device or launching a worker. This ADHD example sets the live budget to the requirement for a larger pool.

```cpp
Expected<void, AudioError> StartAudio(mut RuntimeContext runtime){
    AudioMixerConfig config;
    config.maxVoices = 128u;
    config.commandCapacity = 512u;
    config.memoryBudgetBytes = AudioStreamRequiredMixerBytes(config);
    return runtime.audio.start(config);
}
```

The worker marks a completed voice as stopped after its last sample access. The control thread releases the retained clip on collection, slot reuse, reset or shutdown. `Frame` collects finished voices automatically when it owns the control thread. For standalone playback or an independent control thread, call `mixer().collectFinished()` periodically to release unused references. It returns the number collected. Rendered samples in the output ring remain valid after collection.

## Timing and shutdown

The 64-bit `sampleClock()` counts rendered stereo frames. Each live block spans 256 frames, about 5.33 ms. The worker primes four blocks before playback, then checks for released space every 2 ms. Queued samples can lead device consumption by up to 21.33 ms. The device and OS add their own latency.

The miniaudio callback copies ready frames, publishes the read position and fills any shortfall with silence. `underrunFrames()` counts missing frames separately. A custom output consumer can use `AudioStream::read()`, which returns the number of frames copied before silence padding. Only one consumer may read at a time. An overlapping caller receives `ConcurrentRead`.

Call `runtime.audio.stop()` to close the device. Repeated stops are safe. Stop before reopening a disconnected device. The stream prevents new reads and waits for its worker and any active read before releasing the arena. Complete any external reads before restarting or destroying the stream. Starting again clears both counters, the oscillator phase, queued commands and voice handles. Frame cleanup and runtime destruction also stop playback.

## Verification

On Linux x64, run the focused tests from the repository root.

```bash
python -m launcher build nwb_audio_tests nwb_audio_device_smoke --config dbg
ctest --preset linux-clang-dbg -R '^nwb_audio_(tests|device_smoke)$' --output-on-failure
```

The unit suite needs no device. The smoke test plays a muted looping PCM clip, stops the voice and reopens the default device. It skips when no device is available. To hear the test clip for about a second, opt in for that invocation.

```bash
NWB_AUDIO_SMOKE_TONE=1 ctest --preset linux-clang-dbg -R '^nwb_audio_device_smoke$' --output-on-failure
```
