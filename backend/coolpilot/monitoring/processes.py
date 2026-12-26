"""Process memory info and cache management.

Reads /proc/*/status for memory usage (no ps dependency).
Drops caches via /proc/sys/vm/drop_caches (requires root - backend runs as root).
/proc is found under COOLPILOT_SYSFS_ROOT like the rest, so tests never touch the real one.
"""
from __future__ import annotations

import os
from dataclasses import dataclass

from ..hw import sysfs


@dataclass
class ProcessInfo:
    pid: int
    name: str
    rss_kb: int
    rss_gb: float
    pct_mem: float
    cmdline: str


def _iter_procs() -> list[ProcessInfo]:
    """Return all processes with RSS > 0, sorted by RSS descending."""
    procs = []
    meminfo = sysfs.read("proc/meminfo")
    total_kb = 0
    if meminfo:
        for line in meminfo.splitlines():
            if line.startswith("MemTotal:"):
                total_kb = int(line.split()[1])
                break

    for entry in os.listdir(sysfs.p("proc")):
        if not entry.isdigit():
            continue
        pid = int(entry)
        status_path = sysfs.p(f"proc/{pid}/status")
        cmdline_path = sysfs.p(f"proc/{pid}/cmdline")
        try:
            with open(status_path) as f:
                status = f.read()
        except (OSError, ProcessLookupError):
            continue

        # Parse VmRSS (resident set size in kB)
        rss_kb = 0
        name = ""
        for line in status.splitlines():
            if line.startswith("VmRSS:"):
                rss_kb = int(line.split()[1])
            elif line.startswith("Name:"):
                name = line.split(":", 1)[1].strip()

        if rss_kb == 0:
            continue

        # Read cmdline (null-separated)
        cmdline = ""
        try:
            with open(cmdline_path, "rb") as f:
                data = f.read()
                if data:
                    parts = data.split(b"\x00")
                    # Filter out empty parts and decode each
                    cmd_parts = [p.decode("utf-8", "replace") for p in parts if p]
                    cmdline = " ".join(cmd_parts)
        except (OSError, ProcessLookupError):
            pass

        if not cmdline:
            cmdline = f"[{name}]"

        pct_mem = (rss_kb / total_kb * 100) if total_kb else 0.0

        procs.append(ProcessInfo(
            pid=pid,
            name=name,
            rss_kb=rss_kb,
            rss_gb=round(rss_kb / 1024 / 1024, 2),
            pct_mem=round(pct_mem, 1),
            cmdline=cmdline[:200],  # truncate long command lines
        ))

    procs.sort(key=lambda p: p.rss_kb, reverse=True)
    return procs


def get_processes(limit: int = 50) -> list[ProcessInfo]:
    """Top N processes by RSS."""
    return _iter_procs()[:limit]


def get_swap_info() -> dict:
    """Swap usage from /proc/meminfo."""
    meminfo = sysfs.read("proc/meminfo")
    swap_total = swap_free = 0
    if meminfo:
        for line in meminfo.splitlines():
            if line.startswith("SwapTotal:"):
                swap_total = int(line.split()[1])
            elif line.startswith("SwapFree:"):
                swap_free = int(line.split()[1])
    used = swap_total - swap_free
    return {
        "total_kb": swap_total,
        "used_kb": used,
        "free_kb": swap_free,
        "total_gb": round(swap_total / 1024 / 1024, 2),
        "used_gb": round(used / 1024 / 1024, 2),
        "free_gb": round(swap_free / 1024 / 1024, 2),
        "pct_used": round(used / swap_total * 100, 1) if swap_total else 0,
    }


def drop_caches(compact: bool = False) -> dict:
    """Drop pagecache, dentries, inodes. Optionally compact memory.

    Returns dict with before/after meminfo.
    """
    def read_meminfo() -> dict:
        m = sysfs.read("proc/meminfo")
        out = {}
        if m:
            for line in m.splitlines():
                if ":" in line:
                    k, v = line.split(":", 1)
                    out[k.strip()] = int(v.split()[0])
        return out

    before = read_meminfo()

    # Pagecache + dentries + inodes
    try:
        with open(sysfs.p("proc/sys/vm/drop_caches"), "w") as f:
            f.write("3\n")
    except OSError as e:
        raise RuntimeError(f"drop_caches failed: {e}")

    if compact:
        try:
            with open(sysfs.p("proc/sys/vm/compact_memory"), "w") as f:
                f.write("1\n")
        except OSError:
            pass  # not fatal

    after = read_meminfo()

    cached_before = before.get("Cached", 0) + before.get("SReclaimable", 0)
    cached_after = after.get("Cached", 0) + after.get("SReclaimable", 0)
    freed_kb = max(0, cached_before - cached_after)

    return {
        "freed_kb": freed_kb,
        "freed_gb": round(freed_kb / 1024 / 1024, 2),
        "before": {k: round(v / 1024 / 1024, 2) for k, v in before.items() if k in ("MemTotal", "MemFree", "MemAvailable", "Cached", "Buffers", "SReclaimable")},
        "after": {k: round(v / 1024 / 1024, 2) for k, v in after.items() if k in ("MemTotal", "MemFree", "MemAvailable", "Cached", "Buffers", "SReclaimable")},
    }