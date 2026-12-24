# limztudio@gmail.com

import pathlib
import shutil
import struct
import sys
import tempfile
import wave

from pipeline_cli_tests import read_artifacts, read_volume, run_command


CLIP = struct.Struct("<6I4f")
CLIP_MAGIC = 0x4341574E
EMITTER = """entity asset;
audio_emitter_component right;
right.clip = "project/audio/clip";
right.volume = 0.5;
right.pan = 1.0;
right.bus = 2;
right.streaming = 1;
right.looping = 1;
audio_emitter_component idle;
idle.clip = "project/audio/clip";
idle.play_on_start = 0;
audio_listener_component main;
main.volume = 0.5;
asset.components = [right, idle, main];
"""


def metadata(path: pathlib.Path, source: str) -> None:
    path.write_bytes(source.replace("\n", "\r\n").encode("utf-8"))


def write_wave(path: pathlib.Path, second: int) -> None:
    with wave.open(str(path), "wb") as output:
        output.setnchannels(1)
        output.setsampwidth(2)
        output.setframerate(24000)
        output.writeframes(struct.pack("<4h", 0, second, -32768, 8192))


def check_pipeline(root: pathlib.Path, dependencies: str, builder: str, gatherer: str, repository: str, probe: str) -> None:
    for relative in ("impl/global.adhd", "impl/assets_audio/asset.adhd", "impl/assets_audio/runtime.adhd", "impl/audio/pcm_stream.adhd", "impl/ecs_audio/components.adhd", "impl/ecs_audio/system.adhd", "impl/subsystems/audio.adhd"):
        target = root / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(pathlib.Path(repository) / relative, target)

    assets = root / "test project" / "assets"
    (assets / "audio").mkdir(parents=True)
    project = assets / "project.nwb"
    scene = assets / "stage.nwb"
    entity = assets / "actor.nwb"
    clip = assets / "audio" / "clip.nwb"
    sidecar = clip.with_suffix(".wav")
    metadata(project, 'project asset;\nasset.start_scene = "project/stage";\n')
    metadata(scene, 'scene asset;\nasset.subsystems = ["audio"];\nasset.entities = ["project/actor"];\n')
    metadata(entity, EMITTER)
    metadata(clip, "audio_clip asset;\n")
    metadata(assets / "audio" / "unused.nwb", "audio_clip asset;\n")
    write_wave(sidecar, 16384)

    listing = root / "inputs.list"
    built = root / "built"
    volume = root / "packed"
    roots = ["--repo-root", str(root), "--asset-root", str(assets), "--subsystem-root", str(root / "impl" / "subsystems")]
    discover = [dependencies, *roots, "--output", str(listing)]
    cook = [builder, *roots, "--input-list", str(listing), "--configuration", "tests", "--output", str(built)]
    gather = [gatherer, "--filesystem", "volume", "--input-list", str(built / "assets.list"), "--output", str(volume), "--configuration", "tests"]

    run_command(discover, root)
    paths = {pathlib.Path(line).resolve() for line in listing.read_text(encoding="utf-8").splitlines()}
    if paths != {project, scene, entity, clip}:
        raise AssertionError(f"Audio dependency closure was {paths}")
    run_command(cook, root)
    payloads = read_artifacts(built)
    expected = CLIP.pack(CLIP_MAGIC, 1, 24000, 1, 4, 0, 0.0, 0.5, -1.0, 0.25)
    if len(payloads) != 7 or expected not in payloads.values():
        raise AssertionError("Cooked scene did not contain the normalized clip, both emitters and the listener")
    run_command(gather, root)
    if read_volume(volume) != payloads:
        raise AssertionError("The gathered audio scene differs from its cooked payloads")
    run_command([probe, str(volume)], root)

    run_command(cook, root)
    if read_artifacts(built) != payloads:
        raise AssertionError("Reusing an unchanged audio source changed the payloads")
    write_wave(sidecar, 8192)
    run_command(cook, root)
    changed = read_artifacts(built)
    new_clip = CLIP.pack(CLIP_MAGIC, 1, 24000, 1, 4, 0, 0.0, 0.25, -1.0, 0.25)
    if new_clip not in changed.values() or expected in changed.values():
        raise AssertionError("Editing just the WAV did not invalidate its cached clip")
    sidecar.write_bytes(b"RIFF")
    run_command(cook, root, failure=True)
    sidecar.unlink()
    run_command(cook, root, failure=True)
    write_wave(sidecar, 16384)
    metadata(clip, "audio_clip asset;\nasset.bad_field = 1;\n")
    run_command(cook, root, failure=True)
    metadata(clip, "sampler asset;\n")
    run_command(discover, root, failure=True)
    clip.unlink()
    run_command(discover, root, failure=True)
    metadata(clip, "audio_clip asset;\n")
    for streaming in ("-1", "2", "0.5"):
        metadata(entity, EMITTER.replace("right.streaming = 1;", f"right.streaming = {streaming};"))
        run_command(discover, root, failure=True)
    for bus in ("-1", "32", "0.5"):
        metadata(entity, EMITTER.replace("right.bus = 2;", f"right.bus = {bus};"))
        run_command(discover, root, failure=True)
    for invalid in ("right.pan = 2.0;", "right.pitch = 0.0;", "right.unknown = 1;", "main.volume = -1.0;"):
        metadata(entity, EMITTER.replace("asset.components =", invalid + "\nasset.components ="))
        run_command(discover, root, failure=True)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="nwb-audio-pipeline-") as directory:
        check_pipeline(pathlib.Path(directory).resolve(), *sys.argv[1:])
