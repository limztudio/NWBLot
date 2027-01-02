# Repository launcher

Run project builds and applications from the repository root with `python -m launcher` (`python3` on Linux).
The launcher selects the matching configuration preset, configures when necessary, and builds the requested targets and dependencies.
All configuration and compilation commands can use this entry point. Use CTest to execute the registered suites after building;
[the test guide](../tests/README.md) describes test selection and execution.

## Choose a command

Use `python -m launcher profiles` to list the commands discovered in this checkout. `python -m launcher smoke --profiles` lists the scenes exposed by the smoke launcher. CTest has its own registrations. Use `ctest --list-presets` and `ctest --preset linux-clang-dbg -N` to inspect a configured Linux debug tree.

To prepare Testbed without opening a window, run the following command.

```powershell
python -m launcher testbed --build-only --config opt
```

Build one or more executable, library, or aggregate targets:

```powershell
python -m launcher build testbed --config opt
python -m launcher build nwb_graphics_backend nwb_global_tests --config dbg
python -m launcher build all --config opt
```

Build and run a project, or use the generic executable-target command:

```powershell
python -m launcher testbed --config opt
python -m launcher run testbed --config opt
```

Project and native utility shortcuts retain their own `launch.py` files. Their `--build-only` option stops after building;
it does not resolve an executable, start the application, or start a profiling server.
With `--with-profile`, a build-only project invocation also prepares the profiling dependencies for a later run.

## Select the build tree

- `--config dbg`, `opt`, `fin`, or `tooldbg` selects the build configuration. With the checked-in `Ninja Multi-Config` presets and launcher, pipeline and utility tools build and run as `fin` under `dbg`, `opt`, and `fin`. `tooldbg` compiles everything with `dbg` options strictly for debugging pipeline/utility tools and should not be used otherwise.
- `--arch arm64` or `x64` selects the target architecture; Windows defaults to the native host architecture.
- `--platform windows` or `linux` selects the build platform; the default is the host platform.
- `--domain engine`, `testbed`, `full`, or `namesym` selects a build variant; `full` is the default. The `namesym` variant enables the name-symbol build mode.
- `--configure-preset <name>` selects an explicit preset from `CMakePresets.json`.
- `--jobs 8` controls parallel build work.
- `--configure always` refreshes configuration; `--configure never` fails if configuration is required.
- `-D KEY=VALUE` supplies a configuration setting and triggers configuration.
- `--dry-run` prints the planned commands without configuring, building, or launching anything.

The selected configuration defines `NWB_DEBUG` for `dbg`/`tooldbg`, `NWB_OPTIMIZE` for `opt`, or `NWB_FINAL` for `fin` directly through CMake.

Configuration names are exactly lowercase `dbg`, `opt`, `fin`, and `tooldbg`. For a single-config tree, omitted or empty `CMAKE_BUILD_TYPE` defaults to `dbg`; all other nonempty values fail configuration, including `Debug`, `Release`, `OFF`, `0`, and case variants. Multi-config presets expose the same four names, with Ninja Multi-Config running pipeline and utility tools as `fin` across `dbg`, `opt`, and `fin`, while `tooldbg` builds everything with `dbg` options strictly for tool debugging. Vendor imported-library configuration mappings remain internal dependency integration. The compiler must be Clang-based; GNU-style Clang/AppleClang and clang-cl frontend paths remain supported, with the Windows/MSVC ABI and SDK required for Windows targets.

Windows hosts require Windows 10 version 1709 or newer, the documented minimum for
[IsWow64Process2](https://learn.microsoft.com/en-us/windows/win32/api/wow64apiset/nf-wow64apiset-iswow64process2). Native host detection requires that API. An unavailable API, a failed query, or an
unsupported native machine type produces an error; architecture is not guessed from the Python process or environment.
Use `--arch` to select a target explicitly. Other platforms default to `x64`.

A new custom build directory is configured from the selected preset automatically. Relative paths are resolved against the repository root:

```powershell
python -m launcher build testbed --config opt --build-dir "__cmake/build/custom project"
```

Use `--repo-root` to build another checkout with the same project/preset structure. Installation of the toolchain dependencies
listed in the [root README](../readme.md#requirements) is still required; the launcher invokes those tools internally.

## Pass paths and application options

Native applications start from their runtime output domain directory unless `--working-directory` is supplied.
For utility examples with repository-relative input or output paths, use `--working-directory .` before the application
argument separator so those paths resolve against the repository root.

Pass application arguments after `--` when running:

```powershell
python -m launcher testbed --config opt -- --gpudbg
```

`--gpudbg` enables graphics validation in `dbg`, `opt`, and `tooldbg` applications (`tooldbg` is strictly for debugging pipeline and utility tools). `fin` applications omit this option and reject
explicit requests during command-line parsing. Python capture harnesses also expose `--gpu-validation` / `--no-gpu-validation`;
use `--no-gpu-validation` with a `fin` executable. The root smoke launcher can pass the native request after `--`, as shown
above.

Build-only commands reject application arguments and contradictory `--skip-build` requests before making changes.
`--skip-build` remains available for launching existing binaries. Real launches require an executable artifact from the
selected build and configuration's CMake File API reply, unless `--executable` supplies the path explicitly. Missing target
metadata or artifacts fail before launch. Dry runs can preview the repository naming convention; `--executable-name` and
`--profile-logserver-name` only change that preview. `python -m launcher profiles` lists the discovered project and utility commands.

## Profiling and specialized workflows

A custom `--profile-logserver-executable` accepts `--readiness-token <token>` and `--readiness-notify-port <port>`.
After binding its HTTP listener, the server sends `<bound-port> <token>\n` to the launcher's loopback notification port.
The launcher then verifies that `GET /ready` on the reported port returns HTTP 200 and the exact ASCII token before
starting the application. This check identifies the startup listener.

Specialized workflows such as `pipeline`, `smoke`, and the A/B runners have their own options; use their `--help` output.
To build their CMake targets without running the workflow, use the generic `build` command. The Python `ui-skin` generator
also owns a `launch.py` entry point and is available as `python -m launcher ui-skin`; see [its guide](../utilities/ui_skin/README.md).

## Create and update a solution

Use `python -m launcher solution <path>` to create or refresh either an in-tree catalog project under `CoolStuff/<Name>` or an independent workspace outside this NWBLot checkout:

```powershell
python -m launcher solution CoolStuff/ProjectG
python -m launcher solution ../MyGame --subsystems renderer mesh physics ui --filesystem volume
```

Both modes accept relative paths. When the solution and engine live on the same drive, `nwb_solution.json`, `CMakeLists.txt`, `CMakePresets.json`, and `launch.py` store relative engine paths (`../..`, `../NWBLot`, or `deps/NWBLot`), falling back to an absolute engine path only across different drives.

- **In-tree `CoolStuff/<Name>` catalog projects** use a flat layout matching [Testbed](../CoolStuff/Testbed): `nwb_solution.json`, `CMakeLists.txt`, `launch.py`, and starter `assets/`, `logics/`, `shaders/`, and `subsystems/` directly under `CoolStuff/<Name>/`, with no separate `CMakePresets.json` or `.gitignore`. Root `CMakeLists.txt` discovers and builds them automatically when `NWB_BUILD_COOLSTUFF_PROJECTS=ON` (enabled by default for `full` and `namesym` presets), isolating each project's executable and cooked `res/` assets under `__exec/<platform>/<arch>/<domain>/<config>/<target>/`. Their `launch.py` binds automatically to `CoolStuff/launch.py` and `python -m launcher <name>`.
- **External standalone workspaces** outside NWBLot scaffold `<project-dir>/assets/project.nwb`, `<project-dir>/assets/scenes/main.nwb`, starter subsystem and shader sources, and `.gitignore` alongside managed build and launcher files (`nwb_solution.json`, `CMakeLists.txt`, `<project-dir>/CMakeLists.txt`, `CMakePresets.json`, `launch.py`), then configure CMake automatically.

On subsequent runs, `python -m launcher solution <path>` refreshes only `nwb_solution.json` and the managed CMake, preset, and `launch.py` files without overwriting or recreating starter assets, scripts, or optional `custom.cmake` hooks. Existing directories containing unmanaged project files (`CMakeLists.txt`, `CMakePresets.json`, or `launch.py`) without `nwb_solution.json` (such as `CoolStuff/Testbed`) are rejected rather than overwritten.

Available options:

- `--name <Name>` sets the CMake project name (default derived from the target directory name).
- `--target <target>` sets the executable target name (default `lower_snake_case` without the `nwb_` prefix).
- `--namespace <Ns>` sets the C++ namespace passed to `nwb_target_adhd_sources`.
- `--filesystem <name>` selects the runtime and gatherer filesystem backend (defaults to `volume`; custom packages live under `<project-dir>/fs_<name>/`, or `CoolStuff/<Name>/fs_<name>/` for catalog projects).
- `--subsystems <list...>` chooses linked engine subsystems from `renderer`, `mesh`, `skinning`, `physics`, `ui`, `particles`, `audio`, and `csg` (defaults to `renderer mesh`).
- `--window-title <Title>` sets the starter `project.nwb` window title.
- `--project-dir <dir>` chooses the project subdirectory inside an external workspace (defaults to `project`; not accepted for catalog projects, which always use a flat layout).
- Build options such as `--arch`, `--domain` (`full` or `namesym`), `--configure-preset`, `--build-dir`, `--configure` (`always` by default, `auto`, or `never`), `-D KEY=VALUE`, and `--dry-run` apply to the CMake configure step (`NWB_BUILD_COOLSTUFF_PROJECTS=ON` is set automatically for catalog projects).

For an in-tree `CoolStuff/ProjectG` catalog project, build, run, or refresh its generated files through the repository launcher, `CoolStuff/launch.py`, or `CoolStuff/ProjectG/launch.py`:

```powershell
python -m launcher projectg --config dbg
python CoolStuff/launch.py projectg --config dbg
python CoolStuff/ProjectG/launch.py --config dbg
python -m launcher projectg update
```

From an external workspace directory, build, run, or refresh CMake files using its `launch.py` or CMake presets:

```powershell
python launch.py --config dbg
python launch.py build my_game --config opt
python launch.py update
cmake --preset windows-clang-x64
```

## String-literal pooling and obfuscation

Clang's ordinary C/C++ literal pooling applies on every target; clang-cl also receives `/GF`. The default
`NWB_OBFUSCATE_STRING_LITERALS=ON` build attaches a native C++ LLVM New Pass Manager plugin (`nwb_string_literal_pass` via
`-fpass-plugin`) at compile time and one decoder (`nwb_string_literal_runtime`) per executable, shared library, or module library. Eligible
narrow, UTF-16, and UTF-32 literals share encoded records when their bytes, character width, and alignment match. The
decoder runs at high CRT/ELF constructor priority (`.init_array.101` / `.CRT$XCA00101`) to restore those records before
application static initialization; their storage then lasts for the image's lifetime. Source `constexpr StringView`
evaluation, borrowed view lifetime, and direct pointer/length access remain intact.

Building the pass plugin requires host LLVM development headers and CMake package files matching the C and C++ Clang
toolchain version. Configuration searches beside the compiler for `LLVMConfig.cmake`. On Windows it also checks
`__cmake/toolchains/clang+llvm-<version>-<host>-pc-windows-msvc/lib/cmake/llvm`. Use the Clang host architecture
(`aarch64` or `x86_64`) even when cross-compiling. You can supply the package directory explicitly.

```powershell
python -m launcher build all --config opt -D "LLVM_DIR=C:/Program Files/LLVM/lib/cmake/llvm"
```

If the Windows installer omitted the C++ development files, extract the matching `clang+llvm` archive from
[LLVM releases](https://github.com/llvm/llvm-project/releases) into `__cmake/toolchains`. Keep its top-level directory.
The pass uses `CMAKE_MSVC_RUNTIME_LIBRARY` and can build its compression dependencies from the vendored sources.

This example installs the pinned Clang 23.1.7 ARM64 SDK locally and checks the archive hash before extraction. Run the commands from the repository root.

```powershell
$tools = "__cmake/toolchains"
$sdk = "clang+llvm-23.1.7-aarch64-pc-windows-msvc"
New-Item -ItemType Directory -Force -Path $tools | Out-Null
curl.exe -fL "https://github.com/llvm/llvm-project/releases/download/llvmorg-23.1.7/$sdk.tar.xz" -o "$tools/$sdk.tar.xz"
if ((Get-FileHash "$tools/$sdk.tar.xz").Hash -ne "68c706884a3f12f1946affcb70f1b35563324a35c0a1c4b8daf1d50f2cb8fd9c") { throw "Unexpected LLVM archive" }
tar.exe -xf "$tools/$sdk.tar.xz" -C $tools
```

When `CMAKE_MSVC_RUNTIME_LIBRARY` is `MultiThreaded` and the prebuilt LLVM libraries require a newer MSVC runtime, place matching
host `libcpmt.lib`, `libcmt.lib` and `libvcruntime.lib` in `<sdk>/lib/msvc`. Only the pass links these overrides.
For the ARM64 archive above with VS 2022 14.44, the following example supplies the 14.52 static libraries.

```powershell
$sha = "54c0cfbe40939e96b7c82d0671608e04b431e3cc5e9d0bd778b8640f598ade0c"
$package = "Microsoft.VC.14.52.CRT.ARM64.Desktop.base.vsix"
curl.exe -fL "https://download.visualstudio.microsoft.com/download/pr/aad09a18-fd5d-45d3-91e5-9fc87e932d9f/$sha/$package" -o "$tools/$package"
if ((Get-FileHash "$tools/$package").Hash -ne $sha) { throw "Unexpected MSVC package" }
New-Item -ItemType Directory -Force -Path "$tools/$sdk/lib/msvc" | Out-Null
$lib = "Contents/VC/Tools/MSVC/14.52.37025/lib/arm64"
tar.exe -xf "$tools/$package" -C "$tools/$sdk/lib/msvc" --strip-components 7 "$lib/libcpmt.lib" "$lib/libcmt.lib" "$lib/libvcruntime.lib"
```

To keep ordinary pooling and disable encoding, use this option.

```powershell
python -m launcher build all --config opt -D NWB_OBFUSCATE_STRING_LITERALS=OFF
```

These are CMake cache settings, so a later build keeps the chosen value; pass `-D NWB_OBFUSCATE_STRING_LITERALS=ON` to
reenable encoding.

Pooling can reduce duplicated literal storage, while encoding adds record headers, alignment, writable pages, and one
startup pass over the records. There is no per-access decode branch or heap string allocation. Obfuscation encodes eligible
compiler literal globals; named arrays, address-significant objects, explicitly retained globals, optimized immediates, debug
data, and name-symbol data remain outside its coverage. Decoded text is readable in process memory. The pass handles COFF,
ELF, and Mach-O formats, which does not expand the repository's supported application platforms.
