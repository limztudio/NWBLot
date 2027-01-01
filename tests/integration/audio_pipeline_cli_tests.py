# limztudio@gmail.com

from __future__ import annotations

import argparse
import json
import math
import pathlib
import re
import shutil
import struct
import tempfile
import wave
from xml.etree import ElementTree

from asset_pipeline.artifacts import read_artifacts, read_volume
from asset_pipeline.commands import run_command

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


def check_preview_boundaries(tool: str, root: pathlib.Path) -> None:
    source = root / "edges.wav"
    preview = root / "edges-preview.wav"
    plot = root / "edges.svg"
    frames = 4099
    samples = bytearray(4 * frames)
    heights = [[0] * 960 for _ in range(2)]
    for frame, pair in (
        (0, (8192, -32768)),
        (255, (-16384, 8192)),
        (256, (8192, -32768)),
        (257, (-32768, 16384)),
        (frames - 1, (-8192, 16384)),
    ):
        struct.pack_into("<hh", samples, frame * 4, *pair)
        column = frame * 960 // frames
        for channel, value in enumerate(pair):
            heights[channel][column] = max(heights[channel][column], abs(value) * 136 // 32768)
    with wave.open(str(source), "wb") as output:
        output.setnchannels(2)
        output.setsampwidth(2)
        output.setframerate(48000)
        output.writeframes(samples)
    run_command([tool, "--source", str(source), "--wave", str(preview), "--report", str(plot)], root)
    with wave.open(str(preview)) as output:
        if output.getnframes() != frames or output.readframes(frames) != samples:
            raise AssertionError("Stereo preview lost samples at a block or channel boundary")
    paths = ElementTree.parse(plot).getroot().iter("{http://www.w3.org/2000/svg}path")
    envelopes = [list(map(int, re.findall(r"h1v([0-9]+)h-1Z", path.get("d", "")))) for path in paths]
    if [bars for bars in envelopes if bars] != heights:
        raise AssertionError("Stereo peaks were assigned to the wrong waveform column")


def check_audio_tool(tool: str, root: pathlib.Path, sidecar: pathlib.Path, volume: pathlib.Path) -> None:
    check_preview_boundaries(tool, root)
    run_command([tool, "--help"], root)
    preview = root / "master preview.wav"
    report = root / "meters.json"
    plot = root / "waveform.svg"
    run_command([tool, "--source", str(sidecar), "--gain", "2", "--wave", str(preview), "--json", str(report), "--report", str(plot)], root)
    with wave.open(str(preview)) as rendered:
        if rendered.getparams()[:4] != (2, 2, 48000, 8):
            raise AssertionError("The preview was not a stereo 48 kHz PCM16 WAV")
        if struct.unpack("<16h", rendered.readframes(8)) != tuple(value for sample in (0, 16384, 32767, -16384, -32768, -24576, 16384, 16384) for value in (sample, sample)):
            raise AssertionError("The exported clip did not match mixer resampling and clamping")
    stats = json.loads(report.read_text(encoding="utf-8"))
    master = stats["buses"][0]
    if stats["frames"] != 8 or master["over_frames"] != 1 or master["peak"] != [2.0, 2.0]:
        raise AssertionError(f"Missing pre-clamp readings in the master meter {master}")
    if not math.isclose(master["rms"][0], math.sqrt(6.5625 / 8.0), abs_tol=1.0e-6):
        raise AssertionError("RMS was not weighted by the number of frames")
    drawing = ElementTree.parse(plot).getroot()
    if not drawing.tag.endswith("}svg") or len(drawing.findall(".//{http://www.w3.org/2000/svg}path")) < 5:
        raise AssertionError("Expected a stereo SVG waveform")

    clip = root / "packed.wav"
    run_command([tool, "--volume", str(volume), "--clip", "project/audio/clip", "--gain", "2", "--wave", str(clip)], root)
    if clip.read_bytes() != preview.read_bytes():
        raise AssertionError("Packed clip and source recording produced different WAV output")
    cue = root / "cue.wav"
    event = [tool, "--volume", str(volume), "--event", "project/audio/engine", "--frames", "4"]
    run_command([*event, "--parameter", "speed", "--value", "1", "--wave", str(cue)], root)
    with wave.open(str(cue)) as rendered:
        if struct.unpack("<8h", rendered.readframes(4)) != (8192,) * 8:
            raise AssertionError("Event parameter was not applied")
    run_command([*event, "--parameter", "unknown", "--value", "1"], root, failure=True)

    track = root / "music.json"
    music = [tool, "--volume", str(volume), "--music", "project/audio/score", "--intensity", "0.5", "--snapshot", "project/audio/duck"]
    run_command([*music, "--json", str(track), "--frames", "1025"], root)
    mixed = json.loads(track.read_text(encoding="utf-8"))
    if mixed["frames"] != 1025 or mixed["blocks"] != 5 or mixed["starved_frames"] or mixed["stream_errors"] or mixed["buses"][0]["rms"] != [0.5, 0.5]:
        raise AssertionError("Unexpected levels or starvation in streamed music preview")

    for invalid in (["--outro-at", "0"], ["--outro-at", "13"], ["--outro-at", "9", "--fade-frames", "5"], ["--fade-frames", "2"]):
        run_command([*music, "--frames", "13", *invalid], root, failure=True)

    original = report.read_bytes()
    rollback = root / "rollback.wav"
    run_command([tool, "--source", str(sidecar), "--wave", str(rollback), "--json", str(report)], root, failure=True)
    if rollback.exists() or report.read_bytes() != original:
        raise AssertionError("A failed export changed an existing report or left a partial preview")
    for bad in (["--gain", "5"], ["--frames", "0"], ["--frames", "28800001"], ["--intensity", "0.5"], ["--value", "1"], ["--volume", str(volume)], ["--wave", str(sidecar)]):
        run_command([tool, "--source", str(sidecar), *bad], root, failure=True)
    run_command([tool, "--volume", str(volume), "--music", "project/audio/clip"], root, failure=True)


def check_audio_templates(tool: str, root: pathlib.Path, assets: pathlib.Path, scene: pathlib.Path, discover: list[str], cook: list[str]) -> None:
    saved_scene = scene.read_bytes()
    with tempfile.TemporaryDirectory(dir=assets, prefix="authored-") as temp:
        author = pathlib.Path(temp)
        base = "project/" + author.name
        try:
            for kind in ("clip", "event", "snapshot", "music", "player", "emitter", "listener", "zone", "occluder"):
                path = author / (kind + ".nwb")
                create = [tool, "--init", kind, "--output", str(path)]
                if kind in ("event", "music", "player", "emitter"):
                    reference = base + ("/music" if kind == "player" else "/clip")
                    create.extend(["--reference", reference])
                run_command(create, root)
                original = path.read_bytes()
                if not original or not original.endswith(b"\r\n") or b"\n" in original.replace(b"\r\n", b""):
                    raise AssertionError(f"Unexpected template line endings in {path}")
                run_command(create, root, failure=True)
                if path.read_bytes() != original:
                    raise AssertionError(f"Duplicate template request overwrote {path}")
            for args in (["--init", "invalid"], ["--init", "music"], ["--init", "event", "--reference", "../audio/outside"]):
                run_command([tool, *args, "--output", str(author / "invalid.nwb")], root, failure=True)
            write_wave(author / "clip.wav", 16384)
            metadata(author / "bindings.nwb", f"""entity asset;
audio_emitter_component cue;
cue.event = "{base}/event";
audio_listener_component listener;
listener.snapshot = "{base}/snapshot";
asset.components = [cue, listener];
""")
            entities = [base + "/" + item for item in ("bindings", "player", "emitter", "listener", "zone", "occluder")]
            metadata(scene, 'scene asset;\nasset.subsystems = ["audio"];\nasset.entities = ' + json.dumps(entities) + ';\n')
            listing = root / "authored.list"
            run_command([*discover[:-1], str(listing)], root)
            paths = {pathlib.Path(line).resolve() for line in listing.read_text(encoding="utf-8").splitlines() if line}
            if not set(author.glob("*.nwb")).issubset(paths):
                raise AssertionError("The template scene did not include every generated asset")
            build = list(cook)
            build[build.index("--input-list") + 1] = str(listing)
            build[build.index("--output") + 1] = str(root / "authored-built")
            run_command(build, root)
        finally:
            scene.write_bytes(saved_scene)


def check_full_score(tool: str, root: pathlib.Path, music: pathlib.Path, volume: pathlib.Path, discover: list[str], cook: list[str], gather: list[str]) -> None:
    layers = [
        {"intro": "project/audio/opening", "loop": f"project/audio/{loop}", "outro": "project/audio/exit", "low_gain": 0.125, "high_gain": 0.125}
        for loop in ("base", "top") * 4
    ]
    score = "audio_music asset;\nasset.bpm = 1000.0;\nasset.beats_per_bar = 1;\nasset.beat_unit = 32;\nasset.intro_bars = 1;\nasset.streaming = 1;\n"
    metadata(music, score + f"asset.layers = {json.dumps(layers)};\n")
    intro = music.with_name("opening.nwb")
    metadata(intro, "audio_clip asset;\n")
    with wave.open(str(intro.with_suffix(".wav")), "wb") as output:
        output.setnchannels(1)
        output.setsampwidth(2)
        output.setframerate(48000)
        output.writeframes(struct.pack("<h", 4096) * 360)
    for command in (discover, cook, gather):
        run_command(command, root)
    preview = root / "all-layers.wav"
    command = [tool, "--volume", str(volume), "--music", "project/audio/score", "--frames", "12013"]
    run_command([*command, "--outro-at", "100"], root, failure=True)
    run_command([*command, "--outro-at", "12003", "--fade-frames", "2", "--wave", str(preview)], root)
    with wave.open(str(preview)) as rendered:
        expected = (4096,) * 360 + (16384,) * (12003 - 360) + (10240,) + (4096,) * 7 + (0, 0)
        if rendered.getnframes() != len(expected) or rendered.readframes(len(expected)) != b"".join(struct.pack("<hh", v, v) for v in expected):
            raise AssertionError("The eight-layer streamed intro, loop and outro lost synchronization")


def check_tool_codecs(tool: str, root: pathlib.Path, sidecar: pathlib.Path, volume: pathlib.Path, cook: list[str], gather: list[str]) -> None:
    fixtures = pathlib.Path(__file__).resolve().parent / "assets_audio" / "fixtures"
    sidecar.unlink()
    for extension, *_ in CODEC_CASES:
        source = (fixtures / f"impulses.{extension}").read_bytes()
        compressed = sidecar.with_suffix(f".{extension}")
        compressed.write_bytes(source)
        run_command(cook, root)
        run_command(gather, root)
        source_wave = root / f"source-{extension}.wav"
        packed_wave = root / f"packed-{extension}.wav"
        run_command([tool, "--source", str(compressed), "--wave", str(source_wave)], root)
        run_command([tool, "--volume", str(volume), "--clip", "project/audio/clip", "--wave", str(packed_wave)], root)
        if source_wave.read_bytes() != packed_wave.read_bytes():
            raise AssertionError(f"Preview of the {extension} sidecar differs from its packed clip")
        for invalid in damaged_sources(source):
            compressed.write_bytes(invalid)
            run_command([tool, "--source", str(compressed)], root, failure=True)
        compressed.unlink()


def damaged_sources(source: bytes) -> tuple[bytes, ...]:
    damaged = bytearray(source)
    damaged[-80] ^= 1
    return source[:64], source[:-1], bytes(damaged), source + source


def check_pipeline(root: pathlib.Path, dependencies: str, builder: str, gatherer: str, repository: str, probe: str | None, tool: str | None) -> None:
    repo = pathlib.Path(repository)
    sources = [
        repo / "impl/global.adhd",
        repo / "impl/subsystems/audio.adhd",
        repo / "3rd_parties/opusfile/adhd/opus_decoder.adhd",
        repo / "3rd_parties/vorbis/adhd/vorbis_decoder.adhd",
        repo / "3rd_parties/dr_libs/adhd/flac_decoder.adhd",
    ]
    for domain in ("assets_audio", "audio", "ecs_audio", "ecs_scene"):
        sources.extend((repo / "impl" / domain).glob("*.adhd"))
    for source in sources:
        target = root / source.relative_to(repo)
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, target)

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
    if tool:
        check_audio_tool(tool, root, sidecar, volume)
        check_audio_templates(tool, root, assets, scene, discover, cook)
        check_full_score(tool, root, music, volume, discover, cook, gather)
        check_tool_codecs(tool, root, sidecar, volume, cook, gather)
        return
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
        for invalid_data in damaged_sources(source):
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
    parser = argparse.ArgumentParser()
    parser.add_argument("dependencies")
    parser.add_argument("builder")
    parser.add_argument("gatherer")
    parser.add_argument("repository")
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--probe")
    mode.add_argument("--tool")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="nwb-audio-pipeline-") as directory:
        check_pipeline(pathlib.Path(directory).resolve(), args.dependencies, args.builder, args.gatherer, args.repository, args.probe, args.tool)
