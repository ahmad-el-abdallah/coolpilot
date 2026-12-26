#!/usr/bin/env python3
"""Makes service/tests/golden/gvariant.json: what Python's gnome_displays.parse answers for many texts, for the C++ parser to equal (tests/gvariant_test.cpp).

    python3 service/tests/make_gvariant_golden.py

The Python file is the reference. The texts are by hand (what gdbus prints, and what it could print) and seeded random ones: GVariant text made from
random values, and the same texts with one character taken out, added or changed. Cases where Python answers with something that is not JSON (sets,
bytes, complex numbers, numbers beyond 2**53, dictionaries with keys that are not text) or fails some other way than ValueError/SyntaxError are left out.
"""
import json
import warnings
import math
import os
import random
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "backend"))
from coolpilot.desktop.display_backends import gnome_displays  # noqa: E402

warnings.simplefilter("ignore")   # Python warns about escapes like \q in the texts it reads; the answer is what counts
SEED = int(os.environ.get("GVARIANT_SEED", 20261227))   # another seed and a bigger corpus for a one-off hunt: GVARIANT_SEED=5 GVARIANT_COUNT=20000 GVARIANT_OUT=/tmp/g.json
rng = random.Random(SEED)

HAND = [
    # what gdbus prints
    "(uint32 7, [(('eDP-1', 'AUO', 'B156', '0x0'), [('1920x1080@60.050', 1920, 1080, 60.05, 1.0, [1.0, 1.25], {'is-current': <true>})], "
    "{'is-builtin': <true>, 'display-name': <'Built-in \"display\", true < 2'>})], [(0, 0, 1.25, uint32 0, true, [('eDP-1', 'AUO', 'B156', '0x0')], @a{sv} {})], "
    "{'layout-mode': <uint32 1>})\n",
    "(uint32 1, @a((ssss)a(siiddada{sv})a{sv}) [], @a(iiduba(ssss)a{sv}) [], @a{sv} {})",
    "(uint32 3, [], [], {'layout-mode': <uint32 2>, 'supports-changing-layout-mode': <true>, 'global-scale-required': <false>})",
    "{'a': <@as ['x', 'y']>, 'b': <byte 0x0f>}",
    "(int32 -5, int64 -1, uint64 18446744073709551615, double 1e-05, double -0.5, handle 3, objectpath '/a/b', signature 'a{sv}')",
    # strings
    "'it\\'s'", '"it\'s"', "'a\\\\b'", "'tab\\there'", "'\\x41\\u00e9\\U0001f600'", "'\\101'", "'\\q'", "'unterminated", "'two\nlines'", '"a" "b"', "''", '""',
    "('true', 'false <x>', \"<'>\")", "'ünï'", "'a\\\nb'",
    # numbers
    "1", "-1", "+1", "--1", "1.", ".5", "-.5", "1e3", "1E-3", "1e", "1_000", "1__0", "007", "0", "00", "0.5", "12abc", "1j", "0x10", "1.5.2", "1 2", "- 5", "inf", "nan", "1e999", "1,5",
    # containers
    "()", "(1)", "(1,)", "(1, 2)", "(1, 2,)", "((1, 2), [3, (4,)])", "[]", "[1, 2,]", "[1, , 2]", "[,]", "[1 2]", "{}", "{'a': 1}", "{'a': 1,}", "{'a': 1 'b': 2}", "{1: 2}", "{'a'}",
    "{'a': {'b': [1, {'c': ()}]}}", "(1, 2", "1, 2)", "[1, 2", "{'a': 1", ")", "(", "", "   ", "\n(1, 2)\n", "  [ 1 ,\n 2 ]  ", "(1, 2) 3", "(1, 2) x",
    "True", "False", "None", "true", "false", "nul", "Truee", "[true, false, <true>, <<false>>]",
    "<<<1>>>", "<1", "1>", "@ai [1]", "@a{sv}{}", "@a{sv} {} extra", "uint32", "uint32 ", "uint3 5", "xuint32 5", "byte5", "handle\t4", "double\n1.5",
    "('a', 1, 2.5, True, None, [1], (2,), {'k': 'v'})",
]


def render(value, depth=0):
    """A Python value as GVariant-looking text, with random type words, variants and spaces."""
    sp = lambda: rng.choice(["", " ", " ", "\n", "  "])   # noqa: E731
    if isinstance(value, bool):
        text = "true" if value else "false"
    elif isinstance(value, int):
        text = rng.choice(["", "", "uint32 ", "int32 ", "uint64 ", "int16 ", "byte ", "handle "]) + str(value)
    elif isinstance(value, float):
        text = rng.choice(["", "", "double "]) + repr(value)
    elif isinstance(value, str):
        escaped = value.replace("\\", "\\\\")
        text = f'"{escaped}"' if "'" in value and '"' not in value else "'" + escaped.replace("'", "\\'") + "'"
    elif isinstance(value, tuple):
        inner = (", " + sp()).join(render(v, depth + 1) for v in value)
        text = "(" + sp() + inner + ("," if len(value) == 1 else "") + sp() + ")"
    elif isinstance(value, list):
        inner = (", " + sp()).join(render(v, depth + 1) for v in value)
        text = ("@ai " if not value and rng.random() < 0.5 else "") + "[" + sp() + inner + sp() + "]"
    else:
        inner = (", " + sp()).join(render(k) + ": " + sp() + render(v, depth + 1) for k, v in value.items())
        text = ("@a{sv} " if not value and rng.random() < 0.5 else "") + "{" + sp() + inner + sp() + "}"
    if depth > 0 and rng.random() < 0.25 and not isinstance(value, (tuple,)):
        text = "<" + text + ">"
    return text


WORDS = ["eDP-1", "HDMI-A-1", "AUO", "true", "false", "uint32 5", "a < b", "it's", 'say "hi"', "back\\slash", "tab\there", "ünï", "", "x" * 30, "1920x1080@60.050", "<>", "@as", "'"]


def random_value(depth=0):
    kind = rng.random()
    if depth > 3 or kind < 0.35:
        return rng.choice([rng.randint(-5, 3000), rng.randint(0, 2 ** 32), rng.choice(WORDS), rng.random() < 0.5, round(rng.uniform(-5, 200), rng.randint(0, 4)), float(rng.randint(0, 9)), 1e-05, 2.5e10])
    if kind < 0.6:
        return tuple(random_value(depth + 1) for _ in range(rng.randint(0, 4)))
    if kind < 0.85:
        return [random_value(depth + 1) for _ in range(rng.randint(0, 4))]
    return {rng.choice(WORDS[:12] + ["is-current", "display-name", "layout-mode"]): random_value(depth + 1) for _ in range(rng.randint(0, 3))}


def mutate(text):
    i = rng.randrange(len(text) + 1)
    kind = rng.choice(["delete", "insert", "replace"])
    punct = "'\"()[]{}<>,:@ \\\n"
    if kind == "delete" and text:
        return text[:i] + text[i + 1:]
    if kind == "replace" and text:
        return text[:i] + rng.choice(punct) + text[i + 1:]
    return text[:i] + rng.choice(punct) + text[i:]


def json_of(value):
    """The value as JSON, or raise ValueError when it can't be."""
    if isinstance(value, bool) or value is None or isinstance(value, str):
        return value
    if isinstance(value, int):
        if abs(value) > 2 ** 53:
            raise ValueError("big")
        return value
    if isinstance(value, float):
        if not math.isfinite(value):
            raise ValueError("not finite")
        return value
    if isinstance(value, (tuple, list)):
        return [json_of(v) for v in value]
    if isinstance(value, dict):
        if not all(isinstance(k, str) for k in value):
            raise ValueError("keys")
        return {k: json_of(v) for k, v in value.items()}
    raise ValueError(type(value))


def answer(text):
    try:
        value = gnome_displays.parse(text)
    except (ValueError, SyntaxError):
        return {"text": text, "ok": False}
    except Exception:   # RecursionError and the like: nobody should depend on it
        return None
    try:
        return {"text": text, "ok": True, "value": json_of(value)}
    except ValueError:
        return None


texts = list(HAND)
base = []
for _ in range(int(os.environ.get("GVARIANT_COUNT", 500))):
    base.append(render(random_value()))
texts += base
texts += [mutate(t) for t in base for _ in range(2)]
texts += [mutate(t) for t in HAND]
cases = [c for c in (answer(t) for t in texts) if c]
oks = sum(c["ok"] for c in cases)
with open(os.environ.get("GVARIANT_OUT", os.path.join(HERE, "golden", "gvariant.json")), "w") as f:
    json.dump(cases, f, indent=0, ensure_ascii=False, sort_keys=True)
print(f"{len(cases)} cases, {oks} that Python reads, {len(cases) - oks} that it refuses")
