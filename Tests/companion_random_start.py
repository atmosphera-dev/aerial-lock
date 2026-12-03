"""First decoded clip on both real outputs, re-add, respawn and PAM unlock."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import time

from companion_install import installed_private_executable
from companion_locker import Companion, launch_episode, read_json, run, wait
from fixture_files import publish


def playback_on(locker, names, after=0):
    first = {}
    marker = "LockBackground: decoded "

    def observed(line):
        if marker in line:
            event = json.loads(line.split(marker, 1)[1])
            if event["output"] in names:
                first.setdefault(event["output"], event["path"])
        return first.keys() == names

    if locker.wait_for(observed, after=after, seconds=30) is None:
        raise RuntimeError(f"missing decoded video on {names - first.keys()}: {locker.log}")
    return first


def child_environment(supervisor):
    children = Path(f"/proc/{supervisor}/task/{supervisor}/children").read_text().split()
    assert len(children) == 1, children
    data = Path(f"/proc/{children[0]}/environ").read_bytes()
    return {os.fsdecode(k): os.fsdecode(v) for k, v in (item.split(b"=", 1) for item in data.split(b"\0") if item)}


def random_start(args, installed_session):
    driver, session = installed_session(args, "random-start")
    companion = None
    result = {"case": "random-start", "exit": 1, "sourceIdentity": session.owned.record["current_source_identity"]}
    try:
        session.start()
        outputs = set(session.drm_original_outputs)
        assert len(outputs) == 2, outputs
        exported = session.output / "export"
        run([str(session.root / "build/debug/aerial-tests/companion-transfer-probe"), "--export", str(exported),
             str(installed_private_executable(session.owned, "aerial-media-probe"))], session.env)
        clips = [str(exported / ("mountain-" + name + ".mp4")) for name in ("one", "two", "three")]
        for path in clips:
            shutil.copyfile(exported / "fixture.mp4", path)
        companion = Companion(driver, session, {"theme": "RandomStartProbe.qml", "sources": [
            {"id": str(i), "type": "file", "name": Path(path).stem, "source": path}
            for i, path in enumerate(clips)], "acquisition": {"automatic": {"enabled": False}}})
        themes = companion.config.parent / "themes"
        themes.mkdir()
        # Trigger a normal client failure by letting the test theme exit its own
        # process, not by signaling qs. The per-attempt path makes it one-shot.
        publish(themes / "RandomStartProbe.qml", '''import QtQuick
import Quickshell
import Quickshell.Io
import "root:/Services"
import "root:/Modules/Lock" as LockModule
FocusScope {
    id: root
    required property LockContext context
    readonly property int authWriterToken: field.writerToken
    readonly property var preferredTopics: ["mountain"]
    function focusInput() { field.focusField() }
    LockModule.AuthField { id: field; anchors.centerIn: parent; width: 280; context: root.context }
    FileView {
        id: request
        path: Quickshell.env("AERIAL_LOCK_RUNTIME_DIR") + "/request-test-exit"
        printErrors: false
        blockLoading: false
        onLoaded: Qt.exit(70)
    }
    Timer { interval: 250; repeat: true; running: true; onTriggered: request.reload() }
}
''')
        session.env["AERIAL_LOCK_VERBOSE"] = "1"
        locker = launch_episode(driver, session, 1)
        env = child_environment(locker.process.pid)
        receipt_path = Path(env["AERIAL_LOCK_PLAYBACK_EPISODE"]) / "playlist.json"
        receipt = wait(lambda: read_json(receipt_path), "episode playlist receipt")
        ring = receipt["ring"]
        assert ring in [clips[i:] + clips[:i] for i in range(len(clips))], receipt
        expected = dict.fromkeys(outputs, ring[0])
        result["initial"] = playback_on(locker, outputs)
        assert result["initial"] == expected, result["initial"]

        readded = sorted(outputs)[-1]
        session.drm_output(readded, "off")
        session.wait_drm_outputs(outputs - {readded})
        hotplug = time.monotonic_ns()
        session.drm_output(readded, "on")
        session.wait_drm_outputs(outputs)
        result["readded"] = playback_on(locker, {readded}, hotplug)
        assert result["readded"] == {readded: ring[0]}, result["readded"]
        assert read_json(receipt_path) == receipt

        def respawn(previous_environment):
            after = time.monotonic_ns()
            trigger = Path(previous_environment["AERIAL_LOCK_RUNTIME_DIR"]) / "request-test-exit"
            publish(trigger, "exit\n")
            try:
                locked = locker.wait_for(lambda line: "ext_session_lock_v1" in line and ".locked()" in line,
                                         after=after, seconds=30)
            finally:
                trigger.unlink(missing_ok=True)
            if locked is None:
                raise RuntimeError("replacement normal client did not confirm lock: " + str(locker.log))
            replacement = child_environment(locker.process.pid)
            for key in ("AERIAL_LOCK_PLAYBACK_SEED", "AERIAL_LOCK_PLAYBACK_EPISODE"):
                assert replacement[key] == env[key]
            assert replacement["AERIAL_LOCK_RUNTIME_DIR"] != previous_environment["AERIAL_LOCK_RUNTIME_DIR"]
            return locked[0], replacement

        locked, replacement = respawn(env)
        result["respawn"] = playback_on(locker, outputs, locked)
        assert result["respawn"] == expected, result["respawn"]
        assert read_json(receipt_path) == receipt

        # Losing the opener between clients must advance to the next identity,
        # not reroll the smaller set. The configured file identity stays in the ring.
        Path(ring[0]).unlink()
        locked, _ = respawn(replacement)
        result["respawnAfterLoss"] = playback_on(locker, outputs, locked)
        assert result["respawnAfterLoss"] == dict.fromkeys(outputs, ring[1]), result["respawnAfterLoss"]
        assert read_json(receipt_path) == receipt
        session.unlock(1)
        assert not receipt_path.parent.exists()
        result["exit"] = 0
    except (RuntimeError, subprocess.SubprocessError, OSError, AssertionError, ValueError) as error:
        result["error"] = str(error)
    finally:
        if session.locker and session.locker.process.poll() is None and result["exit"]:
            try:
                session.restore_drm_outputs()
                run(["wtype", "-M", "ctrl", "-k", "a", "-m", "ctrl", "-k", "BackSpace"], session.env)
                session.unlock(0)
            except (RuntimeError, subprocess.SubprocessError, OSError):
                pass
        result["exit"] = session.cleanup() or result["exit"]
        if companion:
            companion.close()
        result["legs"] = session.results
        publish(session.output / "result.json", json.dumps(result, indent=2))
    print("COMPANION_RANDOM_START_" + ("PASS " if result["exit"] == 0 else "FAILED ") + str(session.output))
    return result["exit"]
