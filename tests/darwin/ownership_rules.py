# Copyright 2026 CoderDayton
# SPDX-License-Identifier: GPL-3.0-or-later
"""Fails when a function that hands its caller ownership also autoreleases what it returns.

Core Foundation's Create and Copy functions, and Objective-C's alloc, new, copy and mutableCopy methods, return an
object the caller releases. Autoreleasing it as well frees it twice, which the client hits as a crash some time
later, far from the cause.

Usage: ownership_rules.py <src/darwin>
"""

import re
import sys
from pathlib import Path

EXPORT = re.compile(r'\bdefine\(\s*[^,()]+,\s*"_(?P<name>[A-Za-z0-9_]+)",\s*&?(?P<fn>[A-Za-z_][A-Za-z0-9_:]*)\s*[,)]')
METHOD = re.compile(
    r'(?:\.(?:method|class_method)\(|\badd_instance\(\s*[^,()]+,)\s*"(?P<name>[A-Za-z0-9_:]+)",\s*&?(?P<fn>[A-Za-z_][A-Za-z0-9_:]*)\s*[,)]'
)
CREATE_RULE = re.compile(r"(Create|Copy)(?![a-z])")
OWNED_FAMILY = re.compile(r"^_*(alloc|new|copy|mutableCopy)(?![a-z])")
AUTORELEASES = re.compile(r"\b(keep|autorelease|autorelease_return|objc_autorelease[A-Za-z]*)\s*\(")
RETURNED_CALL = re.compile(r"\breturn\s+(?:[A-Za-z_][A-Za-z0-9_]*::)*([A-Za-z_][A-Za-z0-9_]*)\s*\(")
POOL_CALLS = {"keep", "autorelease", "autorelease_return"}
MIN_EXPORTS = 50
MIN_METHODS = 30


def strip(source: str) -> str:
    """Blanks comments and string contents so braces and names inside them don't count."""
    pattern = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'', re.S)
    return pattern.sub(lambda m: re.sub(r"[^\n]", " ", m.group(0)) if m.group(0)[0] == "/" else '""', source)


def bodies(sources: dict[Path, str]) -> dict[str, list[str]]:
    """Every function definition's body, by unqualified name."""
    found: dict[str, list[str]] = {}
    head = re.compile(r"\b([A-Za-z_][A-Za-z0-9_]*)\s*\(")
    for code in sources.values():
        for match in head.finditer(code):
            name = match.group(1)
            if name in ("if", "for", "while", "switch", "return", "sizeof", "catch"):
                continue
            depth, i = 1, match.end()
            while i < len(code) and depth:
                depth += {"(": 1, ")": -1}.get(code[i], 0)
                i += 1
            rest = re.match(r"[^;{}()]*\{", code[i:])
            if rest is None or re.search(r"[=]", rest.group(0)):
                continue
            start = i + rest.end()
            depth, j = 1, start
            while j < len(code) and depth:
                depth += {"{": 1, "}": -1}.get(code[j], 0)
                j += 1
            found.setdefault(name, []).append(code[start : j - 1])
    return found


def autoreleasing(defined: dict[str, list[str]]) -> set[str]:
    """Functions that return what they autorelease, directly or through another such function."""
    found = set(POOL_CALLS)
    returns = {name: {m.group(1) for body in found_bodies for m in RETURNED_CALL.finditer(body)}
               for name, found_bodies in defined.items()}
    changed = True
    while changed:
        changed = False
        for name, callees in returns.items():
            if name not in found and callees & found:
                found.add(name)
                changed = True
    return found


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__.strip().splitlines()[-1], file=sys.stderr)
        return 2
    root = Path(sys.argv[1])
    files = sorted([*root.rglob("*.cc"), *root.rglob("*.h")])
    raw = {path: path.read_text(encoding="utf-8") for path in files}
    code = {path: strip(text) for path, text in raw.items()}
    defined = bodies(code)
    pooled = autoreleasing(defined)

    owned: list[tuple[str, str, Path]] = []
    exports = methods = 0
    for path, text in raw.items():
        for match in EXPORT.finditer(text):
            if CREATE_RULE.search(match.group("name")):
                exports += 1
                owned.append((match.group("name"), match.group("fn"), path))
        for match in METHOD.finditer(text):
            if OWNED_FAMILY.match(match.group("name")):
                methods += 1
                owned.append((match.group("name"), match.group("fn"), path))

    problems = []
    for name, fn, path in owned:
        for body in defined.get(fn.rsplit("::", 1)[-1], []):
            hit = AUTORELEASES.search(body)
            via = next((m.group(1) for m in RETURNED_CALL.finditer(body) if m.group(1) in pooled), None)
            if hit or via:
                culprit = hit.group(1) if hit else via
                problems.append(f"{path}: {name} ({fn}) returns an owned object but calls {culprit}(), which autoreleases")
                break

    for problem in problems:
        print(problem)
    if exports < MIN_EXPORTS or methods < MIN_METHODS:
        print(f"found only {exports} Create/Copy exports and {methods} owning methods; the patterns no longer match")
        return 1
    print(f"checked {exports} Create/Copy exports and {methods} owning methods")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
