#!/usr/bin/env python3
# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests for vr-offsets on synthetic client images, and on real payloads when
VR_OFFSETS_BINARY names one.

Usage: test_vr_offsets.py
"""

import importlib.machinery
import importlib.util
import os
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
SCRIPT = HERE.parent / "vr-offsets"


def load_script():
    loader = importlib.machinery.SourceFileLoader("vr_offsets", str(SCRIPT))
    spec = importlib.util.spec_from_loader("vr_offsets", loader)
    module = importlib.util.module_from_spec(spec)
    sys.modules["vr_offsets"] = module  # dataclasses look the module up while it loads
    loader.exec_module(module)
    return module


vo = load_script()

TEXT = 0x100000000
DATA = 0x107000000
PROLOGUE = bytes.fromhex("554889e5")
RET = bytes.fromhex("5dc3")
ASSUMED = {"kEyeFramebuffers": 0x150, "kEyeTextures": 0x170, "kEyeWidth": 0x190, "kEyeHeight": 0x194,
           "kVrStateSize": 0x138, "kEngineEmulator": 0x150, "kEngineDevice": 0x108, "kDeviceVrSlot": 0x98,
           "kGetState": 0x28, "kEmulatorEyeSize": 500, "kVtableSlots": 42, "kMaxSlotShift": 3,
           "kEyeTargetIndex": 26, "kEndFrameIndex": 28}


def d32(value: int) -> bytes:
    return struct.pack("<i", value)


class Builder:
    """Lays out code in __TEXT and RTTI and vtables in __DATA."""

    def __init__(self):
        self.text = bytearray(b"\xcc" * 0x10000)
        self.data = bytearray(0x4000)
        self.text_at = 0x100
        self.data_at = 0x100

    def code(self, body: bytes) -> int:
        at = TEXT + self.text_at
        self.text[self.text_at:self.text_at + len(body)] = body
        self.text_at += (len(body) + 0x40) // 0x10 * 0x10
        return at

    def string(self, text: str) -> int:
        return self.code(text.encode() + b"\0")

    def words(self, values: list[int]) -> int:
        at = DATA + self.data_at
        for value in values:
            struct.pack_into("<Q", self.data, self.data_at, value)
            self.data_at += 8
        self.data_at += 8  # a zero word ends each table
        return at

    def vtable(self, name: str, slots: list[int]) -> int:
        typeinfo = self.words([0, self.string(name)])
        return self.words([0, typeinfo, *slots]) + 16

    def image(self):
        segments = [vo.Segment("__TEXT", TEXT, bytes(self.text)), vo.Segment("__DATA_CONST", DATA, bytes(self.data))]
        return vo.Image(segments, TEXT, (TEXT, TEXT + len(self.text)))


def client(shift: int = 0, vr_field: int = 0x2a0, state_size: int = 0x138, eye_size: int = 500):
    b = Builder()
    stub = b.code(PROLOGUE + RET)
    zero = b.code(PROLOGUE + bytes.fromhex("31c0") + RET)
    eye_targets = b.code(PROLOGUE + bytes.fromhex("b101") + vo.SETS_VALID + bytes.fromhex("0000")
                         + bytes.fromhex("488d87") + d32(0x170) + bytes.fromhex("488d87") + d32(0x150)
                         + bytes.fromhex("8b87") + d32(0x190) + bytes.fromhex("8b8f") + d32(0x194) + RET)
    get_state = b.code(PROLOGUE + bytes.fromhex("534889fb4889f7") + bytes.fromhex("4883c614ba")
                       + struct.pack("<I", state_size) + bytes.fromhex("e800000000") + RET)
    slots = [stub] * (42 + shift)
    slots[0x28 // 8] = get_state
    slots[26 + shift] = eye_targets
    slots[31 + shift] = zero
    emulator = b.vtable(vo.EMULATOR_CLASS, slots)

    get_vr = b.code(PROLOGUE + bytes.fromhex("488b8f") + d32(vr_field) + bytes.fromhex("31c04885c9740b80bf")
                    + d32(vr_field + 8) + bytes.fromhex("00480f45c1") + RET)
    set_vr = b.code(PROLOGUE + bytes.fromhex("4088b7") + d32(vr_field + 8) + RET)
    present = b.code(PROLOGUE + bytes.fromhex("488b07ff90") + d32((28 + shift) * 8) + RET)
    device_slots = [stub] * 60
    device_slots[0x70 // 8] = present
    device_slots[0x98 // 8] = get_vr
    device_slots[0xa0 // 8] = set_vr
    b.vtable(vo.METAL_DEVICE_CLASS, device_slots)

    flag = TEXT + 0xff00
    get_vr_device = bytes.fromhex("554889e541574156534881ec38010000" "4889fb488d05")
    get_at = TEXT + b.text_at
    get_vr_device += d32(flag - (get_at + len(get_vr_device) + 4))
    get_vr_device += bytes.fromhex("803801754d4c8bb3") + d32(0x150) + bytes.fromhex(
        "4d85f6741d498b064c8dbdb0feffff4c89ff4c89f6ff502841 80bf".replace(" ", "")) + d32(0x133) + bytes.fromhex(
        "0075 13 488bbb".replace(" ", "")) + d32(0x108) + bytes.fromhex("488b07ff90") + d32(0x98)
    b.code(get_vr_device)
    gate_at = TEXT + b.text_at
    gate = bytes.fromhex("488d05") + d32(flag - (gate_at + 7)) + bytes.fromhex("8038017542bf") + d32(0x228)
    gate += bytes.fromhex("e800000000" "4889c34889c7be") + d32(eye_size) + bytes.fromhex("ba") + d32(eye_size)
    b.code(gate)
    return b.image(), emulator


def rows(report):
    """By name; a name both classes report (vtable) keeps DebugDeviceVR's."""
    found = {}
    for row in report.rows:
        found.setdefault(row.name, row)
    return found


class VrOffsetsTest(unittest.TestCase):
    def test_finds_every_value_of_a_client_without_the_shift(self):
        image, emulator = client()
        report = vo.examine(image, "synthetic", ASSUMED)
        self.assertEqual(report.errors, [])
        self.assertTrue(report.ok, [(r.name, r.status) for r in report.rows])
        found = rows(report)
        self.assertEqual(found["vtable"].found, emulator)
        self.assertEqual(found["slot shift"].found, 0)
        self.assertEqual(found["eye-target slot"].found, 0xd0)
        self.assertEqual(found["end-frame slot"].found, 0xe0)
        self.assertEqual(found["present-window slot"].note, "returns 0")
        self.assertEqual(found["state"].found, 0x14)
        self.assertEqual(found["valid byte"].found, 0x147)
        self.assertEqual(found["calls end-frame"].found, "0x70")
        self.assertEqual(found["calls present-window"].found, "none")
        self.assertEqual(found["VR device field"].found, 0x2a0)
        self.assertEqual(found["VR enabled field"].found, 0x2a8)
        self.assertEqual(found["setVR slot"].found, 0xa0)
        self.assertEqual(found["emulator field"].found, 0x150)
        self.assertEqual(found["emulator gate"].note, "same flag")

    def test_follows_slots_moved_by_three(self):
        image, _ = client(shift=3, vr_field=0x2a8)
        report = vo.examine(image, "synthetic", ASSUMED)
        self.assertTrue(report.ok, report.errors)
        found = rows(report)
        self.assertEqual(found["slots"].found, 45)
        self.assertEqual(found["eye-target slot"].found, 0xe8)
        self.assertEqual(found["end-frame slot"].found, 0xf8)
        self.assertEqual(found["end-frame slot"].assumed, 0xf8)
        self.assertEqual(found["present-window slot"].found, 0x110)
        self.assertEqual(found["VR device field"].found, 0x2a8)

    def test_reports_a_value_that_differs_from_the_patch(self):
        image, _ = client(state_size=0x140, eye_size=640)
        report = vo.examine(image, "synthetic", ASSUMED)
        self.assertFalse(report.ok)
        found = rows(report)
        self.assertEqual(found["state size"].status, "DIFFERS")
        self.assertEqual(found["default eye size"].status, "DIFFERS")

    def test_reads_the_patch_constants(self):
        with tempfile.TemporaryDirectory() as scratch:
            source = Path(scratch) / "vr.cc"
            source.write_text("constexpr std::size_t kEyeTextures = 0x170, kEyeWidth = 400;\n// kNot = 1 ignored? no\n")
            assumed = vo.assumptions([source])
        self.assertEqual(assumed["kEyeTextures"], 0x170)
        self.assertEqual(assumed["kEyeWidth"], 400)

    def test_the_patch_sources_name_every_checked_constant(self):
        assumed = vo.assumptions(vo.DEFAULT_SOURCES)
        for name in ASSUMED:
            self.assertIn(name, assumed)
        self.assertEqual({name: assumed[name] for name in ASSUMED}, ASSUMED)

    def test_rejects_a_file_that_is_not_mach_o(self):
        with tempfile.TemporaryDirectory() as scratch:
            junk = Path(scratch) / "RobloxPlayer"
            junk.write_bytes(b"\0" * 64)
            run = subprocess.run([sys.executable, str(SCRIPT), str(junk)], capture_output=True, text=True, timeout=60)
        self.assertEqual(run.returncode, 2)
        self.assertIn("not a 64-bit Mach-O", run.stderr)

    @unittest.skipUnless(os.environ.get("VR_OFFSETS_BINARY"), "set VR_OFFSETS_BINARY to a RobloxPlayer")
    def test_a_real_client(self):
        run = subprocess.run([sys.executable, str(SCRIPT), os.environ["VR_OFFSETS_BINARY"]],
                             capture_output=True, text=True, timeout=300)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)


if __name__ == "__main__":
    unittest.main()
