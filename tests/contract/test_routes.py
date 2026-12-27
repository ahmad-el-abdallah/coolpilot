"""Every route with every method: the status, and the words of a refusal. What a route does with good values is in the other files; this one
holds the table itself, so moving a route in the code can't change a 404 into a 405 or drop one unseen.

The answers are kept in golden/routes.json. To make them again:  COOLPILOT_CONTRACT_WRITE_GOLDEN=1 pytest contract/test_routes.py"""
import json
import os
import re

import faketree

GOLDEN = os.path.join(os.path.dirname(os.path.abspath(__file__)), "golden", "routes.json")
BOOT = "0" * 32
PATHS = """
/ /api /api/ /api/nothing /api/sensors /api/sensors/ /api/settings /api/settings/ /api/settings/cpu_boost /api/settings/nothing /api/settings/a/b
/api/fans /api/fans/ /api/fans/mode /api/fans/1 /api/fans/one /api/fans/+1 /api/fans/1/x /api/keyboard /api/keyboard/x
/api/profiles /api/profiles/ /api/profiles/nothing /api/profiles/nothing/apply /api/profiles/nothing/boot /api/profiles/nothing/x /api/profiles/a%2Fb/apply
/api/reset /api/reset/x /api/stability /api/stability/config /api/stability/reset /api/stability/section /api/stability/boot /api/stability/x
/api/battery /api/battery/full-once /api/backup /api/backup/inspect /api/backup/restore /api/backup/x
/api/system /api/system/warranty /api/system/x /api/status /api/status?crash=1 /api/status/x
/api/report /api/report?days=x /api/report?days=31 /api/report/exclude /api/report/symptoms /api/report/x
/api/diag /api/diag/start /api/diag/stop /api/diag/mark /api/diag/logs /api/diag/logs/nothing /api/diag/report /api/diag/crashes /api/diag/x
/api/processes /api/processes?limit=x /api/processes?limit=-1 /api/processes/clean /api/processes/x
/api/blackbox /api/blackbox/crashes /api/blackbox/crashes/nothing /api/blackbox/crashes/BOOT /api/blackbox/seen /api/blackbox/x
/api/history /api/history?range=x /api/history/x /api/nightlight /api/nightlight/x
/api/pointer /api/pointer/ /api/pointer/input-lua /api/pointer/touchpad /api/pointer/x/y
/api/gpu /api/gpu/x /api/gpu/desktop-mode /api/gpu/desktop-mode/restart /api/gpu/desktop-mode/x
/api/monitors /api/monitors/arrange /api/monitors/project /api/monitors/keep /api/monitors/revert /api/monitors/identify /api/monitors/x
/api/workspaces /api/workspaces/switch /api/workspaces/move /api/workspaces/x
/api/alerts /api/alerts/test /api/alerts/recent /api/alerts/x
/api/docker /api/docker/x /api/docker/available /api/docker/stats /api/docker/containers /api/docker/containers/c1 /api/docker/containers/c1/details
/api/docker/containers/c1/logs /api/docker/containers/c1/logs?tail=x /api/docker/containers/c1/logs?tail=-1 /api/docker/containers/c1/exec
/api/docker/containers/c1/start /api/docker/containers/c1/stop /api/docker/containers/c1/restart /api/docker/containers/c1/pause
/api/docker/containers/c1/unpause /api/docker/containers/c1/kill /api/docker/containers/c1/remove /api/docker/containers/c1/restart-policy
/api/docker/containers/c1/enable /api/docker/containers/c1/disable /api/docker/containers/c1/update /api/docker/containers/c1/x
/api/docker/images /api/docker/images/pull /api/docker/images/prune /api/docker/images/i1/remove /api/docker/images/x
/api/docker/networks /api/docker/networks/n1/remove /api/docker/networks/n1/connect /api/docker/networks/n1/disconnect /api/docker/networks/n1/x
/api/docker/volumes /api/docker/volumes/v1/remove /api/docker/volumes/v1/x /api/docker/system/df /api/docker/system/prune /api/docker/system/x
/api/docker/daemon /api/docker/daemon/status /api/docker/daemon/start /api/docker/daemon/x
""".replace("BOOT", BOOT).split()


def _answers(client):
    """{"METHOD path [body]": [status, error or null]}, each asked on a fresh machine."""
    out = {}
    for path in PATHS:
        for name, method, body in (("GET", "GET", None), ("POST {}", "POST", {}), ("POST [1]", "POST", [1]), ("DELETE", "DELETE", None), ("PUT", "PUT", None)):
            faketree.reset()
            r = client.request(method, path, json_body=body)
            answer = r.get_json()
            error = answer.get("error") if r.status_code != 200 and isinstance(answer, dict) else None
            if error:
                error = re.sub(r"[^\s:']*/(coolpilot-contract-\w+)-\w+", r"\1", error)   # the fake machine's folders get a new name each run
            out[f"{name} {path}"] = [r.status_code, error]
    return out


def test_every_route_answers_each_method_as_before(client):
    got = _answers(client)
    if os.environ.get("COOLPILOT_CONTRACT_WRITE_GOLDEN"):
        with open(GOLDEN, "w") as f:
            f.write("{\n" + ",\n".join(f"{json.dumps(k)}: {json.dumps(v, ensure_ascii=False)}" for k, v in got.items()) + "\n}\n")
        return
    with open(GOLDEN) as f:
        want = json.load(f)
    assert {k: v for k, v in got.items() if want.get(k) != v} == {} and set(got) == set(want)
