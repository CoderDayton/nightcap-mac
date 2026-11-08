#!/usr/bin/env python3
# Copyright 2026 CoderDayton and Nightcap contributors
# SPDX-License-Identifier: Apache-2.0
"""Check nightcap-macho-inspect against llvm-objdump on real binaries.

Usage: compare_with_objdump.py <nightcap-macho-inspect> <llvm-objdump> <file>...

Compares rebases (address), binds (kind, address, symbol) and exports
(name, address) as sets. Exits 1 and prints a sample of the differences if
any file disagrees.
"""

import re
import subprocess
import sys

BIND_SECTIONS = {
    "Bind table:": "bind",
    "Lazy bind table:": "lazy-bind",
    "Weak bind table:": "weak-bind",
}


def run(*args: str) -> str:
    return subprocess.run(args, check=True, capture_output=True, text=True).stdout


def objdump_view(objdump: str, path: str, base: int):
    out = run(objdump, "--macho", "--rebase", "--bind", "--lazy-bind", "--weak-bind",
              "--exports-trie", path)
    rebases, binds, exports = set(), set(), set()
    table = None
    for line in out.splitlines():
        stripped = line.strip()
        if stripped in BIND_SECTIONS:
            table = BIND_SECTIONS[stripped]
            continue
        if stripped == "Rebase table:":
            table = "rebase"
            continue
        if stripped == "Exports trie:":
            table = "exports"
            continue
        if not stripped or stripped.startswith("segment") or table is None:
            continue
        fields = stripped.split()
        if table == "rebase" and len(fields) >= 4:
            rebases.add(int(fields[2], 16))
        elif table in ("bind", "lazy-bind", "weak-bind") and len(fields) >= 4:
            symbol = fields[-2] if fields[-1] == "(weak_import)" else fields[-1]
            binds.add((table, int(fields[2], 16), symbol))
        elif table == "exports" and len(fields) >= 2 and fields[0].startswith("0x"):
            address = int(fields[0], 16)
            # objdump prints executable exports as absolute addresses.
            if address >= base:
                address -= base
            exports.add((fields[1], address))
    return rebases, binds, exports


def nightcap_view(inspect: str, path: str):
    summary = run(inspect, "--summary", path)
    base = int(re.search(r"preferred_base\t(0x[0-9a-f]+)", summary).group(1), 16)
    rebases = {int(line.split("\t")[0], 16) for line in run(inspect, "--rebases", path).splitlines()}
    binds = set()
    for line in run(inspect, "--binds", path).splitlines():
        fields = line.split("\t")
        if fields[0] == "strong-definition":
            continue
        binds.add((fields[0], int(fields[1], 16), fields[3]))
    exports = set()
    for line in run(inspect, "--exports", path).splitlines():
        fields = line.split("\t")
        if "reexport" in fields:
            continue
        exports.add((fields[1], int(fields[0], 16)))
    return base, rebases, binds, exports


def main() -> int:
    if len(sys.argv) < 4:
        print(__doc__, file=sys.stderr)
        return 2
    inspect, objdump, paths = sys.argv[1], sys.argv[2], sys.argv[3:]
    failed = False
    for path in paths:
        base, ours_rebases, ours_binds, ours_exports = nightcap_view(inspect, path)
        theirs = objdump_view(objdump, path, base)
        name = path.rsplit("/", 1)[-1]
        for label, ours, ref in (("rebases", ours_rebases, theirs[0]),
                                 ("binds", ours_binds, theirs[1]),
                                 ("exports", ours_exports, theirs[2])):
            missing, extra = ref - ours, ours - ref
            status = "ok" if not missing and not extra else "MISMATCH"
            print(f"{name}\t{label}\t{len(ours)} ours\t{len(ref)} objdump\t{status}")
            if missing or extra:
                failed = True
                for item in sorted(missing, key=str)[:5]:
                    print(f"  missing {item}")
                for item in sorted(extra, key=str)[:5]:
                    print(f"  extra   {item}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
