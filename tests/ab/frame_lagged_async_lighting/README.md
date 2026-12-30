# Frame-lagged async-lighting smoke

This is an opt-in target-hardware check for the one-frame-lagged async-lighting path through the selected graphics backend. It requires a visible native window and a GPU with a dedicated compute-only queue; the Graphics queue route exits with code `77` (skip), not a passing async result.

From the repository root, use the build-aware launcher:

```text
python -m launcher frame-lagged-async-lighting
```

The launcher configures the required test targets, builds the smoke executable and cooked runtime assets, and starts GPU validation by default outside `fin` (e.g., `dbg` or `opt`). For a Final run, use `python -m launcher frame-lagged-async-lighting --config fin --no-gpu-validation`; the `fin` loader rejects `--gpudbg`. To pass a lifecycle-runner option, place it after `--`, for example `python -m launcher frame-lagged-async-lighting -- --transition-timeout 30`.

## Verify the transitions

The [runner](run.py) starts with lagged lighting enabled and checks [accepted GPU submissions](lifecycle_evidence.py) in this order.

| Step | Expected evidence |
| --- | --- |
| Start | A bootstrap submission initializes the history. |
| Continue | Active history supplies the lighting inputs. |
| Press F1 | The renderer accepts the current-frame path. |
| Press F1 again | A second bootstrap precedes a fresh active-history submission. |

A key press by itself cannot establish that the graph changed. The runner rejects validation errors, recovery failures and missing or rejected history captures. Use `--transition-timeout` for the wait on each transition. For an independent measurement of the shadow queue, use [async-shadow M4](../async_shadow_m4/README.md).
