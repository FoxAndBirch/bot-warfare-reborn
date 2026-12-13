"""Pinned shipping-stage batching of eight logging-field appends; raw source stays exact.

No source/GSC compiler or process access. Unknown groups stay unchanged. Only the
explicit approved definition/group hashes below are eligible; the source grammar
and complete local-array usage proof are checked again before each rewrite.
"""
from __future__ import annotations

import base64
import hashlib
import json
from pathlib import Path
import shutil
import uuid

import defaultpack

SCHEMA = "botwarfare-fieldpack-v1"
HELPER = "maps/mp/bots/_bot_fields.gsc"
HELPER_NAME = "append8"
APPROVED_SITES = {}
HELPER_SOURCE = b'''// SOURCE PILOT ONLY. Constructor-generated ASCII schema, <=90 bytes, eight fields.
// Value types are passed untouched. Use the same GSC string + value operation.
// Arrays passed to GSC functions are copied: return/rebind the augmented array.
append8( fields, schema, a0, a1, a2, a3, a4, a5, a6, a7 )
{
    if ( !isdefined( schema ) || !isstring( schema ) || schema.size > 90 ) return fields;
    labels = []; cursor = 0;
    for ( i = 0; i < 8; i++ )
    {
        start = cursor;
        while ( cursor < schema.size && getsubstr( schema, cursor, cursor + 1 ) != ":" ) cursor++;
        if ( cursor == start || cursor >= schema.size ) return fields;
        n = int( getsubstr( schema, start, cursor ) ); cursor++;
        if ( n < 0 || cursor + n > schema.size ) return fields;
        prefix = "";
        if ( n > 0 ) prefix = getsubstr( schema, cursor, cursor + n );
        labels[ i ] = prefix; cursor += n;
    }
    if ( cursor != schema.size ) return fields;
    values = [];
    values[ 0 ] = a0; values[ 1 ] = a1; values[ 2 ] = a2; values[ 3 ] = a3;
    values[ 4 ] = a4; values[ 5 ] = a5; values[ 6 ] = a6; values[ 7 ] = a7;
    for ( i = 0; i < 8; i++ ) fields[ fields.size ] = labels[ i ] + values[ i ];
    return fields;
}
'''


def _need(ok, message):
    if not ok:
        raise ValueError("fieldpack: " + message)


def sha(raw):
    return hashlib.sha256(raw).hexdigest()


def blob(raw):
    return hashlib.sha1(b"blob " + str(len(raw)).encode() + b"\0" + raw).hexdigest()


def _b64(raw):
    return base64.b64encode(raw).decode("ascii")


def _pure_value(expr, array):
    """No calls/side effects or reads of the array being appended to."""
    if not expr or any(t[0] == "identifier" and t[1] == array for t in expr):
        return False
    if len(expr) == 1 and expr[0][0] in ("number", "identifier"):
        return expr[0][1] not in (b"undefined", b"wait", b"thread", b"notify")
    if expr[0][0] != "identifier":
        return False
    i = 1
    while i < len(expr):
        if expr[i][1] == b"." and i + 1 < len(expr) and expr[i + 1][0] == "identifier":
            i += 2
        elif (expr[i][1] == b"[" and i + 2 < len(expr) and expr[i + 2][1] == b"]"
              and expr[i + 1][0] in ("number", "identifier", "string")):
            i += 3
        else:
            return False
    return True


def _functions(tokens, pairs):
    values = [t[1] for t in tokens]
    depth = 0
    for i in range(len(tokens) - 3):
        if values[i] == b"{":
            depth += 1
        elif values[i] == b"}":
            depth -= 1
        if depth or tokens[i][0] != "identifier" or values[i + 1] != b"(":
            continue
        j = pairs[i + 1]
        if j + 1 < len(tokens) and values[j + 1] == b"{":
            yield i, j + 1, pairs[j + 1], values[i].decode("ascii")


def _array_proof(tokens, pairs, op, close, array):
    """Fresh local dominates selected groups; only appends and original print use it."""
    values = [t[1] for t in tokens]
    references, initializers, dominating, sinks, releases = [], [], [], [], []
    depth = 1
    for i in range(op + 1, close):
        if values[i] == b"{":
            depth += 1
        elif values[i] == b"}":
            depth -= 1
        if tokens[i][0] != "identifier" or values[i] != array or values[i - 1] == b".":
            continue
        role = None
        if values[i + 1:i + 4] == [b"=", b"[", b"]"]:
            role = "fresh-local-array"
            initializers.append(tokens[i][2])
            # A top-level unconditionally sequenced statement, not if(...) f=[];
            if depth == 1 and values[i - 1] in (b"{", b"}", b";"):
                dominating.append(tokens[i][2])
        elif values[i + 1:i + 3] == [b"=", b"undefined"]:
            role = "terminal-local-release"
            releases.append(tokens[i][2])
        elif values[i + 1] == b"[":
            j = pairs[i + 1]
            if values[i + 2:j] == [array, b".", b"size"] and values[j + 1] == b"=":
                role = "append-lhs"
        elif values[i - 1] == b"[" and values[i + 1:i + 4] == [b".", b"size", b"]"]:
            role = "append-size"
        elif values[i - 1] == b"," and values[i + 1] == b")":
            opening = pairs[i + 1]
            if values[opening - 1].lower() == b"botprintfields":
                role = "original-print-sink"
                sinks.append(tokens[i][2])
        if role is None:
            return None
        references.append({"offset": tokens[i][2], "role": role})
    if (not initializers or not dominating or not sinks or
            releases and min(releases) < max(sinks)):
        return None
    return {"array": array.decode("ascii"), "fresh_initializers": initializers,
            "dominating_initializers": dominating, "original_sinks": sinks,
            "terminal_releases": releases, "references": references,
            "no_alias_identity_or_value_escape": True}


def find_sites(raw, path="", *, protect=()):
    """Opportunity analysis only. Rewrite additionally requires APPROVED_SITES pins."""
    canonical = defaultpack.normalize_member(path) if path else ""
    if canonical in defaultpack.protected_members(protect) or canonical == HELPER:
        return []
    tokens = defaultpack.lex(raw)
    pairs = defaultpack._pairs(tokens)
    values = [t[1] for t in tokens]
    found = []
    for definition, op, close, function in _functions(tokens, pairs):
        definition_raw = raw[tokens[definition][2]:tokens[close][3]]
        rows = []
        for i in range(op + 1, close - 7):
            if tokens[i][0] != "identifier" or values[i + 1] != b"[":
                continue
            j = pairs[i + 1]
            if values[i + 2:j] != [values[i], b".", b"size"] or values[j + 1] != b"=":
                continue
            end = j + 2
            while end < close and values[end] != b";":
                if values[end] in (b"(", b"[", b"{"):
                    end = pairs[end] + 1
                else:
                    end += 1
            expr = tokens[j + 2:end]
            if (end >= close or len(expr) < 3 or expr[0][0] != "string" or
                    expr[1][1] != b"+" or b"\\" in expr[0][1] or
                    not _pure_value(expr[2:], values[i])):
                continue
            prefix = expr[0][1][1:-1]
            if not all(32 <= b <= 126 for b in prefix):
                continue
            rows.append((i, end, values[i], prefix, expr[2:]))
        runs, run = [], []
        for row in rows:
            if run and (run[-1][1] + 1 != row[0] or run[-1][2] != row[2]):
                if len(run) >= 8:
                    runs.append(run)
                run = []
            run.append(row)
        if len(run) >= 8:
            runs.append(run)
        proofs = {}
        for run in runs:
            for off in range(0, len(run) - 7, 8):
                group = run[off:off + 8]
                encoded = b"".join(str(len(r[3])).encode() + b":" + r[3] for r in group)
                if len(encoded) > 90:
                    continue
                array = group[0][2]
                if array not in proofs:
                    proofs[array] = _array_proof(tokens, pairs, op, close, array)
                proof = proofs[array]
                if proof is None:
                    continue
                start, end = tokens[group[0][0]][2], tokens[group[-1][1]][3]
                if not any(p < start for p in proof["dominating_initializers"]) or not all(p > end for p in proof["original_sinks"]):
                    continue
                expressions = [raw[r[4][0][2]:r[4][-1][3]] for r in group]
                replacement = (array + b" = maps\\mp\\bots\\_bot_fields::append8( " + array + b", " +
                               json.dumps(encoded.decode("ascii")).encode("ascii") + b", " +
                               b", ".join(expressions) + b" );")
                source = raw[start:end]
                found.append({"function": function, "definition_sha256": sha(definition_raw),
                              "definition_span": [tokens[definition][2], tokens[close][3]],
                              "source_span": [start, end], "source_sha256": sha(source),
                              "source_b64": _b64(source), "replacement_b64": _b64(replacement),
                              "schema": encoded.decode("ascii"), "schema_bytes": len(encoded),
                              "prefixes": [r[3].decode("ascii") for r in group],
                              "expressions": [x.decode("utf-8") for x in expressions],
                              "expression_tokens": [[[t[0], t[1].decode("utf-8")] for t in r[4]] for r in group],
                              "array_proof": proof})
    return found


def rewrite_source(raw, path, *, protect=()):
    canonical = defaultpack.normalize_member(path)
    protected = canonical in defaultpack.protected_members(protect)
    record = {"path": path, "canonical_path": canonical, "source_sha256": sha(raw),
              "source_git_blob": blob(raw), "protected": protected, "sites": [],
              "unproved_sites_left_unchanged": 0}
    approved = APPROVED_SITES.get(canonical, {})
    sites = []
    if not protected and canonical != HELPER:
        for site in find_sites(raw, path, protect=protect):
            pin = approved.get(site["function"].lower())
            if (pin is None or pin["definition_sha256"] != site["definition_sha256"] or
                    site["source_sha256"] not in pin["groups"]):
                record["unproved_sites_left_unchanged"] += 1
                continue
            sites.append(site)
    out, source_cursor, staged_cursor = [], 0, 0
    for site in sorted(sites, key=lambda s: s["source_span"][0]):
        start, end = site["source_span"]
        _need(source_cursor <= start < end <= len(raw), "overlapping source group")
        replacement = base64.b64decode(site["replacement_b64"], validate=True)
        prefix = raw[source_cursor:start]
        out.extend((prefix, replacement))
        staged_cursor += len(prefix)
        site["staged_span"] = [staged_cursor, staged_cursor + len(replacement)]
        record["sites"].append(site)
        staged_cursor += len(replacement)
        source_cursor = end
    out.append(raw[source_cursor:])
    staged = b"".join(out)
    record["staged_sha256"] = sha(staged)
    _need(restore_source(staged, record) == raw, "source inverse mismatch")
    if protected:
        _need(staged == raw and not record["sites"], "protected member changed")
    return staged, record


def restore_source(staged, record):
    _need(sha(staged) == record["staged_sha256"], "staged hash mismatch")
    parts, cursor = [], 0
    for site in record["sites"]:
        start, end = site["staged_span"]
        _need(cursor <= start < end <= len(staged), "overlapping staged group")
        replacement = base64.b64decode(site["replacement_b64"], validate=True)
        _need(staged[start:end] == replacement, "staged group mismatch")
        source = base64.b64decode(site["source_b64"], validate=True)
        _need(sha(source) == site["source_sha256"], "original group hash mismatch")
        parts.extend((staged[cursor:start], source))
        cursor = end
    parts.append(staged[cursor:])
    raw = b"".join(parts)
    _need(sha(raw) == record["source_sha256"] and blob(raw) == record["source_git_blob"], "restored hash mismatch")
    return raw


def _link(path):
    return path.is_symlink() or getattr(path, "is_junction", lambda: False)()


def compact_tree(src, dest, *, protect=()):
    """Publish only a NEW disjoint tree, after checking source bytes unchanged."""
    src, dest = Path(src), Path(dest)
    _need(not _link(src) and not _link(dest), "linked roots unsupported")
    src, dest = src.resolve(), dest.resolve()
    _need(src.is_dir() and not dest.exists(), "source directory and NEW destination required")
    _need(src != dest and src not in dest.parents and dest not in src.parents, "trees must be disjoint")
    paths = sorted(src.rglob("*"), key=lambda p: p.relative_to(src).as_posix())
    _need(not any(_link(p) for p in paths), "linked input unsupported")
    data = {p.relative_to(src).as_posix(): p.read_bytes() for p in paths if p.is_file()}
    canonical = {p: defaultpack.normalize_member(p) for p in data}
    _need(len(set(canonical.values())) == len(canonical), "normalized member collision")
    _need(not any(name == HELPER and p != HELPER for p, name in canonical.items()), "noncanonical helper collision")
    _need(
        HELPER not in data
        or data[HELPER].replace(b"\r\n", b"\n") == HELPER_SOURCE.replace(b"\r\n", b"\n"),
        "unknown helper collision",
    )
    made, modules, preserved = dict(data), [], []
    for path, raw in sorted(data.items()):
        if path.lower().endswith(".gsc") and path != HELPER:
            staged, record = rewrite_source(raw, path, protect=protect)
            made[path] = staged
            if record["protected"]:
                preserved.append(record)
            if record["sites"]:
                modules.append(record)
    if APPROVED_SITES:
        _need(modules, "no approved eight-field groups")
    made[HELPER] = HELPER_SOURCE
    parent = dest.parent.resolve()
    parent.mkdir(parents=True, exist_ok=True)
    prefix = "." + dest.name + ".fieldpack-"
    temp = parent / (prefix + uuid.uuid4().hex)
    temp.mkdir()  # inherited workspace ACL, never Windows tempfile0700
    try:
        for path, raw in made.items():
            target = temp / path
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(raw)
        actual = {p.relative_to(temp).as_posix(): p.read_bytes() for p in temp.rglob("*") if p.is_file()}
        _need(len(actual) == len(made) and {defaultpack.normalize_member(p): b for p, b in actual.items()} ==
              {defaultpack.normalize_member(p): b for p, b in made.items()}, "staged byte set changed")
        _need(not any(_link(p) for p in temp.rglob("*")), "staged link appeared")
        _need(not any(_link(p) for p in src.rglob("*")), "source link appeared")
        current = {p.relative_to(src).as_posix(): p.read_bytes() for p in src.rglob("*") if p.is_file()}
        _need(current == data, "source changed while staging")
        _need(not dest.exists(), "destination appeared while staging")
        temp.rename(dest)
    except BaseException:
        _need(temp.resolve().parent == parent and temp.name.startswith(prefix) and not _link(temp), "unsafe own-stage cleanup")
        if temp.exists():
            shutil.rmtree(temp)
        raise
    return {"schema": SCHEMA, "groups": sum(len(m["sites"]) for m in modules),
            "fields": 8 * sum(len(m["sites"]) for m in modules), "modules": modules,
            "helper": {"path": HELPER, "sha256": sha(HELPER_SOURCE), "added": HELPER not in data},
            "protected_members": sorted(defaultpack.protected_members(protect)), "preserved_members": preserved,
            "source_manifest_sha256": sha(json.dumps([(p, sha(b)) for p, b in sorted(data.items())], separators=(",", ":")).encode()),
            "scope": "source conservation only; actual compiled saving/runtime formatting not established"}
