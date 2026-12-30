# Dependency Inversion Exceptions

Follow the dependency from the contract to the implementation. [Core graphics](../core/graphics) defines runtime requirements. The [shader asset module](../impl/assets_shader/README.md) admits compiled stages. The [renderer](../impl/ecs_render/material) consumes the material contract, and [Testbed](../CoolStuff/Testbed/shaders) supplies its own surface and lighting code.

## Accepted Shape

Project-owned assets may implement an engine-defined runtime contract without being treated as dependency inversion.

Test asset trees and their test-only code must remain under `tests/`. These dependency-inversion exceptions do not permit test-related code or assets in production directories; follow `.helper/standard.md` section 20.

Project material + BXDF policy is project-owned. Do not move a project's material shader stages (the surface/geometry mesh + pixel shaders), material shader includes (the surface material interface + color helpers), per-material BXDF lighting models, or material metadata selectors into `impl/assets` or any `engine/...` virtual asset path. Each project or test asset tree that needs materials must own its own project-local material interface, such as Testbed's `shaders/surface.adhd`, its surface stages and helpers, and its per-material BXDF lighting models (e.g. `shaders/lambert_bxdf.adhd`). Pass the directory as a shader root and select the authored `[bxdf("nickname")]` through the material `bxdf` field. (Note: "BXDF" means only the deferred lighting shading model; the G-buffer-writing surface/geometry pipeline is "surface"/"material", not "bxdf".)

This includes project material/shader assets, such as the surface/geometry shader stages + the per-material BXDF lighting models under a project asset tree, being referenced by project material metadata and consumed by the engine through typed asset references, virtual asset paths, or declared shader-stage contracts.

It also includes engine render-pass shaders consuming a declared project shader hook, such as deferred lighting consuming the cook-generated BXDF dispatch assembled from project-owned implementations.

The ownership direction is:

```text
engine/runtime defines contract or shader hook
project asset implements contract or hook
project metadata selects asset, or shader metadata declares the project include root
engine/runtime consumes selected asset through asset APIs or declared shader hook
```

That shape is allowed because the engine depends on the abstract asset/material contract, not on project code or project-specific implementation details.

## Asset Payload Ownership

Shader asset binary payload helpers, including SPIR-V bytecode payload validation, are owned by the shader asset implementation domain at [`impl/assets_shader/types.adhd`](../impl/assets_shader/types.adhd).

Runtime SPIR-V entry-point parsing is owned by [`core/graphics/spirv_entry_point.h`](../core/graphics/spirv_entry_point.h) because it maps SPIR-V execution models to engine `ShaderType` values for runtime shader setup. Do not move shader payload helpers into `core/graphics` only because runtime parsing also needs SPIR-V constants, and do not make core graphics depend on `impl/assets_shader` for runtime parsing.

Concrete shader assets reuse that neutral parser at their admission boundary to validate the exact entry point and physical stage. `IShader`, concrete stage types, their codecs, and shared payload encoding remain owned by `impl/assets_shader`; archive roles do not change physical asset types or justify provider-specific consumer includes.

## Disallowed Shapes

Do not use this exception to justify these shapes:

- Core modules including or linking implementation/project modules.
- Compatibility aliases in `core/*` that expose implementation ECS types.
- Engine default assets owning project-specific material/BXDF policy (the engine ships no default BXDF; every material declares its own).
- Material/surface shader stages, material includes, material interfaces, per-material BXDF lighting models, or material metadata selectors placed under `impl/assets` or referenced as `engine/...`.
- Project-specific shader or material implementations placed under engine shader/asset directories (`impl/ecs_render/`, `impl/assets_graphics/`, or `impl/assets/`) only because an engine path needs a default.
- Engine shaders depending on arbitrary project shader internals instead of a narrow declared hook.
- Hardcoded engine lookups of one project asset when the project should provide metadata or typed `AssetRef<T>` selection.
- Moving shader asset binary payload ownership into `core/graphics` solely to share SPIR-V validation details with Vulkan runtime code.

## Enforcement

Dependency shapes matching the accepted contract above are valid architecture and must stay in place; shapes listed under `Disallowed Shapes` are dependency inversions to fix.
