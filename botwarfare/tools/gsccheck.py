"""Static sanity check for GSC sources.

There is no GSC compiler on this machine -- Plutonium compiles the scripts at
map load, and the only symptom of a bad file is that the whole mod silently
does not run.  This catches the failures that are actually plausible when
hand-editing: unbalanced delimiters, an unterminated string, a call to a
function that does not exist in the file it names, a `#include`d file that
is not in the tree, and a local or parameter named after a GSC keyword.

The keyword rule prevents bugs where a local named after a GSC keyword (such as
`in`, from `foreach ( x in a )`) slips past syntax checks and is rejected by
gsc-tool's parser during compilation.

Usage:  python tools/gsccheck.py src
        python tools/gsccheck.py --selftest
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

# ---------------------------------------------------------------- tokenising

def strip_code(text: str) -> str:
    """Blank out comments and string bodies, keeping offsets and newlines.

    Returning a same-length string means every index we report still lines up
    with the original file, so error positions are real line numbers.
    """
    out = list(text)
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c == '/' and i + 1 < n and text[i + 1] == '/':
            while i < n and text[i] != '\n':
                out[i] = ' '
                i += 1
        elif c == '/' and i + 1 < n and text[i + 1] == '*':
            out[i] = out[i + 1] = ' '
            i += 2
            while i < n and not (text[i] == '*' and i + 1 < n and text[i + 1] == '/'):
                if text[i] != '\n':
                    out[i] = ' '
                i += 1
            if i < n:
                out[i] = out[i + 1] = ' '
                i += 2
        elif c == '"':
            i += 1
            while i < n and text[i] != '"':
                if text[i] == '\\':
                    out[i] = ' '
                    i += 1
                    if i < n:
                        out[i] = ' '
                        i += 1
                    continue
                if text[i] == '\n':
                    return ''.join(out[:i]) + '\x00UNTERMINATED'
                out[i] = ' '
                i += 1
            if i >= n:
                return ''.join(out) + '\x00UNTERMINATED'
            i += 1
        else:
            i += 1
    return ''.join(out)


def line_of(text: str, idx: int) -> int:
    return text.count('\n', 0, idx) + 1


# ------------------------------------------------------------------- checks

PAIRS = {')': '(', '}': '{', ']': '['}


def check_balance(path: Path, src: str, code: str) -> list[str]:
    errs, stack = [], []
    for i, c in enumerate(code):
        if c in '({[':
            stack.append((c, i))
        elif c in ')}]':
            if not stack:
                errs.append(f"{path}:{line_of(src, i)}: stray '{c}'")
                return errs
            open_c, open_i = stack.pop()
            if open_c != PAIRS[c]:
                errs.append(
                    f"{path}:{line_of(src, i)}: '{c}' closes "
                    f"'{open_c}' opened at line {line_of(src, open_i)}")
                return errs
    for open_c, open_i in stack:
        errs.append(f"{path}:{line_of(src, open_i)}: unclosed '{open_c}'")
    return errs


# A function definition is a name + parameter list at column zero followed by
# a brace on its own line -- which is the house style of every file here.
FUNC_DEF = re.compile(r'^([A-Za-z_][A-Za-z0-9_]*)\s*\(([^)]*)\)\s*$\n^\s*\{',
                      re.MULTILINE)

# maps\mp\bots\_bot_utility::somefunc(   /  ::somefunc  in a func pointer
QUALIFIED_CALL = re.compile(r'((?:[A-Za-z_][A-Za-z0-9_]*\\)+[A-Za-z_][A-Za-z0-9_]*)'
                            r'::([A-Za-z_][A-Za-z0-9_]*)')
INCLUDE = re.compile(r'^#include\s+([^;]+);', re.MULTILINE)

# Words gsc-tool's parser takes as keywords, so a local or a parameter of that
# name is a parse error the game reports only at load: the statements, the
# literals and the thread words. A field (self.in, level.wait) is not a local
# and is not matched; comments and strings are blanked before matching.
KEYWORDS = ('in', 'if', 'else', 'for', 'foreach', 'while', 'switch', 'case',
            'default', 'break', 'continue', 'return', 'wait', 'waittill',
            'waittillmatch', 'waittillframeend', 'endon', 'notify', 'thread',
            'childthread', 'true', 'false', 'undefined', 'breakpoint',
            'prof_begin', 'prof_end')
KEYWORD_LOCAL = re.compile(r'(?<![A-Za-z0-9_.\]])(' + '|'.join(KEYWORDS) +
                           r')\s*[-+*/%&|^]?=(?!=)')


def check_keyword_names(rel: str, src: str, code: str) -> list[str]:
    errs = []
    for m in KEYWORD_LOCAL.finditer(code):
        errs.append(f"{rel}:{line_of(src, m.start())}: local named '{m.group(1)}', "
                    f"a GSC keyword (gsc-tool refuses the file)")
    for m in FUNC_DEF.finditer(code):
        for p in (x.strip() for x in m.group(2).split(',')):
            if p in KEYWORDS:
                errs.append(f"{rel}:{line_of(src, m.start())}: {m.group(1)}() has a "
                            f"parameter named '{p}', a GSC keyword")
    return errs


def collect(root: Path) -> dict[str, dict]:
    files = {}
    for p in sorted(root.rglob('*.gsc')):
        src = p.read_text(encoding='utf-8', errors='replace')
        code = strip_code(src)
        rel = p.relative_to(root).as_posix()
        files[rel] = {
            'path': p, 'src': src, 'code': code,
            'funcs': {m.group(1): line_of(src, m.start()) for m in FUNC_DEF.finditer(code)},
        }
    return files


def gsc_path_to_rel(gsc_path: str) -> str:
    return gsc_path.strip().replace('\\', '/') + '.gsc'


def main(root_arg: str, only: list[str]) -> int:
    root = Path(root_arg)
    files = collect(root)
    errs: list[str] = []

    # Files outside the tree that the game itself provides; calls into these
    # cannot be resolved here and are not the thing we are checking.
    external = ('common_scripts/', 'maps/mp/_utility', 'maps/mp/gametypes/',
                'maps/mp/perks/', 'maps/mp/killstreaks/', 'maps/mp/_')

    targets = [k for k in files if not only or any(o in k for o in only)]

    for rel in targets:
        f = files[rel]
        src, code = f['src'], f['code']

        if '\x00UNTERMINATED' in code:
            errs.append(f"{rel}: unterminated string literal")
            continue

        errs += [e.replace(str(f['path']), rel) for e in check_balance(Path(rel), src, code)]

        for m in INCLUDE.finditer(code):
            target = gsc_path_to_rel(m.group(1))
            if target.startswith(external) or target in files:
                continue
            errs.append(f"{rel}:{line_of(src, m.start())}: #include of unknown file {target}")

        for m in QUALIFIED_CALL.finditer(code):
            target, func = gsc_path_to_rel(m.group(1)), m.group(2)
            if target.startswith(external):
                continue
            if target not in files:
                errs.append(f"{rel}:{line_of(src, m.start())}: "
                            f"call into missing file {target}")
            elif func not in files[target]['funcs']:
                errs.append(f"{rel}:{line_of(src, m.start())}: "
                            f"{target} has no function {func}()")

        errs += check_keyword_names(rel, src, code)

        dupes = {}
        for m in FUNC_DEF.finditer(code):
            dupes.setdefault(m.group(1), []).append(line_of(src, m.start()))
        for name, lines in dupes.items():
            if len(lines) > 1:
                errs.append(f"{rel}: {name}() defined {len(lines)} times "
                            f"(lines {', '.join(map(str, lines))})")

    for e in errs:
        print(e)

    checked = len(targets)
    total_funcs = sum(len(files[r]['funcs']) for r in targets)
    print(f"\n{checked} file(s), {total_funcs} functions, {len(errs)} problem(s)")
    return 1 if errs else 0


# The keyword rule both ways (a canary must catch the fault and pass a clean
# file). FAULT is Drop Zone's grnd_far as refs/modes/grnd ddfe8221e held it,
# lines 197 and 203 of that file, the two gsc-tool refused; CLEAN keeps every
# legal use of the words (foreach's in, fields, strings, comments, ==).
SELFTEST_FAULT = '''grnd_far( w )
{
	set = level.grnd_dropzones[ level.script ];
	rest = [];
	i = 0;
	k = 0;

	for ( i = 0; i < set.size; i++ )
	{
		in = false;

		for ( k = 0; k < w.seen.size; k++ )
		{
			if ( w.seen[ k ] == i )
			{
				in = true;
				break;
			}
		}
	}
}

pass_wait( wait )
{
}
'''
SELFTEST_CLEAN = '''clean( w )
{
	inside = false;
	foreach ( z in level.grnd_dropzones )
	{
		self.in = 1;
		level.wait[ "x" ] = 2;
		s = "in = 3";
		// in = 4;
		if ( w == true )
		{
			inside = true;
		}
	}
}
'''


def selftest() -> int:
    fault = check_keyword_names('fault.gsc', SELFTEST_FAULT, strip_code(SELFTEST_FAULT))
    clean = check_keyword_names('clean.gsc', SELFTEST_CLEAN, strip_code(SELFTEST_CLEAN))
    want = ['fault.gsc:10:', 'fault.gsc:16:', "pass_wait() has a parameter named 'wait'"]
    ok = len(fault) == 3 and all(any(w in e for e in fault) for w in want) and not clean
    for e in fault + clean:
        print(e)
    print(f"selftest: {'OK' if ok else 'FAILED'}, the fault's {len(fault)} of 3 caught, the clean file's {len(clean)} of 0")
    return 0 if ok else 1


if __name__ == '__main__':
    args = sys.argv[1:]
    if args and args[0] == '--selftest':
        sys.exit(selftest())
    root = args[0] if args else 'src'
    sys.exit(main(root, args[1:]))
