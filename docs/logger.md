# Logger

Use `python -m launcher testbed --with-profile` to start the log server with Testbed.
To run the server independently, use the repository launcher.

```console
python -m launcher run nwb_logserver --config dbg -- --logport 7117
```

The server listens on IPv4 loopback. Linux displays messages in the console and stops on
SIGINT or SIGTERM. Windows displays a log window. Ctrl+C copies its rows to the clipboard.
Both write a timestamped log next to the executable. On shutdown the server stops accepting
requests, finishes accepted crash uploads, drains the display queue and closes the file.

## Logging from a program

The core logger interface and registration guard live in
[core/common](../core/common/logger_registration.h). The [loader](../loader/main.cpp)
chooses a client before the project runs. Use the usual ADHD logging calls in project code.

| Component | Responsibility |
| --- | --- |
| [Standalone client](../logger/client/standalone.adhd) | Writes formatted messages to a per-launch file and stdout or stderr. |
| [HTTP client](../logger/client/module.adhd) | Alternates queued messages and telemetry, retries temporary failures and reports rejected payloads. |
| [Message codec](../logger/common/message_payload_codec.adhd) | Checks the level, native text width, payload length and trailing terminator. |
| [HTTP service](../logger/server/http_handler.adhd) | Handles readiness, admission, upload limits and responses. |
| [Telemetry](../logger/telemetry/ingest.adhd) | Preserves the raw stream and publishes decoded reports. |
| [Crash worker](../logger/server/crash_ingest_worker.adhd) | Processes completed archives independently of HTTP callbacks. |

The server loads `.namesym` sidecars beside its executable at startup. Restart it after
updating those files. [Allocation and telemetry](allocation_perf_telemetry.md) describes how
to collect them.

## Check startup and delivery separately

The [launcher](../launcher/README.md#profiling-and-specialized-workflows) passes a readiness token and a loopback notification port to the profiling server. It checks the token returned by `GET /ready` on the reported port before starting the application. A port that accepts connections may belong to another process.

For a missing report, follow the [HTTP client](../logger/client/http_log_transport.adhd) to the server's upload response, then check the report directory. A telemetry upload can succeed before decoding finishes. For an allocation report, match the binary identity and source using the [memory guide](allocation_perf_telemetry.md).

## HTTP behavior

| Endpoint | Input and limit |
| --- | --- |
| `GET /ready` | Returns the configured readiness token when one was supplied. |
| `POST /` | A native [log message](../logger/common/message_payload_codec.adhd) up to 1 MiB including its header and terminator. |
| `POST /telemetry` | A binary telemetry stream up to 64 MiB. |
| `POST /crash` | A crash archive up to 128 MiB. When `--crash-upload-token` is set, supply the matching bearer token. |

An accepted telemetry stream is saved under `telemetry/raw/` before decoding. Valid streams
produce JSON and timing CSV files under `telemetry/reports/`, plus DOT output for frame graphs.
A failed decode leaves the original stream available for inspection.

The server streams crash uploads into `crashes/inbox/` and removes incomplete uploads on
disconnect. A successful HTTP response confirms that the server queued the archive. The
worker extracts valid packages into `crashes/packages/`, writes `server_symbolication.txt`
and retains the original archives under `crashes/raw/`. Rejected archives go to
`crashes/invalid/`. Set `--crash-symbol-store` to select a symbol directory. The
`--crash-retain-packages`, `--crash-retain-raw` and `--crash-retain-invalid` limits default
to 256, 256 and 64 respectively. Zero disables pruning for that category.

## Compiler startup

The public ADHD compiler and standalone command-line tools use the same ADHD logger.
CMake builds `nwb_adhd_bootstrap` first from the compiler driver and a minimal stderr sink.
It compiles `nwb_logcommon` and `nwb_logstandalone`, which lets `nwb_adhd_compiler` link the
standalone logger. That compiler builds the remaining ADHD modules. A normal build handles
these steps automatically, including when the asset pipeline is disabled.

Application code under [logger/](../logger/) is written in ADHD. The client uses the
[curl bridge](../3rd_parties/curl/adhd/curl.adhd) and the server uses
[libmicrohttpd](../3rd_parties/libmicrohttpd/adhd/loopback_http.adhd). Crash analysis uses
[Radeon GPU Detective](../3rd_parties/radeon_gpu_detective/adhd/rgd.adhd) and
[Aftermath](../3rd_parties/aftermath/adhd/aftermath_decoder.adhd) where available.
A Git LFS pointer alone leaves Aftermath disabled. On supported x64 systems,
run `git lfs pull origin --include="3rd_parties/aftermath/**"` and rebuild to enable the decoder.
The [Windows desktop list](../logger/server/windows/list_window.h) and
[Windows symbol lookup](../core/crash/windows_symbols.h) provide the native platform handles. The [application entry template](../utilities/cli/application_entry.cpp.in)
adapts the native command line for the [server entry point](../logger/server/main.adhd).
