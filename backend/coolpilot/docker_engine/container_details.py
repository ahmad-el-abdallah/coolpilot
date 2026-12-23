"""Everything the detail drawer shows about one container."""
from __future__ import annotations

import json

from . import connection
from .connection import DockerError
from .containers import parse_ports


def get_container_details(container_id: str) -> dict:
    """Get comprehensive container details for the detail drawer."""
    if connection.DOCKER_SDK_AVAILABLE:
        return _get_details_sdk(container_id)
    return _get_details_cli(container_id)


def _get_details_sdk(container_id: str) -> dict:
    try:
        client = connection.get_client()
        c = client.containers.get(container_id)
        details = _describe(c.attrs)
        for mount, raw in zip(details["mounts"], c.attrs.get("Mounts", [])):
            mount["propagation"] = raw.get("Propagation", "")
        return {**details, "id": c.short_id, "name": c.name, "status": c.status}
    except Exception as e:
        raise connection.api_error(e, f"Container {container_id}")


def _get_details_cli(container_id: str) -> dict:
    r = connection.run_docker_cli(["inspect", container_id])
    if r.returncode != 0:
        raise DockerError(f"docker inspect failed: {r.stderr}")
    try:
        data = json.loads(r.stdout)
    except json.JSONDecodeError:
        raise DockerError("Failed to parse docker inspect output")
    if not data:
        raise DockerError(f"Container {container_id} not found")
    attrs = data[0]
    return {
        **_describe(attrs),
        "id": attrs.get("Id", "")[:12],
        "name": attrs.get("Name", "").lstrip("/"),
        "status": attrs.get("State", {}).get("Status", ""),
    }


def _describe(attrs: dict) -> dict:
    """The parts of `docker inspect` that read the same through the SDK and the CLI."""
    state = attrs.get("State", {})
    config = attrs.get("Config", {})
    host_config = attrs.get("HostConfig", {})
    network_settings = attrs.get("NetworkSettings", {})
    health = state.get("Health", {})
    return {
        "image": config.get("Image", ""),
        "state": state.get("Status", ""),
        "created": attrs.get("Created", "")[:19].replace("T", " "),
        "started_at": state.get("StartedAt", "")[:19].replace("T", " "),
        "finished_at": state.get("FinishedAt", "")[:19].replace("T", " "),
        "exit_code": state.get("ExitCode", 0),
        "restart_policy": host_config.get("RestartPolicy", {}).get("Name", "no"),
        "restart_count": host_config.get("RestartPolicy", {}).get("MaximumRetryCount", 0),
        "ports": parse_ports(network_settings.get("Ports", {})),
        "labels": config.get("Labels", {}) or {},
        "env": config.get("Env", []),
        "cmd": config.get("Cmd", []),
        "entrypoint": config.get("Entrypoint", []),
        "working_dir": config.get("WorkingDir", ""),
        "user": config.get("User", ""),
        "networks": {
            name: {"ip": net.get("IPAddress", ""), "gateway": net.get("Gateway", ""), "mac": net.get("MacAddress", "")}
            for name, net in network_settings.get("Networks", {}).items()
        },
        "mounts": [
            {
                "type": m.get("Type", ""),
                "source": m.get("Source", ""),
                "destination": m.get("Destination", ""),
                "mode": m.get("Mode", ""),
                "rw": m.get("RW", False),
            }
            for m in attrs.get("Mounts", [])
        ],
        "health": {
            "status": health.get("Status", "none"),
            "log": health.get("Log", [])[-5:] if health.get("Log") else [],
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
