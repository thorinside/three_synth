#!/usr/bin/env python3
"""Inspect an ARM Cortex-M7 disting NT relocatable plugin object (.o)."""

import re
import subprocess
import sys
from collections import defaultdict

# Verified Disting NT firmware/newlib float/runtime symbols allowed as undefined imports.
ALLOWED_UNDEFINED_EXACT = {
    # Disting NT API v13 host globals & functions
    "NT_globals",
    "NT_algorithmIndex",
    "NT_algorithmCount",
    "NT_getSlot",
    "NT_setParameterFromAudio",
    "NT_setParameterFromUi",
    "NT_setParameterGrayedOut",
    "NT_parameterOffset",
    "NT_updateParameterDefinition",
    "NT_updateParameterPages",
    "NT_getCpuCycleCount",
    "NT_intToString",
    "NT_floatToString",
    # Single-precision math & standard C memory primitives provided by NT firmware
    "expf",
    "exp2f",
    "logf",
    "log2f",
    "powf",
    "sinf",
    "cosf",
    "tanf",
    "tanhf",
    "sqrtf",
    "floorf",
    "ceilf",
    "roundf",
    "fabsf",
    "fmodf",
    "copysignf",
    "memcpy",
    "memmove",
    "memset",
    "strlen",
    "strncpy",
    # ARM EABI / PIC linker symbols
    "_GLOBAL_OFFSET_TABLE_",
    "__aeabi_memcpy",
    "__aeabi_memcpy4",
    "__aeabi_memcpy8",
    "__aeabi_memmove",
    "__aeabi_memmove4",
    "__aeabi_memset",
    "__aeabi_memset4",
    "__aeabi_memset8",
    "__aeabi_memclr",
    "__aeabi_memclr4",
    "__aeabi_memclr8",
    "__aeabi_idiv",
    "__aeabi_uidiv",
    "__aeabi_idivmod",
    "__aeabi_uidivmod",
    "__aeabi_uldivmod",
    "__aeabi_ldivmod",
}

FORBIDDEN_PREFIXES = (
    "__aeabi_d",   # double-precision soft-float helpers
    "__aeabi_f2d",
    "__aeabi_d2f",
    "__cxa_",      # C++ exception / static-guard runtime
    "_Unwind_",
    "_Znw",        # operator new
    "_Zna",
    "_Zdl",        # operator delete
    "_Zda",
)


def run(cmd):
    return subprocess.check_output(cmd, text=True)


def check_header(readelf, obj):
    header = run([readelf, "-h", obj])
    checks = [
        ("ELF32", "Class:.*ELF32"),
        ("little-endian", "Data:.*2's complement, little endian"),
        ("REL", "Type:.*REL \\(Relocatable file\\)"),
        ("ARM", "Machine:.*ARM"),
    ]
    for label, pattern in checks:
        if not re.search(pattern, header):
            print(f"FAIL: ELF header check failed for {label}", file=sys.stderr)
            print(header, file=sys.stderr)
            return False
    return True


def check_symbols(nm, obj):
    ok = True
    globals_out = run([nm, "-g", "--defined-only", obj])
    if not re.search(r"\bT\s+pluginEntry$", globals_out, re.MULTILINE):
        print("FAIL: global text symbol pluginEntry not exported", file=sys.stderr)
        ok = False

    undef_out = run([nm, "-u", obj])
    undefined = []
    for line in undef_out.splitlines():
        parts = line.strip().split()
        if len(parts) >= 2 and parts[0] == "U":
            undefined.append(parts[1])

    unexpected = []
    for sym in sorted(set(undefined)):
        if any(sym.startswith(p) for p in FORBIDDEN_PREFIXES):
            unexpected.append(f"{sym} (forbidden)")
        elif sym not in ALLOWED_UNDEFINED_EXACT:
            unexpected.append(f"{sym} (unallowlisted)")

    if unexpected:
        print("FAIL: disallowed undefined symbols in ARM object:", file=sys.stderr)
        for item in unexpected:
            print(f"  - {item}", file=sys.stderr)
        ok = False

    print(f"Undefined symbols ({len(undefined)}): {', '.join(sorted(set(undefined))) or '(none)'}")
    return ok


def check_relocations(readelf, obj):
    out = run([readelf, "-W", "-r", obj])
    by_sym = defaultdict(set)
    for line in out.splitlines():
        m = re.match(
            r"^[0-9a-f]+\s+[0-9a-f]+\s+(\S+)\s+(?:[0-9a-f]+\s+)?(\S+)$",
            line.strip(),
        )
        if m and m.group(1).startswith("R_ARM_"):
            by_sym[m.group(2)].add(m.group(1))

    bad = [
        (sym, sorted(types))
        for sym, types in sorted(by_sym.items())
        if "R_ARM_GOT_BREL" in types and len(types) > 1
    ]
    if bad:
        print("FAIL: R_ARM_GOT_BREL relocation collisions detected:", file=sys.stderr)
        for sym, types in bad:
            print(f"  - {sym}: {types}", file=sys.stderr)
        return False
    return True


def report_sections(readelf, obj):
    out = run([readelf, "-SW", obj])
    fast_text = 0
    dram_text = 0
    rodata = 0
    data_bss = 0
    for line in out.splitlines():
        m = re.match(
            r"^\s*\[\s*\d+\]\s+(\S+)\s+(\S+)\s+[0-9a-f]+\s+[0-9a-f]+\s+([0-9a-f]+)\s+[0-9a-f]+\s+(\S*)",
            line,
        )
        if not m:
            continue
        name, stype, size_hex, flags = m.group(1), m.group(2), m.group(3), m.group(4)
        size = int(size_hex, 16)
        if "A" not in flags:
            continue
        if name.startswith(".text.nt_dram"):
            dram_text += size
        elif "X" in flags:
            fast_text += size
        elif name.startswith(".rodata"):
            rodata += size
        elif "W" in flags or stype == "NOBITS":
            data_bss += size

    print(
        f"Section summary: fast .text={fast_text} B, .text.nt_dram={dram_text} B, "
        f".rodata={rodata} B, .data/.bss={data_bss} B"
    )


def main():
    if len(sys.argv) != 4:
        print("Usage: inspect_elf.py <arm-readelf> <arm-nm> <plugin.o>", file=sys.stderr)
        sys.exit(2)
    readelf, nm, obj = sys.argv[1], sys.argv[2], sys.argv[3]
    ok = True
    ok = check_header(readelf, obj) and ok
    ok = check_symbols(nm, obj) and ok
    ok = check_relocations(readelf, obj) and ok
    report_sections(readelf, obj)
    if not ok:
        sys.exit(1)
    print(f"OK: {obj} passed ARM ELF, symbol, and relocation checks")


if __name__ == "__main__":
    main()
