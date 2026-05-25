from __future__ import annotations

import ctypes
import importlib.util
import sys
from pathlib import Path

import pytest


TASKS_DIR = Path(__file__).resolve().parents[1] / "scripts" / "tasks"
if str(TASKS_DIR) not in sys.path:
    sys.path.insert(0, str(TASKS_DIR))

SPEC = importlib.util.spec_from_file_location(
    "task_loadfw", TASKS_DIR / "task-loadfw.py"
)
assert SPEC is not None and SPEC.loader is not None
task_loadfw = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(task_loadfw)


def test_choose_coremidi_destination_prefers_matching_name_over_index():
    destinations = [
        (0, 100, "Other Device"),
        (1, 101, "Deluge Port 2"),
        (2, 102, "Deluge Port 1"),
    ]

    assert (
        task_loadfw.choose_coremidi_destination(destinations, "Deluge Port 1")
        == destinations[2]
    )


def test_coremidi_sender_send_message_completes():
    class FakeCoreMIDI:
        def __init__(self):
            self.calls = 0

        def MIDISendSysex(self, request_ptr):
            self.calls += 1
            request = ctypes.cast(
                request_ptr,
                ctypes.POINTER(task_loadfw.CoreMIDISysexSender.MIDISysexSendRequest),
            ).contents
            request.complete = True
            return 0

    sender = task_loadfw.CoreMIDISysexSender.__new__(task_loadfw.CoreMIDISysexSender)
    sender.ctypes = ctypes
    sender.coremidi = FakeCoreMIDI()
    sender.destination = 123
    sender.verbose = False
    sender.MIDISysexSendRequest = task_loadfw.CoreMIDISysexSender.MIDISysexSendRequest

    sender.send_message(bytearray([0xF0, 0x01, 0x02, 0xF7]))

    assert sender.coremidi.calls == 1


def test_coremidi_sender_send_message_times_out(monkeypatch):
    class FakeCoreMIDI:
        def __init__(self):
            self.calls = 0

        def MIDISendSysex(self, request_ptr):
            self.calls += 1
            return 0

    sender = task_loadfw.CoreMIDISysexSender.__new__(task_loadfw.CoreMIDISysexSender)
    sender.ctypes = ctypes
    sender.coremidi = FakeCoreMIDI()
    sender.destination = 123
    sender.verbose = False
    sender.MIDISysexSendRequest = task_loadfw.CoreMIDISysexSender.MIDISysexSendRequest

    monotonic_values = iter([0.0, 31.0])
    monkeypatch.setattr(task_loadfw.time, "monotonic", lambda: next(monotonic_values))
    monkeypatch.setattr(task_loadfw.time, "sleep", lambda *_: None)

    with pytest.raises(TimeoutError):
        sender.send_message(bytearray([0xF0, 0x01, 0x02, 0xF7]))

    assert sender.coremidi.calls == 1
