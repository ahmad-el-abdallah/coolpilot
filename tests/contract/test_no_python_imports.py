"""The contract tests ask a running program; none may import a service instead (the first one was a Python package, coolpilot)."""
import os
import re

HERE = os.path.dirname(os.path.abspath(__file__))


def test_nothing_here_imports_the_service():
    bad = []
    for name in sorted(os.listdir(HERE)):
        if not name.endswith(".py") or name == os.path.basename(__file__):
            continue
        for n, line in enumerate(open(os.path.join(HERE, name)), 1):
            if re.match(r"\s*(from|import)\s+coolpilot\b", line):
                bad.append(f"{name}:{n}")
    assert not bad, bad
