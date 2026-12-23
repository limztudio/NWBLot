# Audio

Link `nwb_audio` for the C++ APIs in `core/audio/`. The core ADHD prelude exports the same types. All three use interleaved stereo `f32` at 48,000 frames per second. A frame contains one left sample and one right sample.

| Type | Owner and use |
| --- | --- |
| `Core::AudioRenderer` | A single caller renders directly into a writable span. Offline rendering needs no device, thread or game loop. |
| `Core::AudioStream` | An NWBLot worker runs the renderer and feeds a single output consumer through a bounded ring buffer. |
| `Core::AudioRuntime` | The control thread owns playback device startup and shutdown. `Frame::audio()` and `RuntimeContext::audio` refer to the same instance. |

## Device playback

Creating a frame leaves the device closed. Start it explicitly from the control thread. The initial output is silence unless the caller sets a test tone. This ADHD example starts a quiet 440 Hz sine wave.

```cpp
Expected<void, AudioError> StartTone(mut RuntimeContext runtime){
    const auto tone = runtime.audio.setTestTone(440.0f, 0.05f);
    if(!tone.has_value())
        return MakeUnexpected(tone.error());
    return runtime.audio.start();
}
```

Call `runtime.audio.setTestTone(440.0f, 0.0f)` to mute and check its result. Setting a tone publishes the frequency and linear amplitude together. The renderer samples the pair at the next render boundary. Frequency must be finite and strictly between 0 and 24,000 Hz. Amplitude must be finite and between 0 and 1 inclusive. A rejected pair leaves the previous tone intact. Phase continues while muted.

Use `runtime.audio.stop()` to close the device. The runtime waits for callbacks to finish before joining the processing thread. Repeated stops are safe. Frame cleanup and runtime destruction also stop playback. Serialize device lifetime operations and `running()` checks on the control thread. Starting twice returns `AlreadyRunning`. If the device becomes unavailable during playback, stop before reopening it. A machine without an output device can still render offline.

## Mixer memory

Each live stream owns a dedicated `Alloc::PersistentArena` named `core/audio/mixer`. Before starting the worker, the control thread allocates the 64-byte-aligned stereo ring once. It holds 1,024 frames (8 KiB of samples). Refills and device reads reuse that storage. The device and miniaudio allocation callbacks use a separate `Alloc::GlobalArena` named `core/audio/device`, so backend allocations stay outside the mixer budget.

`AudioMixerConfig::memoryBudgetBytes` sets the per-stream ceiling. Calling `start()` uses a 64 KiB ceiling. The stream reserves only what it needs, including arena metadata and alignment padding. Query that amount with `NWB::Core::AudioStream::RequiredMixerBytes()` in C++ or `AudioStreamRequiredMixerBytes()` in ADHD. Both the runtime and a standalone stream accept the same configuration.

This ADHD example sets the budget to the current requirement.

```cpp
Expected<void, AudioError> StartAudio(mut RuntimeContext runtime){
    AudioMixerConfig config;
    config.memoryBudgetBytes = AudioStreamRequiredMixerBytes();
    return runtime.audio.start(config);
}
```

An insufficient budget returns `MixerBudgetExceeded` before opening a device or starting a worker. The caller can retry with a larger budget. `stop()` prevents new reads and waits for the worker and any active read to finish before releasing the arena. Offline renderers use the caller's output memory and reserve no mixer arena.

## Offline rendering

Include `<core/audio/renderer.h>`. This C++ example renders 10 ms into caller-owned storage.

```cpp
Expected<void, NWB::Core::AudioError::Enum> RenderTone(Span<f32> output){
    NWB::Core::AudioRenderer renderer;
    if(const auto tone = renderer.setTestTone(440.0f, 0.05f); !tone)
        return MakeUnexpected(tone.error());
    return renderer.render(output);
}

Array<f32, 480u * NWB::Core::s_AudioChannels> samples;
const auto result = RenderTone(samples);
```

Keep the renderer alive across calls for a continuous signal. Empty spans are valid. Odd sample counts return `IncompleteFrame` without modifying the destination or advancing time. `reset()` rewinds the oscillator and sample clock while preserving the chosen tone.

## Timing and buffering

The 64-bit `sampleClock()` counts rendered stereo frames. It advances by 256 frames per live block, about 5.33 ms of audio. The worker primes four blocks before playback, then checks for released space every 2 ms and renders as many complete blocks as fit. Only the owner signals its stop semaphore. This queues up to 1,024 frames, about 21.33 ms, ahead of device consumption. Device and OS buffers add their own latency. The render clock can therefore lead the sound heard at the speakers.

The miniaudio callback copies ready frames and publishes its read position with an atomic store. It never calls the renderer, submits CPU tasks or waits for the producer. If the device asks for more frames than are ready, the callback fills the remainder with silence. `underrunFrames()` counts those missing frames separately from the render clock. Starting the stream again resets both counters and the oscillator phase.

For a custom output consumer, include `<core/audio/stream.h>`. Call `start()` before the first `read()`. Give one consumer exclusive access to `read()`, which returns the number of frames copied before silence padding. Overlapping reads return `ConcurrentRead` to the second caller. The consumer can observe `NotRunning` during shutdown. Finish all reads before restarting or destroying the stream.

## Verification

On Linux x64, run the focused tests from the repository root.

```bash
python -m launcher build nwb_audio_tests nwb_audio_device_smoke --config dbg
ctest --preset linux-clang-dbg -R '^nwb_audio_(tests|device_smoke)$' --output-on-failure
```

The renderer, block fill, stream read and playback callback carry the Clang nonblocking attribute on supported compilers. These functions serve as check boundaries in RealtimeSanitizer builds.

The unit suite uses no audio device. The smoke test opens the default playback device, verifies independent progress and reopens it after shutdown. It runs silently and skips when no device is available. To hear a short test tone, opt in for that invocation.

```bash
NWB_AUDIO_SMOKE_TONE=1 ctest --preset linux-clang-dbg -R '^nwb_audio_device_smoke$' --output-on-failure
```
