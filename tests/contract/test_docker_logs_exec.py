"""Docker, logs and commands run inside a container: the Engine's stream framing, times, shell-style splitting."""
import threading
import time
from datetime import datetime

from faketree import engine_container as container, engine_requests, fake_engine

T0 = 1700000000.5
LINES = [[T0, "stdout", "hello\n"], [T0 + 0.5, "stderr", "oops\n"], [T0 + 1.5, "stdout", "bye\n"]]


def _stamp(seconds):
    return time.strftime("%Y-%m-%dT%H:%M:%S", time.gmtime(seconds)) + ".%09dZ" % int((seconds % 1) * 1e9)


def _logs(client, query=""):
    r = client.get("/api/docker/containers/web/logs" + query)
    return r.status_code, r.get_json()


def _with_logs(lines=LINES, **kw):
    c = container("web", **kw)
    fake_engine(containers=[c], logs={c["Id"]: lines})
    return c


def _asked():
    return [r for r in engine_requests() if r["path"].endswith("/logs")]


def test_logs_come_with_their_times_in_the_order_they_were_written(client):
    _with_logs()
    code, body = _logs(client)
    assert code == 200
    assert body["logs"] == f"{_stamp(T0)} hello\n{_stamp(T0 + .5)} oops\n{_stamp(T0 + 1.5)} bye\n"
    assert abs(body["timestamp"] - time.time()) < 30
    (asked,) = _asked()
    assert asked["query"] == {"stdout": "1", "stderr": "1", "timestamps": "1", "follow": "0", "tail": "100"}


def test_how_many_lines(client):
    _with_logs()
    assert _logs(client, "?tail=1")[1]["logs"] == f"{_stamp(T0 + 1.5)} bye\n"
    assert _logs(client, "?tail=0")[1]["logs"] == ""
    assert [a["query"]["tail"] for a in _asked()] == ["1", "0"]
    assert _logs(client, "?tail=-1") == (400, {"error": "tail must be 0 or more"})
    assert _logs(client, "?tail=many") == (400, {"error": "tail must be a whole number"})
    assert len(_asked()) == 2


def test_between_two_times_given_as_seconds_or_as_dates(client):
    _with_logs()
    assert _logs(client, f"?since={T0 + 1}")[1]["logs"] == f"{_stamp(T0 + 1.5)} bye\n"
    assert _logs(client, f"?until={T0 + 0.5}")[1]["logs"] == f"{_stamp(T0)} hello\n{_stamp(T0 + .5)} oops\n"
    assert [(a["query"].get("since"), a["query"].get("until")) for a in _asked()] == [(repr(T0 + 1), None), (None, repr(T0 + 0.5))]
    for text in ("2030-01-01", "2030-01-01T10:00", "2030-01-01 10:00:00", "2030-01-01T10:00:00.250", "2030-01-01T10:00:00Z", "2030-01-01T10:00:00+02:00"):
        _logs(client, "?since=" + text.replace("+", "%2B").replace(" ", "%20"))
        want = datetime.fromisoformat(text.replace("Z", "+00:00")).timestamp()
        assert _asked()[-1]["query"]["since"] == repr(want), text
    _logs(client, "?since=1e3&until=%20%205%20")
    assert (_asked()[-1]["query"]["since"], _asked()[-1]["query"]["until"]) == ("1000.0", "5.0")


def test_a_time_that_is_none_is_refused(client):
    _with_logs()
    code, body = _logs(client, "?since=yesterday")
    assert (code, body) == (400, {"error": "'yesterday' isn't a time (use seconds since 1970, or a date like 2030-12-31T18:00)"})
    assert _logs(client, "?until=20-1-1")[1]["error"].startswith("'20-1-1' isn't a time")
    assert _asked() == []


def test_a_time_before_1970_or_zero_is_refused_by_the_docker_library(client):
    _with_logs()
    assert _logs(client, "?since=-5") == (400, {"error": "Docker API error: since value should be datetime or positive int/float, not <class 'float'>"})
    assert _logs(client, "?since=0")[0] == 400
    assert _logs(client, "?until=-1") == (400, {"error": "Docker API error: until value should be datetime or positive int/float, not <class 'float'>"})
    assert _asked() == []


def test_logs_of_a_container_with_a_terminal_are_not_framed(client):
    c = container("web", tty=True)
    fake_engine(containers=[c], logs={c["Id"]: LINES})
    assert _logs(client, "?tail=2")[1]["logs"] == f"{_stamp(T0 + .5)} oops\n{_stamp(T0 + 1.5)} bye\n"


def test_a_long_log_with_text_that_is_not_ascii_is_read_whole(client):
    lines = [[T0 + i, "stdout" if i % 3 else "stderr", f"line {i} caf\u00e9 \u20ac \U0001f600 " + "x" * (i % 40) + "\n"] for i in range(3000)]
    _with_logs(lines)
    code, body = _logs(client, "?tail=3000")
    assert code == 200
    assert body["logs"] == "".join(f"{_stamp(t)} {text}" for t, _, text in lines)
    assert len(body["logs"]) > 150000


def test_bytes_that_are_not_text_become_replacement_marks(client):
    c = container("web")
    fake_engine(containers=[c], logs={c["Id"]: [[T0, "stdout", "ok \udcff\udcfe end\n"]]})     # the fake writes these as the bytes ff fe
    code, body = _logs(client, "?tail=1")
    assert code == 200 and body["logs"].endswith(" ok \ufffd\ufffd end\n")


def test_logs_of_a_container_that_is_not_there(client):
    _with_logs()
    assert client.get("/api/docker/containers/zzz/logs").get_json() == {"error": "Container zzz not found"}


def _exec(client, body):
    r = client.post("/api/docker/containers/web/exec", json=body)
    return r.status_code, r.get_json()


def _exec_calls():
    return [r for r in engine_requests() if "/exec" in r["path"] or r["path"].startswith("/exec")]


def _running(**kw):
    c = container("web", **kw)
    fake_engine(containers=[c], exec_results={"echo hi": {"stdout": "hi\n", "stderr": "warn\n", "exit": 3}, "true": {"exit": 0}, "slow": {"stdout": "done\n", "exit": 0}})
    return c


def test_a_command_gives_its_output_and_its_exit_code(client):
    c = _running()
    assert _exec(client, {"cmd": ["echo", "hi"]}) == (200, {"output": "hi\nwarn\n", "exit_code": 3, "detach": False})
    create, start, inspect = _exec_calls()
    assert create["body"] == {"Container": c["Id"], "User": "", "Privileged": False, "Tty": False, "AttachStdin": False, "AttachStdout": True,
                              "AttachStderr": True, "Cmd": ["echo", "hi"]}
    assert start["body"] == {"Tty": False, "Detach": False} and inspect["method"] == "GET" and inspect["path"].endswith("/json")


def test_a_command_given_as_text_is_split_like_a_shell_would(client):
    _running()
    cases = {"echo hi": ["echo", "hi"], 'a\\ b \'c d\' "e f"': ["a b", "c d", "e f"], "x # not a comment": ["x", "#", "not", "a", "comment"],
             'say "it\\"s \\\\ \\n"': ["say", 'it"s \\ \\n'], "''": [""], "a''b": ["ab"], "  spaced   out ": ["spaced", "out"], "tab\tsep": ["tab", "sep"]}
    for text, words in cases.items():
        assert _exec(client, {"cmd": text})[0] == 200, text
        assert [c["body"]["Cmd"] for c in _exec_calls() if c["path"].endswith("/exec")][-1] == words, text
    assert _exec(client, {"cmd": 'echo "open'}) == (400, {"error": "Docker API error: No closing quotation"})
    assert _exec(client, {"cmd": "a\\"}) == (400, {"error": "Docker API error: No escaped character"})


def test_a_command_with_a_terminal_and_a_user(client):
    _running()
    assert _exec(client, {"cmd": ["echo", "hi"], "tty": True, "user": "root"}) == (200, {"output": "hi\nwarn\n", "exit_code": 3, "detach": False})
    create, start, _ = _exec_calls()
    assert create["body"]["Tty"] is True and create["body"]["User"] == "root" and start["body"] == {"Tty": True, "Detach": False}


def test_a_command_left_running(client):
    _running()
    code, body = _exec(client, {"cmd": ["echo", "hi"], "detach": True})
    assert code == 200 and body["ok"] is True and body["detach"] is True and len(body["exec_id"]) == 64
    create, start = _exec_calls()
    assert start["body"] == {"Tty": False, "Detach": True}


def test_what_is_not_a_command_is_refused(client):
    _running()
    assert _exec(client, {}) == (400, {"error": "cmd is required"})
    assert _exec(client, {"cmd": ""}) == (400, {"error": "cmd is required"})
    assert _exec(client, {"cmd": []}) == (400, {"error": "cmd is required"})
    assert _exec(client, {"cmd": 5}) == (400, {"error": "cmd must be a list of words, or text"})
    assert _exec(client, {"cmd": {"a": 1}}) == (400, {"error": "cmd must be a list of words, or text"})
    assert client.post("/api/docker/containers/web/exec", json=[1]).get_json() == {"error": "the request must be a JSON object"}
    assert _exec_calls() == []


def test_a_command_in_a_container_that_is_not_running(client):
    c = container("web", status="exited")
    fake_engine(containers=[c])
    code, body = _exec(client, {"cmd": ["ls"]})
    assert code == 400 and body["error"].startswith("Docker API error: ") and "is not running" in body["error"]
    assert _exec(client, {"cmd": ["ls"]})[0] == 400
    assert client.post("/api/docker/containers/zzz/exec", json={"cmd": ["ls"]}).get_json() == {"error": "Container zzz not found"}


def test_an_exit_code_the_engine_does_not_know_yet_is_null(client):
    c = container("web")
    fake_engine(containers=[c], exec_results={"true": {"stdout": "x", "exit": None}})
    assert _exec(client, {"cmd": ["true"]}) == (200, {"output": "x", "exit_code": None, "detach": False})


def test_output_that_is_not_text_becomes_replacement_marks(client):
    c = container("web")
    fake_engine(containers=[c], exec_results={"true": {"stdout": "a\udcffb\udcc3", "exit": 0}})
    assert _exec(client, {"cmd": ["true"]})[1]["output"] == "a\ufffdb\ufffd"


def test_a_command_that_takes_long_does_not_stop_the_service_answering(client):
    c = _running()
    fake_engine(containers=[c], exec_results={"slow": {"stdout": "done\n", "exit": 0}}, stall={"/exec/": 3})
    answer = {}
    t = threading.Thread(target=lambda: answer.update(r=_exec(client, {"cmd": ["slow"]})))
    t.start()
    time.sleep(0.4)
    slowest = 0
    for _ in range(8):
        started = time.time()
        assert client.get("/api/sensors").status_code == 200
        slowest = max(slowest, time.time() - started)
        time.sleep(0.05)
    assert t.is_alive() and slowest < 1.0
    t.join(20)
    assert answer["r"] == (200, {"output": "done\n", "exit_code": 0, "detach": False})


def test_damaged_utf8_is_replaced_the_way_python_replaces_it(client):
    """One mark for a cut-off sequence, one for each stray byte: the cases where decoders differ."""
    c = container("web")
    cases = {"\udce2\udc82": "\ufffd",                 # a euro sign cut after two of its three bytes
             "\udcf0\udc9f": "\ufffd",                 # an emoji cut after two of four
             "\udcc0\udc80": "\ufffd\ufffd",          # an overlong 'NUL'
             "\udced\udca0\udc80": "\ufffd\ufffd\ufffd",   # a surrogate written in UTF-8
             "\udcf4\udc90\udc80\udc80": "\ufffd\ufffd\ufffd\ufffd",   # beyond U+10FFFF
             "\udce2\udc82x": "\ufffdx", "\udc80": "\ufffd", "\udcfe\udcff": "\ufffd\ufffd"}
    fake_engine(containers=[c], exec_results={"cut": {"stdout": "|".join(cases), "exit": 0}})
    out = _exec(client, {"cmd": ["cut"]})[1]["output"]
    assert out == "|".join(cases.values())
