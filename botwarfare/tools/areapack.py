"""Stage lossless literal area/spot operands after waypoint packing.

Original providers are never edited. Main/includes/callbacks stay unchanged;
only the two literal data-function bodies are rewritten in a NEW tree.
"""
from pathlib import Path
import argparse
import importlib.util
import json
import re
import shutil
import struct
import tempfile

# Reuse the normal production lexer/chunker, never a historical proof script.
_spec = importlib.util.spec_from_file_location("_areapack_waypointpack", Path(__file__).with_name("waypointpack.py"))
wp = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(wp)
MAX_CHUNK = 512
MAX_ROWS = 8
PROVIDER = re.compile(r"scripts/mp/[^/]+/area_[^/]+\.gsc\Z")
INTEGER = re.compile(r"-?\d+\Z")
VECTOR = re.compile(r"\(\s*(-?\d+)\s*,\s*(-?\d+)\s*,\s*(-?\d+)\s*\)\Z")
SCHEMAS = {"bot_rows_area": ("area", "bot_area_add", 7, 2), "bot_rows_spots": ("spots", "bot_area_spot", 4, 1)}
DECODER = r"maps\mp\bots\_bot_areapack"
HELPERS = ("maps/mp/bots/_bot_areapack.gsc", "maps/mp/bots/_bot_waypointdata.gsc")


class AreaPackError(ValueError):
    pass


def _need(ok, message):
    if not ok:
        raise AreaPackError(message)


def _integer(text):
    _need(INTEGER.fullmatch(text) is not None and -2147483648 <= int(text) <= 2147483647, "expected int32 literal")
    _need(str(int(text)) == text, "unsupported integer spelling")
    return text


def _args(text):
    out = []
    start = depth = 0
    for i, char in enumerate(text):
        if char == "(":
            depth += 1
        elif char == ")":
            depth -= 1
            _need(depth >= 0, "unbalanced operands")
        elif char == "," and depth == 0:
            out.append(text[start:i].strip())
            start = i + 1
    _need(depth == 0, "unbalanced operands")
    out.append(text[start:].strip())
    return out


def parse_source(raw):
    text = raw.decode("utf8")
    code, mask, _ = wp._lex(text)
    functions = {}
    outside = list(mask)
    for match in wp.FUNCTION.finditer(mask):
        name = match[1]
        _need(not code[match.start(2):match.end(2)].strip() and name not in functions, "unsupported/duplicate function signature")
        a = match.end() - 1
        z = mask.find("}", a + 1)
        _need(z >= 0 and "{" not in mask[a + 1:z], "unsupported nested function body")
        functions[name] = (a, z)
        outside[match.start():z + 1] = " " * (z + 1 - match.start())
    _need(set(functions) == {"main", *SCHEMAS}, "expected exactly the registered no-argument providers")
    _need(re.fullmatch(r"\s*#include\s+maps\\mp\\bots\\_bot_area\s*;\s*", "".join(outside)) is not None, "unsupported include/top-level code")
    a, z = functions["main"]
    _need(re.fullmatch(r'\s*level\.bot_maprows\[\s*"area"\s*\]\s*=\s*::bot_rows_area\s*;\s*level\.bot_maprows\[\s*"spots"\s*\]\s*=\s*::bot_rows_spots\s*;\s*', code[a + 1:z]) is not None, "unsupported callback registration/order")
    providers = []
    for name, (kind, callee, arity, vector_at) in SCHEMAS.items():
        a, z = functions[name]
        sequence = []
        for statement in (s.strip() for s in code[a + 1:z].split(";") if s.strip()):
            call = re.fullmatch(re.escape(callee) + r"\s*\((.*)\)", statement, re.S)
            _need(call is not None, "unsupported provider statement")
            values = _args(call[1])
            _need(len(values) == arity, "wrong/optional operand arity")
            row = []
            for i, value in enumerate(values):
                if i == vector_at:
                    vector = VECTOR.fullmatch(value)
                    _need(vector is not None, "expected literal vector of audited integer components")
                    row.append(tuple(_integer(x) for x in vector.groups()))
                else:
                    row.append(_integer(value))
            sequence.append(row)
        _need(sequence, "empty provider is outside audited schema")
        _, _, comments = wp._lex(text[a + 1:z])
        providers.append({"name": name, "kind": kind, "callee": callee, "arity": arity,
                          "vector_at": vector_at, "body": (a + 1, z), "rows": sequence, "comments": comments,
                          "newline": "\r\n" if "\r\n" in text[a + 1:z] else "\n"})
    return {"text": text, "providers": providers, "main_sha256": wp._sha(text[functions["main"][0]:functions["main"][1] + 1].encode())}


def _rewrite(raw):
    parsed = parse_source(raw)
    replacements, reports = [], []
    for provider in parsed["providers"]:
        encoded = ["|".join(" ".join(x) if isinstance(x, tuple) else x for x in row) for row in provider["rows"]]
        _need(all(row.isascii() and len(row) <= MAX_CHUNK and all(row.split("|")) for row in encoded), "unbounded/non-ASCII/empty operands")
        chunks = list(wp._chunks(encoded))
        lines = ["", *(x.rstrip("\r\n") for x in provider["comments"])]
        lines += ['    if ( !' + DECODER + '::dispatch( "' + provider["kind"] + '", "' + chunk + '" ) ) return;' for chunk in chunks]
        lines.append("")
        replacements.append((*provider["body"], provider["newline"].join(lines)))
        projected = [[{"type": "vector", "bits": [struct.pack("<f", float(v)).hex() for v in x]} if isinstance(x, tuple)
                      else {"type": "int", "value": int(x)} for x in row] for row in provider["rows"]]
        reports.append({"function": provider["name"], "kind": provider["kind"], "callee": provider["callee"],
                        "arity": provider["arity"], "vector_argument": provider["vector_at"], "calls": len(encoded),
                        "operand_text_sha256": wp._sha(json.dumps(provider["rows"], separators=(",", ":")).encode()),
                        "float32_operands_sha256": wp._sha(json.dumps(projected, sort_keys=True, separators=(",", ":")).encode()),
                        "payload_sha256": wp._sha(";".join(encoded).encode("ascii")), "chunks": len(chunks),
                        "max_chunk_bytes": max(map(len, chunks)), "max_rows_per_chunk": max(len(x.split(";")) for x in chunks)})
    text = parsed["text"]
    for a, z, replacement in sorted(replacements, reverse=True):
        text = text[:a] + replacement + text[z:]
    staged = text.encode("utf8")
    return staged, {"source_sha256": wp._sha(raw), "staged_sha256": wp._sha(staged),
                    "main_sha256": parsed["main_sha256"], "providers": reports}


def compact_tree(src, dest):
    """Copy GSC src (raw or WP-packed) to a NEW disjoint area-packed tree."""
    _need(wp.MAX_CHUNK == MAX_CHUNK and wp.MAX_ROWS == MAX_ROWS, "incompatible production chunk bounds")
    src, dest = Path(src), Path(dest)
    _need(not src.is_symlink() and not dest.is_symlink(), "symlink roots unsupported")
    src, dest = src.resolve(), dest.resolve()
    _need(src.is_dir() and not dest.exists(), "source directory / NEW destination required")
    _need(src != dest and src not in dest.parents and dest not in src.parents, "source/destination must be disjoint")
    paths = sorted(src.rglob("*"), key=lambda p: p.relative_to(src).as_posix())
    _need(not any(p.is_symlink() for p in paths), "source symlinks unsupported")
    data, packed, other = {}, {}, []
    for path in paths:
        if not path.is_file():
            continue
        rel = path.relative_to(src).as_posix()
        raw = path.read_bytes()
        data[rel] = raw
        if path.name.lower().startswith("area_") and path.suffix.lower() == ".gsc":
            _need(PROVIDER.fullmatch(rel) is not None, "unsupported area provider location")
            try:
                packed[rel] = _rewrite(raw)
            except (ValueError, UnicodeError) as exc:
                raise AreaPackError(rel + ": " + str(exc)) from exc
        else:
            other.append({"path": rel, "sha256": wp._sha(raw)})
    no_legacy_areas = (not packed) and ("maps/mp/bots/_bot_areapack.gsc" not in data)
    if not no_legacy_areas:
        _need(packed and all(path in data for path in HELPERS), "area providers/shared helpers missing")
    parent = dest.parent.resolve()
    parent.mkdir(parents=True, exist_ok=True)
    prefix = "." + dest.name + ".areapack-"
    stage = Path(tempfile.mkdtemp(prefix=prefix, dir=parent)).resolve()
    try:
        shutil.copytree(src, stage, dirs_exist_ok=True)
        for rel, (raw, _) in packed.items():
            (stage / rel).write_bytes(raw)
        _need({p.relative_to(src).as_posix() for p in src.rglob("*") if p.is_file()} == set(data), "source file set changed")
        _need({p.relative_to(stage).as_posix() for p in stage.rglob("*") if p.is_file()} == set(data), "staging file set changed")
        _need(not any(p.is_symlink() for p in src.rglob("*")), "source symlink appeared")
        for rel, original in data.items():
            _need((src / rel).read_bytes() == original, "source changed during staging")
            _need((stage / rel).read_bytes() == (packed[rel][0] if rel in packed else original), "staging bytes differ")
        _need(not dest.exists() and stage.parent == parent and dest.parent == parent, "destination changed before publish")
        stage.rename(dest)
    except BaseException:
        if stage.exists():
            _need(stage.parent == parent and stage.name.startswith(prefix) and not stage.is_symlink(), "unsafe own-stage cleanup")
            shutil.rmtree(stage)
        raise
    return {"schema": "areapack-1", "limits": {"chunk_bytes": MAX_CHUNK, "rows_per_chunk": MAX_ROWS},
            "helpers": {} if no_legacy_areas else {path: wp._sha(data[path]) for path in HELPERS},
            "providers": [{"path": rel, **report} for rel, (_, report) in sorted(packed.items())], "unchanged_files": other,
            "source_manifest_sha256": wp._sha(json.dumps([(p, wp._sha(raw)) for p, raw in sorted(data.items())], separators=(",", ":")).encode())}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("src")
    parser.add_argument("dest")
    args = parser.parse_args()
    try:
        print(json.dumps(compact_tree(args.src, args.dest), indent=2))
        return 0
    except (ValueError, OSError) as exc:
        parser.exit(2, str(exc) + "\n")


if __name__ == "__main__":
    raise SystemExit(main())
