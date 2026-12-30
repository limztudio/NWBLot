# Model metadata

A model names its objects locally and binds them to assets through typed references. See [the model cooker](cook/model.adhd) and [the runtime system](../ecs_model/system.adhd) for the two stages of resolution.

| Collection | Required binding | Optional fields and constraints |
| --- | --- | --- |
| `skeletons` | `skeleton` references a skeleton asset. | `transform` places the skeleton in the model. |
| `static_meshes` | `mesh` references a mesh asset. | `material`, `transform`, `parent_object` and `parent_joint`. A parent object names a local skeleton. A joint requires that parent and resolves against its skeleton at instantiation. |
| `skinned_meshes` | `skin` references a skin asset. `skeleton` names the local skeleton object. | `material` and `transform`. The cooker rejects a separate `mesh` field. |

The model must contain at least one object. Each local name must be unique. References to local objects use the exact canonical identity of that name. A skeleton asset path cannot select a local object. Missing targets and targets of the wrong kind fail validation.

## Follow a reference

Testbed's [ground entity](../../CoolStuff/Testbed/assets/entities/ground_plane.nwb) selects `project/meshes/ground_plane/model`. In [ground_plane.nwb](../../CoolStuff/Testbed/assets/meshes/ground_plane.nwb), `model` is a member of the asset bunch. Its static object named `plane` uses the mesh declared in the same file. The [mesh importer](../../utilities/nwb_mesh/README.md#fbx-render-asset-layouts) can also publish related assets in separate files.

For a skinned object the loader reads the mesh reference from the selected skin. The source cache uses the skin identity. Each runtime instance uses its entity as the key and retains its source skin identity.

## Transforms and runtime expansion

Every authored `transform` is a compact three-row, four-column affine matrix. Translation occupies the last column. An omitted transform supplies identity. The cooker requires 3x4 matrices and rejects 4x4 homogeneous matrices. Model, skeleton, and skin source matrices share the same finite-value and dimensional validation.

Runtime model objects retain their local identities and typed asset references through cooking and serialization, and the internal `MDL2` payload stores only the Skin reference on skinned objects. If model loading or expansion fails, `ModelSystem` clears the spawned runtime objects and resets the runtime state; a later synchronization can retry.

Use the [metadata and model cases](../../tests/integration/assets_graphics/assets_graphics_metadata_and_model_cases.adhd) to check an object map before diagnosing a rendering failure.
