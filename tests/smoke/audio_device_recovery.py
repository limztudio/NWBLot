# limztudio@gmail.com

import contextlib
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile
import time


TOOLS = ("dbus-run-session", "pipewire", "wireplumber", "pipewire-pulse", "pactl", "paplay")
SKIPPED = 77


@contextlib.contextmanager
def process(*command):
    child = subprocess.Popen(command)
    try:
        yield child
    finally:
        if child.poll() is None:
            child.terminate()
            try:
                child.wait(timeout=3)
            except subprocess.TimeoutExpired:
                child.kill()
                child.wait()


def wait_for(child, ready, step, timeout=6):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if child.poll() is not None:
            raise AssertionError(f"{child.args[0]} exited with {child.returncode} before {step}")
        if ready():
            return
        time.sleep(0.025)
    raise AssertionError(f"Timed out waiting for {step}")


def control(*args):
    return subprocess.check_output(["pactl", "--server", os.environ["PULSE_SERVER"], *args], text=True, timeout=3).strip()


def sinks():
    rows = control("list", "short", "sinks").splitlines()
    return {name: index for index, name, *_ in (row.split() for row in rows)}


def add_output(child, name):
    module = control("load-module", "module-null-sink", "sink_name=" + name)
    wait_for(child, lambda: name in sinks(), f"{name} to connect")
    return module


def select_default(child, name):
    control("set-default-sink", name)
    wait_for(child, lambda: control("get-default-sink") == name, f"{name} to become the primary output")


def verify_route(child, name, hold=False):
    def routed():
        target = sinks().get(name)
        destinations = [line.split()[1] for line in control("list", "short", "sink-inputs").splitlines()]
        return target is not None and destinations == [target]

    wait_for(child, routed, f"one playback stream on {name}")
    if hold:
        # Check across a device scan, including after the server has settled.
        deadline = time.monotonic() + 0.8
        while time.monotonic() < deadline:
            if child.poll() is not None or not routed():
                raise AssertionError(f"Playback unexpectedly left {name}")
            time.sleep(0.05)


@contextlib.contextmanager
def outputs():
    server = os.environ["PULSE_SERVER"]
    with process("pipewire-pulse") as pulse:
        wait_for(pulse, pathlib.Path("pulse/native").is_socket, "private PulseAudio socket")
        first = add_output(pulse, "nwb_one")
        second = add_output(pulse, "nwb_two")
        select_default(pulse, "nwb_one")
        subprocess.run(
            ["paplay", "--server=" + server, "--device=nwb_one", "--raw", "--format=s16le", "--rate=48000", "--channels=2"],
            input=bytes(19200), check=True, timeout=5,
        )
        yield first, second


def expect_step(client, step):
    wait_for(client, pathlib.Path(step).exists, step, timeout=9)


def run_hotplug(executable, first, second):
    control("unload-module", second)
    control("unload-module", first)
    with process(executable, "--gtest_filter=AudioDevice.OutputHotplug*") as client:
        expect_step(client, "empty")
        first = add_output(client, "nwb_one")
        select_default(client, "nwb_one")
        expect_step(client, "automatic")
        verify_route(client, "nwb_one")
        second = add_output(client, "nwb_two")
        select_default(client, "nwb_two")
        verify_route(client, "nwb_two")
        pathlib.Path("choose").touch(exist_ok=False)
        expect_step(client, "selected")
        select_default(client, "nwb_one")
        verify_route(client, "nwb_two", hold=True)

        control("unload-module", second)
        expect_step(client, "fallback")
        verify_route(client, "nwb_one")
        second = add_output(client, "nwb_two")
        select_default(client, "nwb_one")
        expect_step(client, "restored")
        verify_route(client, "nwb_two")

        control("unload-module", first)
        control("unload-module", second)
        expect_step(client, "offline")
        add_output(client, "nwb_three")
        select_default(client, "nwb_three")
        expect_step(client, "cleared")
        verify_route(client, "nwb_three")
        second = add_output(client, "nwb_two")
        verify_route(client, "nwb_three", hold=True)
        select_default(client, "nwb_two")
        verify_route(client, "nwb_two")
        pathlib.Path("finish").touch(exist_ok=False)
        if client.wait(timeout=6) != 0:
            raise AssertionError("Hotplug playback checks failed")

    return second


def run_preselection(executable, second):
    with process(executable, "--gtest_filter=AudioDevice.PreselectedOutput*") as client:
        expect_step(client, "remembered")
        select_default(client, "nwb_three")
        control("unload-module", second)
        pathlib.Path("unplugged").touch(exist_ok=False)
        expect_step(client, "using_fallback")
        verify_route(client, "nwb_three")
        pathlib.Path("suspend").touch(exist_ok=False)
        expect_step(client, "suspended")
        add_output(client, "nwb_two")
        select_default(client, "nwb_three")
        time.sleep(0.8)
        if control("list", "short", "sink-inputs"):
            raise AssertionError("A suspended client opened an output")
        pathlib.Path("resume").touch(exist_ok=False)
        expect_step(client, "resumed")
        verify_route(client, "nwb_two")
        pathlib.Path("shutdown").touch(exist_ok=False)
        if client.wait(timeout=6) != 0:
            raise AssertionError("Preferred output was not restored on resume")


def run_session(executable):
    root = pathlib.Path.cwd()
    if os.environ.get("PIPEWIRE_RUNTIME_DIR") != str(root) or os.environ.get("PULSE_SERVER") != f"unix:{root}/pulse/native" or (root / "pipewire-0").exists():
        raise RuntimeError("Expected an isolated runtime directory for the audio test")
    with process("pipewire") as engine:
        wait_for(engine, pathlib.Path("pipewire-0").is_socket, "private PipeWire socket")
        with process("wireplumber", "--profile=policy"), contextlib.ExitStack() as session:
            os.environ["NWB_AUDIO_SMOKE_STARTUP"] = "1"
            with process(executable, "--gtest_filter=AudioDevice.RecoverableStartup*") as startup:
                wait_for(startup, pathlib.Path("waiting").exists, "startup without a device")
                with outputs():
                    if startup.wait(timeout=11) != 0:
                        raise AssertionError("Playback did not start when an output appeared")

                    del os.environ["NWB_AUDIO_SMOKE_STARTUP"]
                    os.environ["NWB_AUDIO_SMOKE_SWITCH"] = "1"
                    os.environ["NWB_AUDIO_SMOKE_RECOVERY"] = "1"
                    playback = session.enter_context(process(executable, "--gtest_filter=AudioDevice.DeviceChanges*"))
                    wait_for(playback, pathlib.Path("playing").exists, "device switches and reopen", timeout=12)

            wait_for(playback, pathlib.Path("reconnecting").exists, "disconnection and retry")
            with outputs() as devices:
                if playback.wait(timeout=10) != 0:
                    raise AssertionError("Playback did not survive a device outage")
                selected = run_hotplug(executable, *devices)
                run_preselection(executable, selected)


def main():
    executable = pathlib.Path(sys.argv[1]).resolve(strict=True)
    if len(sys.argv) == 3 and sys.argv[2] == "--session":
        run_session(executable)
        return 0
    missing = [name for name in TOOLS if not shutil.which(name)]
    if missing or "--profile" not in subprocess.check_output(["wireplumber", "--help"], text=True, timeout=5):
        print("The private audio test needs PipeWire, PulseAudio clients and policy-only WirePlumber")
        return SKIPPED

    with tempfile.TemporaryDirectory(prefix="nwb-audio-") as directory:
        root = pathlib.Path(directory).resolve()
        # Exercise a running server with zero sinks and streams that do not
        # migrate automatically when the default changes.
        pulse_config = root / "config" / "pipewire" / "pipewire-pulse.conf.d"
        pulse_config.mkdir(parents=True)
        (pulse_config / "90-test.conf").write_text(
            "pulse.properties = { pulse.cmd.always-sink = false }\n"
            "stream.properties = { node.dont-reconnect = true }\n",
            encoding="ascii",
        )
        alsa = root / "isolated-alsa.conf"
        alsa.write_text("# No physical devices in the private test session.\n", encoding="ascii")
        environment = {k: v for k, v in os.environ.items() if not k.startswith(("NWB_AUDIO_SMOKE_", "PIPEWIRE_", "PULSE_", "WIREPLUMBER_"))}
        environment.update(
            HOME=str(root), XDG_RUNTIME_DIR=str(root), XDG_CONFIG_HOME=str(root / "config"),
            XDG_STATE_HOME=str(root / "state"), XDG_CACHE_HOME=str(root / "cache"),
            PIPEWIRE_RUNTIME_DIR=str(root), PIPEWIRE_REMOTE="pipewire-0",
            PULSE_SERVER="unix:" + str(root / "pulse/native"), PULSE_RUNTIME_PATH=str(root / "pulse"),
            ALSA_CONFIG_PATH=str(alsa), JACK_NO_START_SERVER="1", JACK_DEFAULT_SERVER="nwb-audio-test",
            NWB_AUDIO_SMOKE_ISOLATED="1",
        )
        command = ["dbus-run-session", "--", sys.executable, "-B", pathlib.Path(__file__).resolve(), executable, "--session"]
        return subprocess.run(command, cwd=root, env=environment).returncode


if __name__ == "__main__":
    raise SystemExit(main())
