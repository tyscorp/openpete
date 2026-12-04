#!/usr/bin/env python3
"""Forced-entry harvester for handwritten `jr $reg` returns.

A few of Spyro's handwritten asm functions save `$ra` into a non-`$ra`
register and later return via `jr <that reg>` instead of the usual
`jr $ra`. Examples:

  * particle_alloc.s `func_80053570`     - saves to `$a3`
  * 42CC4.s          `func_800530C0`     - saves to `$t7`

When the recompiler translates such a function, the `jr $reg` falls into
the global dispatch table (the static analyzer can't prove which PC the
register holds). At runtime the register holds the caller's return PC
(`callsite + 8`) - but psxrecomp only registers function *entries* as
dispatch cases, so the return PC stub-misses unless we forced-entry it.

This is a generalization of the per-overlay `--forced-entry=...` flags
in scripts/regen-recomp.sh: rather than hand-listing every Stone Hill
or Artisans Homeworld particle-alloc return site, scan the handwritten
asm for the pattern, find every `jal <fn>` callsite, and emit
`<callsite>+8` into the per-binary forced-entry file.

Callsites come from two sources, unioned. The .s files give the callers
still in asm. With `--elf`, the decomp's linked psx.elf gives every
caller: each sized FUNC symbol's bytes are decoded for a `jal` whose
target is a jr-reg-return function of the same binary or of the main
executable. The ELF pass keeps a callsite once its caller is matched
into C and leaves asm/, since the binary still holds the `jal`.

Usage:
    extract_handwritten_ra_returns.py <asm-root> <out-dir> [--elf psx.elf]

`<out-dir>` is the same directory `extract_asm_dispatch_targets.py`
writes to (manifest/asm_dispatch_targets/) - this script *appends* to
the existing per-binary files, so run that script first.
"""
import argparse
import re
import struct
from collections import defaultdict
from pathlib import Path

GLABEL_RE = re.compile(r'^glabel\s+(\S+)\s*$')
ADDR_INSTR_RE = re.compile(
    r'^/\*\s+\w+\s+([0-9A-Fa-f]{8})\s+([0-9A-Fa-f]{8})\s+\*/\s*(.*)'
)
SAVE_RA_RE = re.compile(r'^addi\s+\$(\w+),\s*\$ra,\s*0x0\b')
JR_REG_RE = re.compile(r'^jr\s+\$(\w+)\b')
JAL_RE = re.compile(r'^jal\s+(\S+)')


def binary_for(asm_root: Path, path: Path) -> str:
    parts = path.relative_to(asm_root).parts
    if 'overlays' in parts:
        i = parts.index('overlays')
        if i + 1 < len(parts):
            return parts[i + 1]
    return 'main_exe'


def find_ra_save_functions(asm_root: Path) -> dict[str, tuple[str, int]]:
    """Return {func_name: (binary, entry_addr)} for handwritten functions that save
    `$ra` into a non-`$ra` register and later `jr <that reg>` in the same
    function body. Scans every .s file (the pattern shows up only in
    handwritten ones, but the check is cheap)."""
    out: dict[str, tuple[str, int]] = {}
    for path in asm_root.rglob('*.s'):
        binary = binary_for(asm_root, path)
        lines = path.read_text().splitlines()
        # Pre-pass: split into function blocks keyed by glabel.
        blocks: list[tuple[str, int, int]] = []  # (name, start, end)
        cur_name = None
        cur_start = 0
        for i, line in enumerate(lines):
            m = GLABEL_RE.match(line.strip())
            if m:
                if cur_name is not None:
                    blocks.append((cur_name, cur_start, i))
                cur_name = m.group(1)
                cur_start = i
        if cur_name is not None:
            blocks.append((cur_name, cur_start, len(lines)))

        for name, start, end in blocks:
            entry_addr = None
            saved_regs: set[str] = set()
            jr_regs: set[str] = set()
            for j in range(start, end):
                am = ADDR_INSTR_RE.match(lines[j])
                if not am:
                    continue
                addr = int(am.group(1), 16)
                rest = am.group(3).lstrip()
                if entry_addr is None:
                    entry_addr = addr
                m = SAVE_RA_RE.match(rest)
                if m and m.group(1) != 'ra':
                    saved_regs.add(m.group(1))
                m = JR_REG_RE.match(rest)
                if m and m.group(1) != 'ra':
                    jr_regs.add(m.group(1))
            if entry_addr is not None and (saved_regs & jr_regs):
                out[name] = (binary, entry_addr)
    return out


def find_callsites(
    asm_root: Path, fn_names: set[str]
) -> dict[str, set[int]]:
    """For every `jal <fn>` line whose target is in fn_names, record
    `callsite + 8` (the PC the JAL returns to) keyed by the .s file's
    owning binary."""
    out: dict[str, set[int]] = defaultdict(set)
    for path in asm_root.rglob('*.s'):
        binary = binary_for(asm_root, path)
        for line in path.read_text().splitlines():
            am = ADDR_INSTR_RE.match(line)
            if not am:
                continue
            jal_addr = int(am.group(1), 16)
            rest = am.group(3).lstrip()
            jm = JAL_RE.match(rest)
            if not jm:
                continue
            target = jm.group(1).rstrip(',')
            if target in fn_names:
                out[binary].add(jal_addr + 8)
    return out


def section_binary(section: str) -> str | None:
    """Binary name of a psx.elf section: `.main` is `main_exe`, an
    overlay section is its name without the dot and without an `_ovl`
    suffix (`.options_ovl` is the `options` overlay); `.header` holds no
    code and maps to None."""
    name = section.lstrip('.')
    if name == 'header':
        return None
    if name == 'main':
        return 'main_exe'
    return name[:-4] if name.endswith('_ovl') else name


def find_elf_callsites(
    elf_path: Path, ra_addrs: dict[str, set[int]]
) -> dict[str, set[int]]:
    """Decode every sized FUNC symbol of a little-endian ELF32 and record
    `callsite + 8` for each `jal` whose target is in ra_addrs[main_exe] or
    ra_addrs[<the symbol's binary>], keyed by that binary."""
    data = elf_path.read_bytes()
    if data[:4] != b'\x7fELF' or data[4] != 1 or data[5] != 1:
        raise SystemExit(f'{elf_path}: not a little-endian ELF32 file')
    shoff, = struct.unpack_from('<I', data, 0x20)
    shentsize, shnum, shstrndx = struct.unpack_from('<HHH', data, 0x2E)
    secs = [struct.unpack_from('<IIIIIIIIII', data, shoff + i * shentsize)
            for i in range(shnum)]
    shstr_off = secs[shstrndx][4]

    def cstr(off: int) -> str:
        return data[off:data.index(b'\0', off)].decode('ascii', 'replace')

    names = [cstr(shstr_off + sh[0]) for sh in secs]
    out: dict[str, set[int]] = defaultdict(set)
    main_targets = ra_addrs.get('main_exe', set())
    for sh in secs:
        if sh[1] != 2:  # SHT_SYMTAB
            continue
        str_off = secs[sh[6]][4]
        for k in range(sh[5] // sh[9]):
            st_name, st_value, st_size, st_info, _, st_shndx = struct.unpack_from(
                '<IIIBBH', data, sh[4] + k * sh[9])
            if st_info & 0xF != 2 or st_size == 0 or not 0 < st_shndx < shnum:
                continue  # not a sized STT_FUNC in a real section
            sec = secs[st_shndx]
            binary = section_binary(names[st_shndx])
            if binary is None or sec[1] != 1:  # SHT_PROGBITS only
                continue
            targets = main_targets | ra_addrs.get(binary, set())
            base = sec[4] + (st_value - sec[3])
            for pc in range(st_value, st_value + st_size, 4):
                word, = struct.unpack_from('<I', data, base + (pc - st_value))
                if word >> 26 != 3:  # jal
                    continue
                target = ((pc + 4) & 0xF0000000) | ((word & 0x03FFFFFF) << 2)
                if target in targets:
                    out[binary].add(pc + 8)
    return out


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument(
        'asm_root',
        type=Path,
        nargs='?',
        default=Path('games/spyro-1/spyro-1/asm'),
    )
    p.add_argument('out_dir', type=Path)
    p.add_argument('--elf', type=Path,
                   help="the decomp's linked psx.elf: also harvest callers "
                        "matched into C")
    args = p.parse_args()

    args.out_dir.mkdir(parents=True, exist_ok=True)
    ra_funcs = find_ra_save_functions(args.asm_root)
    if not ra_funcs:
        print('no handwritten jr-reg-return functions found')
        return 0
    print(f'detected {len(ra_funcs)} handwritten jr-reg-return functions:')
    for name, (binary, addr) in sorted(ra_funcs.items(), key=lambda kv: kv[1][1]):
        print(f'  {name} @ 0x{addr:08X} ({binary})')

    by_binary = find_callsites(args.asm_root, set(ra_funcs))
    if args.elf:
        ra_addrs: dict[str, set[int]] = defaultdict(set)
        for binary, addr in ra_funcs.values():
            ra_addrs[binary].add(addr)
        elf_sites = find_elf_callsites(args.elf, ra_addrs)
        for binary, addrs in elf_sites.items():
            extra = addrs - by_binary.get(binary, set())
            if extra:
                print(f'{binary}: {len(extra)} callsite(s) found only in {args.elf}')
            by_binary[binary] |= addrs
    total = 0
    for binary, addrs in sorted(by_binary.items()):
        path = args.out_dir / f'{binary}.txt'
        existing = set()
        header = (
            f'# {binary}.txt - auto-generated by\n'
            '# tools/extract_asm_dispatch_targets.py and\n'
            '# tools/extract_handwritten_ra_returns.py. Do not hand-edit.\n'
        )
        if path.exists():
            for ln in path.read_text().splitlines():
                ln = ln.strip()
                if ln.startswith('0x'):
                    existing.add(int(ln, 16))
        merged = sorted(existing | addrs)
        with path.open('w') as f:
            f.write(header)
            for a in merged:
                f.write(f'0x{a:08X}\n')
        added = len(merged) - len(existing)
        print(f'{binary}: +{added} ra-return entries '
              f'({len(addrs)} found, total {len(merged)})')
        total += added
    print(f'total new entries: {total}')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
