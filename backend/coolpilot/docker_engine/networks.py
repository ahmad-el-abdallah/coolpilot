"""Docker networks: list, create, remove, connect and disconnect containers."""
from __future__ import annotations

from dataclasses import dataclass, asdict

from . import connection
from .connection import DockerError


@dataclass
class NetworkInfo:
    id: str
    name: str
    driver: str
    scope: str
    containers: list[str]

    def to_dict(self) -> dict:
        return asdict(self)


def list_networks() -> list[NetworkInfo]:
    """List all networks."""
    if connection.DOCKER_SDK_AVAILABLE:
        return _list_networks_sdk()
    return _list_networks_cli()


def _list_networks_sdk() -> list[NetworkInfo]:
    try:
        client = connection.get_client()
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
    r = connection.run_docker_cli(["network", "ls", "--format", fmt])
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
    if connection.DOCKER_SDK_AVAILABLE:
        return _create_network_sdk(name, driver, options)
    return _create_network_cli(name, driver, options)


def _create_network_sdk(name: str, driver: str, options: dict) -> dict:
    try:
        client = connection.get_client()
        network = client.networks.create(name, driver=driver, options=options or {})
        return {"ok": True, "id": network.short_id, "name": name}
    except Exception as e:
        raise DockerError(f"Docker create network failed: {e}")


def _create_network_cli(name: str, driver: str, options: dict) -> dict:
    args = ["network", "create", "--driver", driver, name]
    if options:
        for k, v in options.items():
            args.extend(["-o", f"{k}={v}"])
    r = connection.run_docker_cli(args)
    if r.returncode != 0:
        raise DockerError(f"docker network create failed: {r.stderr}")
    return {"ok": True, "id": r.stdout.strip()[:12], "name": name}


def remove_network(network_id: str) -> dict:
    """Remove a network."""
    if connection.DOCKER_SDK_AVAILABLE:
        return _remove_network_sdk(network_id)
    return _remove_network_cli(network_id)


def _remove_network_sdk(network_id: str) -> dict:
    try:
        client = connection.get_client()
        network = client.networks.get(network_id)
        network.remove()
        return {"ok": True, "network": network_id}
    except Exception as e:
        raise connection.api_error(e, f"Network {network_id}")


def _remove_network_cli(network_id: str) -> dict:
    r = connection.run_docker_cli(["network", "rm", network_id])
    if r.returncode != 0:
        raise DockerError(f"docker network rm failed: {r.stderr}")
    return {"ok": True, "network": network_id}


def connect_network(network_id: str, container_id: str, ip: str = "") -> dict:
    """Connect container to network."""
    if connection.DOCKER_SDK_AVAILABLE:
        return _connect_network_sdk(network_id, container_id, ip)
    return _connect_network_cli(network_id, container_id, ip)


def _connect_network_sdk(network_id: str, container_id: str, ip: str) -> dict:
    try:
        client = connection.get_client()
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
    r = connection.run_docker_cli(args)
    if r.returncode != 0:
        raise DockerError(f"docker network connect failed: {r.stderr}")
    return {"ok": True, "network": network_id, "container": container_id}


def disconnect_network(network_id: str, container_id: str, force: bool = False) -> dict:
    """Disconnect container from network."""
    if connection.DOCKER_SDK_AVAILABLE:
        return _disconnect_network_sdk(network_id, container_id, force)
    return _disconnect_network_cli(network_id, container_id, force)


def _disconnect_network_sdk(network_id: str, container_id: str, force: bool) -> dict:
    try:
        client = connection.get_client()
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
    r = connection.run_docker_cli(args)
    if r.returncode != 0:
        raise DockerError(f"docker network disconnect failed: {r.stderr}")
    return {"ok": True, "network": network_id, "container": container_id}
