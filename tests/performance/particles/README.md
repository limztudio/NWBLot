# Particle dispatch and delivery benchmark

The workload runs without a window on the selected graphics device. It uses a second world without graphics as the CPU reference. Both run the same ADHD update with identical seeds, velocities and step sizes. It does not change the project's graphics profile.

From the repository root, build and run the opt-in executable, then convert the raw samples to CSV.

```sh
python -m launcher run nwb_particle_benchmark --config fin --working-directory . -- --gtest_output=xml:__artifacts/particles/samples.xml
python tests/performance/particles/report.py __artifacts/particles/samples.xml > __artifacts/particles/summary.csv
```

The [workload](benchmark.adhd) exercises motion without events, one emission per 64 particles, and one per particle. It samples both sides of the [CPU and automatic dispatch thresholds](../../../docs/particle_system_plan.md#automatic-execution-and-event-timing). The largest workload contains 262,144 particles. Trail cases repeat each emission pattern with one, two, four, eight, sixteen and thirty-two segments to measure how the cost of retaining history changes dispatch. No draws occur during timing. After each trail run, the harness verifies the history length and samples the positions after detaching from the device. Every sample includes one request that cannot fit. A wrong live count, event count, transfer size or rejected birth count fails the run. After timing, the benchmark swaps the final message buffer and checks the delivered particle IDs in order.

Each case warms up for four steps, then records eleven. Each XML property identifies the mode, event interval (0 for motion only) and particle count. Trail properties also include the segment count. Each pipe-delimited sample records CPU particles, GPU particles, time to issue the tick, time through delivery preparation, GPU duration, timed GPU batches, wait duration, upload bytes, readback bytes and rejected births. Raw times are nanoseconds.

## Reading the CSV

The report uses medians except for the nearest-rank 95th percentile of total step time. Reported times are microseconds.

- `trail_segments` is zero for an ordinary update. Compare rows with the same particle and event counts to measure history costs.
- `host_reference_us` covers a complete step and delivery preparation without graphics.
- `issue_us` covers the world tick, including message swapping, emission and any graph recording and submission. `step_us` includes completion and message publication before the following tick. The benchmark immediately requests completion so the results include the cost of waiting without overlapping rendering.
- `gpu_us` is the device timestamp interval around the compute dispatch and any staged result copies. It stays empty for CPU steps or when timestamps are unavailable. `gpu_samples` counts valid measurements.
- `wait_us` covers joining the pending graph and resolving its writebacks. Scanning mapped event slots and posting messages contribute to `step_us` after the wait. GPU work can overlap host work. Do not add the GPU and host columns together.
- Transfer counts are logical bytes for simulation only. They exclude renderer uploads, allocation padding and explicit snapshots. Each timed GPU step uploads a single 64-byte group record. Trail history stays on the device. Sparse events still require the full event-slot range.
- Compare runs on the same adapter and driver. The [ADHD calibration workload](../../unit/ecs_graphics/dispatch/gpu_dispatch_calibration.adhd) measures general dispatch costs. An active device profile can change automatic placement.
