"""Factor literal dvar guards in a NEW shipping tree; never edit raw source.

SOURCE OFFER ONLY. No compiler saving or actual-VM equivalence is claimed.
The lexer retains byte offsets. Only a whole, exact, one-setter guard is
eligible; all other statement shapes remain byte-identical. The manifest
records every replaced token and supports verified, byte-exact restoration.
"""
from __future__ import annotations

import base64
import hashlib
import json
from pathlib import Path
import re
import shutil
import uuid

SCHEMA = "literal-defaultpack-source-offer-2"
HELPER = "maps/mp/bots/_bot_defaults.gsc"
# Mandatory even when a caller supplies an empty/additional protection list.
# The build also passes the shortener's replaceable list, so future members
# remain on the same original one-member calibration/replacement path.
PROTECTED_MEMBERS = frozenset(("maps/mp/bots/_bot_weapondata.gsc",))
CALLEE = rb"maps\mp\bots\_bot_defaults::ensure_default"
HELPER_SOURCE = (
    b"/* Inert in raw source; shipping staging alone introduces callers. */\n"
    b"ensure_default( name, value )\n"
    b"{\n"
    b"    if ( getdvar( name ) == \"\" ) setdvar( name, value );\n"
    b"}\n"
)
IDENT = re.compile(rb"[A-Za-z_][A-Za-z_0-9]*")
NUMBER = re.compile(rb"(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?")
DVAR = re.compile(rb'"[A-Za-z_][A-Za-z_0-9]*"\Z')
INTEGER = re.compile(rb"\d+\Z")
NEWLINE = re.compile(rb"\r\n|\r|\n")


class DefaultPackError(ValueError):
    pass


def _need(ok, message):
    if not ok:
        raise DefaultPackError(message)


def sha(raw):
    return hashlib.sha256(raw).hexdigest()


def blob(raw):
    return hashlib.sha1(b"blob " + str(len(raw)).encode() + b"\0" + raw).hexdigest()


def _b64(raw):
    return base64.b64encode(raw).decode("ascii")


def normalize_member(path):
    """Canonical relative GSC member spelling; no filesystem resolution."""
    _need(isinstance(path, str) and path and "\0" not in path, "invalid member path")
    text = path.replace("\\", "/")
    _need(not text.startswith("/") and ":" not in text, "absolute/drive member path")
    parts = [part for part in text.split("/") if part not in ("", ".")]
    _need(parts and ".." not in parts, "parent/empty member path")
    return "/".join(parts).lower()


def protected_members(additional=()):
    _need(not isinstance(additional, (str, bytes)), "protection list must contain member strings")
    return frozenset(PROTECTED_MEMBERS | {normalize_member(path) for path in additional})


def lex(raw):
    """Return (kind, exact token bytes, start, end), ignoring only trivia."""
    out = []
    i = 0
    while i < len(raw):
        if raw[i] in b" \t\r\n\v\f":
            i += 1
            continue
        if raw.startswith(b"//", i):
            end = NEWLINE.search(raw, i + 2)
            i = len(raw) if end is None else end.start()
            continue
        if raw.startswith(b"/*", i):
            end = raw.find(b"*/", i + 2)
            _need(end >= 0, "unterminated comment")
            i = end + 2
            continue
        start = i
        if raw[i] == 34:
            i += 1
            while i < len(raw) and raw[i] != 34:
                _need(raw[i] not in b"\r\n", "newline in string literal")
                if raw[i] == 92:
                    i += 1
                    _need(i < len(raw) and raw[i] not in b"\r\n", "bad string escape")
                i += 1
            _need(i < len(raw), "unterminated string")
            i += 1
            kind = "string"
        elif (match := IDENT.match(raw, i)) is not None:
            i = match.end()
            kind = "identifier"
        elif (match := NUMBER.match(raw, i)) is not None:
            i = match.end()
            kind = "number"
        else:
            i += 2 if raw[i:i + 2] in (b"==", b"!=", b"<=", b">=", b"::", b"&&", b"||", b"++", b"--") else 1
            kind = "punctuation"
        out.append((kind, raw[start:i], start, i))
    return out


def _pairs(tokens):
    pairs, stack = {}, []
    close = {b")": b"(", b"]": b"[", b"}": b"{"}
    for i, token in enumerate(tokens):
        value = token[1]
        if value in (b"(", b"[", b"{"):
            stack.append(i)
        elif value in close:
            _need(stack and tokens[stack[-1]][1] == close[value], "unbalanced delimiters")
            other = stack.pop()
            pairs[i] = other
            pairs[other] = i
    _need(not stack, "unclosed delimiter")
    return pairs


def _literal(tokens):
    if len(tokens) == 1:
        kind, value, _, _ = tokens[0]
        if kind == "string":
            return "string", value
        if value in (b"true", b"false"):
            return "boolean", value
        if kind == "number":
            return ("integer" if INTEGER.fullmatch(value) else "float"), value
    if len(tokens) == 2 and tokens[0][1] in (b"-", b"+") and tokens[1][0] == "number":
        value = tokens[1][1]
        return ("integer" if INTEGER.fullmatch(value) else "float"), tokens[0][1] + value
    return None


def _guard(tokens, i, pairs):
    if tokens[i][1] != b"if" or i + 1 >= len(tokens) or tokens[i + 1][1] != b"(":
        return None
    condition_end = pairs[i + 1]
    condition = tokens[i + 2:condition_end]
    if (len(condition) != 6 or [t[1] for t in condition[:2]] != [b"getdvar", b"("]
            or [t[1] for t in condition[3:]] != [b")", b"==", b'""']
            or not DVAR.fullmatch(condition[2][1])):
        return None
    body_start = condition_end + 1
    if body_start >= len(tokens):
        return None
    braced = tokens[body_start][1] == b"{"
    if braced:
        end = pairs[body_start]
        statement = tokens[body_start + 1:end]
    else:
        if (tokens[body_start][1] != b"setdvar" or body_start + 1 >= len(tokens)
                or tokens[body_start + 1][1] != b"("):
            return None
        end = pairs[body_start + 1] + 1
        if end >= len(tokens) or tokens[end][1] != b";":
            return None
        statement = tokens[body_start:end + 1]
    # Replacing an if which owns an else would alter binding or break syntax.
    if end + 1 < len(tokens) and tokens[end + 1][1] == b"else":
        return None
    if (len(statement) < 7 or [t[1] for t in statement[:2]] != [b"setdvar", b"("]
            or statement[2][1] != condition[2][1] or statement[3][1] != b","
            or [t[1] for t in statement[-2:]] != [b")", b";"]):
        return None
    literal_tokens = statement[4:-2]
    literal = _literal(literal_tokens)
    if literal is None:
        return None
    return {"last_token": end, "name": condition[2][1], "kind": literal[0],
            "argument": literal[1], "literal_tokens": literal_tokens,
            "condition_span": (tokens[i + 1][2], tokens[condition_end][3]),
            "setter_span": (statement[0][2], statement[-1][3]), "braced": braced}


def rewrite_source(raw: bytes, path: str = "", *, protect=()):
    canonical = normalize_member(path) if path else ""
    protected = canonical in protected_members(protect)
    tokens = lex(raw)
    pairs = _pairs(tokens)
    # A second stage must refuse instead of silently counting zero defaults.
    _need(not any(t[1].lower() == b"_bot_defaults" and i + 1 < len(tokens)
                  and tokens[i + 1][1] == b"::" for i, t in enumerate(tokens)), "already staged/helper namespace collision")
    edits = []
    for i, token in enumerate(tokens):
        if protected:
            break  # keep protected bytes; do not even consider guard factoring
        candidate = _guard(tokens, i, pairs)
        if candidate is None:
            continue
        end = candidate["last_token"]
        start_byte, end_byte = token[2], tokens[end][3]
        before = raw[start_byte:end_byte]
        call = CALLEE + b"( " + candidate["name"] + b", " + candidate["argument"] + b" );"
        after = call + b"".join(NEWLINE.findall(before))
        edits.append({"source_span": [start_byte, end_byte], "source_line": len(NEWLINE.findall(raw[:start_byte])) + 1,
                      "condition_span": list(candidate["condition_span"]), "setter_span": list(candidate["setter_span"]),
                      "literal_span": [candidate["literal_tokens"][0][2], candidate["literal_tokens"][-1][3]],
                      "token_span": [i, end + 1], "tokens": [[t[0], _b64(t[1]), t[2], t[3]] for t in tokens[i:end + 1]],
                      "name_literal": candidate["name"].decode("ascii"), "literal_kind": candidate["kind"],
                      "argument_b64": _b64(candidate["argument"]), "braced": candidate["braced"],
                      "source_b64": _b64(before), "replacement_b64": _b64(after)})
    out, cursor, size = [], 0, 0
    for edit in edits:
        start, end = edit["source_span"]
        _need(start >= cursor, "overlapping guards")
        prefix, replacement = raw[cursor:start], base64.b64decode(edit["replacement_b64"])
        out.extend((prefix, replacement))
        size += len(prefix)
        edit["staged_span"] = [size, size + len(replacement)]
        size += len(replacement)
        cursor = end
    out.append(raw[cursor:])
    staged = b"".join(out)
    _need(NEWLINE.findall(raw) == NEWLINE.findall(staged), "EOL sequence changed")
    report = {"path": path, "canonical_path": canonical, "protected": protected,
              "source_sha256": sha(raw), "source_git_blob": blob(raw),
              "staged_sha256": sha(staged), "source_bytes": len(raw), "staged_bytes": len(staged),
              "source_tokens": len(tokens), "sites": edits}
    _need(restore_source(staged, report) == raw, "restoration changed source")
    return staged, report


def restore_source(staged, report):
    _need(sha(staged) == report["staged_sha256"], "staged source hash mismatch")
    out, cursor = [], 0
    for site in report["sites"]:
        start, end = site["staged_span"]
        _need(cursor <= start <= end <= len(staged), "invalid/overlapping staged span")
        _need(staged[start:end] == base64.b64decode(site["replacement_b64"], validate=True), "replacement mismatch")
        out.extend((staged[cursor:start], base64.b64decode(site["source_b64"], validate=True)))
        cursor = end
    out.append(staged[cursor:])
    raw = b"".join(out)
    _need(sha(raw) == report["source_sha256"] and blob(raw) == report["source_git_blob"], "restored source hash mismatch")
    return raw


def _link(path):
    return path.is_symlink() or (getattr(path, "is_junction", lambda: False)())


def compact_tree(src, dest, *, protect=()):
    """Write only a NEW disjoint tree; input bytes are checked before publish."""
    src, dest = Path(src), Path(dest)
    _need(not _link(src) and not _link(dest), "linked roots unsupported")
    src, dest = src.resolve(), dest.resolve()
    _need(src.is_dir() and not dest.exists(), "source directory and NEW destination required")
    _need(src != dest and src not in dest.parents and dest not in src.parents, "trees must be disjoint")
    paths = sorted(src.rglob("*"), key=lambda p: p.relative_to(src).as_posix())
    _need(not any(_link(p) for p in paths), "linked inputs unsupported")
    data = {p.relative_to(src).as_posix(): p.read_bytes() for p in paths if p.is_file()}
    canonical = {rel: normalize_member(rel) for rel in data}
    _need(len(set(canonical.values())) == len(canonical), "duplicate normalized input members")
    protected = protected_members(protect)
    _need(not any(name == HELPER and rel != HELPER for rel, name in canonical.items()), "noncanonical helper collision")
    _need(
        HELPER not in data
        or data[HELPER].replace(b"\r\n", b"\n") == HELPER_SOURCE.replace(b"\r\n", b"\n"),
        "unknown helper collision",
    )
    made, modules, preserved = dict(data), [], []
    for rel, raw in sorted(data.items()):
        if rel.lower().endswith(".gsc") and rel != HELPER:
            staged, record = rewrite_source(raw, rel, protect=protected)
            made[rel] = staged
            if record["protected"]:
                _need(staged == raw and not record["sites"], "protected member changed")
                preserved.append(record)
            if record["sites"]:
                modules.append(record)
    _need(modules, "no eligible literal defaults")
    made[HELPER] = HELPER_SOURCE
    parent = dest.parent.resolve()
    parent.mkdir(parents=True, exist_ok=True)
    prefix = "." + dest.name + ".defaultpack-"
    # Inherit the workspace ACL. Python's Windows 0700 tempfile ACL may exclude
    # the sandbox token even when this parent is explicitly writable.
    temp = parent / (prefix + uuid.uuid4().hex)
    temp.mkdir()
    try:
        for rel, raw in made.items():
            target = temp / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(raw)
        staged_files = {p.relative_to(temp).as_posix(): p.read_bytes() for p in temp.rglob("*") if p.is_file()}
        # Windows preserves a pre-existing directory's case when a new helper
        # shares that directory. Compare canonical member identities as well as
        # file count; bytes and source member spellings are never rewritten.
        _need(len(staged_files) == len(made) and
              {normalize_member(p): b for p, b in staged_files.items()} ==
              {normalize_member(p): b for p, b in made.items()} and
              not any(_link(p) for p in temp.rglob("*")), "staging bytes/file set changed")
        _need(not any(_link(p) for p in src.rglob("*")), "source link appeared")
        current = {p.relative_to(src).as_posix(): p.read_bytes() for p in src.rglob("*") if p.is_file()}
        _need(current == data, "source changed while staging")
        _need(not dest.exists(), "destination appeared while staging")
        temp.rename(dest)
    except BaseException:
        _need(temp.parent == parent and temp.name.startswith(prefix) and not _link(temp), "unsafe own-stage cleanup")
        if temp.exists():
            shutil.rmtree(temp)
        raise
    return {"schema": SCHEMA, "helper": {"path": HELPER, "sha256": sha(HELPER_SOURCE), "added": HELPER not in data},
            "protected_members": sorted(protected), "preserved_members": preserved,
            "source_manifest_sha256": sha(json.dumps([(p, sha(b)) for p, b in sorted(data.items())], separators=(",", ":")).encode()),
            "sites": sum(len(m["sites"]) for m in modules), "modules": modules,
            "unchanged": [{"path": p, "sha256": sha(b)} for p, b in sorted(data.items()) if made[p] == b]}
