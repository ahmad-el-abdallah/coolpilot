"""Docker container management and resource monitoring.

Uses Docker SDK for Python when available, falls back to CLI.
Backend runs as root so it has access to /var/run/docker.sock
"""
from __future__ import annotations

import json
import subprocess
import time
from dataclasses import dataclass, asdict
from typing import Optional

try:
    import docker
    DOCKER_SDK_AVAILABLE = True
except ImportError:
    DOCKER_SDK_AVAILABLE = False


@dataclass
class ContainerInfo:
    id: str
    name: str
    image: str
    status: str
    state: str
    ports: list[str]
    created: str
    restart_policy: str
    labels: dict

    def to_dict(self) -> dict:
        return asdict(self)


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


class DockerError(RuntimeError):
    pass


def _get_client() -> "docker.DockerClient":
    if not DOCKER_SDK_AVAILABLE:
        raise DockerError("Docker SDK not installed. Run: pip install docker")
    try:
        return docker.from_env()
    except docker.errors.DockerException as e:
        raise DockerError(f"Cannot connect to Docker daemon: {e}")


def _run_docker_cli(args: list[str]) -> subprocess.CompletedProcess:
    """Fallback to docker CLI when SDK not available."""
    try:
        return subprocess.run(
            ["docker", *args],
            capture_output=True,
            text=True,
            timeout=30,
        )
    except (subprocess.TimeoutExpired, FileNotFoundError) as e:
        raise DockerError(f"docker CLI failed: {e}")


def _parse_ports(ports: dict) -> list[str]:
    """Convert Docker port mapping to human-readable strings."""
    out = []
    for container_port, host_bindings in (ports or {}).items():
        if host_bindings:
            for binding in host_bindings:
                host_ip = binding.get("HostIp", "")
                host_port = binding.get("HostPort", "")
                if host_ip and host_ip != "0.0.0.0":
                    out.append(f"{host_ip}:{host_port}->{container_port}")
                else:
                    out.append(f"{host_port}->{container_port}")
        else:
            out.append(f"{container_port} (not published)")
    return out


def list_containers(all: bool = True) -> list[ContainerInfo]:
    """List all containers with basic info."""
    if DOCKER_SDK_AVAILABLE:
        return _list_containers_sdk(all)
    return _list_containers_cli(all)


def _list_containers_sdk(all: bool) -> list[ContainerInfo]:
    client = _get_client()
    containers = client.containers.list(all=all)
    result = []
    for c in containers:
        attrs = c.attrs
        state = attrs.get("State", {})
        host_config = attrs.get("HostConfig", {})
        restart_policy = host_config.get("RestartPolicy", {}).get("Name", "no")
        ports = _parse_ports(attrs.get("NetworkSettings", {}).get("Ports", {}))
        result.append(ContainerInfo(
            id=c.short_id,
            name=c.name,
            image=attrs.get("Config", {}).get("Image", ""),
            status=c.status,
            state=state.get("Status", ""),
            ports=ports,
            created=attrs.get("Created", "")[:19].replace("T", " "),
            restart_policy=restart_policy,
            labels=attrs.get("Config", {}).get("Labels", {}) or {},
        ))
    return result


def _list_containers_cli(all: bool) -> list[ContainerInfo]:
    fmt = "{{.ID}}\t{{.Names}}\t{{.Image}}\t{{.Status}}\t{{.State}}\t{{.Ports}}\t{{.CreatedAt}}\t{{.RestartPolicy}}"
    args = ["ps", "--format", fmt]
    if all:
        args.insert(1, "-a")
    r = _run_docker_cli(args)
    if r.returncode != 0:
        raise DockerError(f"docker ps failed: {r.stderr}")

    result = []
    for line in r.stdout.strip().split("\n"):
        if not line:
            continue
        parts = line.split("\t")
        if len(parts) < 8:
            continue
        ports_str = parts[5]
        ports = [p.strip() for p in ports_str.split(",")] if ports_str else []
        result.append(ContainerInfo(
            id=parts[0][:12],
            name=parts[1].lstrip("/"),
            image=parts[2],
            status=parts[3],
            state=parts[4],
            ports=ports,
            created=parts[6],
            restart_policy=parts[7] or "no",
            labels={},
        ))
    return result


def get_stats() -> list[ContainerStats]:
    """Get resource stats for all running containers (one-shot)."""
    if DOCKER_SDK_AVAILABLE:
        return _get_stats_sdk()
    return _get_stats_cli()


def _get_stats_sdk() -> list[ContainerStats]:
    client = _get_client()
    containers = client.containers.list()
    result = []
    for c in containers:
        try:
            stats = c.stats(stream=False)
            result.append(_parse_stats_sdk(c.short_id, c.name, stats))
        except (docker.errors.APIError, KeyError, ValueError):
            continue
    return result


def _parse_stats_sdk(container_id: str, name: str, stats: dict) -> ContainerStats:
    # CPU calculation
    cpu_delta = stats["cpu_stats"]["cpu_usage"]["total_usage"] - \
                stats["precpu_stats"]["cpu_usage"]["total_usage"]
    system_delta = stats["cpu_stats"]["system_cpu_usage"] - \
                   stats["precpu_stats"]["system_cpu_usage"]
    cpu_percent = 0.0
    if system_delta > 0 and cpu_delta > 0:
        cpu_percent = (cpu_delta / system_delta) * \
                      len(stats["cpu_stats"]["cpu_usage"].get("percpu_usage", [1])) * 100

    # Memory
    mem_usage = stats["memory_stats"].get("usage", 0)
    mem_limit = stats["memory_stats"].get("limit", 0)
    mem_percent = (mem_usage / mem_limit * 100) if mem_limit > 0 else 0.0

    # Network
    net_rx = net_tx = 0
    for iface in stats.get("networks", {}).values():
        net_rx += iface.get("rx_bytes", 0)
        net_tx += iface.get("tx_bytes", 0)

    # Block I/O
    blk_read = blk_write = 0
    for blk in stats.get("blkio_stats", {}).get("io_service_bytes_recursive", []):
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
    r = _run_docker_cli(["stats", "--no-stream", "--format", fmt])
    if r.returncode != 0:
        raise DockerError(f"docker stats failed: {r.stderr}")

    result = []
    for line in r.stdout.strip().split("\n"):
        if not line:
            continue
        parts = line.split("\t")
        if len(parts) < 8:
            continue
        # Parse CPUPerc (e.g., "1.23%")
        cpu = float(parts[2].rstrip("%")) if parts[2].endswith("%") else 0.0
        # Parse MemUsage (e.g., "100MiB / 1GiB")
        mem_parts = parts[3].split("/")
        mem_usage = _parse_size(mem_parts[0].strip()) if len(mem_parts) > 0 else 0
        mem_limit = _parse_size(mem_parts[1].strip()) if len(mem_parts) > 1 else 0
        mem_pct = float(parts[4].rstrip("%")) if parts[4].endswith("%") else 0.0
        # Parse NetIO (e.g., "100kB / 200kB")
        net_parts = parts[5].split("/")
        net_rx = _parse_size(net_parts[0].strip()) if len(net_parts) > 0 else 0
        net_tx = _parse_size(net_parts[1].strip()) if len(net_parts) > 1 else 0
        # Parse BlockIO (e.g., "100kB / 200kB")
        blk_parts = parts[6].split("/")
        blk_read = _parse_size(blk_parts[0].strip()) if len(blk_parts) > 0 else 0
        blk_write = _parse_size(blk_parts[1].strip()) if len(blk_parts) > 1 else 0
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


def _parse_size(s: str) -> int:
    """Parse size string like '100MiB', '1.5GiB', '500kB' to bytes."""
    s = s.strip()
    if not s:
        return 0
    units = {"B": 1, "kB": 1000, "MB": 1000**2, "GB": 1000**3, "TB": 1000**4,
             "KiB": 1024, "MiB": 1024**2, "GiB": 1024**3, "TiB": 1024**4}
    for unit, mult in units.items():
        if s.endswith(unit):
            try:
                return int(float(s[:-len(unit)]) * mult)
            except ValueError:
                return 0
    return int(s) if s.isdigit() else 0


def inspect_container(container_id: str) -> dict:
    """Get detailed container info."""
    if DOCKER_SDK_AVAILABLE:
        return _inspect_sdk(container_id)
    return _inspect_cli(container_id)


def _inspect_sdk(container_id: str) -> dict:
    client = _get_client()
    try:
        c = client.containers.get(container_id)
        return c.attrs
    except docker.errors.NotFound:
        raise DockerError(f"Container {container_id} not found")
    except docker.errors.APIError as e:
        raise DockerError(f"Docker API error: {e}")


def _inspect_cli(container_id: str) -> dict:
    r = _run_docker_cli(["inspect", container_id])
    if r.returncode != 0:
        raise DockerError(f"docker inspect failed: {r.stderr}")
    try:
        data = json.loads(r.stdout)
        return data[0] if data else {}
    except json.JSONDecodeError:
        raise DockerError("Failed to parse docker inspect output")


def _container_action(container_id: str, action: str, **kwargs) -> dict:
    if DOCKER_SDK_AVAILABLE:
        return _action_sdk(container_id, action, **kwargs)
    return _action_cli(container_id, action, **kwargs)


def _action_sdk(container_id: str, action: str, **kwargs) -> dict:
    client = _get_client()
    try:
        c = client.containers.get(container_id)
        if action == "start":
            c.start()
        elif action == "stop":
            timeout = kwargs.get("timeout", 10)
            c.stop(timeout=timeout)
        elif action == "restart":
            c.restart()
        else:
            raise DockerError(f"Unknown action: {action}")
        return {"ok": True, "action": action, "container": c.short_id}
    except docker.errors.NotFound:
        raise DockerError(f"Container {container_id} not found")
    except docker.errors.APIError as e:
        raise DockerError(f"Docker API error: {e}")


def _action_cli(container_id: str, action: str, **kwargs) -> dict:
    args = [action, container_id]
    if action == "stop":
        args.insert(1, f"--timeout={kwargs.get('timeout', 10)}")
    r = _run_docker_cli(args)
    if r.returncode != 0:
        raise DockerError(f"docker {action} failed: {r.stderr}")
    return {"ok": True, "action": action, "container": container_id[:12]}


def start_container(container_id: str) -> dict:
    return _container_action(container_id, "start")


def stop_container(container_id: str, timeout: int = 10) -> dict:
    return _container_action(container_id, "stop", timeout=timeout)


def restart_container(container_id: str) -> dict:
    return _container_action(container_id, "restart")


def set_restart_policy(container_id: str, policy: str) -> dict:
    """Set container restart policy: no, always, unless-stopped, on-failure."""
    valid = {"no", "always", "unless-stopped", "on-failure"}
    if policy not in valid:
        raise DockerError(f"Invalid restart policy: {policy}. Must be one of {valid}")

    if DOCKER_SDK_AVAILABLE:
        return _set_restart_policy_sdk(container_id, policy)
    return _set_restart_policy_cli(container_id, policy)


def _set_restart_policy_sdk(container_id: str, policy: str) -> dict:
    client = _get_client()
    try:
        c = client.containers.get(container_id)
        c.update(restart_policy={"Name": policy})
        return {"ok": True, "container": c.short_id, "restart_policy": policy}
    except docker.errors.NotFound:
        raise DockerError(f"Container {container_id} not found")
    except docker.errors.APIError as e:
        raise DockerError(f"Docker API error: {e}")


def _set_restart_policy_cli(container_id: str, policy: str) -> dict:
    r = _run_docker_cli(["update", "--restart", policy, container_id])
    if r.returncode != 0:
        raise DockerError(f"docker update failed: {r.stderr}")
    return {"ok": True, "container": container_id[:12], "restart_policy": policy}


def available() -> bool:
    """Check if Docker is available."""
    if DOCKER_SDK_AVAILABLE:
        try:
            client = _get_client()
            client.ping()
            return True
        except Exception:
            return False
    # Check CLI
    r = _run_docker_cli(["version"])
    return r.returncode == 0