"""Disk space Docker uses, and cleaning it up."""
from __future__ import annotations

from . import connection
from .connection import DockerError


def system_df() -> dict:
    """Get disk usage."""
    if connection.DOCKER_SDK_AVAILABLE:
        return _system_df_sdk()
    return _system_df_cli()


def _system_df_sdk() -> dict:
    try:
        df = connection.get_client().df()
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
    r = connection.run_docker_cli(["system", "df"])
    if r.returncode != 0:
        raise DockerError(f"docker system df failed: {r.stderr}")
    return {"raw": r.stdout, "images_size": 0, "containers_size": 0, "volumes_size": 0, "build_cache_size": 0}


def system_prune(containers: bool = True, images: bool = True, volumes: bool = False, networks: bool = True, builder: bool = True) -> dict:
    """Prune unused resources."""
    if connection.DOCKER_SDK_AVAILABLE:
        return _system_prune_sdk(containers, images, volumes, networks, builder)
    return _system_prune_cli(containers, images, volumes, networks, builder)


def _system_prune_sdk(containers: bool, images: bool, volumes: bool, networks: bool, builder: bool) -> dict:
    try:
        client = connection.get_client()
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
    r = connection.run_docker_cli(args)
    if r.returncode != 0:
        raise DockerError(f"docker system prune failed: {r.stderr}")
    return {"ok": True, "output": r.stdout}
