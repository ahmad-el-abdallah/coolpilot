"""Docker volumes: list, create, remove."""
from __future__ import annotations

from dataclasses import dataclass, asdict

from . import connection
from .connection import DockerError


@dataclass
class VolumeInfo:
    name: str
    driver: str
    mountpoint: str
    size_mb: float

    def to_dict(self) -> dict:
        return asdict(self)


def list_volumes() -> list[VolumeInfo]:
    """List all volumes."""
    if connection.DOCKER_SDK_AVAILABLE:
        return _list_volumes_sdk()
    return _list_volumes_cli()


def _list_volumes_sdk() -> list[VolumeInfo]:
    try:
        client = connection.get_client()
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
    r = connection.run_docker_cli(["volume", "ls", "--format", fmt])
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
    if connection.DOCKER_SDK_AVAILABLE:
        return _create_volume_sdk(name, driver, options)
    return _create_volume_cli(name, driver, options)


def _create_volume_sdk(name: str, driver: str, options: dict) -> dict:
    try:
        client = connection.get_client()
        client.volumes.create(name, driver=driver, driver_opts=options or {})
        return {"ok": True, "name": name}
    except Exception as e:
        raise DockerError(f"Docker create volume failed: {e}")


def _create_volume_cli(name: str, driver: str, options: dict) -> dict:
    args = ["volume", "create", "--driver", driver, name]
    if options:
        for k, v in options.items():
            args.extend(["-o", f"{k}={v}"])
    r = connection.run_docker_cli(args)
    if r.returncode != 0:
        raise DockerError(f"docker volume create failed: {r.stderr}")
    return {"ok": True, "name": name}


def remove_volume(volume_name: str, force: bool = False) -> dict:
    """Remove a volume."""
    if connection.DOCKER_SDK_AVAILABLE:
        return _remove_volume_sdk(volume_name, force)
    return _remove_volume_cli(volume_name, force)


def _remove_volume_sdk(volume_name: str, force: bool) -> dict:
    try:
        client = connection.get_client()
        volume = client.volumes.get(volume_name)
        volume.remove(force=force)
        return {"ok": True, "volume": volume_name}
    except Exception as e:
        raise connection.api_error(e, f"Volume {volume_name}")


def _remove_volume_cli(volume_name: str, force: bool) -> dict:
    args = ["volume", "rm"]
    if force:
        args.append("-f")
    args.append(volume_name)
    r = connection.run_docker_cli(args)
    if r.returncode != 0:
        raise DockerError(f"docker volume rm failed: {r.stderr}")
    return {"ok": True, "volume": volume_name}
