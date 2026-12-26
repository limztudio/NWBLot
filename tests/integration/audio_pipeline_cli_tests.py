# limztudio@gmail.com

import pathlib
import shutil
import struct
import sys
import tempfile
import wave

from pipeline_cli_tests import read_artifacts, read_volume, run_command


CLIP = struct.Struct("<6IQ4f")
CLIP_MAGIC = 0x4341574E
COMPRESSED_HEADER = struct.Struct("<6IQ")
CODEC_CASES = (
    ("flac", 1, 44100, 2, 65539),
    ("ogg", 2, 32000, 1, 65539),
    ("opus", 3, 48000, 2, 98309),
)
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
idle.spatial = 1;
idle.min_distance = 2.0;
idle.max_distance = 6.0;
idle.doppler_scale = 0.25;
idle.looping = 1;
audio_emitter_component triggered;
triggered.event = "project/audio/engine";
triggered.bus = 3;
triggered.priority = 210;
triggered.delay_frames = 3;
triggered.duration_frames = 13;
triggered.play_on_start = 0;
triggered.looping = 1;
transform_component emitter_pose;
emitter_pose.position = [6.0, 0.0, 0.0];
asset.components = [right, idle, triggered, emitter_pose];
"""
LISTENER = """entity asset;
audio_listener_component main;
main.volume = 0.5;
main.snapshot = "project/audio/duck";
main.speed_of_sound = 125.0;
transform_component listener_pose;
listener_pose.position = [2.0, 0.0, 0.0];
audio_music_player_component player;
player.track = "project/audio/score";
player.quantize = "beat";
player.lead_frames = 0;
player.play_on_start = 0;
audio_reverb_zone_component room;
room.radius = 8.0;
room.fade_distance = 1.5;
room.wet = 0.75;
room.priority = 17;
room.enabled = 0;
audio_occluder_component wall;
wall.transmission = 0.125;
wall.occlusion = 0.75;
wall.enabled = 0;
asset.components = [main, listener_pose, player, room, wall];
"""
MUSIC = """audio_music asset;
asset.bpm = 123.456;
asset.beats_per_bar = 7;
asset.beat_unit = 8;
asset.streaming = 1;
asset.layers = [
    {"loop": "project/audio/base", "outro": "project/audio/exit", "low_gain": 1.0, "high_gain": 0.0},
    {"loop": "project/audio/top", "outro": "project/audio/exit", "low_gain": 0.0, "high_gain": 1.0},
];
"""
EVENT = """audio_event asset;
asset.clips = ["project/audio/soft", "project/audio/loud"];
asset.ramp_frames = 4;
asset.priority = 192;
asset.max_instances = 1;
asset.overflow = "replace_oldest";
asset.parameters = [
    {"name": "speed", "target": "volume", "low": 0.0, "high": 1.0, "initial": 0.5},
    {"name": "speed", "target": "pitch", "low": 0.5, "high": 1.5, "initial": 0.5},
    {"name": "direction", "target": "pan", "low": -1.0, "high": 1.0, "initial": 0.5},
];
"""
SNAPSHOT = """audio_snapshot asset;
asset.fade_frames = 2;
asset.levels = [{"bus": 3, "gain": 0.5}];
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
    for relative in (
        "impl/global.adhd",
        "impl/assets_audio/asset.adhd",
        "impl/assets_audio/control_assets.adhd",
        "impl/assets_audio/runtime_controls.adhd",
        "impl/audio/events.adhd",
        "impl/audio/music.adhd",
        "impl/assets_audio/music.adhd",
        "impl/assets_audio/runtime_music.adhd",
        "impl/audio/music_player.adhd",
        "impl/assets_audio/runtime.adhd",
        "3rd_parties/opusfile/adhd/opus_decoder.adhd",
        "3rd_parties/vorbis/adhd/vorbis_decoder.adhd",
        "3rd_parties/dr_libs/adhd/flac_decoder.adhd",
        "impl/audio/clip_stream.adhd",
        "impl/audio/spatial.adhd",
        "impl/audio/acoustics.adhd",
        "impl/audio/filter.adhd",
        "impl/audio/reverb.adhd",
        "impl/audio/samples.adhd",
        "impl/ecs_scene/global.adhd",
        "impl/ecs_scene/camera_types.adhd",
        "impl/ecs_scene/lighting_types.adhd",
        "impl/ecs_scene/view_types.adhd",
        "impl/ecs_scene/component_types.adhd",
        "impl/ecs_audio/components.adhd",
        "impl/ecs_audio/system.adhd",
        "impl/subsystems/audio.adhd",
    ):
        target = root / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(pathlib.Path(repository) / relative, target)

    assets = root / "test project" / "assets"
    (assets / "audio").mkdir(parents=True)
    project = assets / "project.nwb"
    scene = assets / "stage.nwb"
    entity = assets / "actor.nwb"
    listener = assets / "listener.nwb"
    clip = assets / "audio" / "clip.nwb"
    event = assets / "audio" / "engine.nwb"
    snapshot = assets / "audio" / "duck.nwb"
    soft = assets / "audio" / "soft.nwb"
    loud = assets / "audio" / "loud.nwb"
    music = assets / "audio" / "score.nwb"
    base = assets / "audio" / "base.nwb"
    top = assets / "audio" / "top.nwb"
    outro = assets / "audio" / "exit.nwb"
    sidecar = clip.with_suffix(".wav")
    metadata(project, 'project asset;\nasset.start_scene = "project/stage";\n')
    metadata(scene, 'scene asset;\nasset.subsystems = ["audio"];\nasset.entities = ["project/actor", "project/listener"];\n')
    metadata(entity, EMITTER)
    metadata(listener, LISTENER)
    metadata(clip, "audio_clip asset;\n")
    metadata(event, EVENT)
    metadata(snapshot, SNAPSHOT)
    metadata(music, MUSIC)
    for variant, sample in ((soft, 8192), (loud, 24576), (base, 8192), (top, 24576), (outro, 4096)):
        metadata(variant, "audio_clip asset;\n")
        with wave.open(str(variant.with_suffix(".wav")), "wb") as output:
            output.setnchannels(1)
            output.setsampwidth(2)
            output.setframerate(48000)
            output.writeframes(struct.pack("<8h", *([sample] * 8)))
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
    if paths != {project, scene, entity, listener, clip, event, snapshot, soft, loud, music, base, top, outro}:
        raise AssertionError(f"Audio dependency closure was {paths}")
    run_command(cook, root)
    payloads = read_artifacts(built)
    expected = CLIP.pack(CLIP_MAGIC, 2, 24000, 1, 4, 0, 16, 0.0, 0.5, -1.0, 0.25)
    if len(payloads) != 22 or expected not in payloads.values():
        raise AssertionError("Cooked scene did not contain the expected event, snapshot, music, clips and scene components")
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
    new_clip = CLIP.pack(CLIP_MAGIC, 2, 24000, 1, 4, 0, 16, 0.0, 0.25, -1.0, 0.25)
    if new_clip not in changed.values() or expected in changed.values():
        raise AssertionError("Editing just the WAV did not invalidate its cached clip")
    fixtures = pathlib.Path(__file__).resolve().parent / "assets_audio" / "fixtures"
    conflict = sidecar.with_suffix(".flac")
    shutil.copyfile(fixtures / "impulses.flac", conflict)
    run_command(cook, root, failure=True)
    conflict.unlink()
    sidecar.unlink()
    for extension, encoding, rate, channels, frames in CODEC_CASES:
        compressed = clip.with_suffix(f".{extension}")
        source = (fixtures / f"impulses.{extension}").read_bytes()
        compressed.write_bytes(source)
        run_command(cook, root)
        artifacts = read_artifacts(built)
        header = COMPRESSED_HEADER.pack(CLIP_MAGIC, 2, rate, channels, frames, encoding, len(source))
        if header + source not in artifacts.values():
            raise AssertionError(f"The {extension} payload or decoded format did not survive cooking")
        run_command(gather, root)
        if read_volume(volume) != artifacts:
            raise AssertionError(f"The packed {extension} payload differs from its cooked bytes")
        run_command([probe, str(volume), "compressed"], root)
        damaged = bytearray(source)
        damaged[-80] ^= 1
        for invalid_data in (source[:64], source[:-1], damaged, source + source):
            compressed.write_bytes(invalid_data)
            run_command(cook, root, failure=True)
        compressed.unlink()
        if extension == "opus":
            alias = clip.with_suffix(".ogg")
            alias.write_bytes(source)
            run_command(cook, root)
            if header + source not in read_artifacts(built).values():
                raise AssertionError("Ogg Opus was not identified by its stream data")
            alias.unlink()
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
    for invalid in (
        'right.event = "project/audio/engine";',
        "right.pan = 2.0;",
        "right.pitch = 0.0;",
        "right.priority = -1;",
        "right.priority = 256;",
        "right.priority = 0.5;",
        "right.delay_frames = -1;",
        "right.delay_frames = 1.5;",
        "right.duration_frames = -1;",
        "right.duration_frames = 0.25;",
        "right.unknown = 1;",
        "right.spatial = 2;",
        "right.min_distance = 0.0;",
        "right.max_distance = 1.0;",
        "right.doppler_scale = -0.1;",
    ):
        metadata(entity, EMITTER.replace("asset.components =", invalid + "\nasset.components ="))
        run_command(discover, root, failure=True)
    metadata(entity, EMITTER.replace('right.clip = "project/audio/clip";', ""))
    run_command(discover, root, failure=True)
    metadata(entity, EMITTER.replace("project/audio/engine", "project/audio/soft"))
    run_command(discover, root, failure=True)
    metadata(entity, EMITTER)
    for invalid in (
        EVENT.replace("project/audio/loud", "project/audio/missing"),
        EVENT.replace("project/audio/loud", "project/audio/duck"),
        EVENT.replace("project/audio/loud", "project/audio/soft"),
        EVENT.replace('["project/audio/soft", "project/audio/loud"]', "[]"),
        EVENT.replace("ramp_frames = 4", "ramp_frames = -1"),
        EVENT.replace("priority = 192", "priority = 256"),
        EVENT.replace("priority = 192", "priority = -1"),
        EVENT.replace("max_instances = 1", "max_instances = 0"),
        EVENT.replace("max_instances = 1", "max_instances = 4097"),
        EVENT.replace("max_instances = 1", "max_instances = 0.5"),
        EVENT.replace("replace_oldest", "random"),
        EVENT.replace('"target": "pitch"', '"target": "volume"'),
        EVENT.replace('"target": "pan"', '"target": "filter"'),
        EVENT.replace('"low": 0.5', '"low": 0.0'),
        EVENT.replace('"initial": 0.5', '"initial": 1.25'),
        EVENT.replace('"high": 1.5, "initial": 0.5', '"high": 1.5, "initial": 0.75'),
    ):
        metadata(event, invalid)
        run_command(discover, root, failure=True)
    metadata(event, EVENT)
    for invalid in (
        SNAPSHOT.replace("fade_frames = 2", "fade_frames = 0.5"),
        SNAPSHOT.replace('"bus": 3', '"bus": 32'),
        SNAPSHOT.replace('"gain": 0.5', '"gain": 5.0'),
        SNAPSHOT.replace('{"bus": 3, "gain": 0.5}', ""),
        SNAPSHOT.replace('}];', '}, {"bus": 3, "gain": 1.0}];'),
    ):
        metadata(snapshot, invalid)
        run_command(discover, root, failure=True)
    metadata(snapshot, SNAPSHOT)
    for invalid in (
        MUSIC.replace("123.456", "0"),
        MUSIC.replace("beat_unit = 8", "beat_unit = 3"),
        MUSIC.replace("beats_per_bar = 7", "beats_per_bar = 0"),
        MUSIC.replace("project/audio/base", "project/audio/missing"),
        MUSIC.replace("project/audio/top", "project/audio/duck"),
        MUSIC.replace('"outro": "project/audio/exit", "low_gain": 1.0', '"low_gain": 1.0'),
        MUSIC.replace('"high_gain": 1.0', '"high_gain": 1.5'),
        MUSIC.replace("asset.streaming = 1;", "asset.intro_bars = 1;"),
        MUSIC.replace('"loop":', '"unknown":'),
    ):
        metadata(music, invalid)
        run_command(discover, root, failure=True)
    metadata(music, MUSIC)
    for invalid in (
        LISTENER.replace('"beat"', '"unknown"'),
        LISTENER.replace("project/audio/score", "project/audio/clip"),
        LISTENER.replace("lead_frames = 0", "lead_frames = -1"),
        LISTENER.replace("radius = 8.0", "radius = 0.0"),
        LISTENER.replace("fade_distance = 1.5", "fade_distance = 9.0"),
        LISTENER.replace("room.priority = 17", "room.priority = 256"),
        LISTENER.replace("wet = 0.75", "wet = 1.25"),
        LISTENER.replace("occlusion = 0.75", "occlusion = -1.0"),
        LISTENER.replace("transmission = 0.125", "transmission = 2.0"),
    ):
        metadata(listener, invalid)
        run_command(discover, root, failure=True)
    metadata(listener, LISTENER.replace("project/audio/duck", "project/audio/engine"))
    run_command(discover, root, failure=True)
    for valid, invalid in (("main.volume = 0.5;", "main.volume = -1.0;"), ("main.speed_of_sound = 125.0;", "main.speed_of_sound = 0.0;")):
        metadata(listener, LISTENER.replace(valid, invalid))
        run_command(discover, root, failure=True)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="nwb-audio-pipeline-") as directory:
        check_pipeline(pathlib.Path(directory).resolve(), *sys.argv[1:])
