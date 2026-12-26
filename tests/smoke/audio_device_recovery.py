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


@contextlib.contextmanager
def outputs():
    server = os.environ["PULSE_SERVER"]
    with process("pipewire-pulse") as pulse:
        wait_for(pulse, pathlib.Path("pulse/native").is_socket, "private PulseAudio socket")
        control = ["pactl", "--server", server]
        for identifier in ("nwb_one", "nwb_two"):
            subprocess.run([*control, "load-module", "module-null-sink", "sink_name=" + identifier], check=True, timeout=5)

        def select_default():
            selected = subprocess.run([*control, "set-default-sink", "nwb_one"], stderr=subprocess.DEVNULL, timeout=2)
            return selected.returncode == 0 and subprocess.check_output([*control, "get-default-sink"], text=True, timeout=2).strip() == "nwb_one"

        wait_for(pulse, select_default, "two virtual playback devices")
        subprocess.run(
            ["paplay", "--server=" + server, "--device=nwb_one", "--raw", "--format=s16le", "--rate=48000", "--channels=2"],
            input=bytes(19200), check=True, timeout=5,
        )
        yield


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
            with outputs():
                if playback.wait(timeout=10) != 0:
                    raise AssertionError("Playback did not survive a device outage")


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
