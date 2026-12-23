"""How CoolPilot reaches Docker: the Python SDK when installed, the `docker` command otherwise.

The backend runs as root, so it can use /var/run/docker.sock.
"""
from __future__ import annotations

import importlib.util
import subprocess
import threading

# The SDK is imported on first use (≈10 MB of RAM the service doesn't need until Docker is opened).
DOCKER_SDK_AVAILABLE = importlib.util.find_spec("docker") is not None
docker = None  # set by load_sdk()


def load_sdk():
    global docker
    if docker is None:
        import docker as _d
        docker = _d
    return docker


class DockerError(RuntimeError):
    pass


_client = None
_client_lock = threading.Lock()


def get_client() -> "docker.DockerClient":
    """One shared client (a new one per call leaked sockets)."""
    global _client
    if not DOCKER_SDK_AVAILABLE:
        raise DockerError("Docker SDK not installed. Run: pip install docker")
    with _client_lock:
        if _client is None:
            try:
                _client = load_sdk().from_env(timeout=15)
            except Exception as e:
                raise DockerError(f"Cannot connect to Docker daemon: {e}")
        return _client


def reset_client() -> None:
    global _client
    with _client_lock:
        try:
            if _client is not None:
                _client.close()
        except Exception:
            pass
        _client = None


def run_docker_cli(args: list[str], timeout: int = 30) -> subprocess.CompletedProcess:
    """Fallback to docker CLI when SDK not available."""
    try:
        return subprocess.run(
            ["docker", *args],
            capture_output=True,
            text=True,
            timeout=timeout,
        )
    except Exception as e:
        raise DockerError(f"docker CLI failed: {e}")


def api_error(e: Exception, missing: str) -> DockerError:
    """What to tell the user when an SDK call failed; `missing` names what was looked up."""
    if "NotFound" in type(e).__name__ or "404" in str(e):
        return DockerError(f"{missing} not found")
    return DockerError(f"Docker API error: {e}")


def parse_size(s: str) -> int:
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


def available() -> bool:
    """Check if Docker is available."""
    if DOCKER_SDK_AVAILABLE:
        try:
            client = get_client()
            client.ping()
            return True
        except Exception:
            return False
    try:
        return run_docker_cli(["version"]).returncode == 0
    except DockerError:  # no `docker` command either
        return False
