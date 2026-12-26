"""Memory by process, swap, and "free memory" (dropping the page cache), on a fake /proc."""
import os

from faketree import ROOT, read, w

MEMINFO = ("MemTotal: 16000000 kB\nMemFree: 2000000 kB\nMemAvailable: 8000000 kB\nBuffers: 100000 kB\nCached: 4000000 kB\n"
           "SReclaimable: 500000 kB\nSwapTotal: 8388608 kB\nSwapFree: 6291456 kB\n")


def process(pid, name, rss_kb=None, cmdline=None):
    status = f"Name:\t{name}\nState:\tS (sleeping)\n" + (f"VmRSS:\t{rss_kb} kB\n" if rss_kb is not None else "")
    w(f"proc/{pid}/status", status)
    if cmdline is not None:
        with open(os.path.join(ROOT, f"proc/{pid}/cmdline"), "wb") as f:
            f.write(cmdline)


def machine():
    w("proc/meminfo", MEMINFO.rstrip("\n"))
    process(100, "firefox", 2097152, b"firefox\0--new-window\0")
    process(101, "kworker/0:1")                                     # no resident memory: left out
    process(102, "code", 1048576)                                   # no command line file: its name in brackets
    process(103, "node", 786432, b"node\0" + b"x" * 300 + b"\0")   # a very long command line is cut at 200 characters
    process(104, "bash", 524288, b"")                               # an empty one too
    w("proc/notaprocess", "x")


def test_processes_by_resident_memory(client):
    machine()
    d = client.get("/api/processes").get_json()
    assert [p["pid"] for p in d["processes"]] == [100, 102, 103, 104]
    first = d["processes"][0]
    assert first == {"pid": 100, "name": "firefox", "rss_kb": 2097152, "rss_gb": 2.0, "pct_mem": 13.1, "cmdline": "firefox --new-window"}
    assert d["processes"][1]["cmdline"] == "[code]" and d["processes"][3]["cmdline"] == "[bash]"
    assert d["processes"][1]["rss_gb"] == 1.0 and d["processes"][1]["pct_mem"] == 6.6 and d["processes"][3]["pct_mem"] == 3.3
    assert d["processes"][2]["cmdline"] == "node " + "x" * 195 and d["processes"][2]["rss_gb"] == 0.75
    assert d["swap"] == {"total_kb": 8388608, "used_kb": 2097152, "free_kb": 6291456,
                         "total_gb": 8.0, "used_gb": 2.0, "free_gb": 6.0, "pct_used": 25.0}


def test_how_many_processes(client):
    machine()
    assert [p["pid"] for p in client.get("/api/processes?limit=2").get_json()["processes"]] == [100, 102]
    assert client.get("/api/processes?limit=0").get_json()["processes"] == []
    assert client.get("/api/processes?limit=many").status_code == 400
    assert client.get("/api/processes?limit=-1").status_code == 400


def test_no_swap(client):
    w("proc/meminfo", "MemTotal: 16000000 kB\nMemAvailable: 8000000 kB")
    swap = client.get("/api/processes").get_json()["swap"]
    assert swap == {"total_kb": 0, "used_kb": 0, "free_kb": 0, "total_gb": 0.0, "used_gb": 0.0, "free_gb": 0.0, "pct_used": 0}


def test_freeing_memory_drops_the_cache_and_can_compact(client):
    machine()
    w("proc/sys/vm/drop_caches", "0")
    w("proc/sys/vm/compact_memory", "0")
    d = client.post("/api/processes/clean", json={}).get_json()
    assert read("proc/sys/vm/drop_caches") == "3" and read("proc/sys/vm/compact_memory") == "0"
    assert d["freed_kb"] == 0 and d["freed_gb"] == 0.0
    assert d["before"] == d["after"] == {"MemTotal": 15.26, "MemFree": 1.91, "MemAvailable": 7.63, "Cached": 3.81,
                                         "Buffers": 0.1, "SReclaimable": 0.48}
    client.post("/api/processes/clean", json={"compact": True})
    assert read("proc/sys/vm/compact_memory") == "1"


def test_freeing_memory_says_when_it_cannot(client):
    machine()
    r = client.post("/api/processes/clean", json={})                # nothing to write to
    assert r.status_code == 400 and r.get_json()["error"].startswith("drop_caches failed: ")
