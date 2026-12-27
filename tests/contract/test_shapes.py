"""The window reads many more keys than the other tests check. This compares the *shape* of the main answers (the keys and the kinds of
values) with what the first (Python) service answered on the fake machine, so a service that passes every other test can't still break a page.

Shapes are kept in golden/*.json, which are frozen. COOLPILOT_CONTRACT_WRITE_GOLDEN=1 writes them again from the service under test: only for an
answer that was changed on purpose.
A null in the golden answer matches any value (a reading that was empty on that day); a number matches a number, whole or not."""
import json
import os

import pytest

GOLDEN = os.path.join(os.path.dirname(os.path.abspath(__file__)), "golden")
PATHS = {"settings": "/api/settings", "sensors": "/api/sensors", "fans": "/api/fans", "keyboard": "/api/keyboard",
         "system": "/api/system", "status": "/api/status", "report": "/api/report", "diag": "/api/diag",
         "blackbox": "/api/blackbox", "processes": "/api/processes"}


def shape(v):
    if v is None:
        return None
    if isinstance(v, bool):
        return "bool"
    if isinstance(v, (int, float)):
        return "number"
    if isinstance(v, str):
        return "string"
    if isinstance(v, dict):
        return {k: shape(x) for k, x in v.items()}
    if v and all(isinstance(x, dict) and "key" in x for x in v):
        return {"by key": {x["key"]: shape(x) for x in v}}
    if v and all(isinstance(x, dict) and "fan" in x for x in v):
        return {"by fan": {str(x["fan"]): shape(x) for x in v}}
    kinds = []
    for x in v:
        s = shape(x)
        if s not in kinds:
            kinds.append(s)
    return {"list of": kinds}


def differences(want, got, where="$"):
    if want is None:
        return []
    if isinstance(want, dict):
        if not isinstance(got, dict):
            return [f"{where}: expected an object, got {got!r}"]
        out = [f"{where}.{k}: missing" for k in want if k not in got]
        out += [f"{where}.{k}: not in the golden answer" for k in got if k not in want]
        for k in want:
            if k in got:
                out += differences(want[k], got[k], f"{where}.{k}")
        return out
    if isinstance(want, list):
        return [] if got == want else [f"{where}: {got!r} != {want!r}"]
    return [] if got == want else [f"{where}: expected {want}, got {got!r}"]


@pytest.mark.parametrize("name", sorted(PATHS))
def test_answer_has_the_shape_the_window_reads(client, name):
    got = shape(client.get(PATHS[name]).get_json())
    file = os.path.join(GOLDEN, name + ".json")
    if os.environ.get("COOLPILOT_CONTRACT_WRITE_GOLDEN"):
        with open(file, "w") as f:
            json.dump(got, f, indent=1, sort_keys=True)
        return
    with open(file) as f:
        want = json.load(f)
    assert differences(want, got) == []


def test_the_words_and_values_of_the_settings_are_unchanged(client):
    """The window shows `label`, `help` and `unit` and Ctrl+K searches `keywords`: those, and every value, on the fake machine, as in golden/."""
    got = {s["key"]: s for s in client.get("/api/settings").get_json()}
    with open(os.path.join(GOLDEN, "settings_text.json")) as f:
        want = json.load(f)
    assert sorted(got) == sorted(want)
    for key, fields in want.items():
        for name, value in fields.items():
            assert got[key].get(name) == value, (key, name)


EXACT = {"stability": "/api/stability", "profiles": "/api/profiles", "full_once": "/api/battery/full-once", "alerts": "/api/alerts"}


def _plain(v):
    """Whole numbers as ints, so 3000 and 3000.0 are the same (the window can't tell them apart)."""
    if isinstance(v, float) and v == int(v):
        return int(v)
    if isinstance(v, dict):
        return {k: _plain(x) for k, x in v.items()}
    if isinstance(v, list):
        return [_plain(x) for x in v]
    return v


@pytest.mark.parametrize("name", sorted(EXACT))
def test_the_answer_on_a_fresh_machine_is_the_same(client, name):
    """Everything the page shows, on the fake machine in its first state: the words, ranges and values, as in golden/."""
    got = _plain(client.get(EXACT[name]).get_json())
    file = os.path.join(GOLDEN, name + "_exact.json")
    if os.environ.get("COOLPILOT_CONTRACT_WRITE_GOLDEN"):
        with open(file, "w") as f:
            json.dump(got, f, indent=1, sort_keys=True, ensure_ascii=False)
        return
    with open(file) as f:
        assert got == json.load(f)
