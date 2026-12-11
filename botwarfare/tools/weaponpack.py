"""Lossless typed numeric operands in a NEW shipping-stage tree only.

One pure stdlib codec is shared with calibration delivery. No compiler, engine,
renderer, source generator, gameplay cache or live-file operation is performed.
"""
from pathlib import Path
import argparse
import base64
import collections
import hashlib
import json
import math
import os
import re
import shutil
import struct
import uuid

CODEC = "weapon-operand-v3-widths"
TABLE = "maps/mp/bots/_bot_weapondata.gsc"
HELPER = "maps/mp/bots/_bot_weaponpack.gsc"
HELPER_SHA256 = "a8b05e4414827cfea1e4a091a2b7ad69a059fcd1fead757d4a28b6c7159ccc9e"
DECLARATION = "weapon-operands.json"
MAX_PAYLOAD = 1024
MAX_NUMBER = 48
MAX_INT_DIGITS = 9
MAX_SOURCE = 2 * 1024 * 1024
BEGIN = b"/* WEAPON_OPERANDS_V3_WIDTHS\n"
END = b"\nEND_WEAPON_OPERANDS_V3_WIDTHS */\n"
FAMILIES = {
    "bot_cal_row": ({9: "C9", 16: "C16", 17: "C17", 18: "C18"}, r"maps\mp\bots\_bot_weaponcal::bot_cal_row"),
    "bot_weapondata_kickrow": ({15: "K15", 16: "K16"}, "::bot_weapondata_kickrow"),
    "bot_weapondata_timerow": ({11: "T11"}, "::bot_weapondata_timerow"),
}
COUNTS = {tag: count for widths, _ in FAMILIES.values() for count, tag in widths.items()}
NS = r"maps\mp\bots\_bot_weaponpack"
I_RE = re.compile(r"-?(?:0|[1-9][0-9]*)\Z")
F_RE = re.compile(r"-?(?:0|[1-9][0-9]*)\.[0-9]+\Z")
E_RE = re.compile(r"-?[1-9](?:\.[0-9]+)?[eE][+-]?[0-9]{1,3}\Z")
WORDS = {"if", "while", "for", "foreach", "switch"}


class WeaponPackError(ValueError):
    pass


def need(ok, why):
    if not ok:
        raise WeaponPackError(why)


def sha(raw):
    return hashlib.sha256(raw).hexdigest()


def helper_bytes():
    raw = (Path(__file__).resolve().parents[1] / "src" / HELPER).read_bytes()
    need(sha(raw) == HELPER_SHA256, "reviewed operand helper bytes changed")
    return raw


def decoder_contract(helper=None):
    expected = helper_bytes()
    if helper is not None:
        need(helper == expected, "installed/source decoder differs from this codec")
    return {"codec": CODEC, "helper": HELPER, "helper_sha256": sha(expected),
            "table": TABLE, "max_payload": MAX_PAYLOAD, "types": "decimal_float_mask_lsb_operand0",
            "number_chars": MAX_NUMBER, "int_digits": MAX_INT_DIGITS,
            "float_grammar": "fixed_or_normalized_exponent_signed_zero_v1",
            "families": {tag: [name, count] for name, (widths, _) in FAMILIES.items()
                         for count, tag in widths.items()}}


def _contract(contract):
    expected = decoder_contract()
    need(contract is None or contract == expected, "unknown codec/helper contract")
    return expected


def _mask(text):
    """Blank comments/strings but retain every source offset and line ending."""
    out = list(text)
    at = 0
    while at < len(text):
        start = at
        if text.startswith("//", at):
            at = text.find("\n", at)
            if at < 0:
                at = len(text)
        elif text.startswith("/*", at):
            end = text.find("*/", at + 2)
            need(end >= 0, "unterminated comment")
            at = end + 2
        elif text[at] == '"':
            at += 1
            while at < len(text) and text[at] != '"':
                at += 2 if text[at] == "\\" else 1
            need(at < len(text), "unterminated string")
            at += 1
        else:
            at += 1
            continue
        for i in range(start, at):
            if text[i] not in "\r\n":
                out[i] = " "
    return "".join(out)


def literal(token):
    """Source numeric class + exact model value, without rewriting its lexeme."""
    need(token.isascii() and 0 < len(token) <= MAX_NUMBER, "unbounded/non-ASCII number")
    if I_RE.fullmatch(token):
        digits = token.removeprefix("-")
        need(len(digits) <= MAX_INT_DIGITS, "unsupported int spelling/range")
        return "I", int(token)
    need(F_RE.fullmatch(token) is not None or E_RE.fullmatch(token) is not None, "unsupported nonliteral/float spelling")
    if "e" in token.lower():
        exponent = int(token.lower().split("e")[1])
        need(-324 <= exponent <= 38, "exponent outside finite producer/F32 range")
    value = float(token)
    need(math.isfinite(value), "nonfinite float")
    try:
        bits = struct.pack("<f", value)
    except OverflowError as exc:
        raise WeaponPackError("unrepresentable float32") from exc
    need(math.isfinite(struct.unpack("<f", bits)[0]), "unrepresentable float32")
    return "F", bits.hex()


def decode_payload(packed, family):
    """Independent model of the bounded GSC I/F decoder (not a VM claim)."""
    counts = COUNTS
    need(family in counts and isinstance(packed, str) and packed.isascii() and 0 < len(packed) <= MAX_PAYLOAD, "unknown family/payload bounds")
    fields = packed.split("|")
    need(fields[0] == family and len(fields) == counts[family] + 2 and all(fields), "unknown family/arity/empty field")
    need(I_RE.fullmatch(fields[1]) is not None and not fields[1].startswith("-") and len(fields[1]) <= 5, "noncanonical decimal type mask")
    mask = int(fields[1])
    need(mask < 1 << counts[family], "type mask exceeds family arity")
    result = []
    for i, text_value in enumerate(fields[2:]):
        field = ("F" if mask & (1 << i) else "I") + text_value
        need(len(field) >= 2 and field[0] in "IF", "unknown numeric class")
        cls, text = field[0], field[1:]
        need(0 < len(text) <= MAX_NUMBER, "number bounds")
        # Independent character walk matching the GSC decoder, not literal().
        at = int(text.startswith("-")); point = -1; ep = -1; digits = 0
        need(at < len(text), "missing digits")
        for i in range(at, len(text)):
            ch = text[i]
            if ch == ".":
                need(cls == "F" and point == -1 and ep == -1, "bad decimal point")
                point = i
            elif ch in "eE":
                need(cls == "F" and ep == -1 and digits > 0, "bad exponent marker")
                ep = i
                break
            else:
                need(ch in "0123456789", "nondecimal character")
                digits += 1
        if cls == "I":
            need(point == ep == -1 and 1 <= digits <= MAX_INT_DIGITS and
                 not (digits > 1 and text[at] == "0"), "bad integer")
            result.append(("I", int(text)))
            continue
        stop = ep if ep >= 0 else len(text)
        if point >= 0:
            need(at < point < stop - 1 and not (point > at + 1 and text[at] == "0"), "bad float mantissa")
        else:
            need(ep >= 0, "float mask needs decimal/exponent lexeme")
        if ep >= 0:
            need((point if point >= 0 else ep) == at + 1 and text[at] != "0", "nonnormalized exponent mantissa")
            start = ep + 1
            if start < len(text) and text[start] in "+-":start += 1
            need(1 <= len(text) - start <= 3 and all(ch in "0123456789" for ch in text[start:]), "bad exponent digits")
            need(-324 <= int(text[ep + 1:]) <= 38, "bad exponent range")
        value = float(text)
        need(math.isfinite(value), "nonfinite decoded float")
        try:bits = struct.pack("<f", value)
        except OverflowError as exc:raise WeaponPackError("unrepresentable decoded float32") from exc
        need(math.isfinite(struct.unpack("<f", bits)[0]), "nonfinite decoded float32")
        result.append(("F", bits.hex()))
    return result


def _functions(mask):
    depth = 0
    depths = []
    for ch in mask:
        depths.append(depth)
        depth += (ch == "{") - (ch == "}")
        need(depth >= 0, "unbalanced braces")
    need(depth == 0, "unbalanced braces")
    result = {}
    for z in re.finditer(r"(?m)^[ \t]*(\w+)\s*\(([^()]*)\)\s*\{", mask):
        if depths[z.start()] or z[1] in WORDS:
            continue
        need(z[1] not in result, "duplicate function")
        at = z.end() - 1
        end = at + 1
        d = 1
        while d:
            d += (mask[end] == "{") - (mask[end] == "}")
            end += 1
        result[z[1]] = {"start": z.start(), "end": end, "args": [v.strip() for v in z[2].split(",") if v.strip()]}
    return result


def parse_source(raw):
    need(isinstance(raw, bytes) and 0 < len(raw) <= MAX_SOURCE and BEGIN not in raw, "source size/already packed")
    text = raw.decode("utf-8")
    mask = _mask(text)
    includes = re.findall(r"(?m)^\s*#include\s+([^;\s]+)\s*;", mask)
    need(includes == [r"maps\mp\bots\_bot_weaponcal"], "unknown include/constructor resolution")
    functions = _functions(mask)
    need("bot_weapondata_table" in functions and "bot_cal_row" not in functions, "unknown local cal constructor/table")
    for name in ["bot_weapondata_kickrow", "bot_weapondata_timerow"]:
        if name in functions:
            need(len(functions[name]["args"]) in FAMILIES[name][0], "changed constructor signature")
    calls = []
    rx = re.compile(r"\b(" + "|".join(FAMILIES) + r")\s*\(")
    for z in rx.finditer(mask):
        opening = mask.index("(", z.start())
        end = mask.find(")", opening + 1)
        need(end >= 0 and "(" not in mask[opening + 1:end], "nested/nonliteral row operands")
        after = mask[end + 1:].lstrip()
        if after.startswith("{"):
            need(z[1] in functions, "unknown row declaration")
            continue
        need(z.start() == 0 or mask[z.start() - 1] not in r"\:", "qualified row ctor is outside source schema")
        need(after.startswith(";"), "unsupported row expression")
        owner = [name for name, f in functions.items() if f["start"] < z.start() < f["end"]]
        need(len(owner) == 1, "row outside one function")
        name = z[1]
        widths, factory = FAMILIES[name]
        allowed = owner[0] in {"bot_weapondata_table", "bot_weapondata_attachments"} if name == "bot_cal_row" else re.fullmatch(r"bot_weapondata_" + ("kick" if name == "bot_weapondata_kickrow" else "time") + r"\d+", owner[0])
        need(allowed, "row outside generated lookup branch")
        if name != "bot_cal_row":
            need(name in functions, "missing original constructor")
        values = [v.strip() for v in text[opening + 1:end].split(",")]
        count = len(values)
        need(count in widths, "unknown row arity")
        family = widths[count]
        if name != "bot_cal_row":
            need(count <= len(functions[name]["args"]), "call wider than original constructor")
        model = [literal(value) for value in values]
        float_mask = sum(1 << i for i, (cls, _) in enumerate(model) if cls == "F")
        packed = "|".join([family, str(float_mask)] + values)
        need(len(packed) <= MAX_PAYLOAD and decode_payload(packed, family) == model, "typed model/F32 mismatch")
        replacement = NS + "::" + name + "( " + factory + ', "' + packed + '" )'
        calls.append({"start": z.start(), "end": end + 1, "name": name, "family": family, "owner": owner[0],
                      "factory": factory, "lexemes": values, "model": model, "payload": packed, "replacement": replacement})
    return {"text": text, "functions": functions, "calls": calls}


def _body(raw):
    parsed = parse_source(raw)
    text = parsed["text"]
    for call in reversed(parsed["calls"]):
        text = text[:call["start"]] + call["replacement"] + text[call["end"]:]
    return text.encode("utf-8"), parsed


def compact_source(raw, contract=None):
    contract = _contract(contract)
    body, parsed = _body(raw)
    record = {"codec": CODEC, "helper_sha256": contract["helper_sha256"],
              "source_sha256": sha(raw), "source_bytes": len(raw)}
    encoded = base64.b64encode(raw).decode("ascii")
    reference = "\n".join(encoded[i:i + 76] for i in range(0, len(encoded), 76))
    header = json.dumps(record, sort_keys=True, separators=(",", ":")).encode("ascii")
    packed = body + (b"" if body.endswith(b"\n") else b"\n") + BEGIN + header + b"\nBASE64\n" + reference.encode("ascii") + END
    payloads = collections.Counter(call["payload"] for call in parsed["calls"])
    stats = {"source_sha256": sha(raw), "staged_sha256": sha(packed), "calls": len(parsed["calls"]),
             "families": {f: sum(c["family"] == f for c in parsed["calls"]) for f in COUNTS},
             "numeric_operands": sum(len(c["lexemes"]) for c in parsed["calls"]),
             "typed_model_sha256": sha(json.dumps([c["model"] for c in parsed["calls"]], separators=(",", ":")).encode()),
             "payload_literals": len(parsed["calls"]), "unique_payloads": len(payloads),
             "identical_call_payload_duplicates": sum(v - 1 for v in payloads.values()),
             "payload_bytes_if_repeated": sum(len(c["payload"].encode("ascii")) for c in parsed["calls"]),
             "payload_bytes_if_interned": sum(len(v.encode("ascii")) for v in payloads),
             "max_payload_bytes": max(map(len, payloads), default=0),
             "reference_comment_bytes": len(packed) - len(body),
             "source_bytes": len(raw), "staged_bytes": len(packed),
             "new_helper_function_names": ["operand_number", "operand_row"],
             "reused_constructor_name_texts": list(FAMILIES),
             "canonical_note": "Payload/reference strings are not new function/field name IDs; actual names.txt/canonical and charged budget require ROOT compiler checks. No interning/saving claim from source size."}
    return packed, stats


def restore_source(packed, contract=None):
    contract = _contract(contract)
    need(isinstance(packed, bytes) and packed.count(BEGIN) == 1 and packed.endswith(END), "missing/ambiguous codec reference")
    at = packed.index(BEGIN)
    record_text, marker, reference = packed[at + len(BEGIN):-len(END)].partition(b"\nBASE64\n")
    need(marker and len(record_text) <= 4096 and len(reference) <= (MAX_SOURCE * 4 // 3 + 8) * 2, "reference bounds")
    def unique(pairs):
        out = {}
        for k, v in pairs:
            need(k not in out, "duplicate record key")
            out[k] = v
        return out
    record = json.loads(record_text, object_pairs_hook=unique)
    need(set(record) == {"codec", "helper_sha256", "source_sha256", "source_bytes"}, "unknown reference fields")
    need(record["codec"] == CODEC and record["helper_sha256"] == contract["helper_sha256"], "unknown reference codec/helper")
    need(type(record["source_bytes"]) is int and 0 < record["source_bytes"] <= MAX_SOURCE, "source bounds")
    raw = base64.b64decode(reference.replace(b"\n", b""), validate=True)
    need(len(raw) == record["source_bytes"] and sha(raw) == record["source_sha256"], "source reference hash/length")
    expected, _ = compact_source(raw, contract)
    need(expected == packed, "executable/table reference differ; refusing logical shape")
    return raw


def compact_tree(src, dest):
    """Atomic source-only stage, disjoint NEW destination; no partial publish."""
    src, dest = Path(src), Path(dest)
    need(not src.is_symlink() and not dest.is_symlink(), "symlink roots unsupported")
    src, dest = src.resolve(), dest.resolve()
    need(src.is_dir() and not dest.exists() and src != dest and src not in dest.parents and dest not in src.parents, "disjoint source/NEW destination required")
    paths = sorted(src.rglob("*"), key=lambda p: p.relative_to(src).as_posix())
    need(not any(p.is_symlink() for p in paths), "source symlinks unsupported")
    data = {p.relative_to(src).as_posix(): p.read_bytes() for p in paths if p.is_file()}
    need(TABLE in data and HELPER in data and DECLARATION not in data, "table/helper missing or already staged")
    contract = decoder_contract(data[HELPER])
    packed, stats = compact_source(data[TABLE], contract)
    need(restore_source(packed, contract) == data[TABLE], "stage inverse failed")
    declaration = (json.dumps(contract, sort_keys=True, indent=2) + "\n").encode("utf-8")
    dest.parent.mkdir(parents=True, exist_ok=True)
    stage = dest.parent / ("." + dest.name + ".weaponpack-" + uuid.uuid4().hex)
    stage.mkdir()  # inherit normal project ACLs, including on Windows Python 3.14
    try:
        shutil.copytree(src, stage, dirs_exist_ok=True)
        (stage / TABLE).write_bytes(packed)
        (stage / DECLARATION).write_bytes(declaration)
        need({p.relative_to(src).as_posix(): p.read_bytes() for p in src.rglob("*") if p.is_file()} == data, "source changed while staging")
        expected = dict(data); expected[TABLE] = packed; expected[DECLARATION] = declaration
        need({p.relative_to(stage).as_posix(): p.read_bytes() for p in stage.rglob("*") if p.is_file()} == expected, "staging bytes differ")
        need(not any(p.is_symlink() for p in src.rglob("*")), "source symlink appeared")
        os.replace(stage, dest)
    finally:
        if stage.exists():
            need(not stage.is_symlink() and stage.resolve().parent == dest.parent and stage.name.startswith("." + dest.name + ".weaponpack-"), "cleanup target escaped staging parent")
            shutil.rmtree(stage)
    return {"codec": contract, "table": stats,
            "unchanged_files": {rel: sha(raw) for rel, raw in data.items() if rel != TABLE},
            "bridge_status": "companion widths bridge required; source/model only until native types/cache and composed all-map gates"}


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("source", type=Path)
    ap.add_argument("dest", type=Path)
    args = ap.parse_args(argv)
    result = compact_tree(args.source, args.dest)
    print(json.dumps(result, sort_keys=True, indent=2))


if __name__ == "__main__":
    main()
