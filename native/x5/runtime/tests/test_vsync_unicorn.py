#!/usr/bin/env python3
"""ARM/Thumb integration test for the native X5 VSync/CD callback runtime.

Builds x5_frame.c + x5_frame_asm.S + x5_tasks.c + x5_tasks_asm.S + the bare
metal harness with devkitARM, loads the linked binary into Unicorn at
0x02100000 and runs test_main() (Thumb) on the emulated ARM946 RAM layout.
Verifies VSync mode handling, pad bytes, present hook, CD callback stack
contract (SP=0x02F80000, r0-r11=0, LR=trampoline, CPSR SYS/Thumb/IF masked),
callback budget, and callback ChangeTh/YIELD/thread-exit interactions.

Run from native/x5/runtime/tests:
    /home/law/.local/x5env/bin/python test_vsync_unicorn.py
or pass --keep / --no-build.
"""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE, UC_HOOK_MEM_INVALID, UC_PROT_ALL
from unicorn.arm_const import (
    UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
    UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7,
    UC_ARM_REG_R8, UC_ARM_REG_R9, UC_ARM_REG_R10, UC_ARM_REG_R11,
    UC_ARM_REG_R12, UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC,
    UC_ARM_REG_CPSR,
)

HERE = Path(__file__).resolve().parent
RUNTIME = HERE.parent
ROOT = RUNTIME.parents[2]
SDK = ROOT / "ambiente/sdk/devkitARM/bin"
GCC = str(SDK / "arm-none-eabi-gcc")
NM = str(SDK / "arm-none-eabi-nm")
OBJCOPY = str(SDK / "arm-none-eabi-objcopy")
OBJDUMP = str(SDK / "arm-none-eabi-objdump")

BASE = 0x02100000
RAM_BASE = 0x02000000
RAM_SIZE = 0x01000000

CFLAGS = [
    "-std=gnu11", "-Os", "-mcpu=arm946e-s", "-mfloat-abi=soft",
    "-fno-builtin", "-ffunction-sections", "-fdata-sections",
    "-fno-asynchronous-unwind-tables", "-fno-unwind-tables",
    "-mthumb-interwork", "-I", str(RUNTIME),
]


def run(cmd, **kw):
    print("+", " ".join(str(c) for c in cmd))
    return subprocess.run([str(c) for c in cmd], check=True, **kw)


def parse_symbols(path):
    out = subprocess.check_output([NM, str(path)], text=True)
    syms = {}
    for line in out.splitlines():
        p = line.split()
        if len(p) >= 3:
            try:
                syms[p[2]] = int(p[0], 16)
            except ValueError:
                pass
    return syms


def build(tmp):
    objs = []
    def cc(name, src, extra):
        obj = tmp / (name + ".o")
        run([GCC, *CFLAGS, *extra, "-c", str(src), "-o", str(obj)])
        objs.append(obj)

    cc("x5_frame", RUNTIME / "x5_frame.c", ["-mthumb"])
    cc("x5_frame_asm", RUNTIME / "x5_frame_asm.S", ["-marm"])
    cc("x5_tasks", RUNTIME / "x5_tasks.c", ["-marm"])
    cc("x5_tasks_asm", RUNTIME / "x5_tasks_asm.S", ["-marm"])
    cc("harness", HERE / "test_arm_harness.c", ["-mthumb"])

    elf = tmp / "test_arm.elf"
    run([GCC, "-nostdlib", "-Wl,-T," + str(HERE / "test_arm.ld"),
         "-Wl,--gc-sections", "-Wl,-e,test_main",
         "-Wl,--no-warn-rwx-segments", *objs, "-o", str(elf)])
    bin_path = tmp / "test_arm.bin"
    run([OBJCOPY, "-O", "binary", str(elf), str(bin_path)])
    return elf, bin_path, parse_symbols(elf)


def main():
    keep = "--keep" in sys.argv
    no_build = "--no-build" in sys.argv
    tmp = Path(tempfile.mkdtemp(prefix="x5unicorn-"))
    elf = tmp / "test_arm.elf"
    bin_path = tmp / "test_arm.bin"
    if no_build and (tmp / "syms.txt").exists():
        syms = {}
        for line in (tmp / "syms.txt").read_text().splitlines():
            p = line.split()
            if len(p) >= 3:
                syms[p[2]] = int(p[0], 16)
    else:
        elf, bin_path, syms = build(tmp)
        (tmp / "syms.txt").write_text(
            "\n".join("%08x %s" % (v, k) for k, v in sorted(syms.items(), key=lambda kv: kv[1])))
    print("symbols:", {k: hex(syms[k]) for k in (
        "test_main", "cb_simple", "cb_switch_exit", "cb_switch_yield",
        "x5_cb_return_trampoline", "g_fail", "g_done", "g_step") if k in syms})

    uc = Uc(UC_ARCH_ARM, UC_MODE_ARM)
    uc.mem_map(RAM_BASE, RAM_SIZE, UC_PROT_ALL)
    code = bin_path.read_bytes()
    uc.mem_write(BASE, code)

    # Record callback entry register state (r0-r11=0, r12=cb|1, SP/LR/CPSR).
    cb_events = []
    cb_addrs = {
        syms["cb_simple"] & ~1: "cb_simple",
        syms["cb_switch_exit"] & ~1: "cb_switch_exit",
        syms["cb_switch_yield"] & ~1: "cb_switch_yield",
        syms["cb_yield_thread"] & ~1: "cb_yield_thread",
    }

    def on_cb(uc_, address, size, user):
        name = cb_addrs.get(address & ~1)
        if name is None:
            return
        regs = [uc_.reg_read(r) for r in (
            UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
            UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7,
            UC_ARM_REG_R8, UC_ARM_REG_R9, UC_ARM_REG_R10, UC_ARM_REG_R11,
            UC_ARM_REG_R12)]
        cb_events.append({
            "name": name,
            "r0_11": regs[:12],
            "r12": regs[12],
            "sp": uc_.reg_read(UC_ARM_REG_SP),
            "lr": uc_.reg_read(UC_ARM_REG_LR),
            "cpsr": uc_.reg_read(UC_ARM_REG_CPSR),
            "pc": uc_.reg_read(UC_ARM_REG_PC),
        })

    for addr in cb_addrs:
        uc.hook_add(UC_HOOK_CODE, on_cb, begin=addr, end=addr)

    faults = []
    def on_mem_invalid(uc_, access, address, size, value, user):
        faults.append((access, address, size, value, uc_.reg_read(UC_ARM_REG_PC)))
        return False
    uc.hook_add(UC_HOOK_MEM_INVALID, on_mem_invalid)

    # Match emulator entry conventions: SYS mode, Thumb, IRQ/FIQ masked.
    entry = (syms["test_main"] | 1) & 0xFFFFFFFF
    uc.reg_write(UC_ARM_REG_CPSR, 0x1F3)
    uc.reg_write(UC_ARM_REG_SP, 0x02FF0000)
    uc.reg_write(UC_ARM_REG_LR, 0)
    for r in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
              UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7,
              UC_ARM_REG_R8, UC_ARM_REG_R9, UC_ARM_REG_R10, UC_ARM_REG_R11,
              UC_ARM_REG_R12):
        uc.reg_write(r, 0)
    uc.reg_write(UC_ARM_REG_PC, entry)

    g_done = syms["g_done"]
    g_fail = syms["g_fail"]
    g_step = syms["g_step"]
    try:
        uc.emu_start(entry, 0, count=3000000)
    except Exception as exc:
        print("emulation stopped with exception:", exc)
        print("pc=%08x lr=%08x sp=%08x cpsr=%08x" % (
            uc.reg_read(UC_ARM_REG_PC), uc.reg_read(UC_ARM_REG_LR),
            uc.reg_read(UC_ARM_REG_SP), uc.reg_read(UC_ARM_REG_CPSR)))
        print("faults:", faults)
        print("cb_events:", cb_events)
        return 1

    def rd32(addr):
        b = bytes(uc.mem_read(addr, 4))
        return int.from_bytes(b, "little")
    done = rd32(g_done)
    fail = rd32(g_fail)
    step = rd32(g_step)
    print("done=%x fail=%d step=%x pc=%08x sp=%08x cpsr=%08x callbacks=%d" % (
        done, fail, step, uc.reg_read(UC_ARM_REG_PC),
        uc.reg_read(UC_ARM_REG_SP), uc.reg_read(UC_ARM_REG_CPSR),
        len(cb_events)))

    ok = True
    if done != 1:
        print("FAIL: test_main did not finish (faults=%r)" % (faults,))
        ok = False
    if fail != 0:
        print("FAIL: harness CHECK code %d failed" % fail)
        ok = False
    if step != 0xA5A5:
        print("FAIL: final marker missing (0x%x)" % step)
        ok = False

    tramp = syms["x5_cb_return_trampoline"]
    print("callback trampoline symbol = 0x%08x" % tramp)
    if not cb_events:
        print("FAIL: no callback entry events recorded")
        ok = False
    for idx, ev in enumerate(cb_events):
        print("cb[%d] %s sp=%08x lr=%08x cpsr=%08x r12=%08x r0_11=%s" % (
            idx, ev["name"], ev["sp"], ev["lr"], ev["cpsr"], ev["r12"],
            ",".join("%x" % v for v in ev["r0_11"])))
        if ev["sp"] != 0x02F80000:
            print("FAIL: callback SP != 0x02F80000")
            ok = False
        if any(v != 0 for v in ev["r0_11"]):
            print("FAIL: callback r0-r11 not zero")
            ok = False
        if (ev["lr"] & 1) == 0 or (ev["lr"] & ~1) != (tramp & ~1):
            print("FAIL: callback LR != trampoline|1")
            ok = False
        if (ev["cpsr"] & 0x20) == 0:
            print("FAIL: callback CPSR T bit not set")
            ok = False
        if (ev["cpsr"] & 0x1F) != 0x13:
            print("FAIL: callback CPSR mode not SVC (0x13)")
            ok = False
        if (ev["cpsr"] & 0xC0) != 0xC0:
            print("FAIL: callback CPSR IRQ/FIQ not masked")
            ok = False
        cb_even = syms[ev["name"]] & ~1
        if ev["r12"] != (cb_even | 1):
            print("FAIL: callback r12 != cb|1")
            ok = False
    expected_cb_calls = 2 + 1 + 1 + 3 + 1
    if len(cb_events) != expected_cb_calls:
        print("FAIL: expected %d callback entries, got %d" % (
            expected_cb_calls, len(cb_events)))
        ok = False

    if ok:
        print("test_vsync_unicorn: OK")
    if keep:
        print("build kept in", tmp)
    else:
        import shutil
        shutil.rmtree(tmp, ignore_errors=True)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
