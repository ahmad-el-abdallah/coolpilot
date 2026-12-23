"""Docker images: list, pull, remove, prune."""
from __future__ import annotations

from dataclasses import dataclass, asdict

from . import connection
from .connection import DockerError


@dataclass
class ImageInfo:
    id: str
    repo_tags: list[str]
    size_mb: float
    created: str

    def to_dict(self) -> dict:
        return asdict(self)


def list_images() -> list[ImageInfo]:
    """List all images."""
    if connection.DOCKER_SDK_AVAILABLE:
        return _list_images_sdk()
    return _list_images_cli()


def _list_images_sdk() -> list[ImageInfo]:
    try:
        client = connection.get_client()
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
    r = connection.run_docker_cli(["images", "--format", fmt])
    if r.returncode != 0:
        raise DockerError(f"docker images failed: {r.stderr}")

    result = []
    for line in r.stdout.strip().split("\n"):
        if not line:
            continue
        parts = line.split("\t")
        if len(parts) < 5:
            continue
        size = connection.parse_size(parts[3].strip())
        result.append(ImageInfo(
            id=parts[0][:12],
            repo_tags=[f"{parts[1]}:{parts[2]}"],
            size_mb=round(size / 1024 / 1024, 1),
            created=parts[4],
        ))
    return result


def pull_image(image: str) -> dict:
    """Pull an image."""
    if connection.DOCKER_SDK_AVAILABLE:
        return _pull_image_sdk(image)
    return _pull_image_cli(image)


def _pull_image_sdk(image: str) -> dict:
    try:
        client = connection.get_client()
        client.images.pull(image)
        return {"ok": True, "image": image}
    except Exception as e:
        raise DockerError(f"Docker pull failed: {e}")


def _pull_image_cli(image: str) -> dict:
    r = connection.run_docker_cli(["pull", image])
    if r.returncode != 0:
        raise DockerError(f"docker pull failed: {r.stderr}")
    return {"ok": True, "image": image}


def remove_image(image_id: str, force: bool = False) -> dict:
    """Remove an image."""
    if connection.DOCKER_SDK_AVAILABLE:
        return _remove_image_sdk(image_id, force)
    return _remove_image_cli(image_id, force)


def _remove_image_sdk(image_id: str, force: bool) -> dict:
    try:
        client = connection.get_client()
        client.images.remove(image_id, force=force)
        return {"ok": True, "image": image_id}
    except Exception as e:
        raise connection.api_error(e, f"Image {image_id}")


def _remove_image_cli(image_id: str, force: bool) -> dict:
    args = ["rmi"]
    if force:
        args.append("-f")
    args.append(image_id)
    r = connection.run_docker_cli(args)
    if r.returncode != 0:
        raise DockerError(f"docker rmi failed: {r.stderr}")
    return {"ok": True, "image": image_id}


def prune_images(filters: dict = None) -> dict:
    """Prune unused images."""
    if connection.DOCKER_SDK_AVAILABLE:
        return _prune_images_sdk(filters)
    return _prune_images_cli(filters)


def _prune_images_sdk(filters: dict) -> dict:
    client = connection.get_client()
    try:
        result = client.images.prune(filters=filters or {})
        return {"ok": True, "deleted": result.get("ImagesDeleted", []), "space_reclaimed": result.get("SpaceReclaimed", 0)}
    except connection.load_sdk().errors.APIError as e:
        raise DockerError(f"Docker API error: {e}")


def _prune_images_cli(filters: dict) -> dict:
    args = ["image", "prune", "-f"]
    if filters:
        for k, v in filters.items():
            args.extend(["--filter", f"{k}={v}"])
    r = connection.run_docker_cli(args)
    if r.returncode != 0:
        raise DockerError(f"docker image prune failed: {r.stderr}")
    return {"ok": True, "output": r.stdout}
