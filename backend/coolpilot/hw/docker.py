"""Docker container management and resource monitoring.

Uses Docker SDK for Python when available, falls back to CLI.
Backend runs as root so it has access to /var/run/docker.sock
"""
from __future__ import annotations

import json
import subprocess
import threading
import time
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, asdict
from typing import Optional

import importlib.util

# The SDK is imported on first use (≈10 MB of RAM the service doesn't need until Docker is opened).
DOCKER_SDK_AVAILABLE = importlib.util.find_spec("docker") is not None
docker = None  # set by _load_sdk()


def _load_sdk():
    global docker
    if docker is None:
        import docker as _d
        docker = _d
    return docker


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
    project: str = ""      # Compose project = the "app" this container belongs to
    service: str = ""      # Compose service name inside that app
    working_dir: str = ""
    oneoff: bool = False   # `docker compose run` container

    def to_dict(self) -> dict:
        return asdict(self)


_L_PROJECT = "com.docker.compose.project"
_L_SERVICE = "com.docker.compose.service"
_L_DIR = "com.docker.compose.project.working_dir"
_L_ONEOFF = "com.docker.compose.oneoff"


def _compose_meta(labels: Optional[dict]) -> dict:
    """Pull the Docker Compose grouping info out of a container's labels."""
    labels = labels or {}
    return {
        "project": labels.get(_L_PROJECT, ""),
        "service": labels.get(_L_SERVICE, ""),
        "working_dir": labels.get(_L_DIR, ""),
        "oneoff": str(labels.get(_L_ONEOFF, "")).lower() == "true",
    }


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


@dataclass
class ImageInfo:
    id: str
    repo_tags: list[str]
    size_mb: float
    created: str

    def to_dict(self) -> dict:
        return asdict(self)


@dataclass
class NetworkInfo:
    id: str
    name: str
    driver: str
    scope: str
    containers: list[str]

    def to_dict(self) -> dict:
        return asdict(self)


@dataclass
class VolumeInfo:
    name: str
    driver: str
    mountpoint: str
    size_mb: float

    def to_dict(self) -> dict:
        return asdict(self)


class DockerError(RuntimeError):
    pass


_client = None
_client_lock = threading.Lock()


def _get_client() -> "docker.DockerClient":
    """One shared client (a new one per call leaked sockets)."""
    global _client
    if not DOCKER_SDK_AVAILABLE:
        raise DockerError("Docker SDK not installed. Run: pip install docker")
    with _client_lock:
        if _client is None:
            try:
                _client = _load_sdk().from_env(timeout=15)
            except Exception as e:
                raise DockerError(f"Cannot connect to Docker daemon: {e}")
        return _client


def _reset_client() -> None:
    global _client
    with _client_lock:
        try:
            if _client is not None:
                _client.close()
        except Exception:
            pass
        _client = None


def _run_docker_cli(args: list[str]) -> subprocess.CompletedProcess:
    """Fallback to docker CLI when SDK not available."""
    try:
        return subprocess.run(
            ["docker", *args],
            capture_output=True,
            text=True,
            timeout=30,
        )
    except Exception as e:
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
    try:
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
                **_compose_meta(attrs.get("Config", {}).get("Labels")),
            ))
        return result
    except Exception as e:
        raise DockerError(f"Failed to list containers: {e}")


def _list_containers_cli(all: bool) -> list[ContainerInfo]:
    fmt = "{{.ID}}\t{{.Names}}\t{{.Image}}\t{{.Status}}\t{{.State}}\t{{.Ports}}\t{{.CreatedAt}}\t{{.Label \"%s\"}}\t{{.Label \"%s\"}}\t{{.Label \"%s\"}}\t{{.Label \"%s\"}}" % (_L_PROJECT, _L_SERVICE, _L_DIR, _L_ONEOFF)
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
        if len(parts) < 7:
            continue
        parts += [""] * (11 - len(parts))  # label columns may be absent/empty
        ports_str = parts[5]
        ports = [p.strip() for p in ports_str.split(",")] if ports_str else []
        result.append(ContainerInfo(
            id=parts[0][:12],
            name=parts[1].lstrip("/"),
            image=parts[2],
            status=parts[4],  # machine state ("running"), not the "Up 10 minutes" text
            state=parts[4],
            ports=ports,
            created=parts[6],
            restart_policy="no",
            labels={},
            **_compose_meta({_L_PROJECT: parts[7], _L_SERVICE: parts[8], _L_DIR: parts[9], _L_ONEOFF: parts[10]}),
        ))
    return result


def get_stats() -> list[ContainerStats]:
    """Get resource stats for all running containers (one-shot)."""
    if DOCKER_SDK_AVAILABLE:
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
            client = _get_client()
            containers = client.containers.list()
        except Exception as e:
            _reset_client()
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
        cpu = float(parts[2].rstrip("%")) if parts[2].endswith("%") else 0.0
        mem_parts = parts[3].split("/")
        mem_usage = _parse_size(mem_parts[0].strip()) if len(mem_parts) > 0 else 0
        mem_limit = _parse_size(mem_parts[1].strip()) if len(mem_parts) > 1 else 0
        mem_pct = float(parts[4].rstrip("%")) if parts[4].endswith("%") else 0.0
        net_parts = parts[5].split("/")
        net_rx = _parse_size(net_parts[0].strip()) if len(net_parts) > 0 else 0
        net_tx = _parse_size(net_parts[1].strip()) if len(net_parts) > 1 else 0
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
    try:
        client = _get_client()
        c = client.containers.get(container_id)
        return c.attrs
    except Exception as e:
        if "NotFound" in type(e).__name__ or "404" in str(e):
            raise DockerError(f"Container {container_id} not found")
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
    try:
        client = _get_client()
        c = client.containers.get(container_id)
        if action == "start":
            c.start()
        elif action == "stop":
            timeout = kwargs.get("timeout", 10)
            c.stop(timeout=timeout)
        elif action == "restart":
            c.restart()
        elif action == "pause":
            c.pause()
        elif action == "unpause":
            c.unpause()
        elif action == "kill":
            signal = kwargs.get("signal", "SIGKILL")
            c.kill(signal=signal)
        elif action == "remove":
            force = kwargs.get("force", False)
            volumes = kwargs.get("volumes", False)
            c.remove(force=force, v=volumes)
        else:
            raise DockerError(f"Unknown action: {action}")
        return {"ok": True, "action": action, "container": c.short_id}
    except Exception as e:
        if "NotFound" in type(e).__name__ or "404" in str(e):
            raise DockerError(f"Container {container_id} not found")
        raise DockerError(f"Docker API error: {e}")


def _action_cli(container_id: str, action: str, **kwargs) -> dict:
    args = [action, container_id]
    if action == "stop":
        args.insert(1, f"--timeout={kwargs.get('timeout', 10)}")
    elif action == "kill":
        signal = kwargs.get("signal", "SIGKILL")
        args.insert(1, f"--signal={signal}")
    elif action == "remove":
        if kwargs.get("force", False):
            args.insert(1, "-f")
        if kwargs.get("volumes", False):
            args.insert(1, "-v")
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


def pause_container(container_id: str) -> dict:
    return _container_action(container_id, "pause")


def unpause_container(container_id: str) -> dict:
    return _container_action(container_id, "unpause")


def kill_container(container_id: str, signal: str = "SIGKILL") -> dict:
    return _container_action(container_id, "kill", signal=signal)


def remove_container(container_id: str, force: bool = False, volumes: bool = False) -> dict:
    return _container_action(container_id, "remove", force=force, volumes=volumes)


def set_restart_policy(container_id: str, policy: str) -> dict:
    """Set container restart policy: no, always, unless-stopped, on-failure."""
    valid = {"no", "always", "unless-stopped", "on-failure"}
    if policy not in valid:
        raise DockerError(f"Invalid restart policy: {policy}. Must be one of {valid}")

    if DOCKER_SDK_AVAILABLE:
        return _set_restart_policy_sdk(container_id, policy)
    return _set_restart_policy_cli(container_id, policy)


def _set_restart_policy_sdk(container_id: str, policy: str) -> dict:
    try:
        client = _get_client()
        c = client.containers.get(container_id)
        c.update(restart_policy={"Name": policy})
        return {"ok": True, "container": c.short_id, "restart_policy": policy}
    except Exception as e:
        if "NotFound" in type(e).__name__ or "404" in str(e):
            raise DockerError(f"Container {container_id} not found")
        raise DockerError(f"Docker API error: {e}")


def _set_restart_policy_cli(container_id: str, policy: str) -> dict:
    r = _run_docker_cli(["update", "--restart", policy, container_id])
    if r.returncode != 0:
        raise DockerError(f"docker update failed: {r.stderr}")
    return {"ok": True, "container": container_id[:12], "restart_policy": policy}


def update_container(container_id: str, **kwargs) -> dict:
    """Update container resource limits and settings.
    
    Supported kwargs:
    - cpus: float (e.g., 1.5)
    - memory: str (e.g., "512m", "1g")
    - memory_swap: str (e.g., "1g")
    - cpuset_cpus: str (e.g., "0,1")
    - cpu_shares: int (e.g., 1024)
    - blkio_weight: int (10-1000)
    - restart_policy: str (no, always, unless-stopped, on-failure)
    - restart_max_retry: int
    - oom_score_adj: int
    - oom_kill_disable: bool
    """
    if DOCKER_SDK_AVAILABLE:
        return _update_container_sdk(container_id, **kwargs)
    return _update_container_cli(container_id, **kwargs)


def _update_container_sdk(container_id: str, **kwargs) -> dict:
    try:
        client = _get_client()
        c = client.containers.get(container_id)
        
        update_kwargs = {}
        
        if "cpus" in kwargs:
            # Convert to nano CPUs
            update_kwargs["nano_cpus"] = int(float(kwargs["cpus"]) * 1e9)
        
        if "memory" in kwargs:
            update_kwargs["mem_limit"] = kwargs["memory"]
        
        if "memory_swap" in kwargs:
            update_kwargs["memswap_limit"] = kwargs["memory_swap"]
        
        if "cpuset_cpus" in kwargs:
            update_kwargs["cpuset_cpus"] = kwargs["cpuset_cpus"]
        
        if "cpu_shares" in kwargs:
            update_kwargs["cpu_shares"] = int(kwargs["cpu_shares"])
        
        if "blkio_weight" in kwargs:
            update_kwargs["blkio_weight"] = int(kwargs["blkio_weight"])
        
        if "restart_policy" in kwargs:
            policy = kwargs["restart_policy"]
            max_retry = kwargs.get("restart_max_retry", 0)
            if policy == "on-failure" and max_retry > 0:
                update_kwargs["restart_policy"] = {"Name": policy, "MaximumRetryCount": max_retry}
            else:
                update_kwargs["restart_policy"] = {"Name": policy}
        
        if "oom_score_adj" in kwargs:
            update_kwargs["oom_score_adj"] = int(kwargs["oom_score_adj"])
        
        if "oom_kill_disable" in kwargs:
            update_kwargs["oom_kill_disable"] = bool(kwargs["oom_kill_disable"])
        
        if update_kwargs:
            c.update(**update_kwargs)
        
        return {"ok": True, "container": c.short_id, "updated": list(update_kwargs.keys())}
    except Exception as e:
        if "NotFound" in type(e).__name__ or "404" in str(e):
            raise DockerError(f"Container {container_id} not found")
        raise DockerError(f"Docker API error: {e}")


def _update_container_cli(container_id: str, **kwargs) -> dict:
    args = ["update", container_id]
    updated = []
    
    if "cpus" in kwargs:
        args.extend(["--cpus", str(kwargs["cpus"])])
        updated.append("cpus")
    
    if "memory" in kwargs:
        args.extend(["--memory", kwargs["memory"]])
        updated.append("memory")
    
    if "memory_swap" in kwargs:
        args.extend(["--memory-swap", kwargs["memory_swap"]])
        updated.append("memory_swap")
    
    if "cpuset_cpus" in kwargs:
        args.extend(["--cpuset-cpus", kwargs["cpuset_cpus"]])
        updated.append("cpuset_cpus")
    
    if "cpu_shares" in kwargs:
        args.extend(["--cpu-shares", str(kwargs["cpu_shares"])])
        updated.append("cpu_shares")
    
    if "blkio_weight" in kwargs:
        args.extend(["--blkio-weight", str(kwargs["blkio_weight"])])
        updated.append("blkio_weight")
    
    if "restart_policy" in kwargs:
        args.extend(["--restart", kwargs["restart_policy"]])
        updated.append("restart_policy")
        if "restart_max_retry" in kwargs:
            args.extend(["--restart-max-retry", str(kwargs["restart_max_retry"])])
            updated.append("restart_max_retry")
    
    if "oom_score_adj" in kwargs:
        args.extend(["--oom-score-adj", str(kwargs["oom_score_adj"])])
        updated.append("oom_score_adj")
    
    if "oom_kill_disable" in kwargs:
        if bool(kwargs["oom_kill_disable"]):
            args.append("--oom-kill-disable")
        updated.append("oom_kill_disable")
    
    r = _run_docker_cli(args)
    if r.returncode != 0:
        raise DockerError(f"docker update failed: {r.stderr}")
    
    return {"ok": True, "container": container_id[:12], "updated": updated}


def get_container_logs(container_id: str, tail: int = 100, follow: bool = False, since: str = "", until: str = "") -> dict:
    """Get container logs."""
    if DOCKER_SDK_AVAILABLE:
        return _get_logs_sdk(container_id, tail, follow, since, until)
    return _get_logs_cli(container_id, tail, follow, since, until)


def _get_logs_sdk(container_id: str, tail: int, follow: bool, since: str, until: str) -> dict:
    try:
        client = _get_client()
        c = client.containers.get(container_id)
        logs = c.logs(tail=tail, follow=follow, since=since, until=until, timestamps=True)
        if isinstance(logs, bytes):
            logs = logs.decode("utf-8", "replace")
        return {"logs": logs, "timestamp": time.time()}
    except Exception as e:
        if "NotFound" in type(e).__name__ or "404" in str(e):
            raise DockerError(f"Container {container_id} not found")
        raise DockerError(f"Docker API error: {e}")


def _get_logs_cli(container_id: str, tail: int, follow: bool, since: str, until: str) -> dict:
    args = ["logs", "--tail", str(tail), "--timestamps"]
    if follow:
        args.append("-f")
    if since:
        args.extend(["--since", since])
    if until:
        args.extend(["--until", until])
    args.append(container_id)
    
    r = _run_docker_cli(args)
    if r.returncode != 0:
        raise DockerError(f"docker logs failed: {r.stderr}")
    
    return {"logs": r.stdout, "timestamp": time.time()}


def exec_in_container(container_id: str, cmd: list[str], detach: bool = False, tty: bool = False, user: str = "") -> dict:
    """Execute a command in a running container."""
    if DOCKER_SDK_AVAILABLE:
        return _exec_sdk(container_id, cmd, detach, tty, user)
    return _exec_cli(container_id, cmd, detach, tty, user)


def _exec_sdk(container_id: str, cmd: list[str], detach: bool, tty: bool, user: str) -> dict:
    try:
        client = _get_client()
        c = client.containers.get(container_id)
        exec_id = c.client.api.exec_create(
            c.id,
            cmd,
            detach=detach,
            tty=tty,
            user=user,
        )["Id"]
        if detach:
            c.client.api.exec_start(exec_id, detach=True)
            return {"ok": True, "exec_id": exec_id, "detach": True}
        output = c.client.api.exec_start(exec_id, detach=False, tty=tty)
        inspect = c.client.api.exec_inspect(exec_id)
        exit_code = inspect.get("ExitCode", 0)
        if isinstance(output, bytes):
            output = output.decode("utf-8", "replace")
        return {"output": output, "exit_code": exit_code, "detach": False}
    except Exception as e:
        if "NotFound" in type(e).__name__ or "404" in str(e):
            raise DockerError(f"Container {container_id} not found")
        raise DockerError(f"Docker API error: {e}")


def _exec_cli(container_id: str, cmd: list[str], detach: bool, tty: bool, user: str) -> dict:
    args = ["exec"]
    if detach:
        args.append("-d")
    if tty:
        args.append("-t")
    if user:
        args.extend(["-u", user])
    args.append(container_id)
    args.extend(cmd)
    
    r = _run_docker_cli(args)
    if r.returncode != 0:
        raise DockerError(f"docker exec failed: {r.stderr}")
    
    return {"output": r.stdout, "exit_code": r.returncode, "detach": detach}


def get_container_details(container_id: str) -> dict:
    """Get comprehensive container details for the detail drawer."""
    if DOCKER_SDK_AVAILABLE:
        return _get_details_sdk(container_id)
    return _get_details_cli(container_id)


def _get_details_sdk(container_id: str) -> dict:
    try:
        client = _get_client()
        c = client.containers.get(container_id)
        attrs = c.attrs
        
        # Build comprehensive details
        state = attrs.get("State", {})
        config = attrs.get("Config", {})
        host_config = attrs.get("HostConfig", {})
        network_settings = attrs.get("NetworkSettings", {})
        mounts = attrs.get("Mounts", [])
        
        # Parse mounts
        mount_list = []
        for m in mounts:
            mount_list.append({
                "type": m.get("Type", ""),
                "source": m.get("Source", ""),
                "destination": m.get("Destination", ""),
                "mode": m.get("Mode", ""),
                "rw": m.get("RW", False),
                "propagation": m.get("Propagation", ""),
            })
        
        # Parse networks
        networks = {}
        for name, net in network_settings.get("Networks", {}).items():
            networks[name] = {
                "ip": net.get("IPAddress", ""),
                "gateway": net.get("Gateway", ""),
                "mac": net.get("MacAddress", ""),
            }
        
        # Parse ports
        ports = _parse_ports(network_settings.get("Ports", {}))
        
        # Health check
        health = state.get("Health", {})
        health_status = health.get("Status", "none")
        health_log = health.get("Log", [])[-5:] if health.get("Log") else []
        
        return {
            "id": c.short_id,
            "name": c.name,
            "image": config.get("Image", ""),
            "status": c.status,
            "state": state.get("Status", ""),
            "created": attrs.get("Created", "")[:19].replace("T", " "),
            "started_at": state.get("StartedAt", "")[:19].replace("T", " "),
            "finished_at": state.get("FinishedAt", "")[:19].replace("T", " "),
            "exit_code": state.get("ExitCode", 0),
            "restart_policy": host_config.get("RestartPolicy", {}).get("Name", "no"),
            "restart_count": host_config.get("RestartPolicy", {}).get("MaximumRetryCount", 0),
            "ports": ports,
            "labels": config.get("Labels", {}) or {},
            "env": config.get("Env", []),
            "cmd": config.get("Cmd", []),
            "entrypoint": config.get("Entrypoint", []),
            "working_dir": config.get("WorkingDir", ""),
            "user": config.get("User", ""),
            "networks": networks,
            "mounts": mount_list,
            "health": {
                "status": health_status,
                "log": health_log,
            },
            "resources": {
                "cpus": host_config.get("NanoCpus", 0) / 1e9 if host_config.get("NanoCpus") else None,
                "memory_limit": host_config.get("Memory", 0),
                "memory_swap_limit": host_config.get("MemorySwap", 0),
                "cpuset_cpus": host_config.get("CpusetCpus", ""),
                "cpu_shares": host_config.get("CpuShares", 0),
                "blkio_weight": host_config.get("BlkioWeight", 0),
                "oom_score_adj": host_config.get("OomScoreAdj", 0),
                "oom_kill_disable": host_config.get("OomKillDisable", False),
            },
            "hostname": config.get("Hostname", ""),
            "domainname": config.get("Domainname", ""),
        }
    except Exception as e:
        if "NotFound" in type(e).__name__ or "404" in str(e):
            raise DockerError(f"Container {container_id} not found")
        raise DockerError(f"Docker API error: {e}")


def _get_details_cli(container_id: str) -> dict:
    r = _run_docker_cli(["inspect", container_id])
    if r.returncode != 0:
        raise DockerError(f"docker inspect failed: {r.stderr}")
    try:
        data = json.loads(r.stdout)
        if not data:
            raise DockerError(f"Container {container_id} not found")
        attrs = data[0]
        
        state = attrs.get("State", {})
        config = attrs.get("Config", {})
        host_config = attrs.get("HostConfig", {})
        network_settings = attrs.get("NetworkSettings", {})
        mounts = attrs.get("Mounts", [])
        
        mount_list = []
        for m in mounts:
            mount_list.append({
                "type": m.get("Type", ""),
                "source": m.get("Source", ""),
                "destination": m.get("Destination", ""),
                "mode": m.get("Mode", ""),
                "rw": m.get("RW", False),
            })
        
        networks = {}
        for name, net in network_settings.get("Networks", {}).items():
            networks[name] = {
                "ip": net.get("IPAddress", ""),
                "gateway": net.get("Gateway", ""),
                "mac": net.get("MacAddress", ""),
            }
        
        ports = _parse_ports(network_settings.get("Ports", {}))
        
        health = state.get("Health", {})
        health_status = health.get("Status", "none")
        health_log = health.get("Log", [])[-5:] if health.get("Log") else []
        
        return {
            "id": attrs.get("Id", "")[:12],
            "name": attrs.get("Name", "").lstrip("/"),
            "image": config.get("Image", ""),
            "status": state.get("Status", ""),
            "state": state.get("Status", ""),
            "created": attrs.get("Created", "")[:19].replace("T", " "),
            "started_at": state.get("StartedAt", "")[:19].replace("T", " "),
            "finished_at": state.get("FinishedAt", "")[:19].replace("T", " "),
            "exit_code": state.get("ExitCode", 0),
            "restart_policy": host_config.get("RestartPolicy", {}).get("Name", "no"),
            "restart_count": host_config.get("RestartPolicy", {}).get("MaximumRetryCount", 0),
            "ports": ports,
            "labels": config.get("Labels", {}) or {},
            "env": config.get("Env", []),
            "cmd": config.get("Cmd", []),
            "entrypoint": config.get("Entrypoint", []),
            "working_dir": config.get("WorkingDir", ""),
            "user": config.get("User", ""),
            "networks": networks,
            "mounts": mount_list,
            "health": {
                "status": health_status,
                "log": health_log,
            },
            "resources": {
                "cpus": host_config.get("NanoCpus", 0) / 1e9 if host_config.get("NanoCpus") else None,
                "memory_limit": host_config.get("Memory", 0),
                "memory_swap_limit": host_config.get("MemorySwap", 0),
                "cpuset_cpus": host_config.get("CpusetCpus", ""),
                "cpu_shares": host_config.get("CpuShares", 0),
                "blkio_weight": host_config.get("BlkioWeight", 0),
                "oom_score_adj": host_config.get("OomScoreAdj", 0),
                "oom_kill_disable": host_config.get("OomKillDisable", False),
            },
            "hostname": config.get("Hostname", ""),
            "domainname": config.get("Domainname", ""),
        }
    except json.JSONDecodeError:
        raise DockerError("Failed to parse docker inspect output")


# --- Images ---

def list_images() -> list[ImageInfo]:
    """List all images."""
    if DOCKER_SDK_AVAILABLE:
        return _list_images_sdk()
    return _list_images_cli()


def _list_images_sdk() -> list[ImageInfo]:
    try:
        client = _get_client()
        images = client.images.list()
        result = []
        for img in images:
            attrs = img.attrs
            for tag in attrs.get("RepoTags", ["<none>:<none>"]):
                result.append(ImageInfo(
                    id=img.short_id,
                    repo_tags=[tag],
                    size_mb=round(attrs.get("Size", 0) / 1024 / 1024, 1),
                    created=attrs.get("Created", "")[:19].replace("T", " "),
                ))
        return result
    except Exception as e:
        raise DockerError(f"Failed to list images: {e}")


def _list_images_cli() -> list[ImageInfo]:
    fmt = "{{.ID}}\t{{.Repository}}\t{{.Tag}}\t{{.Size}}\t{{.CreatedAt}}"
    r = _run_docker_cli(["images", "--format", fmt])
    if r.returncode != 0:
        raise DockerError(f"docker images failed: {r.stderr}")
    
    result = []
    for line in r.stdout.strip().split("\n"):
        if not line:
            continue
        parts = line.split("\t")
        if len(parts) < 5:
            continue
        size = _parse_size(parts[3].strip())
        result.append(ImageInfo(
            id=parts[0][:12],
            repo_tags=[f"{parts[1]}:{parts[2]}"],
            size_mb=round(size / 1024 / 1024, 1),
            created=parts[4],
        ))
    return result


def pull_image(image: str) -> dict:
    """Pull an image."""
    if DOCKER_SDK_AVAILABLE:
        return _pull_image_sdk(image)
    return _pull_image_cli(image)


def _pull_image_sdk(image: str) -> dict:
    try:
        client = _get_client()
        client.images.pull(image)
        return {"ok": True, "image": image}
    except Exception as e:
        raise DockerError(f"Docker pull failed: {e}")


def _pull_image_cli(image: str) -> dict:
    r = _run_docker_cli(["pull", image])
    if r.returncode != 0:
        raise DockerError(f"docker pull failed: {r.stderr}")
    return {"ok": True, "image": image}


def remove_image(image_id: str, force: bool = False) -> dict:
    """Remove an image."""
    if DOCKER_SDK_AVAILABLE:
        return _remove_image_sdk(image_id, force)
    return _remove_image_cli(image_id, force)


def _remove_image_sdk(image_id: str, force: bool) -> dict:
    try:
        client = _get_client()
        client.images.remove(image_id, force=force)
        return {"ok": True, "image": image_id}
    except Exception as e:
        if "NotFound" in type(e).__name__ or "404" in str(e):
            raise DockerError(f"Image {image_id} not found")
        raise DockerError(f"Docker API error: {e}")


def _remove_image_cli(image_id: str, force: bool) -> dict:
    args = ["rmi"]
    if force:
        args.append("-f")
    args.append(image_id)
    r = _run_docker_cli(args)
    if r.returncode != 0:
        raise DockerError(f"docker rmi failed: {r.stderr}")
    return {"ok": True, "image": image_id}


def prune_images(filters: dict = None) -> dict:
    """Prune unused images."""
    if DOCKER_SDK_AVAILABLE:
        return _prune_images_sdk(filters)
    return _prune_images_cli(filters)


def _prune_images_sdk(filters: dict) -> dict:
    client = _get_client()
    try:
        result = client.images.prune(filters=filters or {})
        return {"ok": True, "deleted": result.get("ImagesDeleted", []), "space_reclaimed": result.get("SpaceReclaimed", 0)}
    except _load_sdk().errors.APIError as e:
        raise DockerError(f"Docker API error: {e}")


def _prune_images_cli(filters: dict) -> dict:
    args = ["image", "prune", "-f"]
    if filters:
        for k, v in filters.items():
            args.extend(["--filter", f"{k}={v}"])
    r = _run_docker_cli(args)
    if r.returncode != 0:
        raise DockerError(f"docker image prune failed: {r.stderr}")
    return {"ok": True, "output": r.stdout}


# --- Networks ---

def list_networks() -> list[NetworkInfo]:
    """List all networks."""
    if DOCKER_SDK_AVAILABLE:
        return _list_networks_sdk()
    return _list_networks_cli()


def _list_networks_sdk() -> list[NetworkInfo]:
    try:
        client = _get_client()
        networks = client.networks.list()
        result = []
        for n in networks:
            attrs = n.attrs
            containers = list(attrs.get("Containers", {}).keys())
            result.append(NetworkInfo(
                id=n.short_id,
                name=n.name,
                driver=attrs.get("Driver", ""),
                scope=attrs.get("Scope", ""),
                containers=containers,
            ))
        return result
    except Exception as e:
        raise DockerError(f"Failed to list networks: {e}")


def _list_networks_cli() -> list[NetworkInfo]:
    fmt = "{{.ID}}\t{{.Name}}\t{{.Driver}}\t{{.Scope}}"
    r = _run_docker_cli(["network", "ls", "--format", fmt])
    if r.returncode != 0:
        raise DockerError(f"docker network ls failed: {r.stderr}")
    
    result = []
    for line in r.stdout.strip().split("\n"):
        if not line:
            continue
        parts = line.split("\t")
        if len(parts) < 4:
            continue
        result.append(NetworkInfo(
            id=parts[0][:12],
            name=parts[1],
            driver=parts[2],
            scope=parts[3],
            containers=[],
        ))
    return result


def create_network(name: str, driver: str = "bridge", options: dict = None) -> dict:
    """Create a network."""
    if DOCKER_SDK_AVAILABLE:
        return _create_network_sdk(name, driver, options)
    return _create_network_cli(name, driver, options)


def _create_network_sdk(name: str, driver: str, options: dict) -> dict:
    try:
        client = _get_client()
        network = client.networks.create(name, driver=driver, options=options or {})
        return {"ok": True, "id": network.short_id, "name": name}
    except Exception as e:
        raise DockerError(f"Docker create network failed: {e}")


def _create_network_cli(name: str, driver: str, options: dict) -> dict:
    args = ["network", "create", "--driver", driver, name]
    if options:
        for k, v in options.items():
            args.extend(["-o", f"{k}={v}"])
    r = _run_docker_cli(args)
    if r.returncode != 0:
        raise DockerError(f"docker network create failed: {r.stderr}")
    return {"ok": True, "id": r.stdout.strip()[:12], "name": name}


def remove_network(network_id: str) -> dict:
    """Remove a network."""
    if DOCKER_SDK_AVAILABLE:
        return _remove_network_sdk(network_id)
    return _remove_network_cli(network_id)


def _remove_network_sdk(network_id: str) -> dict:
    try:
        client = _get_client()
        network = client.networks.get(network_id)
        network.remove()
        return {"ok": True, "network": network_id}
    except Exception as e:
        if "NotFound" in type(e).__name__ or "404" in str(e):
            raise DockerError(f"Network {network_id} not found")
        raise DockerError(f"Docker API error: {e}")


def _remove_network_cli(network_id: str) -> dict:
    r = _run_docker_cli(["network", "rm", network_id])
    if r.returncode != 0:
        raise DockerError(f"docker network rm failed: {r.stderr}")
    return {"ok": True, "network": network_id}


def connect_network(network_id: str, container_id: str, ip: str = "") -> dict:
    """Connect container to network."""
    if DOCKER_SDK_AVAILABLE:
        return _connect_network_sdk(network_id, container_id, ip)
    return _connect_network_cli(network_id, container_id, ip)


def _connect_network_sdk(network_id: str, container_id: str, ip: str) -> dict:
    try:
        client = _get_client()
        network = client.networks.get(network_id)
        container = client.containers.get(container_id)
        network.connect(container, ipv4_address=ip if ip else None)
        return {"ok": True, "network": network_id, "container": container_id}
    except Exception as e:
        if "NotFound" in type(e).__name__ or "404" in str(e):
            raise DockerError(str(e))
        raise DockerError(f"Docker API error: {e}")


def _connect_network_cli(network_id: str, container_id: str, ip: str) -> dict:
    args = ["network", "connect"]
    if ip:
        args.extend(["--ip", ip])
    args.extend([network_id, container_id])
    r = _run_docker_cli(args)
    if r.returncode != 0:
        raise DockerError(f"docker network connect failed: {r.stderr}")
    return {"ok": True, "network": network_id, "container": container_id}


def disconnect_network(network_id: str, container_id: str, force: bool = False) -> dict:
    """Disconnect container from network."""
    if DOCKER_SDK_AVAILABLE:
        return _disconnect_network_sdk(network_id, container_id, force)
    return _disconnect_network_cli(network_id, container_id, force)


def _disconnect_network_sdk(network_id: str, container_id: str, force: bool) -> dict:
    try:
        client = _get_client()
        network = client.networks.get(network_id)
        container = client.containers.get(container_id)
        network.disconnect(container, force=force)
        return {"ok": True, "network": network_id, "container": container_id}
    except Exception as e:
        if "NotFound" in type(e).__name__ or "404" in str(e):
            raise DockerError(str(e))
        raise DockerError(f"Docker API error: {e}")


def _disconnect_network_cli(network_id: str, container_id: str, force: bool) -> dict:
    args = ["network", "disconnect"]
    if force:
        args.append("-f")
    args.extend([network_id, container_id])
    r = _run_docker_cli(args)
    if r.returncode != 0:
        raise DockerError(f"docker network disconnect failed: {r.stderr}")
    return {"ok": True, "network": network_id, "container": container_id}


# --- Volumes ---

def list_volumes() -> list[VolumeInfo]:
    """List all volumes."""
    if DOCKER_SDK_AVAILABLE:
        return _list_volumes_sdk()
    return _list_volumes_cli()


def _list_volumes_sdk() -> list[VolumeInfo]:
    try:
        client = _get_client()
        volumes = client.volumes.list()
        result = []
        for v in volumes:
            attrs = v.attrs
            # Try to get size via docker system df -v or inspect
            size = 0
            try:
                inspect = client.api.inspect_volume(v.name)
                if "UsageData" in inspect and "Size" in inspect["UsageData"]:
                    size = inspect["UsageData"]["Size"]
            except:
                pass
            result.append(VolumeInfo(
                name=v.name,
                driver=attrs.get("Driver", ""),
                mountpoint=attrs.get("Mountpoint", ""),
                size_mb=round(size / 1024 / 1024, 1),
            ))
        return result
    except Exception as e:
        raise DockerError(f"Failed to list volumes: {e}")


def _list_volumes_cli() -> list[VolumeInfo]:
    fmt = "{{.Name}}\t{{.Driver}}\t{{.Mountpoint}}"
    r = _run_docker_cli(["volume", "ls", "--format", fmt])
    if r.returncode != 0:
        raise DockerError(f"docker volume ls failed: {r.stderr}")
    
    result = []
    for line in r.stdout.strip().split("\n"):
        if not line:
            continue
        parts = line.split("\t")
        if len(parts) < 3:
            continue
        result.append(VolumeInfo(
            name=parts[0],
            driver=parts[1],
            mountpoint=parts[2],
            size_mb=0,
        ))
    return result


def create_volume(name: str, driver: str = "local", options: dict = None) -> dict:
    """Create a volume."""
    if DOCKER_SDK_AVAILABLE:
        return _create_volume_sdk(name, driver, options)
    return _create_volume_cli(name, driver, options)


def _create_volume_sdk(name: str, driver: str, options: dict) -> dict:
    try:
        client = _get_client()
        volume = client.volumes.create(name, driver=driver, driver_opts=options or {})
        return {"ok": True, "name": name}
    except Exception as e:
        raise DockerError(f"Docker create volume failed: {e}")


def _create_volume_cli(name: str, driver: str, options: dict) -> dict:
    args = ["volume", "create", "--driver", driver, name]
    if options:
        for k, v in options.items():
            args.extend(["-o", f"{k}={v}"])
    r = _run_docker_cli(args)
    if r.returncode != 0:
        raise DockerError(f"docker volume create failed: {r.stderr}")
    return {"ok": True, "name": name}


def remove_volume(volume_name: str, force: bool = False) -> dict:
    """Remove a volume."""
    if DOCKER_SDK_AVAILABLE:
        return _remove_volume_sdk(volume_name, force)
    return _remove_volume_cli(volume_name, force)


def _remove_volume_sdk(volume_name: str, force: bool) -> dict:
    try:
        client = _get_client()
        volume = client.volumes.get(volume_name)
        volume.remove(force=force)
        return {"ok": True, "volume": volume_name}
    except Exception as e:
        if "NotFound" in type(e).__name__ or "404" in str(e):
            raise DockerError(f"Volume {volume_name} not found")
        raise DockerError(f"Docker API error: {e}")


def _remove_volume_cli(volume_name: str, force: bool) -> dict:
    args = ["volume", "rm"]
    if force:
        args.append("-f")
    args.append(volume_name)
    r = _run_docker_cli(args)
    if r.returncode != 0:
        raise DockerError(f"docker volume rm failed: {r.stderr}")
    return {"ok": True, "volume": volume_name}


# --- System ---

def system_df() -> dict:
    """Get disk usage."""
    if DOCKER_SDK_AVAILABLE:
        return _system_df_sdk()
    return _system_df_cli()


def _system_df_sdk() -> dict:
    try:
        df = _get_client().df()
    except Exception as e:
        raise DockerError(f"Docker system df failed: {e}")
    images = df.get("Images") or []
    containers = df.get("Containers") or []
    volumes = df.get("Volumes") or []
    cache = df.get("BuildCache") or []
    return {
        "images_size": df.get("LayersSize") or sum(i.get("Size", 0) for i in images),
        "containers_size": sum(c.get("SizeRw", 0) or 0 for c in containers),
        "volumes_size": sum(((v.get("UsageData") or {}).get("Size", 0) or 0) for v in volumes),
        "build_cache_size": sum(b.get("Size", 0) or 0 for b in cache),
        "images": len(images), "containers": len(containers),
        "volumes": len(volumes), "build_cache": len(cache),
    }


def _system_df_cli() -> dict:
    r = _run_docker_cli(["system", "df"])
    if r.returncode != 0:
        raise DockerError(f"docker system df failed: {r.stderr}")
    return {"raw": r.stdout, "images_size": 0, "containers_size": 0, "volumes_size": 0, "build_cache_size": 0}


def system_prune(containers: bool = True, images: bool = True, volumes: bool = False, networks: bool = True, builder: bool = True) -> dict:
    """Prune unused resources."""
    if DOCKER_SDK_AVAILABLE:
        return _system_prune_sdk(containers, images, volumes, networks, builder)
    return _system_prune_cli(containers, images, volumes, networks, builder)


def _system_prune_sdk(containers: bool, images: bool, volumes: bool, networks: bool, builder: bool) -> dict:
    try:
        client = _get_client()
        reclaimed = 0
        out: dict = {"ok": True, "containers_deleted": [], "images_deleted": []}
        if containers:
            r = client.containers.prune()
            out["containers_deleted"] = r.get("ContainersDeleted") or []
            reclaimed += r.get("SpaceReclaimed", 0) or 0
        if images:
            r = client.images.prune(filters={"dangling": False})
            out["images_deleted"] = r.get("ImagesDeleted") or []
            reclaimed += r.get("SpaceReclaimed", 0) or 0
        if networks:
            client.networks.prune()
        if volumes:
            r = client.volumes.prune()
            reclaimed += r.get("SpaceReclaimed", 0) or 0
        if builder:
            r = client.api.prune_builds()
            reclaimed += r.get("SpaceReclaimed", 0) or 0
        out["space_reclaimed"] = reclaimed
        return out
    except Exception as e:
        raise DockerError(f"Docker system prune failed: {e}")


def _system_prune_cli(containers: bool, images: bool, volumes: bool, networks: bool, builder: bool) -> dict:
    args = ["system", "prune", "-f"]
    if images:
        args.append("-a")
    if volumes:
        args.append("--volumes")
    r = _run_docker_cli(args)
    if r.returncode != 0:
        raise DockerError(f"docker system prune failed: {r.stderr}")
    return {"ok": True, "output": r.stdout}


def available() -> bool:
    """Check if Docker is available."""
    if DOCKER_SDK_AVAILABLE:
        try:
            client = _get_client()
            client.ping()
            return True
        except Exception:
            return False
    r = _run_docker_cli(["version"])
    return r.returncode == 0