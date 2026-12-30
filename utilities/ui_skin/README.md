# UI skin generator

The utility owns `launch.py` and is discovered as `ui-skin` by the repository launcher.
Run it from the repository root to regenerate the default artwork and atlas metadata:

```powershell
python -m launcher ui-skin --help
python -m launcher ui-skin
```

The default output directory is `impl/assets/ui/skins/default`. Use `--directory` to select another output directory:

```powershell
python -m launcher ui-skin -- --directory "path/to/skin"
```

## Check a replacement directory

`--directory` chooses where the generator writes files. The [generator](generate_default.py) writes `engine/ui/skins/default/texture` into `atlas.nwb` even when the destination changes. For a project skin at `assets/ui/skins/blue/`, set `asset.texture` to `"project/ui/skins/blue/texture"` after generation. Keep `texture.nwb` and `texture.tex` together. Check the [skin contract](../../impl/assets_ui_skin/README.md) before selecting `project/ui/skins/blue/atlas`.

## Convert the artwork

This Python generator writes `source.png` and `atlas.nwb`. The atlas uses current versionless `ui_skin` metadata
and `asset.toolkit_contract = "widgets";` to validate the complete stock widget region set. Authors do not maintain
schema or revision numbers. To convert the generated artwork into the runtime texture
with automatic converter configuration and compilation, use the native utility launcher:

```powershell
python -m launcher tex-conv --config opt --working-directory . -- impl/assets/ui/skins/default/source.png --output impl/assets/ui/skins/default/texture --force
```

The converter's `--force` option replaces the existing texture pair. The generated intermediate `source.png` is omitted
from the repository and is not required at runtime. The [default skin guide](../../impl/assets/ui/skins/default/README.md)
describes the asset contract, named regions, and replacement skins.

If a converter is already built, the generator can invoke it during generation with `--tex-conv`:

```powershell
python -m launcher tex-conv --build-only --arch arm64 --config dbg
python -m launcher ui-skin -- --tex-conv __exec/windows/arm64/full/fin/tex_conv.exe
```

Native utility tools execute from `fin` (`dbg`/`opt`/`fin` build utilities as `fin`); select the matching path for another
platform, architecture, or domain. The generator's options are shown by `python -m launcher ui-skin --help`.
Native build options belong to `tex-conv`; the Python generator accepts `--directory` and `--tex-conv`.

## Publish the files

The generator stages its outputs and restores earlier files if publication fails. It reports the recovery directory if
rollback cannot complete. Publication across multiple files is not atomic against process crashes or concurrent readers
or writers. On POSIX, existing owner, group, and mode bits are copied to replacements; publication fails if they cannot
be set. ACLs and extended attributes are not preserved by this generator.

To exercise the publication and rollback paths without replacing the shipped files, run `ctest --preset linux-clang-dbg -R '^nwb_ui_skin_publication_unit$' --output-on-failure` in a configured Linux test build.
