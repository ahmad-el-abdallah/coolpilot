"""Live CPU, memory, network and disk use of the running containers."""
from __future__ import annotations

import threading
import time
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, asdict

from . import connection
from .connection import DockerError


@dataclass
class ContainerStats:
    id: str
    name: str
    cpu_percent: float
    memory_usage_mb: float
    memory_limit_mb: float
    memory_percent: float
    network_rx_mb: float
    network_tx_mb: float
    block_read_mb: float
    block_write_mb: float
    pids: int
    timestamp: float

    def to_dict(self) -> dict:
        return asdict(self)


def get_stats() -> list[ContainerStats]:
    """Get resource stats for all running containers (one-shot)."""
    if connection.DOCKER_SDK_AVAILABLE:
        return _get_stats_sdk()
    return _get_stats_cli()


_stats_cache: dict = {"at": 0.0, "data": []}
_stats_lock = threading.Lock()
_STATS_TTL = 2.0
_stats_pool = ThreadPoolExecutor(max_workers=8, thread_name_prefix="docker-stats")


def _get_stats_sdk() -> list[ContainerStats]:
    # Serialise + cache so overlapping polls share one result instead of piling up.
    with _stats_lock:
        if time.time() - _stats_cache["at"] < _STATS_TTL:
            return _stats_cache["data"]
        try:
            client = connection.get_client()
            containers = client.containers.list()
        except Exception as e:
            connection.reset_client()
            raise DockerError(f"Failed to get stats: {e}")

        def one(c):
            try:
                return _parse_stats_sdk(c.short_id, c.name, c.stats(stream=False))
            except Exception:
                return None

        result = [r for r in _stats_pool.map(one, containers) if r is not None]
        _stats_cache["at"] = time.time()
        _stats_cache["data"] = result
        return result


def _parse_stats_sdk(container_id: str, name: str, stats: dict) -> ContainerStats:
    # CPU calculation
    cpu = stats.get("cpu_stats", {})
    pre = stats.get("precpu_stats", {})
    cpu_delta = cpu.get("cpu_usage", {}).get("total_usage", 0) - pre.get("cpu_usage", {}).get("total_usage", 0)
    system_delta = cpu.get("system_cpu_usage", 0) - pre.get("system_cpu_usage", 0)
    ncpu = cpu.get("online_cpus") or len(cpu.get("cpu_usage", {}).get("percpu_usage") or []) or 1
    cpu_percent = 0.0
    if system_delta > 0 and cpu_delta > 0:
        cpu_percent = (cpu_delta / system_delta) * ncpu * 100

    # Memory
    mem_stats = stats.get("memory_stats", {})
    # match `docker stats`: usage minus page cache
    cache = (mem_stats.get("stats") or {}).get("inactive_file", 0) or (mem_stats.get("stats") or {}).get("cache", 0)
    mem_usage = max(mem_stats.get("usage", 0) - cache, 0)
    mem_limit = mem_stats.get("limit", 0)
    mem_percent = (mem_usage / mem_limit * 100) if mem_limit > 0 else 0.0

    # Network
    net_rx = net_tx = 0
    for iface in (stats.get("networks") or {}).values():
        net_rx += iface.get("rx_bytes", 0)
        net_tx += iface.get("tx_bytes", 0)

    # Block I/O
    blk_read = blk_write = 0
    for blk in (stats.get("blkio_stats") or {}).get("io_service_bytes_recursive") or []:
        if blk.get("op") == "Read":
            blk_read += blk.get("value", 0)
        elif blk.get("op") == "Write":
            blk_write += blk.get("value", 0)

    # PIDs
    pids = stats.get("pids_stats", {}).get("current", 0)

    return ContainerStats(
        id=container_id,
        name=name,
        cpu_percent=round(cpu_percent, 1),
        memory_usage_mb=round(mem_usage / 1024 / 1024, 1),
        memory_limit_mb=round(mem_limit / 1024 / 1024, 1),
        memory_percent=round(mem_percent, 1),
        network_rx_mb=round(net_rx / 1024 / 1024, 1),
        network_tx_mb=round(net_tx / 1024 / 1024, 1),
        block_read_mb=round(blk_read / 1024 / 1024, 1),
        block_write_mb=round(blk_write / 1024 / 1024, 1),
        pids=pids,
        timestamp=time.time(),
    )


def _get_stats_cli() -> list[ContainerStats]:
    fmt = "{{.ID}}\t{{.Name}}\t{{.CPUPerc}}\t{{.MemUsage}}\t{{.MemPerc}}\t{{.NetIO}}\t{{.BlockIO}}\t{{.PIDs}}"
    r = connection.run_docker_cli(["stats", "--no-stream", "--format", fmt])
    if r.returncode != 0:
        raise DockerError(f"docker stats failed: {r.stderr}")

    result = []
    for line in r.stdout.strip().split("\n"):
        if not line:
            continue
        parts = line.split("\t")
        if len(parts) < 8:
            continue
        cpu = float(parts[2].rstrip("%")) if parts[2].endswith("%") else 0.0
        mem_parts = parts[3].split("/")
        mem_usage = connection.parse_size(mem_parts[0].strip()) if len(mem_parts) > 0 else 0
        mem_limit = connection.parse_size(mem_parts[1].strip()) if len(mem_parts) > 1 else 0
        mem_pct = float(parts[4].rstrip("%")) if parts[4].endswith("%") else 0.0
        net_parts = parts[5].split("/")
        net_rx = connection.parse_size(net_parts[0].strip()) if len(net_parts) > 0 else 0
        net_tx = connection.parse_size(net_parts[1].strip()) if len(net_parts) > 1 else 0
        blk_parts = parts[6].split("/")
        blk_read = connection.parse_size(blk_parts[0].strip()) if len(blk_parts) > 0 else 0
        blk_write = connection.parse_size(blk_parts[1].strip()) if len(blk_parts) > 1 else 0
        pids = int(parts[7]) if parts[7].isdigit() else 0

        result.append(ContainerStats(
            id=parts[0][:12],
            name=parts[1].lstrip("/"),
            cpu_percent=cpu,
            memory_usage_mb=round(mem_usage / 1024 / 1024, 1),
            memory_limit_mb=round(mem_limit / 1024 / 1024, 1),
            memory_percent=mem_pct,
            network_rx_mb=round(net_rx / 1024 / 1024, 1),
            network_tx_mb=round(net_tx / 1024 / 1024, 1),
            block_read_mb=round(blk_read / 1024 / 1024, 1),
            block_write_mb=round(blk_write / 1024 / 1024, 1),
            pids=pids,
            timestamp=time.time(),
        ))
    return result
