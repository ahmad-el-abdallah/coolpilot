"""Containers: list, inspect, start/stop, limits, logs and commands run inside them."""
from __future__ import annotations

import json
import time
from dataclasses import dataclass, asdict
from typing import Optional

from . import connection
from .connection import DockerError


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


def parse_ports(ports: dict) -> list[str]:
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
    if connection.DOCKER_SDK_AVAILABLE:
        return _list_containers_sdk(all)
    return _list_containers_cli(all)


def _list_containers_sdk(all: bool) -> list[ContainerInfo]:
    try:
        client = connection.get_client()
        containers = client.containers.list(all=all)
        result = []
        for c in containers:
            attrs = c.attrs
            state = attrs.get("State", {})
            host_config = attrs.get("HostConfig", {})
            restart_policy = host_config.get("RestartPolicy", {}).get("Name", "no")
            ports = parse_ports(attrs.get("NetworkSettings", {}).get("Ports", {}))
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
    r = connection.run_docker_cli(args)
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


def inspect_container(container_id: str) -> dict:
    """Get detailed container info."""
    if connection.DOCKER_SDK_AVAILABLE:
        return _inspect_sdk(container_id)
    return _inspect_cli(container_id)


def _inspect_sdk(container_id: str) -> dict:
    try:
        client = connection.get_client()
        c = client.containers.get(container_id)
        return c.attrs
    except Exception as e:
        raise connection.api_error(e, f"Container {container_id}")


def _inspect_cli(container_id: str) -> dict:
    r = connection.run_docker_cli(["inspect", container_id])
    if r.returncode != 0:
        raise DockerError(f"docker inspect failed: {r.stderr}")
    try:
        data = json.loads(r.stdout)
        return data[0] if data else {}
    except json.JSONDecodeError:
        raise DockerError("Failed to parse docker inspect output")


def _container_action(container_id: str, action: str, **kwargs) -> dict:
    if connection.DOCKER_SDK_AVAILABLE:
        return _action_sdk(container_id, action, **kwargs)
    return _action_cli(container_id, action, **kwargs)


def _action_sdk(container_id: str, action: str, **kwargs) -> dict:
    try:
        client = connection.get_client()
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
        raise connection.api_error(e, f"Container {container_id}")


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
    r = connection.run_docker_cli(args)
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

    if connection.DOCKER_SDK_AVAILABLE:
        return _set_restart_policy_sdk(container_id, policy)
    return _set_restart_policy_cli(container_id, policy)


def _set_restart_policy_sdk(container_id: str, policy: str) -> dict:
    try:
        client = connection.get_client()
        c = client.containers.get(container_id)
        c.update(restart_policy={"Name": policy})
        return {"ok": True, "container": c.short_id, "restart_policy": policy}
    except Exception as e:
        raise connection.api_error(e, f"Container {container_id}")


def _set_restart_policy_cli(container_id: str, policy: str) -> dict:
    r = connection.run_docker_cli(["update", "--restart", policy, container_id])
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
    if connection.DOCKER_SDK_AVAILABLE:
        return _update_container_sdk(container_id, **kwargs)
    return _update_container_cli(container_id, **kwargs)


def _update_container_sdk(container_id: str, **kwargs) -> dict:
    try:
        client = connection.get_client()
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
        raise connection.api_error(e, f"Container {container_id}")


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

    r = connection.run_docker_cli(args)
    if r.returncode != 0:
        raise DockerError(f"docker update failed: {r.stderr}")

    return {"ok": True, "container": container_id[:12], "updated": updated}


def get_container_logs(container_id: str, tail: int = 100, follow: bool = False, since: str = "", until: str = "") -> dict:
    """Get container logs."""
    if connection.DOCKER_SDK_AVAILABLE:
        return _get_logs_sdk(container_id, tail, follow, since, until)
    return _get_logs_cli(container_id, tail, follow, since, until)


def _get_logs_sdk(container_id: str, tail: int, follow: bool, since: str, until: str) -> dict:
    try:
        client = connection.get_client()
        c = client.containers.get(container_id)
        logs = c.logs(tail=tail, follow=follow, since=since, until=until, timestamps=True)
        if isinstance(logs, bytes):
            logs = logs.decode("utf-8", "replace")
        return {"logs": logs, "timestamp": time.time()}
    except Exception as e:
        raise connection.api_error(e, f"Container {container_id}")


def _get_logs_cli(container_id: str, tail: int, follow: bool, since: str, until: str) -> dict:
    args = ["logs", "--tail", str(tail), "--timestamps"]
    if follow:
        args.append("-f")
    if since:
        args.extend(["--since", since])
    if until:
        args.extend(["--until", until])
    args.append(container_id)

    r = connection.run_docker_cli(args)
    if r.returncode != 0:
        raise DockerError(f"docker logs failed: {r.stderr}")

    return {"logs": r.stdout, "timestamp": time.time()}


def exec_in_container(container_id: str, cmd: list[str], detach: bool = False, tty: bool = False, user: str = "") -> dict:
    """Execute a command in a running container."""
    if connection.DOCKER_SDK_AVAILABLE:
        return _exec_sdk(container_id, cmd, detach, tty, user)
    return _exec_cli(container_id, cmd, detach, tty, user)


def _exec_sdk(container_id: str, cmd: list[str], detach: bool, tty: bool, user: str) -> dict:
    try:
        client = connection.get_client()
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
        raise connection.api_error(e, f"Container {container_id}")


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

    r = connection.run_docker_cli(args)
    if r.returncode != 0:
        raise DockerError(f"docker exec failed: {r.stderr}")

    return {"output": r.stdout, "exit_code": r.returncode, "detach": detach}
