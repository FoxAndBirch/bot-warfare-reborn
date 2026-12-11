"""Refuse GSC that calls a builtin METHOD with no multiplayer handler in iw5mp (Plutonium r5354).

gsc-tool compiles such a call and the game links it, and the FIRST call kills the server (exception 0xC0000005 at
address 0): calling an unimplemented MP method such as `dodamage` crashes immediately (
"a builtin method with no MP handler crashes the server at its call"). The 300 methods are listed, with how they were
read, in tools/agentlab/null_methods_iw5mp.txt.

A call is flagged when a listed name is called as a METHOD: `<expr> name(` with the name after an identifier, `]` or
`)`, or `<expr> thread name(` / `childthread`, on a line that is not a comment, unless a script function of that name
is defined in the files scanned (a script function shadows a builtin of its name). A plain `name(` with no object is a
function call, not a method, and is left alone. A line carrying the marker `nullmethods: allow` in its comment is a
DELIBERATE call (a crash test): it is printed as allowed and never refuses.

    python tools/nullmethods.py [paths...]     files or folders of .gsc; default: botwarfare/src and every
                                               tools/agentlab/bwlab_*.gsc and tools/plugin/**/*.gsc
    python tools/nullmethods.py --selftest     the list's own count, and made lines that must and must not be flagged
Exit 1 when a call is found (or the selftest fails), 0 otherwise.
Importable: nullmethods.scan(paths) -> [(path, line number, name, text)]."""
import os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
LIST = os.path.join(HERE, "agentlab", "null_methods_iw5mp.txt")
DEF = re.compile(r"^\s*(\w+)\s*\([^;]*\)\s*$")


def null_names(path=LIST):
    out = {}
    for line in open(path, encoding="utf-8"):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        mid, name = line.split()
        out[name.lower()] = mid
    return out


def _files(paths):
    for p in paths:
        if os.path.isdir(p):
            for d, _, fs in os.walk(p):
                for f in sorted(fs):
                    if f.lower().endswith(".gsc"):
                        yield os.path.join(d, f)
        elif p.lower().endswith(".gsc") and os.path.isfile(p):
            yield p


def _strip(line):
    """The line with its // comment and string literals blanked, so text inside them is never a call."""
    out, i, q = [], 0, False
    while i < len(line):
        c = line[i]
        if q:
            if c == "\\":
                i += 2
                continue
            if c == '"':
                q = False
            out.append(" ")
        elif c == '"':
            q = True
            out.append(" ")
        elif line.startswith("//", i):
            break
        else:
            out.append(c)
        i += 1
    return "".join(out)


ALLOW = "nullmethods: allow"


def scan(paths, names=None, allowed=None):
    names = names or null_names()
    files = list(_files(paths))
    texts = {}
    defined = set()
    for f in files:
        lines = open(f, "rb").read().decode("utf-8", "replace").splitlines()
        texts[f] = lines
        incomment = False
        for line in lines:
            s = line
            if incomment:
                if "*/" in s:
                    incomment = False
                continue
            if "/*" in s and "*/" not in s.split("/*", 1)[1]:
                incomment = True
                continue
            m = DEF.match(_strip(s))
            if m:
                defined.add(m.group(1).lower())
    alt = "|".join(sorted((re.escape(n) for n in names if n not in defined), key=len, reverse=True))
    if not alt:
        return []
    call = re.compile(r"(?:[\w\]\)]|\bthread|\bchildthread)\s+(" + alt + r")\s*\(", re.I)
    hits = []
    for f in files:
        incomment = False
        for no, line in enumerate(texts[f], 1):
            s = line
            if incomment:
                if "*/" in s:
                    incomment = False
                    s = s.split("*/", 1)[1]
                else:
                    continue
            if "/*" in s:
                head, rest = s.split("/*", 1)
                if "*/" in rest:
                    s = head + " " + rest.split("*/", 1)[1]
                else:
                    s = head
                    incomment = True
            for m in call.finditer(_strip(s)):
                row = (f, no, m.group(1).lower(), line.strip()[:160])
                if ALLOW in line:
                    if allowed is not None:
                        allowed.append(row)
                    continue
                hits.append(row)
    return hits


def default_paths():
    out = [os.path.join(ROOT, "botwarfare", "src")]
    ag = os.path.join(ROOT, "tools", "agentlab")
    out += [os.path.join(ag, f) for f in sorted(os.listdir(ag)) if f.startswith("bwlab_") and f.endswith(".gsc")]
    pl = os.path.join(ROOT, "tools", "plugin")
    if os.path.isdir(pl):
        out.append(pl)
    return out


def selftest():
    import tempfile
    names = null_names()
    bad = 0
    if len(names) != 300 or names.get("dodamage") != "0x804d":
        print(f"FAIL: the list holds {len(names)} names, dodamage {names.get('dodamage')} (wanted 300, 0x804d)")
        bad += 1
    must = ["    sa dodamage( sa.health + 1000, sc.origin, sc );", "\tlevel.players[ i ] kill();",
            "    self thread startragdollfromimpact( x );", "    a.b DoDamage( 1, (0,0,0) );"]
    mustnot = ["    // sa dodamage( 1, x );", '    print( "x dodamage( 1 )" );', "    dodamage( 1, x );",
               "    /* self kill(); */", "    self suicide();", "    radiusdamage( a.origin, 20, 1000, 1000, c );"]
    with tempfile.TemporaryDirectory() as td:
        for i, line in enumerate(must):
            p = os.path.join(td, f"m{i}.gsc")
            open(p, "w", encoding="utf-8").write("f()\n{\n" + line + "\n}\n")
            if len(scan([p], names)) != 1:
                print(f"FAIL: not flagged: {line.strip()}")
                bad += 1
        for i, line in enumerate(mustnot):
            p = os.path.join(td, f"n{i}.gsc")
            open(p, "w", encoding="utf-8").write("f()\n{\n" + line + "\n}\n")
            if scan([p], names):
                print(f"FAIL: flagged: {line.strip()}")
                bad += 1
        p = os.path.join(td, "allow.gsc")
        open(p, "w", encoding="utf-8").write("f()\n{\n    v dodamage( 1, a.origin, a ); // nullmethods: allow (a crash test)\n}\n")
        al = []
        if scan([p], names, al) or len(al) != 1:
            print("FAIL: a marked deliberate call was refused or not listed as allowed")
            bad += 1
        p = os.path.join(td, "shadow.gsc")
        open(p, "w", encoding="utf-8").write("kill()\n{\n}\n\ng()\n{\n    self kill();\n}\n")
        if scan([p], names):
            print("FAIL: a script function named kill was flagged as the builtin")
            bad += 1
    print(f"nullmethods selftest: {len(must)} must, {len(mustnot)} must not, 1 allowed, 1 shadow | " + ("ALL HELD" if not bad else f"{bad} FAILED"))
    return 1 if bad else 0


def main(argv):
    if argv[:1] == ["--selftest"]:
        return selftest()
    paths = argv or default_paths()
    allowed = []
    hits = scan(paths, None, allowed)
    for f, no, name, text in allowed:
        print(f"{os.path.relpath(f, ROOT)}:{no}: {name} ALLOWED (a deliberate call, marked): {text}")
    for f, no, name, text in hits:
        print(f"{os.path.relpath(f, ROOT)}:{no}: {name} has no MP handler and crashes the server at its call: {text}")
    n = len(list(_files(paths)))
    print(f"nullmethods: {n} .gsc files, calls of a method with no MP handler {len(hits)} | " + ("PASS" if not hits else "REFUSED"))
    return 1 if hits else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
