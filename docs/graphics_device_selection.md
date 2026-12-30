# Graphics device selection

The selected Vulkan backend uses installed Vulkan drivers for both hardware and CPU rendering. Software fallback does not install or bundle an ICD, emulate missing Vulkan features, or change graphics providers.

## Automatic and explicit selection

With `DeviceCreationParameters::adapterIndex == -1` and automatic hardware ray tracing enabled, the backend prefers compatible GPUs with Vulkan inline ray queries and acceleration structures. Within each group it prefers a discrete GPU, then the first other non-CPU device. With hardware ray tracing disabled it applies the same device-type preference without considering ray queries. A CPU device is the last fallback for both headless and windowed devices.

Every candidate must satisfy the same required extensions, mandatory features, and graphics/compute queue requirements. Windowed candidates must also provide presentation support and the requested swapchain capabilities. An incompatible hardware candidate does not prevent a compatible software candidate from being selected. An explicitly requested adapter index restricts selection to that adapter; it is never silently replaced with another device.

Selecting a CPU device emits an informational startup message identifying it and explaining that rendering runs on the CPU. Missing or incompatible drivers fail initialization with diagnostics. Software rendering can be substantially slower. Optional capabilities depend on device support and backend policy. The backend disables `VK_EXT_mesh_shader` on CPU devices.

## Trace the selection decision

1. [Adapter discovery](../core/graphics/vulkan/context/backend_context_adapter.cpp) enumerates candidates. Record the adapter name and driver chosen at startup.
2. [Capability checks](../core/graphics/vulkan/context/backend_context_capabilities.cpp) determine which features the device can provide. Check presentation support against the actual window surface.
3. [Optional feature policy](../core/graphics/vulkan/device/optional_device_feature_policy.cpp) and runtime options determine the usable rendering paths. Software ray traversal can run on a hardware GPU. Selecting a CPU Vulkan device changes the device that runs the entire workload.

For a capture failure, also check [swap-chain and readback support](../core/graphics/vulkan/context/backend_context_surface.cpp). A device that can present an image may still be unable to copy the backbuffer for a test.

## Descriptor storage

Resource and sampler descriptor buffers start with bounded working-size reservations. Before the first heap allocation, the backend checks the actual descriptor-set sizes returned by the driver, including alignment and the binding for the acceleration-structure address table. A larger driver representation can increase the initial reservation without reducing the configured descriptor capacity.

The acceleration-structure set contains one read-only storage buffer. Each live handle indexes a pair of 32-bit words that hold the device address of its top-level acceleration structure. The GPU converts those words directly into a ray-query operand. This supports multiple scene handles in one shader without dynamically indexing an array of acceleration-structure descriptors. The heap keeps each address stable until all uses of that slot retire.

Rebuild the graphics volume with the matching compiler and asset tools when updating an installation. The loader checks the shader archive identifier `NWBSDX2` before pipeline creation and rejects incompatible volumes.

Reservations obey checked 32-bit offsets, per-type descriptor ranges and address spaces, and the combined descriptor address-space limit. Growth is allowed only before either segment has published an allocation in the current manager generation. Subsequent allocations retain stable buffer addresses; freeing blocks does not permit relocation. A failed startup replacement invalidates the manager rather than exposing partially initialized storage.

## Verification

Build and run the ordinary selected-backend UI smoke tests:

```sh
python3 -m launcher build nwb_ui_layer_smoke nwb_logserver --arch x64 --config dbg
ctest --test-dir __cmake/build/linux-clang-x64 -C dbg \
  -R '^nwb_ui_layer_(framebuffer|window)_smoke$' --output-on-failure
```

On Linux, use an X11 display or Xvfb and set `VK_DRIVER_FILES` to an installed compatible software ICD manifest to exercise CPU-only initialization. These tests retain the normal loader, global descriptor heap, shaders, rendering, pixel assertions, native input and validation checks. Verify the startup log identifies the software fallback and that the tests pass rather than skip.

`nwb_avboit_depth_warp_probe_smoke` additionally exercises descriptor writes and compute dispatch with full readback and sentinel validation. Build `nwb_avboit_depth_warp_probe_smoke` and run its CTest under the same driver environment.

Hardware-preference qualification requires a machine with compatible hardware and software ICDs visible together. Confirm hardware remains selected with either ICD enumeration order. To exercise fallback from incompatible hardware, leave the software ICD visible while using hardware that fails the required capability checks. No required capability should be disabled to make a candidate pass.
