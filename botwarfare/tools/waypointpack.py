"""Encode audited literal waypoint data only in a fresh shipping-stage tree.

Tracked sources are never rewritten. This does not remove waypoint data or
change controller policy. Runtime casts, allocation and bytecode savings still
require the coordinator's native checks.
"""
from pathlib import Path
import argparse
import hashlib
import json
import math
import re
import shutil
import struct
import tempfile

MAX_CHUNK = 512
MAX_ROWS = 8
MAX_NODES = 622
MAX_CHILDREN = 10
TYPES = frozenset(("stand", "crouch", "prone", "climb", "grenade", "javelin", "tube", "claymore"))
NUMBER = re.compile(r"[+-]?(?:\d+(?:\.\d*)?|\.\d+)\Z")
FUNCTION = re.compile(r"(?m)^[ \t]*(\w+)\s*\(([^()]*)\)\s*\{")
WAYPOINT = re.compile(r"scripts/mp/[^/]+/wps[^/]*\.gsc\Z")
DECODER = r"maps\mp\bots\_bot_waypointdata"
DECODER_FILE = "maps/mp/bots/_bot_waypointdata.gsc"


class WaypointPackError(ValueError):
    pass


def _need(ok, message):
    if not ok:
        raise WaypointPackError(message)


def _sha(data):
    return hashlib.sha256(data).hexdigest()


def _lex(text):
    """Comment and string masks retain source offsets; collect real comments."""
    code = list(text)
    mask = list(text)
    comments = []
    i = 0
    while i < len(text):
        if text[i] == '"':
            end = i + 1
            while end < len(text) and text[end] != '"':
                end += 2 if text[end] == "\\" else 1
            _need(end < len(text), "unterminated string")
            end += 1
            for j in range(i, end):
                if text[j] not in "\r\n":
                    mask[j] = " "
        elif text.startswith("//", i) or text.startswith("/*", i):
            if text.startswith("//", i):
                end = text.find("\n", i)
                end = len(text) if end < 0 else end
            else:
                end = text.find("*/", i + 2)
                _need(end >= 0, "unterminated comment")
                end += 2
            comments.append(text[i:end])
            for j in range(i, end):
                if text[j] not in "\r\n":
                    code[j] = mask[j] = " "
        else:
            i += 1
            continue
        i = end
    return "".join(code), "".join(mask), comments


def _vector(raw):
    _need(raw.startswith("(") and raw.endswith(")"), "expected vector literal")
    values = tuple(x.strip() for x in raw[1:-1].split(","))
    _need(len(values) == 3 and all(NUMBER.fullmatch(x) for x in values), "unsupported numeric spelling")
    for value in values:
        try:
            f32 = struct.unpack("<f", struct.pack("<f", float(value)))[0]
        except (ValueError, OverflowError):
            raise WaypointPackError("unrepresentable float32 literal")
        _need(math.isfinite(f32), "nonfinite float32 literal")
    return values


def parse_source(raw):
    """Recognize the complete audited program, rejecting extra code or fields."""
    text = raw.decode("utf8")
    code, mask, _ = _lex(text)
    functions = {}
    outside = list(mask)
    for match in FUNCTION.finditer(mask):
        name, params = match[1], match[2]
        _need(not code[match.start(2):match.end(2)].strip() and name not in functions, "unsupported/duplicate function signature")
        start = match.end() - 1
        end = mask.find("}", start + 1)
        _need(end >= 0 and "{" not in mask[start + 1:end], "unsupported nested body")
        functions[name] = (start, end)
        outside[match.start():end + 1] = " " * (end + 1 - match.start())
    _need(not "".join(outside).strip(), "unsupported top-level code")
    _need(len(functions) == 2 and "main" in functions, "expected main and one constructor")
    a, z = functions["main"]
    main = re.fullmatch(r"\s*level\.waypoints\s*=\s*(\w+)\s*\(\s*\)\s*;\s*", code[a + 1:z])
    _need(main is not None and main[1] in functions and main[1] != "main", "unsupported main wrapper")
    constructor = main[1]
    a, z = functions[constructor]
    statements = [s.strip() for s in code[a + 1:z].split(";") if s.strip()]
    _need(len(statements) >= 3, "empty constructor")
    initial = re.fullmatch(r"(\w+)\s*=\s*\[\s*\]", statements[0])
    _need(initial is not None, "constructor must initialize a local array")
    var = initial[1]
    _need(re.fullmatch(r"return\s+" + re.escape(var), statements[-1]) is not None, "constructor must return that array")
    root = re.escape(var)
    nodes, orders = [], []
    for statement in statements[1:-1]:
        create = re.fullmatch(root + r"\[\s*(\d+)\s*\]\s*=\s*spawnstruct\(\s*\)", statement)
        if create:
            _need(create[1] == str(len(nodes)), "noncontiguous/duplicate/reordered node index")
            _need(len(nodes) < MAX_NODES, "node count exceeds audited bound")
            nodes.append({"children": []})
            orders.append([])
            continue
        field = re.fullmatch(root + r"\[\s*(\d+)\s*\]\.(\w+)(?:\[\s*(\d+)\s*\])?\s*=\s*(.*)", statement, re.S)
        _need(field is not None and nodes, "unsupported constructor statement")
        index, key, child, value = field[1], field[2], field[3], field[4].strip()
        _need(index == str(len(nodes) - 1), "interleaved/noncanonical node assignment")
        node, order = nodes[-1], orders[-1]
        if not order or order[-1] != key:
            order.append(key)
        if key in ("origin", "angles", "jav_point"):
            _need(child is None and key not in node, "duplicate/indexed vector field")
            node[key] = _vector(value)
        elif key == "type":
            _need(child is None and key not in node and value in ('"' + t + '"' for t in TYPES), "unsupported/duplicate type literal")
            node[key] = value[1:-1]
        elif key == "children":
            _need(child == str(len(node[key])) and len(node[key]) < MAX_CHILDREN, "noncontiguous/duplicate/reordered child index")
            _need(re.fullmatch(r"-?\d+", value) is not None and str(int(value)) == value, "unsupported child integer spelling")
            _need(-2147483648 <= int(value) <= 2147483647, "child integer outside int32")
            node[key].append(value)
        else:
            raise WaypointPackError("unsupported waypoint field " + key)
    allowed = (("origin", "type", "children"), ("origin", "type", "children", "angles"),
               ("origin", "type", "children", "jav_point"), ("origin", "type", "children", "angles", "jav_point"))
    _need(nodes and all(tuple(order) in allowed and node["children"] for node, order in zip(nodes, orders)), "unsupported missing fields/field order")
    _, _, comments = _lex(text[a + 1:z])
    return {"text": text, "body": (a + 1, z), "constructor": constructor, "nodes": nodes, "comments": comments,
            "newline": "\r\n" if "\r\n" in text[a + 1:z] else "\n"}


def _rows(nodes):
    for i, node in enumerate(nodes):
        fields = [str(i), " ".join(node["origin"]), node["type"],
                  " ".join(node["angles"]) if "angles" in node else "U",
                  " ".join(node["jav_point"]) if "jav_point" in node else "U",
                  str(len(node["children"])) + " " + " ".join(node["children"])]
        row = "|".join(fields)
        _need(row.isascii() and len(row) <= MAX_CHUNK and all(fields), "unbounded/non-ASCII/empty row")
        yield row


def _chunks(rows):
    current = []
    for row in rows:
        if current and (len(current) == MAX_ROWS or sum(map(len, current)) + len(current) + len(row) > MAX_CHUNK):
            yield ";".join(current)
            current = []
        current.append(row)
    if current:
        yield ";".join(current)


def _rewrite(raw):
    parsed = parse_source(raw)
    rows = list(_rows(parsed["nodes"]))
    chunks = list(_chunks(rows))
    nl = parsed["newline"]
    # Retain original constructor comments as comments; wrappers/signatures and
    # every byte outside the replaced body remain untouched.
    lines = ["", *(x.rstrip("\r\n") for x in parsed["comments"]), "    wpdata = " + DECODER + "::wp_begin();"]
    for chunk in chunks:
        lines.append('    if ( !' + DECODER + '::wp_append( wpdata, "' + chunk + '" ) ) return undefined;')
    lines.extend(["    return " + DECODER + "::wp_finish( wpdata, " + str(len(rows)) + " );", ""])
    start, end = parsed["body"]
    staged = (parsed["text"][:start] + nl.join(lines) + parsed["text"][end:]).encode("utf8")
    vector_bits = b"".join(struct.pack("<f", float(v)) for n in parsed["nodes"] for f in ("origin", "angles", "jav_point") if f in n for v in n[f])
    # A field-associated host float32 projection for ROOT's later native graph
    # comparison, distinct from lexical data and from a native acceptance claim.
    projected = [{key: [struct.pack("<f", float(x)).hex() for x in value] if key in ("origin", "angles", "jav_point")
                  else [int(x) for x in value] if key == "children" else value
                  for key, value in node.items()} for node in parsed["nodes"]]
    fields = {key: sum(key in n for n in parsed["nodes"]) for key in ("origin", "type", "children", "angles", "jav_point")}
    report = {"source_sha256": _sha(raw), "staged_sha256": _sha(staged), "constructor": parsed["constructor"] + "()",
              "nodes": len(rows), "fields": fields, "children": sum(len(n["children"]) for n in parsed["nodes"]),
              "data_sha256": _sha(json.dumps(parsed["nodes"], sort_keys=True, separators=(",", ":")).encode()),
              "float32_graph_sha256": _sha(json.dumps(projected, sort_keys=True, separators=(",", ":")).encode()),
              "payload_sha256": _sha(";".join(rows).encode("ascii")), "float32_sha256": _sha(vector_bits),
              "float32_components": len(vector_bits) // 4, "chunks": len(chunks), "max_chunk_bytes": max(map(len, chunks)),
              "max_rows_per_chunk": max(len(x.split(";")) for x in chunks)}
    return staged, report


def compact_tree(src, dest):
    """Copy a source tree to NEW dest; atomically publish strict staged data.

    src is the GSC src directory containing scripts/mp/<map>/wps*.gsc. On any
    unsupported input no destination is published. Manifest has no host paths
    or timestamps, so equal inputs produce equal output and provenance.
    """
    src, dest = Path(src), Path(dest)
    _need(not src.is_symlink() and not dest.is_symlink(), "symlink roots are unsupported")
    src, dest = src.resolve(), dest.resolve()
    _need(src.is_dir() and not dest.exists(), "source directory / NEW destination required")
    _need(src != dest and src not in dest.parents and dest not in src.parents, "source and destination must be disjoint")
    files = sorted(src.rglob("*"), key=lambda p: p.relative_to(src).as_posix())
    _need(not any(p.is_symlink() for p in files), "symlink inputs are unsupported")
    data, rewritten, other = {}, {}, []
    for path in files:
        if not path.is_file():
            continue
        rel = path.relative_to(src).as_posix()
        raw = path.read_bytes()
        data[rel] = raw
        if path.name.lower().startswith("wps") and path.suffix.lower() == ".gsc":
            _need(WAYPOINT.fullmatch(rel) is not None, "unsupported waypoint source location " + rel)
            try:
                rewritten[rel] = _rewrite(raw)
            except (ValueError, UnicodeError) as exc:
                raise WaypointPackError(rel + ": " + str(exc)) from exc
        else:
            other.append({"path": rel, "sha256": _sha(raw)})
    no_legacy_waypoints = (not rewritten) and (DECODER_FILE not in data)
    if not no_legacy_waypoints:
        _need(rewritten, "no literal waypoint files")
        _need(DECODER_FILE in data, "shared waypoint decoder is missing from source tree")
    parent = dest.parent.resolve()
    parent.mkdir(parents=True, exist_ok=True)
    prefix = "." + dest.name + ".waypointpack-"
    stage = Path(tempfile.mkdtemp(prefix=prefix, dir=parent)).resolve()
    try:
        shutil.copytree(src, stage, dirs_exist_ok=True)
        for rel, (raw, _) in rewritten.items():
            (stage / rel).write_bytes(raw)
        _need({p.relative_to(src).as_posix() for p in src.rglob("*") if p.is_file()} == set(data), "source file set changed during staging")
        _need({p.relative_to(stage).as_posix() for p in stage.rglob("*") if p.is_file()} == set(data), "staging file set changed")
        _need(not any(p.is_symlink() for p in src.rglob("*")), "source symlink appeared during staging")
        for rel, original in data.items():
            _need((src / rel).read_bytes() == original, "source changed during staging: " + rel)
            expected = rewritten[rel][0] if rel in rewritten else original
            _need((stage / rel).read_bytes() == expected, "staging byte mismatch: " + rel)
        _need(not dest.exists() and stage.parent == parent and dest.parent == parent, "destination changed before publish")
        stage.rename(dest)
    except BaseException:
        # Remove only this invocation's verified, freshly created sibling.
        if stage.exists():
            _need(stage.parent == parent and stage.name.startswith(prefix) and not stage.is_symlink(), "unsafe staging cleanup")
            shutil.rmtree(stage)
        raise
    maps = [{"path": rel, **report} for rel, (_, report) in sorted(rewritten.items())]
    return {"schema": "waypointpack-1", "decoder_sha256": "" if no_legacy_waypoints else _sha(data[DECODER_FILE]),
            "limits": {"chunk_bytes": MAX_CHUNK, "rows_per_chunk": MAX_ROWS},
            "waypoints": maps, "unchanged_files": other,
            "source_manifest_sha256": _sha(json.dumps([(p, _sha(raw)) for p, raw in sorted(data.items())], separators=(",", ":")).encode())}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("src")
    parser.add_argument("dest")
    args = parser.parse_args()
    try:
        print(json.dumps(compact_tree(args.src, args.dest), indent=2))
        return 0
    except (WaypointPackError, OSError) as exc:
        parser.exit(2, str(exc) + "\n")


if __name__ == "__main__":
    raise SystemExit(main())
