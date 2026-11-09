# Copyright 2026 CoderDayton and Nightcap contributors
# SPDX-License-Identifier: Apache-2.0

"""Derives libSystem forwarders by comparing Darwin and host declarations.

Each libSystem import of the client is looked up in Apple's headers and in the
host's. When the two agree on the ABI (scalar kinds, and the layout of every
record reached through a pointer), a forwarder is generated. Integer
parameters that carry constants are mapped through a translate.h group unless
both sides give every constant the same value. Anything else is listed in the
report with the reason it needs hand-written code.
"""

import json
import re
from dataclasses import dataclass, field

# Canonical C scalar spellings, longest first, and the kind each one is.
SCALARS = {
    "unsigned long long": "u64", "long long": "i64", "unsigned long": "u64", "long double": "f80",
    "unsigned __int128": "u128", "__int128": "i128", "unsigned int": "u32", "unsigned short": "u16",
    "unsigned char": "u8", "signed char": "i8", "unsigned": "u32", "long": "i64", "short": "i16", "int": "i32",
    "char": "i8", "_Bool": "b8", "float": "f32", "double": "f64", "void": "v", "wchar_t": "i32",
    "__builtin_va_list": "va_list",
}
SCALAR_RE = re.compile(r"(" + "|".join(re.escape(s) for s in sorted(SCALARS, key=len, reverse=True)) + r")\b")
RECORD_RE = re.compile(r"(struct|union) ([?\w]+)")
OTHER_RE = re.compile(r"\[\d*\]|\.\.\.|\w+|.")
INTEGERS = {"i8", "u8", "i16", "u16", "i32", "u32", "i64", "u64", "b8"}
KEYWORDS = {"const", "volatile", "unsigned", "signed", "char", "short", "int", "long", "float", "double", "void",
            "_Bool", "__int128", "wchar_t", "__builtin_va_list", "struct", "union", "enum"}
QUALIFIERS = re.compile(r"\b(restrict|__restrict|_Nonnull|_Nullable_result|_Nullable|_Null_unspecified|"
                        r"__unaligned)\b")


def strip_attributes(text):
    while (start := text.find("__attribute__((")) >= 0:
        depth = 0
        for end in range(start + len("__attribute__"), len(text)):
            depth += {"(": 1, ")": -1}.get(text[end], 0)
            if depth == 0:
                break
        text = text[:start] + text[end + 1:]
    return text


def clean(text):
    """Drops what does not change the ABI or the C++ spelling (restrict,
    nullability, attributes); keeps const, which C++ needs."""
    text = QUALIFIERS.sub("", strip_attributes(text))
    text = re.sub(r"\(\*\s+\)", "(*)", text)
    return re.sub(r"\s+", " ", text).strip()


def split_params(text):
    depth, start, parts = 0, 0, []
    for i, c in enumerate(text):
        if c == "(":
            depth += 1
        elif c == ")":
            depth -= 1
        elif c == "," and depth == 0:
            parts.append(text[start:i].strip())
            start = i + 1
    tail = text[start:].strip()
    if tail:
        parts.append(tail)
    return parts


def split_function(spelling):
    """Splits `R (P1, P2)` into R and [P1, P2]."""
    spelling = spelling.strip()
    if not spelling.endswith(")"):
        return None
    depth = 0
    for i in range(len(spelling) - 1, -1, -1):
        depth += {")": 1, "(": -1}.get(spelling[i], 0)
        if depth == 0:
            break
    params = split_params(spelling[i + 1:-1])
    return spelling[:i].strip(), [] if params == ["void"] else params


def declarator(type_text, name):
    """Places name inside a C type spelling: `int (*)(int)` -> `int (*name)(int)`."""
    if "(*)" in type_text:
        return type_text.replace("(*)", f"(*{name})", 1)
    return f"{type_text} {name}"


def record_names(text):
    return [f"{m.group(1)} {m.group(2)}" for m in RECORD_RE.finditer(text)]


@dataclass
class Decl:
    name: str
    kind: str                 # "function" or "variable"
    result: str               # return type, or the variable's type
    params: list = field(default_factory=list)   # resolved parameter types
    names: list = field(default_factory=list)    # parameter names without leading underscores
    symbol: str = ""          # Mach-O symbol (Darwin side)
    variadic: bool = False


class Side:
    """Declarations, typedefs and record layouts on one side, from one AST
    dump of the headers and layout dumps of the records asked for."""

    def __init__(self, clang, headers, fail):
        self.clang, self.headers, self.fail = clang, headers, fail
        self.typedefs, self.decls, self.records, self.opaque, self.cache = {}, {}, {}, set(), {}
        result = clang.check(["-fsyntax-only", "-std=c2x", "-Xclang", "-ast-dump=json", str(clang.source(headers))])
        if result.returncode != 0:
            fail(f"clang on {clang.triple} headers:\n{result.stderr[:4000]}")
        nodes = json.loads(result.stdout).get("inner", [])
        for node in nodes:
            if node.get("kind") == "TypedefDecl" and "name" in node:
                self.typedefs[node["name"]] = node["type"]["qualType"]
        for node in nodes:
            decl = self._decl(node)
            # Prefer a declaration that names its parameters.
            if decl is not None and (decl.name not in self.decls or any(decl.names)):
                self.decls[decl.name] = decl

    def _decl(self, node):
        kind = node.get("kind")
        if kind not in ("FunctionDecl", "VarDecl") or node.get("isImplicit") or "name" not in node:
            return None
        name, symbol = node["name"], node.get("mangledName", "")
        if kind == "VarDecl":
            if node.get("storageClass") != "extern":
                return None
            return Decl(name, "variable", self.resolve(node["type"]["qualType"]), symbol=symbol)
        parsed = split_function(clean(node["type"]["qualType"]))
        if parsed is None:
            return None
        result, spelled = parsed
        variadic = "..." in spelled
        spelled = [p for p in spelled if p != "..."]
        parms = [p for p in node.get("inner", []) if p.get("kind") == "ParmVarDecl"]
        names = [p.get("name", "").lstrip("_") for p in parms] if len(parms) == len(spelled) else [""] * len(spelled)
        return Decl(name, "function", self.resolve(result), [self.resolve(p, parameter=True) for p in spelled],
                    names, symbol, variadic)

    def resolve(self, spelling, parameter=False):
        """Replaces typedef names until only C keywords and record names remain."""
        key = (spelling, parameter)
        if key not in self.cache:
            text = clean(spelling)
            for _ in range(16):
                words = [w for w in dict.fromkeys(re.findall(r"[A-Za-z_]\w*", text))
                         if w in self.typedefs and w not in KEYWORDS
                         and not re.search(rf"\b(struct|union|enum) {w}\b", text)]
                if not words:
                    break
                for word in words:
                    text = re.sub(rf"\b{word}\b", self._typedef_value(word, text, parameter), text)
            self.cache[key] = clean(text)
        return self.cache[key]

    def _typedef_value(self, word, text, parameter):
        value = clean(self.typedefs[word])
        if "unnamed" in value or "anonymous" in value:
            return f"struct ?{word}"
        # An array parameter is a pointer (uuid_t out).
        array = re.fullmatch(r"(.+?)\s*\[(\d*)\]", value)
        if array and parameter and re.fullmatch(rf"(const )?{word}", text.strip()):
            return f"{array.group(1)} *"
        return value

    def load_records(self, names):
        """Dumps layouts for names and every record their fields point to."""
        pending = [n for n in dict.fromkeys(names) if n not in self.records and n not in self.opaque]
        for _ in range(8):
            if not pending:
                return
            found, bad = self._dump(pending)
            if bad:
                self.opaque.update(bad)
                pending = [r for r in pending if r not in bad]
                continue
            self.opaque.update(n for n in pending if n not in found)
            self.records.update(found)
            referenced = {r for layout in found.values() for _, t, _ in layout[2] for r in record_names(t)}
            pending = [r for r in sorted(referenced) if r not in self.records and r not in self.opaque]

    def _dump(self, pending):
        body = "".join(f"int __ncl_{i} = sizeof({r});\n" for i, r in enumerate(pending))
        path = self.clang.source(self.headers, body)
        result = self.clang.check(["-fsyntax-only", "-std=c2x", "-w", "-ferror-limit=0",
                                   "-Xclang", "-fdump-record-layouts-canonical", str(path)])
        first = len(self.headers) + 1
        lines = {int(m) - first for m in re.findall(rf"{re.escape(path.name)}:(\d+):\d+: error", result.stderr)}
        bad = {pending[i] for i in lines if 0 <= i < len(pending)}
        return parse_layouts(result.stdout), bad


def parse_layouts(text):
    """{record: (size, align, [(offset, type, name)])} from -fdump-record-layouts-canonical."""
    out = {}
    for block in text.split("*** Dumping AST Record Layout")[1:]:
        lines = block.strip("\n").splitlines()
        head = re.match(r"\s*\d+ \| (.*)$", lines[0])
        if head:
            name = re.sub(r"\s*\(empty\)$", "", head.group(1).strip())
            out.setdefault(name, parse_fields(lines[1:]))
    return {k: v for k, v in out.items() if v[0] is not None}


def parse_fields(lines):
    fields, accepted = [], [3]   # accepted: indents whose lines are this record's fields
    for line in lines:
        size = re.search(r"\[sizeof=(\d+)(?:, dsize=\d+)?, align=(\d+)", line)
        if size:
            return int(size.group(1)), int(size.group(2)), fields
        m = re.match(r"\s*(\d+(?::\d+-\d+)?) \|( +)(\S.*)$", line)
        if not m:
            continue
        indent = len(m.group(2))
        while accepted[-1] > indent:
            accepted.pop()
        if indent != accepted[-1]:
            continue
        text, name = m.group(3).rsplit(" ", 1) if " " in m.group(3) else (m.group(3), "")
        # An anonymous member's own fields stand in for it.
        if "unnamed" in text or "anonymous" in text:
            accepted.append(indent + 2)
            continue
        fields.append((m.group(1), clean(text), name))
    return None, None, fields


def tokens(text):
    """Turns a resolved spelling into kind tokens: scalars, records, punctuation."""
    text = re.sub(r"\benum [\w?]+", "int", text)
    text = re.sub(r"\b(const|volatile)\b", " ", text)
    out, i = [], 0
    while i < len(text):
        if text[i].isspace():
            i += 1
            continue
        m = SCALAR_RE.match(text, i) if (i == 0 or not re.match(r"\w", text[i - 1])) else None
        if m:
            out.append(SCALARS[m.group(1)])
        else:
            m = RECORD_RE.match(text, i) or OTHER_RE.match(text, i)
            out.append(f"{m.group(1)} {m.group(2)}" if m.re is RECORD_RE else m.group(0))
        i = m.end()
    return out


class Compare:
    """Decides whether a Darwin type and a host type have the same ABI."""

    def __init__(self, darwin, host):
        self.darwin, self.host, self.memo = darwin, host, {}

    def same(self, d, h, by_value=False):
        dt, ht = tokens(d), tokens(h)
        # A by-value integer converts in the forwarder, whatever its width.
        if by_value and len(dt) == 1 == len(ht) and dt[0] in INTEGERS and ht[0] in INTEGERS:
            return ""
        return self.same_tokens(dt, ht)

    def same_tokens(self, dt, ht):
        mismatch = f"`{' '.join(dt)}` vs `{' '.join(ht)}`"
        if len(dt) != len(ht):
            return mismatch
        for a, b in zip(dt, ht):
            if " " in a and " " in b:
                why = self.same_record(a, b)
                if why:
                    return why
            elif a != b:
                return mismatch
        return ""

    def same_record(self, d, h):
        if (d, h) not in self.memo:
            self.memo[(d, h)] = ""   # assumed while recursing
            self.memo[(d, h)] = self._record(d, h)
        return self.memo[(d, h)]

    def _record(self, d, h):
        if "?" in d or "?" in h:
            return f"anonymous record {d}"
        self.darwin.load_records([d])
        self.host.load_records([h])
        d_opaque, h_opaque = d in self.darwin.opaque, h in self.host.opaque
        if d_opaque or h_opaque:
            return "" if d_opaque and h_opaque else f"{d} is opaque on one side"
        dsize, dalign, dfields = self.darwin.records[d]
        hsize, halign, hfields = self.host.records[h]
        if (dsize, dalign, len(dfields)) != (hsize, halign, len(hfields)):
            return f"{d} layout differs ({dsize} vs {hsize} bytes)"
        for (doff, dtype, dname), (hoff, htype, hname) in zip(dfields, hfields):
            if doff != hoff:
                return f"{d}.{dname} at {doff} vs {hoff}"
            # Same offsets and types can still hold the fields in another order (struct lconv).
            if dname.lstrip("_") != hname.lstrip("_"):
                return f"{d} field at {doff} is {dname} vs {hname}"
            why = self.same_tokens(tokens(dtype), tokens(htype))
            if why:
                return f"{d}.{dname}: {why}"
        return ""


@dataclass
class Result:
    symbol: str
    status: str               # forward, variadic, data, hand-written, re-exported, needs code
    reason: str = ""
    darwin: Decl = None
    host: Decl = None
    via: Decl = None          # host v-function a variadic forwards to
    errno: bool = True
    groups: dict = field(default_factory=dict)   # parameter index -> constant group


class Classifier:
    def __init__(self, darwin, host, hand, spec):
        self.darwin, self.host, self.hand = darwin, host, hand
        self.compare = Compare(darwin, host)
        self.by_symbol = {d.symbol: d for d in darwin.decls.values() if d.symbol}
        self.deny = spec.get("deny", {})
        self.no_errno = re.compile(spec.get("no_errno", "$^"))
        self.constant_names = re.compile(spec.get("constant_names", "$^"))
        self.params = spec.get("params", {})
        self.reexported = re.compile(spec.get("reexported", "$^"))

    def classify(self, symbol):
        if symbol in self.hand:
            return Result(symbol, "hand-written")
        if self.reexported.search(symbol):
            return Result(symbol, "re-exported", "the Linker binds it to libunwind in the Mach-O libc++")
        name = symbol[1:].split("$")[0]
        d = self.by_symbol.get(symbol) or self.darwin.decls.get(name)
        h = self.host.decls.get(name)
        if name in self.deny:
            return Result(symbol, "needs code", self.deny[name], d, h)
        if d is None:
            return Result(symbol, "needs code", "no declaration in the Darwin headers read")
        if h is None:
            return Result(symbol, "needs code", "no host function of that name", d)
        if d.kind != h.kind:
            return Result(symbol, "needs code", f"{d.kind} on Darwin, {h.kind} on host", d, h)
        if d.kind == "variable":
            why = self.compare.same(d.result, h.result)
            return Result(symbol, "needs code" if why else "data", why, d, h)
        return self._function(symbol, name, d, h)

    def _function(self, symbol, name, d, h):
        via_d, via_h = d, h
        if d.variadic:
            via_d, via_h = self.darwin.decls.get("v" + name), self.host.decls.get("v" + name)
            if (via_d is None or via_h is None or not h.variadic
                    or len(via_d.params) != len(d.params) + 1 or via_d.params[:-1] != d.params):
                return Result(symbol, "needs code", "variadic without a matching v-function", d, h)
        why = self._signature(via_d, via_h)
        if why:
            return Result(symbol, "needs code", why, d, h)
        groups = {}
        for i, (pname, ptype) in enumerate(zip(via_h.names, via_h.params)):
            kind = tokens(ptype)
            if len(kind) != 1 or kind[0] not in INTEGERS:
                continue
            key = f"{name}.{pname}"
            if key in self.params:
                if self.params[key]:
                    groups[i] = self.params[key]
            elif self.constant_names.search(pname):
                return Result(symbol, "needs code",
                              f"parameter `{pname}` may carry constants; map it in [derive.params]", d, h)
        return Result(symbol, "variadic" if d.variadic else "forward", "", d, h, via_h if d.variadic else None,
                      not self.no_errno.search(name), groups)

    def _signature(self, d, h):
        if len(d.params) != len(h.params):
            return f"{len(d.params)} parameters on Darwin, {len(h.params)} on host"
        why = self.compare.same(d.result, h.result, by_value=True)
        if why:
            return f"return type: {why}"
        for i, (a, b) in enumerate(zip(d.params, h.params)):
            why = self.compare.same(a, b, by_value=True)
            if why:
                return f"parameter {i + 1}: {why}"
        return ""


def cxx_type(text):
    # glibc spells enum parameters as int in C++. A va_list parameter decays to clang's internal tag.
    text = re.sub(r"\bstruct __va_list_tag \*|\b__builtin_va_list\b", "va_list", text)
    return re.sub(r"\benum [\w?]+", "int", text)


def emit(results, groups, host, header, includes):
    """functions.cc: forwarders, data symbols and their registration."""
    lines = [header, "", "#include <cstdarg>", "", *includes, "", '#include "forward.h"', '#include "translate.h"', "",
             "namespace nightcap::darwin::generated {", "namespace {", ""]
    forwarded = [r for r in results if r.status in ("forward", "variadic")]
    lines += layout_asserts(forwarded, host)
    done = set()
    for r in forwarded:
        if r.host.name not in done:
            done.add(r.host.name)
            lines += forwarder(r, groups)
    lines += ["}  // namespace", "", "void register_functions(loader::HostLibrary& library) {"]
    for r in results:
        if r.status in ("forward", "variadic"):
            lines.append(f'  define(library, "{r.symbol}", &f_{r.host.name});')
        elif r.status == "data":
            lines.append(f'  define(library, "{r.symbol}", &::{r.host.name});')
    lines += ["}", "", "}  // namespace nightcap::darwin::generated", ""]
    return "\n".join(lines)


def layout_asserts(forwarded, host):
    records = sorted({rec for r in forwarded for t in [r.host.result, *r.host.params] for rec in record_names(t)})
    lines = []
    for rec in (r for r in records if r in host.records):
        size, _, fields = host.records[rec]
        lines.append(f"static_assert(sizeof({rec}) == {size});")
        # Bit-fields have no offsetof.
        lines += [f"static_assert(offsetof({rec}, {name}) == {offset});"
                  for offset, _, name in fields if name and ":" not in offset]
    return ["// Forwarders pass these through unchanged; their layouts matched Darwin's.", *lines, ""] if lines else []


def caller_type(darwin, host):
    """The Darwin spelling of a by-value integer whose width or sign differs
    from the host's: the caller leaves bits past its own width undefined."""
    d, h = tokens(darwin), tokens(host)
    return cxx_type(darwin) if len(d) == 1 == len(h) and d[0] in INTEGERS and d != h else None


def forwarder(r, groups):
    h = r.via or r.host
    params = h.params[:-1] if r.via else h.params
    names = [f"a{i}" for i in range(len(params))]
    darwin = [caller_type(d, p) for d, p in zip(r.darwin.params, params)]
    signature = ", ".join(declarator(d or cxx_type(p), a) for d, p, a in zip(darwin, params, names))
    if r.via:
        signature += ", ..."
    args = []
    for i, a in enumerate(names):
        group = r.groups.get(i)
        if group is None:
            args.append(f"static_cast<{cxx_type(params[i])}>({a})" if darwin[i] else a)
        else:
            args.append(f"{group}_to_host({a}, -1)" if groups[group] == "enum" else f"{group}_to_host({a})")
    if r.via:
        args.append("ap")
    ret = caller_type(r.darwin.result, r.host.result) or cxx_type(r.host.result)
    call = f"(::{h.name})({', '.join(args)})"
    body = [f"  va_list ap;", f"  va_start(ap, {names[-1]});"] if r.via else []
    if r.errno:
        body.append("  errno = 0;")
    if ret == "void":
        body.append(f"  {call};")
    else:
        body.append(f"  auto result = {call};")
    if r.via:
        body.append("  va_end(ap);")
    if r.errno:
        body.append("  store_host_errno();")
    if ret != "void":
        body.append(f"  return forward<{ret}>(result);")
    return [f"{declarator(ret, 'f_' + r.host.name)}({signature}) {{", *body, "}", ""]


def report(results, header):
    """coverage.txt: every import, how it is provided, and why if it is not."""
    counts = {}
    for r in results:
        counts[r.status] = counts.get(r.status, 0) + 1
    lines = [header.replace("// ", "# ").replace("//", "#"), f"# {len(results)} libSystem imports: "
             + ", ".join(f"{n} {s}" for s, n in sorted(counts.items(), key=lambda x: -x[1])), ""]
    order = {"needs code": 0, "hand-written": 1, "re-exported": 2, "forward": 3, "variadic": 4, "data": 5}
    for r in sorted(results, key=lambda r: (order[r.status], r.reason, r.symbol)):
        lines.append(f"{r.status}\t{r.symbol}" + (f"\t{r.reason}" if r.reason else ""))
    return "\n".join(lines) + "\n"
