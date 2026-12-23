"""/api/docker: containers, images, networks, volumes, clean-up and the daemon."""
from __future__ import annotations

from flask import Blueprint, jsonify, request

from ..docker_engine import (
    connection, container_details, containers, daemon, images, networks, stats, system, volumes,
)
from ..docker_engine.connection import DockerError
from .json_api import error, json_body, object_field, query_int, whole_number

bp = Blueprint("docker", __name__, url_prefix="/api/docker")


def _reply(call, *args):
    """The result as JSON, or what Docker complained about."""
    try:
        result = call(*args)
    except DockerError as e:
        return error(str(e))
    return jsonify([item.to_dict() for item in result] if isinstance(result, list) else result)


# ------------------------------------------------------------------ containers
@bp.get("/containers")
def list_containers():
    return _reply(containers.list_containers, request.args.get("all", "true").lower() == "true")


@bp.get("/containers/<container_id>")
def inspect_container(container_id):
    return _reply(containers.inspect_container, container_id)


@bp.get("/containers/<container_id>/details")
def container_drawer_details(container_id):
    return _reply(container_details.get_container_details, container_id)


@bp.post("/containers/<container_id>/start")
def start_container(container_id):
    return _reply(containers.start_container, container_id)


@bp.post("/containers/<container_id>/stop")
def stop_container(container_id):
    timeout = whole_number(json_body().get("timeout", request.args.get("timeout", 10)), "timeout", 0, 600)
    return _reply(containers.stop_container, container_id, timeout)


@bp.post("/containers/<container_id>/restart")
def restart_container(container_id):
    return _reply(containers.restart_container, container_id)


@bp.post("/containers/<container_id>/pause")
def pause_container(container_id):
    return _reply(containers.pause_container, container_id)


@bp.post("/containers/<container_id>/unpause")
def unpause_container(container_id):
    return _reply(containers.unpause_container, container_id)


@bp.post("/containers/<container_id>/kill")
def kill_container(container_id):
    return _reply(containers.kill_container, container_id, str(json_body().get("signal", "SIGKILL")))


@bp.post("/containers/<container_id>/remove")
def remove_container(container_id):
    body = json_body()
    force = bool(body.get("force", False))
    with_volumes = bool(body.get("volumes", False))
    return _reply(containers.remove_container, container_id, force, with_volumes)


@bp.post("/containers/<container_id>/restart-policy")
def set_restart_policy(container_id):
    return _reply(containers.set_restart_policy, container_id, str(json_body().get("policy", "unless-stopped")))


@bp.post("/containers/<container_id>/enable")
def enable_container(container_id):
    return _reply(containers.set_restart_policy, container_id, "always")


@bp.post("/containers/<container_id>/disable")
def disable_container(container_id):
    return _reply(containers.set_restart_policy, container_id, "no")


@bp.post("/containers/<container_id>/update")
def update_container(container_id):
    return _reply(containers.update_container, container_id, json_body())


@bp.get("/containers/<container_id>/logs")
def container_logs(container_id):
    tail = query_int("tail", 100, 0)
    since = request.args.get("since", "")
    until = request.args.get("until", "")
    return _reply(containers.get_container_logs, container_id, tail, since, until)


@bp.post("/containers/<container_id>/exec")
def exec_in_container(container_id):
    body = json_body()
    cmd = body.get("cmd", [])
    detach = bool(body.get("detach", False))
    tty = bool(body.get("tty", False))
    user = str(body.get("user", ""))
    if not cmd:
        return error("cmd is required")
    if not isinstance(cmd, (str, list)):
        return error("cmd must be a list of words, or text")
    return _reply(containers.exec_in_container, container_id, cmd, detach, tty, user)


@bp.get("/stats")
def container_stats():
    return _reply(stats.get_stats)


# ------------------------------------------------------------------ images
@bp.get("/images")
def list_images():
    return _reply(images.list_images)


@bp.post("/images/pull")
def pull_image():
    image = str(json_body().get("image", ""))
    if not image:
        return error("image is required")
    return _reply(images.pull_image, image)


@bp.post("/images/<image_id>/remove")
def remove_image(image_id):
    return _reply(images.remove_image, image_id, bool(json_body().get("force", False)))


@bp.post("/images/prune")
def prune_images():
    return _reply(images.prune_images, object_field(json_body(), "filters"))


# ------------------------------------------------------------------ networks
@bp.get("/networks")
def list_networks():
    return _reply(networks.list_networks)


@bp.post("/networks")
def create_network():
    body = json_body()
    name = str(body.get("name", ""))
    driver = str(body.get("driver", "bridge"))
    options = body.get("options", {})
    if not name:
        return error("name is required")
    return _reply(networks.create_network, name, driver, options)


@bp.post("/networks/<network_id>/remove")
def remove_network(network_id):
    return _reply(networks.remove_network, network_id)


@bp.post("/networks/<network_id>/connect")
def connect_network(network_id):
    body = json_body()
    container_id = str(body.get("container_id", ""))
    ip = str(body.get("ip", ""))
    if not container_id:
        return error("container_id is required")
    return _reply(networks.connect_network, network_id, container_id, ip)


@bp.post("/networks/<network_id>/disconnect")
def disconnect_network(network_id):
    body = json_body()
    container_id = str(body.get("container_id", ""))
    force = bool(body.get("force", False))
    if not container_id:
        return error("container_id is required")
    return _reply(networks.disconnect_network, network_id, container_id, force)


# ------------------------------------------------------------------ volumes
@bp.get("/volumes")
def list_volumes():
    return _reply(volumes.list_volumes)


@bp.post("/volumes")
def create_volume():
    body = json_body()
    name = str(body.get("name", ""))
    driver = str(body.get("driver", "local"))
    options = body.get("options", {})
    if not name:
        return error("name is required")
    return _reply(volumes.create_volume, name, driver, options)


@bp.post("/volumes/<volume_name>/remove")
def remove_volume(volume_name):
    return _reply(volumes.remove_volume, volume_name, bool(json_body().get("force", False)))


# ------------------------------------------------------------------ disk use and clean-up
@bp.get("/system/df")
def disk_usage():
    return _reply(system.system_df)


@bp.post("/system/prune")
def prune_everything():
    body = json_body()
    return _reply(system.system_prune, bool(body.get("containers", True)), bool(body.get("images", True)),
                  bool(body.get("volumes", False)), bool(body.get("networks", True)), bool(body.get("builder", True)))


# ------------------------------------------------------------------ the daemon
@bp.get("/available")
def docker_available():
    return jsonify({"available": connection.available()})


@bp.get("/daemon/status")
def daemon_status():
    try:
        return jsonify(daemon.state())
    except Exception as e:
        return error(f"Failed to get Docker daemon status: {e}")


@bp.post("/daemon/<action>")
def control_daemon(action):
    if action not in daemon.ACTIONS:
        return error("not found", 404)
    try:
        daemon.control(action)
    except DockerError as e:
        return error(str(e))
    return jsonify({"ok": True, **daemon.state()})
