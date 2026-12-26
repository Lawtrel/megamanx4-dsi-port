#!/usr/bin/env python3
"""Unicorn harness for the native Mega Man X5 ARM9 port.

Loads the linked main module + native overlay blobs, patches every unresolved
import to a Thumb SVC trap and implements the PSY-Q/CD/GPU/PAD/SPU services,
the PSY-Q cooperative thread scheduler and the X5 CD callback state machine in
Python.  Used to validate boot, title flow and stage loading without a DS.
"""
import argparse
import json
import math
import os
import struct
import sys
import time
import traceback

from unicorn import *
from unicorn.arm_const import *

try:
    from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB
except Exception:
    Cs = None

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
LINK_DIR = os.environ.get("X5_LINK_DIR", os.path.join(ROOT, "build", "native", "x5-link-dsi"))
BLOBS_DIR = os.path.join(LINK_DIR, "blobs")
SYMS_DIR = os.path.join(LINK_DIR, "symbols")
LAYOUT_PATH = os.path.join(LINK_DIR, "layout.json")
BD_JSON = os.path.join(ROOT, "build", "native", "x5-data", "b_dispatch.json")
DISC_DIR = os.path.join(ROOT, "private", "x5-disc")
DAT_PATH = os.path.join(DISC_DIR, "ROCK_X5.DAT")
BIN_PATH = os.path.join(DISC_DIR, "ROCK_X5.BIN")
DUMP_PATH = "/mnt/c/Users/Administrator/Documents/Dump/Mega Man X5.bin"

RAM_BASE = 0x02000000
RAM_SIZE = 0x01000000
SP_INIT = 0x02FF0000
THREAD_EXIT_ADDR = 0x02FF0000
CALLBACK_RET_ADDR = 0x02FF0010
CB_STACK_TOP = 0x02F80000
DUMMY_RING_ADDR = 0x02F90000
FAKE_HDR_ADDR = 0x02F90100
HANDLE_BASE = 0x02F00000
MAIN_HANDLE = HANDLE_BASE
YIELD_HANDLE = 0xFF000000
CPSR_THUMB_SYS = 0x1F3

REGS = [
    UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
    UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7,
    UC_ARM_REG_R8, UC_ARM_REG_R9, UC_ARM_REG_R10, UC_ARM_REG_R11,
    UC_ARM_REG_R12, UC_ARM_REG_SP, UC_ARM_REG_LR,
]


def s32(v):
    v &= 0xFFFFFFFF
    return v - 0x100000000 if v & 0x80000000 else v


def load_sym_file(path):
    d = {}
    try:
        with open(path, "r", errors="ignore") as f:
            for line in f:
                p = line.split()
                if len(p) >= 2:
                    try:
                        a = int(p[1], 16)
                    except ValueError:
                        continue
                    d[p[0]] = a
    except FileNotFoundError:
        pass
    return d


def bcd_enc(n):
    n = int(n) % 100
    if n < 0:
        n = 0
    return ((n // 10) << 4) | (n % 10)


def bcd_dec(v):
    return ((v >> 4) & 0xF) * 10 + (v & 0xF)


def msf_bcd(frames):
    frames = int(frames)
    if frames < 0:
        frames = 0
    f = frames % 75
    s = (frames // 75) % 60
    m = (frames // 75 // 60) % 100
    return bcd_enc(m), bcd_enc(s), bcd_enc(f)


def pos_bcd(lba):
    m, s, f = msf_bcd(lba + 150)
    return bytes([m, s, f, 0])


def pos_to_int_bytes(b):
    m = bcd_dec(b[0])
    s = bcd_dec(b[1])
    f = bcd_dec(b[2])
    return (m * 60 + s) * 75 + f - 150


class ThreadCtx:
    __slots__ = ("tid", "handle", "fn", "sp", "gp", "state", "ctx", "resumer")

    def __init__(self, tid, handle, fn=0, sp=0, gp=0):
        self.tid = tid
        self.handle = handle
        self.fn = fn
        self.sp = sp
        self.gp = gp
        self.state = "new"
        self.ctx = None
        self.resumer = None


class X5Emulator:
    def __init__(self, args):
        self.args = args
        self.layout = json.load(open(LAYOUT_PATH))
        self.consts = self.layout["constants"]
        self.modules = self.layout["modules"]
        self.syms = {}
        self.syms.update(load_sym_file(os.path.join(SYMS_DIR, "global.sym")))
        self.syms.update(load_sym_file(os.path.join(SYMS_DIR, "main.sym")))
        self.ovl_syms = {}
        for k in self.modules:
            if k == "main":
                continue
            self.ovl_syms[k] = load_sym_file(os.path.join(SYMS_DIR, k + ".sym"))

        self.uc = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        self.uc.mem_map(RAM_BASE, RAM_SIZE)
        main_blob = os.path.join(LINK_DIR, self.modules["main"]["blob"])
        with open(main_blob, "rb") as f:
            self.main_blob = f.read()
        self.uc.mem_write(self.modules["main"]["base"], self.main_blob)

        # Key native symbols (from main.sym).
        def S(name, default=None):
            v = self.syms.get(name)
            if v is None:
                if default is None:
                    raise KeyError("missing symbol " + name)
                return default
            return v
        self.sym = S
        self.addr_slot_a_id = S("x5_slot_a_id")
        self.addr_slot_b_id = S("x5_slot_b_id")
        self.addr_lowram = S("x5_lowram")
        self.addr_highram = S("x5_highram")
        self.addr_scratchpad = S("x5_scratchpad")
        self.addr_D_800E5A18 = S("D_800E5A18")
        self.addr_D_800E5A1C = S("D_800E5A1C")
        self.addr_D_800E5A20 = S("D_800E5A20")
        self.addr_D_800E5A24 = S("D_800E5A24")
        self.addr_D_800E5A30 = S("D_800E5A30")
        self.addr_D_800E5BE9 = S("D_800E5BE9")
        self.addr_D_800D51A0 = S("D_800D51A0")
        self.addr_D_800D1F28 = S("D_800D1F28")
        self.addr_D_8009A420 = S("D_8009A420")
        self.addr_D_80070EA0 = S("D_80070EA0")
        self.addr_D_80070EA4 = S("D_80070EA4")
        self.addr_D_8009811C = S("D_8009811C")
        self.addr_D_80091D50 = S("D_80091D50")
        self.addr_gps = S("g_playthrough_state")
        self.addr_D_800D1F38 = S("D_800D1F38")

        self.blob_cache = {}
        self.stub_by_addr = {}
        self.b_dispatch_targets = {}
        self.asm_only = set()
        self.psyq_names = set()
        self.b_dispatch_names = set()
        self._load_categories()
        self._patch_stubs()
        self._write_trampolines()
        self._init_cd_files()
        self._init_cd_state()
        self._init_services()
        self._init_scheduler()
        self._init_input()

        self.uc.hook_add(UC_HOOK_INTR, self.on_intr)
        self.last_logged_state = None
        self.stop_flag = False
        self.stop_reason = None
        self.crash = None
        self.frame = 0
        self.last_pc = 0
        self.total_insns_chunks = 0

    # ------------------------------------------------------------------ memory
    def rd(self, a, n):
        return bytes(self.uc.mem_read(a & 0xFFFFFFFF, n))

    def rd8(self, a):
        return self.uc.mem_read(a & 0xFFFFFFFF, 1)[0]

    def rd16(self, a):
        return struct.unpack("<H", self.uc.mem_read(a & 0xFFFFFFFF, 2))[0]

    def rd32(self, a):
        return struct.unpack("<I", self.uc.mem_read(a & 0xFFFFFFFF, 4))[0]

    def rds32(self, a):
        return s32(self.rd32(a))

    def wr8(self, a, v):
        self.uc.mem_write(a & 0xFFFFFFFF, bytes([v & 0xFF]))

    def wr16(self, a, v):
        self.uc.mem_write(a & 0xFFFFFFFF, struct.pack("<H", v & 0xFFFF))

    def wr32(self, a, v):
        self.uc.mem_write(a & 0xFFFFFFFF, struct.pack("<I", v & 0xFFFFFFFF))

    def rdstr(self, a, maxlen=128):
        out = bytearray()
        for i in range(maxlen):
            c = self.rd8(a + i)
            if c == 0:
                break
            out.append(c)
        return out.decode("latin-1", errors="replace")

    # ------------------------------------------------------------- categories
    def _load_categories(self):
        self.bd_info = json.load(open(BD_JSON))
        self.b_dispatch = dict(self.consts.get("b_dispatch", {}))
        self.autostubs = dict(self.consts.get("autostubs", {}))
        for name in self.autostubs:
            if name in self.b_dispatch or name in self.bd_info:
                self.b_dispatch_names.add(name)
        self.psyq_names = set()
        self.asm_only = set()
        unres = os.path.join(LINK_DIR, "unresolved.txt")
        cur = None
        if os.path.exists(unres):
            with open(unres, "r", errors="ignore") as f:
                for line in f:
                    line = line.rstrip("\n")
                    if line.startswith("[") and line.endswith("]"):
                        cur = line.strip("[]")
                        continue
                    if not line.strip():
                        cur = None
                        continue
                    if cur == "psyq_service":
                        self.psyq_names.add(line.split()[0])
                    elif cur == "asm_only_func":
                        self.asm_only.add(line.split()[0])
        # b_dispatch names are also in autostubs; resolve their targets.
        for name, addr in self.b_dispatch.items():
            info = self.bd_info.get(name)
            if not info:
                continue
            ovl, tsym, ps1 = info
            key = "ovl%02d" % int(ovl)
            target = self.ovl_syms.get(key, {}).get(tsym)
            if target is None:
                print("WARN: b_dispatch target missing: %s -> %s:%s" % (name, key, tsym))
                continue
            if (target & 1) == 0:
                target |= 1
            self.b_dispatch_targets[addr & ~1] = target
        # Some names in b_dispatch.json may not be in layout's b_dispatch map?
        for name, info in self.bd_info.items():
            if name not in self.b_dispatch:
                print("WARN: b_dispatch.json name not in layout:", name)

    def _patch_svc(self, even_addr, name):
        self.uc.mem_write(even_addr, b"\x00\xdf")
        self.stub_by_addr[even_addr] = name

    def _patch_stubs(self):
        for name, addr in self.autostubs.items():
            a = addr & ~1
            if a in self.stub_by_addr:
                print("WARN: duplicate stub address %08x: %s / %s" % (a, self.stub_by_addr[a], name))
            self._patch_svc(a, name)
        st = self.consts["stubs"]
        self._patch_svc(st["x5_noop_handler"] & ~1, "__x5_noop_handler")
        self._patch_svc(st["x5_stub_func"] & ~1, "__x5_stub_func")
        print("patched %d SVC stubs (%d b_dispatch targets)" %
              (len(self.stub_by_addr), len(self.b_dispatch_targets)))

    def _write_trampolines(self):
        self.uc.mem_write(THREAD_EXIT_ADDR, bytes([0x01, 0xDF, 0x00, 0xBF]))
        self.uc.mem_write(CALLBACK_RET_ADDR, bytes([0x02, 0xDF, 0x00, 0xBF]))
        # Fake StHdr8130 at FAKE_HDR_ADDR: unk8=0x5A (word 2), unk10=0, unk12=0x10
        self.uc.mem_write(FAKE_HDR_ADDR, struct.pack("<IIIIHHII", 0, 0, 0x5A, 0, 0, 0x10, 0, 0))
        self.uc.mem_write(DUMMY_RING_ADDR, b"\x00" * 0x100)

    # ----------------------------------------------------------------- CD I/O
    def _init_cd_files(self):
        self.dat_fp = open(DAT_PATH, "rb")
        self.bin_fp = open(BIN_PATH, "rb")
        self.dat_size = os.path.getsize(DAT_PATH)
        self.bin_size = os.path.getsize(BIN_PATH)
        self.disc_fp = None
        try:
            self.disc_fp = open(DUMP_PATH, "rb")
            self.disc_size = os.path.getsize(DUMP_PATH)
        except Exception as e:
            print("WARN: disc dump not available:", e)
            self.disc_fp = None
            self.disc_size = 0
        # Parse the ROCK_X5.BIN member table (first 2048 bytes = 59 pairs).
        toc = self.bin_fp.read(2048)
        self.bin_members = []
        for i in range(59):
            off, size = struct.unpack_from("<ii", toc, i * 8)
            self.bin_members.append((23693 + off, size))
        print("BIN members: 0=%s 12=%s 43=%s 58=%s" % (
            self.bin_members[0], self.bin_members[12], self.bin_members[43], self.bin_members[58]))

    def _init_cd_state(self):
        self.cd_read_active = False
        self.cd_sector_valid = False
        self.cd_sector_number = 0
        self.cd_getsector_count = 0
        self.cd_sector_buf = b"\x00" * 2352
        self.cd_last_intr = 2
        self.cd_last_result = 0
        self.cd_status = 0
        self.cd_pos_lba = 0
        self.cd_pos_raw = b"\x00\x00\x00\x00"
        self.cd_mode = 0
        self.cd_cb = 0
        self.cd_data_cb = 0
        self.cd_member_idx = None
        self.cb_budget = 0
        self.vsync_stack = []
        self.cd_stats = {"reads": 0, "callbacks": 0, "preloads": 0, "sectors": 0}
        self.str_frame = 0

    def get_blob(self, idx):
        if idx not in self.blob_cache:
            key = "ovl%02d" % idx
            m = self.modules.get(key)
            if not m:
                return b""
            p = os.path.join(LINK_DIR, m["blob"])
            with open(p, "rb") as f:
                self.blob_cache[idx] = f.read()
        return self.blob_cache[idx]

    def raw_sector(self, lba):
        lba &= 0xFFFFFFFF
        # Member BIN read: serve the preloaded native blob so the game's copy
        # is idempotent and preserves appended code / merged partner data.
        if self.cd_member_idx is not None and 0 <= self.cd_member_idx < 59:
            mlba, msize = self.bin_members[self.cd_member_idx]
            nsec = (msize + 2047) // 2048
            if mlba <= lba < mlba + nsec:
                blob = self.get_blob(self.cd_member_idx)
                off = (lba - mlba) * 2048
                data = blob[off:off + 2048]
                if len(data) < 2048:
                    data = data + b"\x00" * (2048 - len(data))
                return self._make_sector(lba, data)
        # DAT file range: LBA 26 .. 26 + 23406
        if 26 <= lba < 26 + self.dat_size // 2048:
            self.dat_fp.seek((lba - 26) * 2048)
            data = self.dat_fp.read(2048)
            if len(data) < 2048:
                data += b"\x00" * (2048 - len(data))
            return self._make_sector(lba, data)
        # BIN file range: LBA 23693 .. 23693 + 676
        if 23693 <= lba < 23693 + self.bin_size // 2048:
            self.bin_fp.seek((lba - 23693) * 2048)
            data = self.bin_fp.read(2048)
            if len(data) < 2048:
                data += b"\x00" * (2048 - len(data))
            return self._make_sector(lba, data)
        # Fallback: raw MODE2/2352 sector from the original disc image.
        if self.disc_fp is not None:
            off = lba * 2352
            if 0 <= off and off + 2352 <= self.disc_size:
                self.disc_fp.seek(off)
                raw = self.disc_fp.read(2352)
                if len(raw) == 2352:
                    return raw
        return self._make_sector(lba, b"\x00" * 2048)

    def _make_sector(self, lba, data):
        sec = bytearray(2352)
        m, s, f = msf_bcd((lba & 0xFFFFFFFF) + 150)
        sec[12] = m
        sec[13] = s
        sec[14] = f
        sec[15] = 2
        sec[16:24] = bytes([0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x08, 0x00])
        sec[24:24 + 2048] = data[:2048]
        return bytes(sec)

    def raw_data(self, lba):
        return self.raw_sector(lba)[24:24 + 2048]

    # --------------------------------------------------------------- services
    def _init_services(self):
        self.stub_counts = {}
        self.stub_first = {}
        self.unknown_stubs = {}
        self.service_handlers = {}
        self.psp_serial = 0
        self.event_next = 1
        self.cd_search_fail = {}

    def _init_scheduler(self):
        self.threads = {}
        self.current_tid = 0
        main_th = ThreadCtx(0, MAIN_HANDLE)
        main_th.state = "running"
        self.threads[0] = main_th
        self.next_tid = 1
        self.handle_to_tid = {MAIN_HANDLE: 0}
        self.sched_switches = 0

    def _init_input(self):
        self.input_schedule = {}
        self.pad_buttons = 0
        if self.args.input:
            for item in self.args.input.split(","):
                item = item.strip()
                if not item:
                    continue
                parts = item.split(":")
                frame = int(parts[0], 0)
                btn = parts[1] if len(parts) > 1 else "START"
                dur = int(parts[2], 0) if len(parts) > 2 else 2
                mask = 0
                for name in btn.upper().split("+"):
                    mask |= self.pad_mask(name)
                for f in range(frame, frame + dur):
                    self.input_schedule[f] = self.input_schedule.get(f, 0) | mask
        self.jump_stage = None
        self._jumped = False
        if getattr(self.args, "jump_stage", None) and not self.args.input:
            # Boot -> title -> new game, then gameplay input for the jumped stage.
            for f in (300, 900, 1500):
                for d in range(3):
                    self.input_schedule[f + d] = self.input_schedule.get(f + d, 0) | 0x800
            for f in range(0, 2000):
                if f % 40 < 4:
                    self.input_schedule[f] = self.input_schedule.get(f, 0) | 0x40
        if getattr(self.args, "jump_stage", None):
            parts = [int(p.strip(), 0) for p in self.args.jump_stage.split(",")]
            if len(parts) < 2:
                raise SystemExit("--jump-stage expects C,D[,ID,SEL,CHAR]")
            while len(parts) < 5:
                parts.append(0)
            self.jump_stage = parts
        # Auto-start schedule when requested.
        if self.args.auto_start:
            # Press START once during FMV, then periodically to advance menus.
            for f in self.args.auto_start:
                for d in range(2):
                    self.input_schedule[f + d] = self.input_schedule.get(f + d, 0) | 0x800

    @staticmethod
    def pad_mask(name):
        table = {
            "SELECT": 0x0100, "L3": 0x0200, "R3": 0x0400, "START": 0x0800,
            "UP": 0x1000, "RIGHT": 0x2000, "DOWN": 0x4000, "LEFT": 0x8000,
            "L2": 0x01, "R2": 0x02, "L1": 0x04, "R1": 0x08,
            "TRIANGLE": 0x10, "CIRCLE": 0x20, "CROSS": 0x40, "SQUARE": 0x80,
        }
        return table.get(name, 0)

    def apply_pad_for_frame(self):
        b = self.input_schedule.get(self.frame, 0)
        if self.jump_stage is not None and self.frame >= 3300:
            if self.frame < 5200:
                b |= 0x2000
            if self.frame % 24 < 3:
                b |= 0x80
        self.pad_buttons = b
        # read_pads: b = ~((buf[2]<<8)|buf[3]); buf[0]=0, buf[1]=0x41
        hi = (~(b >> 8)) & 0xFF
        lo = (~b) & 0xFF
        self.uc.mem_write(self.addr_D_800D51A0, bytes([0x00, 0x41, hi, lo]))

    # ---------------------------------------------------------- CD internals
    def cd_pos_to_int(self, addr):
        return pos_to_int_bytes(self.rd(addr, 3))

    def cd_start_read(self, com=6):
        self.cd_last_com = com
        self.cd_sector_number = self.cd_pos_lba & 0xFFFFFFFF
        self.cd_sector_valid = False
        self.cd_getsector_count = 0
        self.cd_read_active = True
        self.cd_status = (self.cd_status | 0x60) & 0xFF
        self.cd_last_intr = 2
        self.cd_stats["reads"] += 1
        self.cd_member_idx = None
        # Preload the native overlay blob when reading a ROCK_X5.BIN member
        # through the raw single-file path (D_800E5A30 == 0).
        if self.rds32(self.addr_D_800E5A30) == 0:
            idx = self.rd8(self.addr_D_800E5BE9)
            lba = (self.rds32(self.addr_D_800E5A24) + 1) & 0xFFFFFFFF
            if 0 <= idx < 59:
                mlba, msize = self.bin_members[idx]
                if lba == mlba:
                    dest = self.rd32(self.addr_D_800E5A1C)
                    blob = self.get_blob(idx)
                    if blob:
                        mod = self.modules["ovl%02d" % idx]
                        img = int(mod["image_size"])
                        cbase = int(mod["code_base"])
                        self.uc.mem_write(dest, blob[:img])
                        if len(blob) > img:
                            self.uc.mem_write(cbase, blob[img:])
                            try:
                                self.uc.ctl_remove_cache(cbase, cbase + len(blob) - img)
                            except Exception:
                                pass
                    if dest == 0x02600000:
                        self.wr32(self.addr_slot_a_id, idx)
                    elif dest == 0x02620000:
                        self.wr32(self.addr_slot_b_id, idx)
                    self.cd_member_idx = idx
                    self.cd_stats["preloads"] += 1
                    if self.args.trace:
                        print("[f%d] preload ovl%02d (%d bytes) -> %08x" %
                              (self.frame, idx, len(blob), dest))
                elif 23693 <= lba < 23693 + 676:
                    print("WARN: BIN member mismatch idx=%d lba=%d expected=%d" %
                          (idx, lba, mlba))

    def cd_pause(self):
        self.cd_read_active = False
        self.cd_sector_valid = False
        self.cd_status &= ~0x60
        self.cd_status &= 0xFF
        self.cd_last_intr = 2
        self.cd_last_com = 9

    def cd_setloc(self, addr):
        self.cd_pos_raw = self.rd(addr, 4)
        self.cd_pos_lba = pos_to_int_bytes(self.cd_pos_raw)

    def cd_ready(self, mode, result_addr):
        if not self.cd_read_active:
            return 0
        if not self.cd_sector_valid:
            self.cd_sector_buf = self.raw_sector(self.cd_sector_number)
            self.cd_sector_valid = True
            self.cd_getsector_count = 0
        if result_addr:
            self.wr8(result_addr, self.cd_status & 0xFF)
        return 1

    def cd_getsector(self, buf_addr, size_words):
        if not self.cd_sector_valid or buf_addr == 0:
            return 0
        offset = 12 if self.cd_getsector_count == 0 else 24
        self.cd_getsector_count += 1
        nbytes = (size_words & 0xFFFFFFFF) * 4
        if nbytes > 0x40000:
            nbytes = 0x40000
        chunk = self.cd_sector_buf[offset:offset + nbytes]
        if len(chunk) < nbytes:
            chunk = chunk + b"\x00" * (nbytes - len(chunk))
        self.uc.mem_write(buf_addr, chunk)
        if offset == 24:
            self.cd_sector_valid = False
            self.cd_sector_number = (self.cd_sector_number + 1) & 0xFFFFFFFF
            self.cd_getsector_count = 0
            self.cd_stats["sectors"] += 1
        return 1

    def cd_sync(self, mode, result_addr):
        if result_addr:
            self.wr8(result_addr, self.cd_last_result & 0xFF)
        return self.cd_last_intr

    def cd_getlocp_bytes(self):
        lba = self.cd_pos_lba
        rm, rs, rf = msf_bcd(lba)
        am, as_, af = msf_bcd(lba + 150)
        return bytes([0x01, 0x01, rm, rs, rf, am, as_, af])

    def cd_cw(self, cmd, param_addr, result_addr, sync=False):
        cmd &= 0xFF
        self.cd_last_com = cmd
        if cmd == 0x01:  # CdlNop / get status
            self.cd_last_intr = 2
            if result_addr:
                self.wr8(result_addr, self.cd_status & 0xFF)
            return 1
        if cmd == 0x02:  # CdlSetloc
            if param_addr:
                self.cd_setloc(param_addr)
            self.cd_last_intr = 2
            return 1
        if cmd in (0x06, 0x1B):  # CdlReadN / CdlReadS
            self.cd_start_read(cmd)
            return 1
        if cmd == 0x09:  # CdlPause
            self.cd_pause()
            if result_addr:
                self.wr8(result_addr, self.cd_status & 0xFF)
            return 1
        if cmd == 0x0D:  # CdlSetfilter
            if param_addr:
                self.cd_filter = self.rd(param_addr, 2)
            self.cd_last_intr = 2
            return 1
        if cmd == 0x0E:  # CdlSetmode
            if param_addr:
                self.cd_mode = self.rd8(param_addr)
            self.cd_last_intr = 2
            return 1
        if cmd == 0x0F:  # CdlGetparam
            if result_addr:
                self.uc.mem_write(result_addr, bytes([self.cd_mode & 0xFF, 0, 0, 0]))
            self.cd_last_intr = 2
            return 1
        if cmd == 0x10:  # CdlGetlocL
            if result_addr:
                if self.cd_sector_valid:
                    hdr = self.cd_sector_buf[12:20]
                else:
                    m, s, f = msf_bcd(self.cd_pos_lba + 150)
                    hdr = bytes([m, s, f, 2, 0, 0, 8, 0])
                self.uc.mem_write(result_addr, hdr)
            self.cd_last_intr = 2
            return 1
        if cmd == 0x11:  # CdlGetlocP
            if result_addr:
                self.uc.mem_write(result_addr, self.cd_getlocp_bytes())
            self.cd_last_intr = 2
            return 1
        if cmd == 0x15:  # CdlSeekL
            if param_addr:
                self.cd_setloc(param_addr)
            self.cd_last_intr = 2
            return 1
        if cmd == 0x00:
            self.cd_last_intr = 2
            return 1
        if self.args.trace:
            print("[f%d] CdControl unknown cmd %02x" % (self.frame, cmd))
        self.cd_last_intr = 2
        return 1

    def svc_CdSearchFile(self, fp_addr, name_addr):
        name = self.rdstr(name_addr, 128)
        key = name.upper().replace("/", "\\")
        table = [
            ("ROCK_X5.DAT", 26, self.dat_size, "ROCK_X5.DAT;1"),
            ("ROCK_X5.BIN", 23693, self.bin_size, "ROCK_X5.BIN;1"),
            ("CAPLOGO.STR", 24369, 1916928, "CAPLOGO.STR;1"),
            ("X5OP.STR", 25305, 20447232, "X5OP.STR;1"),
            ("BGM.XA", 35289, 397983744, "BGM.XA;1"),
        ]
        lba = size = None
        fname = None
        for tag, l, sz, nm in table:
            if tag in key:
                lba, size, fname = l, sz, nm
                break
        if lba is None:
            self.cd_search_fail[key] = self.cd_search_fail.get(key, 0) + 1
            if self.cd_search_fail[key] <= 5:
                print("[f%d] CdSearchFile unknown name %r" % (self.frame, name))
            return 0
        if fp_addr:
            self.uc.mem_write(fp_addr, pos_bcd(lba))
            self.wr32(fp_addr + 4, size)
            nb = fname.encode("ascii")[:15]
            self.uc.mem_write(fp_addr + 8, nb + b"\x00" * (16 - len(nb)))
        if self.args.trace:
            print("[f%d] CdSearchFile %r -> lba=%d size=%d" % (self.frame, name, lba, size))
        return 1

    def svc_CdRead(self, sectors, buf_addr, mode):
        sectors = s32(sectors)
        if sectors < 0:
            sectors = 0
        if sectors > 4096:
            sectors = 4096
        lba = self.cd_pos_lba
        out = bytearray()
        for i in range(sectors):
            out += self.raw_data(lba + i)
        if buf_addr and out:
            self.uc.mem_write(buf_addr, bytes(out))
        self.cd_pos_lba = (lba + sectors) & 0xFFFFFFFF
        self.cd_last_intr = 2
        self.cd_last_com = 6
        return 1

    def svc_CdRead2(self, mode):
        self.cd_last_com = 6
        self.cd_sector_number = self.cd_pos_lba & 0xFFFFFFFF
        self.cd_sector_valid = False
        self.cd_getsector_count = 0
        self.cd_read_active = True
        self.cd_member_idx = None
        self.cd_status = (self.cd_status | 0x60) & 0xFF
        self.cd_last_intr = 2
        return 1

    # ------------------------------------------------------------ GPU helpers
    @staticmethod
    def get_tpage(tp, abr, x, y):
        return (((x >> 6) & 0xF) | (((y >> 8) & 1) << 4) |
                ((tp & 3) << 7) | ((abr & 3) << 5)) & 0xFFFF

    @staticmethod
    def get_tw_code(tw_addr, rd16):
        if not tw_addr:
            return 0
        x = rd16(tw_addr + 0)
        y = rd16(tw_addr + 2)
        w = rd16(tw_addr + 4)
        h = rd16(tw_addr + 6)
        c0 = (x & 0xFF) >> 3
        c1 = (y & 0xFF) >> 3
        c2 = ((-w) & 0xFF) >> 3
        c3 = ((-h) & 0xFF) >> 3
        return (0xE2000000 | (c1 << 15) | (c0 << 10) | (c3 << 5) | c2) & 0xFFFFFFFF

    def gpu_set_drawenv(self, env, x, y, w, h):
        self.uc.mem_write(env, struct.pack("<hhhhhhhh", x, y, w, h, x, y, 0, 0))
        self.uc.mem_write(env + 0x0C, b"\x00" * 8)
        self.wr16(env + 0x14, self.get_tpage(0, 0, 640, 0))
        self.wr8(env + 0x16, 1)          # dtd
        self.wr8(env + 0x17, 1 if h <= 256 else 0)  # dfe
        self.wr8(env + 0x18, 0)          # isbg
        self.wr8(env + 0x19, 0)
        self.wr8(env + 0x1A, 0)
        self.wr8(env + 0x1B, 0)
        return env

    def gpu_set_dispenv(self, env, x, y, w, h):
        self.uc.mem_write(env, struct.pack("<hhhhhhhh", x, y, w, h, 0, 0, 0, 0))
        self.uc.mem_write(env + 0x10, b"\x00\x00\x00\x00")
        return env

    def gpu_setdrawmode(self, p, dfe, dtd, tpage, tw):
        tag = self.rd32(p)
        self.wr32(p, (tag & 0x00FFFFFF) | (2 << 24))
        code0 = 0xE1000000 | (tpage & 0x9FF)
        if dtd:
            code0 |= 0x200
        if dfe:
            code0 |= 0x400
        self.wr32(p + 4, code0 & 0xFFFFFFFF)
        self.wr32(p + 8, self.get_tw_code(tw, self.rd16))
        return 0

    def gpu_setdrawarea(self, p, rect):
        x, y, w, h = struct.unpack("<hhhh", self.rd(rect, 8))
        tag = self.rd32(p)
        self.wr32(p, (tag & 0x00FFFFFF) | (2 << 24))
        self.wr32(p + 4, (0xE3000000 | ((y & 0x3FF) << 10) | (x & 0x3FF)) & 0xFFFFFFFF)
        self.wr32(p + 8, (0xE4000000 | (((y + h - 1) & 0x3FF) << 10) | ((x + w - 1) & 0x3FF)) & 0xFFFFFFFF)
        return 0

    def gpu_setdrawoffset(self, p, ofs):
        x = self.rd16(ofs)
        y = self.rd16(ofs + 2)
        tag = self.rd32(p)
        self.wr32(p, (tag & 0x00FFFFFF) | (2 << 24))
        self.wr32(p + 4, (0xE5000000 | ((y & 0x7FF) << 11) | (x & 0x7FF)) & 0xFFFFFFFF)
        self.wr32(p + 8, 0)
        return 0

    # ------------------------------------------------------- service dispatch
    def call_service(self, name, r0, r1, r2, r3):
        # CD-ROM services
        if name == "CdControl":
            return self.cd_cw(r0, r1, r2, False)
        if name == "CdControlF":
            return self.cd_cw(r0, r1, 0, True)
        if name == "CdControlB":
            if not self.cd_cw(r0, r1, r2, False):
                return 0
            return 1 if self.cd_sync(0, r2) == 2 else 0
        if name == "CdReady":
            return self.cd_ready(r0, r1)
        if name == "CdGetSector":
            return self.cd_getsector(r0, r1)
        if name == "CdSync":
            return self.cd_sync(r0, r1)
        if name == "CdInit":
            self.cd_last_intr = 2
            return 1
        if name == "CdReset":
            self.cd_read_active = False
            self.cd_sector_valid = False
            self.cd_status = 0
            self.cd_last_intr = 2
            return 1
        if name == "CdLastCom":
            return getattr(self, "cd_last_com", 0)
        if name == "CdMix":
            return 1
        if name == "CdRead":
            return self.svc_CdRead(r0, r1, r2)
        if name == "CdRead2":
            return self.svc_CdRead2(r0)
        if name == "CdReadSync":
            if r1:
                self.wr8(r1, 0)
            return 0
        if name == "CdSearchFile":
            return self.svc_CdSearchFile(r0, r1)
        if name == "CdReadyCallback":
            prev = self.cd_cb
            self.cd_cb = r0 & 0xFFFFFFFF
            if self.args.trace:
                print("[f%d] CdReadyCallback(%08x) (prev=%08x)" % (self.frame, self.cd_cb, prev))
            return prev
        if name == "CdDataCallback":
            prev = self.cd_data_cb
            self.cd_data_cb = r0 & 0xFFFFFFFF
            return prev
        if name == "CdIntToPos":
            self.uc.mem_write(r1, pos_bcd(r0)[:3])
            return r1
        if name == "CdPosToInt":
            return self.cd_pos_to_int(r0) & 0xFFFFFFFF

        # Streaming / MDEC (FMV is completed in two fake frames)
        if name == "StGetNext":
            # Fake MDEC stream: every call delivers a header whose unk8
            # (frame counter) advances by one.  The game stops when
            # unk8 >= D_800E8114 (total frames in the STR).
            self.wr32(FAKE_HDR_ADDR + 8, self.str_frame & 0xFFFFFFFF)
            self.str_frame += 1
            if r0:
                self.wr32(r0, DUMMY_RING_ADDR)
            if r1:
                self.wr32(r1, FAKE_HDR_ADDR)
            return 0
        if name == "StSetStream":
            self.str_frame = 0
            return 0
        if name in ("StSetRing", "StUnSetRing", "StFreeRing",
                    "StCdInterrupt", "DecDCTReset", "DecDCTin", "DecDCTout",
                    "DecDCToutCallback", "DecDCTvlc"):
            return 0

        # GPU
        if name == "ResetGraph":
            return 0
        if name == "InitGeom":
            return 0
        if name == "SetGeomOffset":
            return 0
        if name == "SetGeomScreen":
            return 0
        if name == "SetDispMask":
            return 0
        if name == "DrawSync":
            return 0
        if name == "DrawSyncCallback":
            return 0
        if name == "ClearImage":
            return 0
        if name == "LoadImage":
            return 0
        if name == "MoveImage":
            return 0
        if name == "PutDispEnv":
            return 0
        if name == "PutDrawEnv":
            return 0
        if name == "DrawOTag":
            return 0
        if name == "ClearOTagR":
            return 0
        if name == "GetTPage":
            return self.get_tpage(r0, r1, r2, r3)
        if name == "SetDefDrawEnv":
            h = s32(self.rd32(self.uc.reg_read(UC_ARM_REG_SP)))
            return self.gpu_set_drawenv(r0, s32(r1), s32(r2), s32(r3), h)
        if name == "SetDefDispEnv":
            h = s32(self.rd32(self.uc.reg_read(UC_ARM_REG_SP)))
            return self.gpu_set_dispenv(r0, s32(r1), s32(r2), s32(r3), h)
        if name == "SetDrawMode":
            tw = self.rd32(self.uc.reg_read(UC_ARM_REG_SP))
            return self.gpu_setdrawmode(r0, r1, r2, r3, tw)
        if name == "SetDrawArea":
            return self.gpu_setdrawarea(r0, r1)
        if name == "SetDrawOffset":
            return self.gpu_setdrawoffset(r0, r1)

        # PAD
        if name == "PadInitDirect":
            return 0
        if name == "PadStartCom":
            return 0
        if name == "ChangeClearPAD":
            return 0
        if name == "PadInfoMode":
            return 0
        if name == "PadGetState":
            return 2
        if name == "PadSetAct":
            return 0
        if name == "PadSetActAlign":
            return 0
        if name in ("_padIntPad", "_padIsVsync"):
            return 0

        # SPU / sound
        if name == "SsVabTransCompleted":
            return 1
        if name == "SsVabTransBodyPartly":
            return r2
        if name == "SsUtGetVagAtr":
            if r3:
                self.uc.mem_write(r3, b"\x00" * 0x20)
            return 0
        if name == "SpuGetKeyStatus":
            return 0
        if name in ("SsVabOpenHeadSticky", "SsSepOpenJ", "SsSeqCalledTbyT",
                    "SsInit", "SsStart", "SsEnd", "SsQuit", "SsSetTableSize",
                    "SsSetTickMode", "SsUtSetReverbType", "SsUtReverbOn",
                    "SsUtReverbOff", "SsUtSetReverbDepth", "SsSetMVol",
                    "SsSetSerialAttr", "SsSetSerialVol", "SsSetMono",
                    "SsSetStereo", "SsSepClose", "SsSepSetVol",
                    "SsUtKeyOffV", "SsUtKeyOnV", "SsUtSetVVol",
                    "SsVabClose", "SpuSetTransferMode",
                    "_SpuIsInAllocateArea_", "_spu_t", "WaitEvent"):
            return 0
        if (name.startswith("_Ss") or name.startswith("dmy_")):
            return 0

        # Events / memory card
        if name in ("ResetCallback", "StopCallback", "InitCARD", "StartCARD",
                    "_bu_init", "InitMemcards", "_card_clear", "_card_info",
                    "_card_load"):
            return 0
        if name == "OpenEvent":
            eid = self.event_next
            self.event_next += 1
            return eid
        if name == "EnableEvent":
            return 1
        if name == "TestEvent":
            return 0

        # libc / math
        if name == "memcpy":
            if r2:
                data = bytes(self.uc.mem_read(r1, r2))
                self.uc.mem_write(r0, data)
            return r0
        if name == "memset":
            if r2:
                self.uc.mem_write(r0, bytes([r1 & 0xFF]) * r2)
            return r0
        if name == "strcpy":
            s = bytearray()
            for i in range(4096):
                c = self.rd8(r1 + i)
                s.append(c)
                if c == 0:
                    break
            self.uc.mem_write(r0, bytes(s))
            return r0
        if name in ("printf", "format"):
            return 0
        if name == "open":
            return 0xFFFFFFFF
        if name in ("close", "read", "write", "firstfile", "nextfile"):
            return 0
        if name == "rsin":
            a = s32(r0)
            return int(round(math.sin(a * 2.0 * math.pi / 4096.0) * 4096.0)) & 0xFFFFFFFF
        if name == "rcos":
            a = s32(r0)
            return int(round(math.cos(a * 2.0 * math.pi / 4096.0) * 4096.0)) & 0xFFFFFFFF
        if name == "ratan2":
            y = s32(r0)
            x = s32(r1)
            return int(round(math.atan2(y, x) * 4096.0 / (2.0 * math.pi))) & 0xFFF

        if name == "L_800EEFCC_ovl07":
            return 0

        # Unknown asm-only or psyq service: default 0 and log once.
        self.unknown_stubs[name] = self.unknown_stubs.get(name, 0) + 1
        if self.unknown_stubs[name] <= 3:
            print("[f%d] UNIMPLEMENTED stub %s(r0=%08x r1=%08x r2=%08x r3=%08x)" %
                  (self.frame, name, r0, r1, r2, r3))
        return 0

    # ------------------------------------------------------------ scheduler
    def save_ctx(self, pc, r0=None):
        ctx = {r: self.uc.reg_read(r) for r in REGS}
        ctx["cpsr"] = self.uc.reg_read(UC_ARM_REG_CPSR)
        ctx["pc"] = pc & 0xFFFFFFFF
        if r0 is not None:
            ctx[UC_ARM_REG_R0] = r0 & 0xFFFFFFFF
        return ctx

    def load_ctx(self, ctx):
        for r in REGS:
            self.uc.reg_write(r, ctx.get(r, 0) & 0xFFFFFFFF)
        cpsr = ctx.get("cpsr", CPSR_THUMB_SYS) & 0xFFFFFFFF
        self.uc.reg_write(UC_ARM_REG_CPSR, cpsr)
        self.uc.reg_write(UC_ARM_REG_R0, ctx.get(UC_ARM_REG_R0, 0) & 0xFFFFFFFF)
        pc = ctx.get("pc", 0) & 0xFFFFFFFF
        if (pc & 1) == 0:
            pc |= 1
        self.uc.reg_write(UC_ARM_REG_PC, pc)

    def new_thread_ctx(self, th):
        ctx = {r: 0 for r in REGS}
        ctx[UC_ARM_REG_SP] = th.sp & 0xFFFFFFFF
        ctx[UC_ARM_REG_LR] = THREAD_EXIT_ADDR | 1
        ctx["cpsr"] = CPSR_THUMB_SYS
        ctx["pc"] = (th.fn | 1) & 0xFFFFFFFF
        return ctx

    def ret_pc(self):
        lr = self.uc.reg_read(UC_ARM_REG_LR)
        if lr == 0:
            self.fail("return with LR=0")
            return 1
        if (lr & 1) == 0:
            lr |= 1
        return lr

    def return_to_caller(self):
        self.uc.reg_write(UC_ARM_REG_PC, self.ret_pc())

    def do_open_th(self, fn, sp, gp):
        if fn == 0 or sp == 0:
            return 0xFFFFFFFF
        tid = self.next_tid
        self.next_tid += 1
        handle = HANDLE_BASE + tid * 0x100
        th = ThreadCtx(tid, handle, fn & 0xFFFFFFFF, sp & 0xFFFFFFFF, gp & 0xFFFFFFFF)
        th.state = "new"
        self.threads[tid] = th
        self.handle_to_tid[handle] = tid
        if self.args.trace:
            print("[f%d] OpenTh(fn=%08x sp=%08x gp=%08x) -> tid=%d handle=%08x" %
                  (self.frame, fn, sp, gp, tid, handle))
        return handle

    def do_close_th(self, handle):
        handle &= 0xFFFFFFFF
        tid = self.handle_to_tid.get(handle)
        if tid is None:
            return 0
        th = self.threads.get(tid)
        if th is None or th.state in ("closed", "exited"):
            return 0
        if tid == self.current_tid:
            th.state = "closed"
        else:
            th.state = "closed"
            th.ctx = None
        self.handle_to_tid.pop(handle, None)
        if self.args.trace:
            print("[f%d] CloseTh(%08x) tid=%d -> 1" % (self.frame, handle, tid))
        return 1

    def do_change_th(self, handle):
        handle &= 0xFFFFFFFF
        cur = self.threads[self.current_tid]
        if handle == YIELD_HANDLE:
            target_tid = cur.resumer
            if target_tid is None:
                self.fail("tid %d yielded with no resumer" % cur.tid)
                return
            if cur.state not in ("closed", "exited"):
                cur.ctx = self.save_ctx(self.uc.reg_read(UC_ARM_REG_LR), r0=1)
                cur.state = "suspended"
            target = self.threads.get(target_tid)
            if target is None or target.ctx is None or target.state in ("closed", "exited"):
                self.fail("yield target tid=%s invalid state=%s" %
                          (target_tid, getattr(target, "state", None)))
                return
            target.state = "running"
            self.current_tid = target_tid
            self.sched_switches += 1
            self.load_ctx(target.ctx)
            return
        tid = self.handle_to_tid.get(handle)
        if tid is None:
            self.uc.reg_write(UC_ARM_REG_R0, 0)
            self.return_to_caller()
            return
        target = self.threads.get(tid)
        if target is None or target.state in ("closed", "exited"):
            self.uc.reg_write(UC_ARM_REG_R0, 0)
            self.return_to_caller()
            return
        if target is cur:
            self.uc.reg_write(UC_ARM_REG_R0, 1)
            self.return_to_caller()
            return
        if cur.state not in ("closed", "exited"):
            cur.ctx = self.save_ctx(self.uc.reg_read(UC_ARM_REG_LR), r0=1)
            cur.state = "suspended"
        target.resumer = cur.tid
        if target.state == "new":
            target.ctx = self.new_thread_ctx(target)
            target.state = "running"
            self.current_tid = tid
            self.sched_switches += 1
            if self.args.trace:
                print("[f%d] ChangeTh start tid=%d fn=%08x sp=%08x" %
                      (self.frame, tid, target.fn, target.sp))
            self.load_ctx(target.ctx)
        elif target.state == "suspended":
            target.state = "running"
            self.current_tid = tid
            self.sched_switches += 1
            self.load_ctx(target.ctx)
        else:
            self.fail("ChangeTh to running thread tid=%d" % tid)

    def thread_exit(self):
        cur = self.threads[self.current_tid]
        cur.state = "closed"
        cur.ctx = None
        self.handle_to_tid.pop(cur.handle, None)
        target_tid = cur.resumer
        if target_tid is None:
            self.stop("thread exit with no resumer")
            return
        target = self.threads.get(target_tid)
        if target is None or target.ctx is None or target.state in ("closed", "exited"):
            self.fail("thread exit target tid=%s invalid" % target_tid)
            return
        target.state = "running"
        self.current_tid = target_tid
        self.sched_switches += 1
        if self.args.trace:
            print("[f%d] thread tid=%d exited, resuming tid=%d" % (self.frame, cur.tid, target_tid))
        self.load_ctx(target.ctx)

    # ------------------------------------------------------------- VSync/CD
    def advance_frames(self, n):
        for _ in range(n):
            self.frame += 1
            self.apply_pad_for_frame()
            if self.jump_stage is not None and not self._jumped:
                g = self.rd(self.addr_gps, 0x60)
                if g[0] == 1:
                    c, d, cid, sel, char = self.jump_stage
                    buf = bytearray(g)
                    buf[0] = 7; buf[1] = 0; buf[2] = 0; buf[3] = 0
                    for i in range(16):
                        buf[0x35 + i] = 0
                    buf[0x0C] = c & 0xFF
                    buf[0x0D] = d & 0xFF
                    buf[0x1D] = cid & 0xFF
                    buf[0x1E] = 0xFF
                    buf[0x41] = sel & 0xFF
                    buf[0x44] = char & 0xFF
                    buf[0x46] = 0x20
                    buf[0x47] = 0x20
                    self.uc.mem_write(self.addr_gps, bytes(buf))
                    self._jumped = True
                    print("JUMPED stage c=%d d=%d id=%d sel=%d char=%d at frame %d" %
                          (c, d, cid, sel, char, self.frame), flush=True)
            if self.frame % 10 == 0 or self.frame == 1:
                self.maybe_log_state()
            if self.args.frames and self.frame >= self.args.frames:
                self.stop("frame limit %d reached" % self.args.frames)
                return

    def invoke_cd_callback(self):
        cb = self.cd_cb
        if not cb:
            return
        self.cb_budget -= 1
        self.cd_stats["callbacks"] += 1
        for r in REGS:
            self.uc.reg_write(r, 0)
        self.uc.reg_write(UC_ARM_REG_SP, CB_STACK_TOP)
        self.uc.reg_write(UC_ARM_REG_LR, CALLBACK_RET_ADDR | 1)
        self.uc.reg_write(UC_ARM_REG_CPSR, CPSR_THUMB_SYS)
        self.uc.reg_write(UC_ARM_REG_PC, (cb | 1) & 0xFFFFFFFF)

    def on_callback_return(self):
        if self.cd_read_active and self.cd_cb and self.cb_budget > 0 and self.vsync_stack:
            self.invoke_cd_callback()
            return
        if not self.vsync_stack:
            self.fail("callback return with empty VSync stack")
            return
        cont = self.vsync_stack.pop()
        self.load_ctx(cont)

    def do_vsync(self, mode, lr):
        mode = s32(mode)
        if mode < 0:
            self.uc.reg_write(UC_ARM_REG_R0, self.frame & 0xFFFFFFFF)
            self.return_to_caller()
            return
        ret = 0
        frames = 0
        if mode == 0:
            frames = 1
        elif mode > 0:
            frames = mode
        if frames > 0:
            self.advance_frames(frames)
            self.cb_budget += frames
            if self.cd_read_active and self.cd_cb and self.cb_budget > 0:
                cont = self.save_ctx(self.ret_pc(), r0=ret)
                self.vsync_stack.append(cont)
                self.invoke_cd_callback()
                return
        self.uc.reg_write(UC_ARM_REG_R0, ret & 0xFFFFFFFF)
        self.return_to_caller()

    # -------------------------------------------------------------- intr
    def on_intr(self, uc, intno, user_data):
        try:
            pc = uc.reg_read(UC_ARM_REG_PC)
            if intno != 2:
                self.fail("unexpected interrupt intno=%d pc=%08x" % (intno, pc))
                return
            svc_addr = (pc - 2) & 0xFFFFFFFF
            if svc_addr == THREAD_EXIT_ADDR:
                self.thread_exit()
                return
            if svc_addr == CALLBACK_RET_ADDR:
                self.on_callback_return()
                return
            name = self.stub_by_addr.get(svc_addr)
            if name is None:
                print("[f%d] UNKNOWN SVC at %08x lr=%08x r0=%08x" %
                      (self.frame, svc_addr, uc.reg_read(UC_ARM_REG_LR), uc.reg_read(UC_ARM_REG_R0)))
                self.fail("unknown SVC at %08x" % svc_addr)
                return
            self.stub_counts[name] = self.stub_counts.get(name, 0) + 1
            if name not in self.stub_first:
                self.stub_first[name] = (self.frame, svc_addr)
                if self.args.trace or name in self.asm_only or name.startswith("x5_b_dispatch"):
                    print("[f%d] first call %s @%08x r0=%08x r1=%08x r2=%08x r3=%08x" %
                          (self.frame, name, svc_addr, uc.reg_read(UC_ARM_REG_R0),
                           uc.reg_read(UC_ARM_REG_R1), uc.reg_read(UC_ARM_REG_R2),
                           uc.reg_read(UC_ARM_REG_R3)))
            if name == "__x5_noop_handler":
                self.return_to_caller()
                return
            if name == "__x5_stub_func":
                uc.reg_write(UC_ARM_REG_R0, 0)
                uc.reg_write(UC_ARM_REG_R1, 0)
                self.return_to_caller()
                return
            if svc_addr in self.b_dispatch_targets:
                target = self.b_dispatch_targets[svc_addr]
                if self.args.trace:
                    print("[f%d] b_dispatch %s -> %08x" % (self.frame, name, target))
                uc.reg_write(UC_ARM_REG_PC, target | 1)
                return
            r0 = uc.reg_read(UC_ARM_REG_R0)
            r1 = uc.reg_read(UC_ARM_REG_R1)
            r2 = uc.reg_read(UC_ARM_REG_R2)
            r3 = uc.reg_read(UC_ARM_REG_R3)
            if name == "ChangeTh":
                self.do_change_th(r0)
                return
            if name == "OpenTh":
                ret = self.do_open_th(r0, r1, r2)
                uc.reg_write(UC_ARM_REG_R0, ret & 0xFFFFFFFF)
                self.return_to_caller()
                return
            if name == "CloseTh":
                ret = self.do_close_th(r0)
                uc.reg_write(UC_ARM_REG_R0, ret & 0xFFFFFFFF)
                self.return_to_caller()
                return
            if name in ("EnterCriticalSection", "ExitCriticalSection"):
                uc.reg_write(UC_ARM_REG_R0, 0)
                self.return_to_caller()
                return
            if name == "VSync":
                self.do_vsync(r0, uc.reg_read(UC_ARM_REG_LR))
                return
            ret = self.call_service(name, r0, r1, r2, r3)
            uc.reg_write(UC_ARM_REG_R0, ret & 0xFFFFFFFF)
            self.return_to_caller()
        except Exception as e:
            traceback.print_exc()
            self.fail("exception in intr: %s" % e)

    def fail(self, msg):
        if not self.stop_flag:
            self.stop_reason = "FAIL: " + msg
            self.crash = msg
            print("[f%d] %s" % (self.frame, self.stop_reason))
        self.stop_flag = True
        try:
            self.uc.emu_stop()
        except Exception:
            pass

    def stop(self, reason):
        if not self.stop_flag:
            self.stop_reason = reason
            print("[f%d] STOP: %s" % (self.frame, reason))
        self.stop_flag = True
        try:
            self.uc.emu_stop()
        except Exception:
            pass

    # ----------------------------------------------------------- reporting
    def state_tuple(self):
        try:
            s = self.rd(self.addr_D_800D1F28, 16)
            a = self.rd(self.addr_D_8009A420, 16)
            g = self.rd(self.addr_gps, 16)
            return (
                s[0], s[1], s[2], s[3], s[0x0D], s[0x0E],
                a[4], a[7],
                self.rd8(self.addr_D_80070EA0),
                self.rd8(self.addr_D_8009811C),
                self.rd8(self.addr_D_80091D50),
                self.rd8(self.addr_D_800E5BE9) if hasattr(self, "addr_D_800E5BE9") else 0,
                self.rd32(self.addr_D_800E5A24) if hasattr(self, "addr_D_800E5A24") else 0,
                self.rd32(self.addr_D_800E5A30) if hasattr(self, "addr_D_800E5A30") else 0,
                g[0], g[1], g[2], g[3], g[0x0C], g[0x0D],
            )
        except Exception:
            return None

    def log_state(self, force=False):
        st = self.state_tuple()
        if st is None:
            return
        if not force and st == self.last_logged_state:
            return
        self.last_logged_state = st
        extra = ""
        try:
            gp = self.sym("g_Player")
            def s8v(v):
                return v - 256 if v >= 128 else v
            gps = self.rd(self.addr_gps, 0x20)
            extra = " a1c=%08x a2c=%08x a18=%d bd8=%08x be0=%08x a40=%d d1f8=%08x e794=%08x px=%08x py=%08x u4=%d act=%d ast=%d php=%d pat=%04x pp=%04x fac=%d d3=%d d0=%d d1=%d d2=%d d4=%d gF=%d g10=%d g1D=%d g1E=%d g1F=%d cc=%d xv=%08x w44=%08x b67=%d b89=%02x bce=%d chr=%d arm=%d atbl=%08x acur=%08x aidx=%d" % (
                self.rd32(self.sym("D_800E5A1C")),
                self.rd32(self.sym("D_800E5A2C")),
                self.rd32(self.sym("D_800E5A18")),
                self.rd32(self.sym("D_800E5BD8")),
                self.rd32(self.sym("D_800E5BE0")),
                self.rd32(self.sym("D_800E5A40")),
                self.rd32(self.addr_scratchpad),
                self.rd32(self.sym("D_8009E794")),
                self.rd32(gp + 8),
                self.rd32(gp + 0xC),
                s8v(self.rd8(gp + 4)),
                s8v(self.rd8(gp + 5)),
                s8v(self.rd8(gp + 6)),
                s8v(self.rd8(gp + 0x5C)),
                self.rd16(gp + 0x7C),
                self.rd16(gp + 0x80),
                self.rd8(gp + 0x15),
                self.rd8(gp + 0xD3),
                s8v(self.rd8(gp + 0xD0)),
                s8v(self.rd8(gp + 0xD1)),
                s8v(self.rd8(gp + 0xD2)),
                s8v(self.rd8(gp + 0xD4)),
                s8v(gps[0x0F]),
                s8v(gps[0x10]),
                s8v(gps[0x1D]),
                s8v(gps[0x1E]),
                s8v(gps[0x1F]),
                s8v(self.rd8(gp + 0xCC)),
                self.rd32(gp + 0x20),
                self.rd32(gp + 0x44),
                s8v(self.rd8(gp + 0x67)),
                self.rd8(gp + 0x89),
                s8v(self.rd8(gp + 0xCE)),
                s8v(self.rd8(gp + 2)),
                self.rd8(gp + 0xFA),
                self.rd32(gp + 0x30),
                self.rd32(gp + 0x34),
                self.rd8(gp + 0x17),
            )
        except Exception:
            pass
        print("[f%5d] task=%d sub=%d p2=%d p3=%d pD=%d pE=%d a4=%d a7=%d title=%d cd=%d l50=%d idx=%d lba=%d m30=%d gps=%d,%d,%d,%d c=%d d=%d%s" % (
            (self.frame,) + tuple(st) + (extra,)))

    def maybe_log_state(self):
        st = self.state_tuple()
        if st is None:
            return
        if self.args.trace_frames and self.frame % self.args.trace_frames == 0:
            self.log_state(True)
        elif st != self.last_logged_state:
            self.log_state(True)

    def dump_registers(self):
        print("  PC=%08x LR=%08x SP=%08x CPSR=%08x" % (
            self.uc.reg_read(UC_ARM_REG_PC),
            self.uc.reg_read(UC_ARM_REG_LR),
            self.uc.reg_read(UC_ARM_REG_SP),
            self.uc.reg_read(UC_ARM_REG_CPSR)))
        print("  " + " ".join("R%d=%08x" % (i, self.uc.reg_read(REGS[i])) for i in range(13)))
        pc = self.uc.reg_read(UC_ARM_REG_PC) & ~1
        try:
            code = bytes(self.uc.mem_read(pc - 16, 48))
            if Cs is not None:
                md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
                for insn in md.disasm(code, pc - 16):
                    mark = ">>" if insn.address == pc else "  "
                    print("  %s %08x: %s %s" % (mark, insn.address, insn.mnemonic, insn.op_str))
            else:
                print("  code:", code.hex())
        except Exception as e:
            print("  disasm failed:", e)
        print("  threads: current=%d" % self.current_tid)
        for tid, th in sorted(self.threads.items()):
            print("    tid=%d handle=%08x state=%s fn=%08x sp=%08x resumer=%s" % (
                tid, th.handle, th.state, th.fn, th.sp, th.resumer))

    def print_summary(self):
        print("=" * 70)
        print("STOP:", self.stop_reason)
        print("frames=%d switches=%d cd_stats=%s" % (self.frame, self.sched_switches, self.cd_stats))
        self.log_state(True)
        print("stub call counts (top 60):")
        for name, cnt in sorted(self.stub_counts.items(), key=lambda kv: -kv[1])[:60]:
            print("  %-36s %8d" % (name, cnt))
        if self.unknown_stubs:
            print("unimplemented stubs:")
            for name, cnt in sorted(self.unknown_stubs.items(), key=lambda kv: -kv[1]):
                print("  %-36s %8d" % (name, cnt))
        if self.stub_first:
            asm_called = [(n, c) for n, c in self.stub_counts.items() if n in self.asm_only]
            if asm_called:
                print("asm_only stubs called:")
                for n, c in sorted(asm_called):
                    print("  %-36s %8d (first f%d)" % (n, c, self.stub_first[n][0]))
            bd_called = [(n, c) for n, c in self.stub_counts.items() if n in self.b_dispatch_names]
            if bd_called:
                print("b_dispatch stubs called:")
                for n, c in sorted(bd_called):
                    print("  %-36s %8d (first f%d)" % (n, c, self.stub_first[n][0]))
        if self.crash:
            self.dump_registers()

    # ----------------------------------------------------------------- run
    def run(self):
        max_frames = self.args.frames
        chunk = self.args.chunk
        start_pc = self.sym("main") | 1
        self.uc.reg_write(UC_ARM_REG_SP, SP_INIT)
        self.uc.reg_write(UC_ARM_REG_LR, 0)
        t0 = time.time()
        first = True
        print("starting main at %08x, max_frames=%d" % (start_pc, max_frames))
        while not self.stop_flag:
            if max_frames and self.frame >= max_frames:
                self.stop("frame limit %d reached" % max_frames)
                break
            if first:
                pc = start_pc
                first = False
            else:
                pc = self.uc.reg_read(UC_ARM_REG_PC)
                cpsr = self.uc.reg_read(UC_ARM_REG_CPSR)
                if cpsr & 0x20:
                    pc = (pc & ~1) | 1
            try:
                self.uc.emu_start(pc, 0, count=chunk)
            except UcError as e:
                self.fail("UcError: %s" % e)
                break
            self.total_insns_chunks += 1
            if self.stop_flag:
                break
            if max_frames and self.frame >= max_frames:
                self.stop("frame limit %d reached" % max_frames)
                break
            if self.args.timeout and (time.time() - t0) > self.args.timeout:
                self.stop("wall timeout %.1fs" % self.args.timeout)
                break
        self.print_summary()
        return 0 if not self.crash else 1


def parse_args(argv):
    p = argparse.ArgumentParser(description="Mega Man X5 native ARM9 Unicorn harness")
    p.add_argument("--frames", type=int, default=1200, help="max frames to emulate (0=unlimited)")
    p.add_argument("--chunk", type=int, default=2000000, help="instructions per emu_start chunk")
    p.add_argument("--trace", action="store_true", help="trace stub calls/CD events")
    p.add_argument("--input", default="", help="input schedule, e.g. 60:START:2,120:CROSS:2")
    p.add_argument("--auto-start", default="", help="comma separated frames to press START for 2 frames")
    p.add_argument("--timeout", type=float, default=0, help="wall clock timeout in seconds (0=off)")
    p.add_argument("--trace-frames", type=int, default=0, help="log state every N frames")
    p.add_argument("--jump-stage", default=None,
                   help="cheat: C,D[,ID,SEL,CHAR] after init_new_game (state 1)")
    return p.parse_args(argv)


def main(argv=None):
    args = parse_args(sys.argv[1:] if argv is None else argv)
    if args.auto_start:
        args.auto_start = [int(x, 0) for x in args.auto_start.split(",") if x.strip()]
    else:
        args.auto_start = []
    emu = X5Emulator(args)
    return emu.run()


if __name__ == "__main__":
    sys.exit(main())
