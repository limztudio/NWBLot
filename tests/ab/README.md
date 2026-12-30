# A/B workflows

Choose the workflow by the question you need to answer. Run the command from the repository root, using `python3` on Linux.

| Question | Launcher command | What makes the result useful |
| --- | --- | --- |
| Did a change affect the image? | [`python -m launcher renderer-baseline <profile>`](renderer_baseline/README.md) | The candidate and reference use the same scene, capture mode and validation settings. |
| Did moving shadow work change frame cost? | [`python -m launcher async-shadow-m4`](async_shadow_m4/README.md) | A distinct compute-only queue runs the async work. Compare the graphics critical path and inspect the pixel comparison. |
| Does lighting history survive a mode change? | [`python -m launcher frame-lagged-async-lighting`](frame_lagged_async_lighting/README.md) | The log contains the accepted bootstrap, history, current-frame and reactivation transitions in order. |
| What does transparent shadow work cost? | [`python -m launcher hardware-shadow-boundary`](hardware_shadow_boundary/README.md) | The two runs use the intended hardware routes. Their material classes deliberately differ. |

For image or timing failures in a single build, start with the [smoke tests](../README.md#interpret-a-smoke-result). For CPU scene preparation, use the [gathering benchmark](../smoke/RENDERER_GATHER_BENCHMARK.md).

The directory-level `launch.py` is a router, not a workflow. Do not add an A/B script that needs manual source edits, hard-coded build paths, or a platform shell. Keep raw captures, logs, timing tables, diff images, and result summaries under `.cozter/out/ab-results/`.
