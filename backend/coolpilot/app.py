"""CoolPilot — Flask backend. Serves the built React app and the /api."""
from __future__ import annotations

import html
import os
import platform
import re
import shutil
import subprocess
import time

from flask import Flask, jsonify, request, send_from_directory

from . import omo_agent, security, wipe_files
from .desktop import gpu_mode, monitors, night_light, pointer, workspaces
from .hw import docker, fans, gpu, keyboard_rgb, sensors, sysfs
from .hw.device import cpu_model, device_name
from .monitoring import alerts, blackbox, crash_diagnostics, processes, repair_report
from .tuning import backup, charge_limit, config_store, fan_mode, profiles, stability

DIST = os.environ.get(
    "COOLPILOT_DIST", os.path.join(os.path.dirname(__file__), "..", "..", "frontend", "dist"))

DATE = re.compile(r"^\d{4}-\d{2}-\d{2}$")


# services that manage the same settings and would silently undo changes
CONFLICTS = {
    "asusd": "asusctl daemon - manages performance mode, fan curves and charge limit",
    "tlp": "TLP - manages CPU boost, energy preference and charge thresholds",
    "auto-cpufreq": "auto-cpufreq - manages CPU boost and frequency",
    "tuned": "TuneD - manages CPU and power profiles",
    "laptop-mode": "laptop-mode-tools - manages CPU and power settings",
}


def conflicts() -> list[dict]:
    if not shutil.which("systemctl"):
        return []
    try:
        r = subprocess.run(["systemctl", "is-active", *CONFLICTS], capture_output=True, text=True, timeout=5)
    except (OSError, subprocess.TimeoutExpired):
        return []
    states = r.stdout.split()
    return [{"unit": u, "what": CONFLICTS[u]} for u, st in zip(CONFLICTS, states) if st == "active"]


_crash_cache: dict = {"at": 0.0, "value": None}


def _newest_crash() -> dict | None:
    """Most recent crash, cached for a minute (the bar asks every few seconds)."""
    if time.time() - _crash_cache["at"] > 60:
        crashes = blackbox.crash_events(limit=5)
        _crash_cache.update(at=time.time(), value=crashes[0] if crashes else None)
    return _crash_cache["value"]


def _err(msg: str, code: int = 400):
    return jsonify({"error": msg}), code


def create_app(token: str | None = None) -> Flask:
    app = Flask(__name__, static_folder=None)
    app.config["MAX_CONTENT_LENGTH"] = 2 * 1024 * 1024  # biggest request: an imported backup
    token = token or security.load_token()
    security.install(app, token)

    # ------------------------------------------------------------------ UI
    @app.get("/")
    @app.get("/<path:path>")
    def ui(path: str = ""):
        if path.startswith("api/"):
            return _err("not found", 404)
        dist = os.path.abspath(DIST)
        if path and os.path.isfile(os.path.join(dist, path)):
            return send_from_directory(dist, path)
        index = os.path.join(dist, "index.html")
        if not os.path.isfile(index):
            return "Frontend not built. Run: cd frontend && npm install && npm run build", 503
        with open(index) as f:
            page = f.read()
        meta = f'<meta name="coolpilot-token" content="{html.escape(token)}">'
        return page.replace("<head>", "<head>" + meta, 1), 200, {"Content-Type": "text/html"}

    # ------------------------------------------------------------------ read
    @app.get("/api/sensors")
    def api_sensors():
        return jsonify(sensors.snapshot())

    @app.get("/api/settings")
    def api_settings():
        return jsonify(sysfs.describe_all())

    @app.get("/api/fans")
    def api_fans():
        return jsonify({**fans.read_all(), **fan_mode.state()})

    @app.post("/api/fans/mode")
    def api_fan_mode():
        try:
            results = fan_mode.set_mode(str((request.get_json(silent=True) or {}).get("mode")))
        except ValueError as e:
            return _err(str(e))
        return jsonify({**fans.read_all(), **fan_mode.state(), "results": results})

    @app.post("/api/reset")
    def api_factory_reset():
        body = request.get_json(silent=True) or {}
        results = profiles.factory_reset(bool(body.get("delete_profiles")))
        return jsonify({"results": results})

    @app.get("/api/system")
    def api_system():
        r = sysfs.read
        return jsonify({
            "device": device_name(),
            "model": r("sys/class/dmi/id/product_name"),
            "vendor": r("sys/class/dmi/id/sys_vendor"),
            "serial": r("sys/class/dmi/id/product_serial"),
            "bios": {"version": r("sys/class/dmi/id/bios_version"), "date": r("sys/class/dmi/id/bios_date")},
            "cpu": cpu_model(),
            "kernel": platform.release(),
            "hostname": platform.node(),
            "uptime_min": round(float((r("proc/uptime") or "0").split()[0]) / 60),
            "cpu_driver": r("sys/devices/system/cpu/cpu0/cpufreq/scaling_driver"),
            "governor": r("sys/devices/system/cpu/cpu0/cpufreq/scaling_governor"),
            "gpu_state": gpu.power_state(),
            "warranty": config_store.config().get("warranty"),
            "conflicts": conflicts(),
            "features": {"fan_curves": fans.available(), "diagnostics": crash_diagnostics.available(),
                         "gpu_mode_switch": gpu_mode.desktop_mode()["available"]},
        })

    @app.post("/api/system/warranty")
    def api_warranty():
        """Warranty info the user copies from ASUS's checker (kept only on this machine)."""
        body = request.get_json(silent=True) or {}
        if body.get("clear"):
            config_store.update_config(warranty=None)
            return api_system()
        w = {}
        for k in ("start", "end"):
            v = str(body.get(k, "")).strip()
            if v and not DATE.match(v):
                return _err(f"{k} must be a date like 2030-12-31")
            w[k] = v or None
        for k in ("territory", "note"):
            w[k] = str(body.get(k, "")).strip()[:120] or None
        if not w["end"]:
            return _err("the warranty end date is required")
        config_store.update_config(warranty=w)
        return api_system()

    # ------------------------------------------------------------------ write
    @app.post("/api/settings/<key>")
    def api_set(key):
        body = request.get_json(silent=True) or {}
        if "value" not in body:
            return _err("missing 'value'")
        try:
            if key == "charge_limit" and charge_limit.full_once_active():
                charge_limit.stop_full_once("manual", restore=False)  # a hand-picked limit ends "100% once"
            if key == "platform_profile":
                profiles.set_platform_profile(sysfs.SETTINGS[key].validate(body["value"]))
                fan_mode.enforce()  # the firmware just reloaded its own fan curves
                res = sysfs.SETTINGS[key].describe()
            else:
                res = sysfs.set_setting(key, body["value"])
                if key == "charge_limit":
                    config_store.update_config(charge_limit_boot=res["value"])  # sticks, like the Fans page mode
        except sysfs.SettingError as e:
            return _err(str(e))
        config_store.update_config(active_profile=None)
        return jsonify(res)

    @app.get("/api/pointer")
    def api_pointer():
        return jsonify(pointer.describe())

    @app.get("/api/pointer/input-lua")
    def api_pointer_input_lua():
        return jsonify(pointer.hypr_input_lua())

    @app.post("/api/pointer/input-lua")
    def api_pointer_input_lua_set():
        body = request.get_json(silent=True) or {}
        try:
            return jsonify(pointer.set_hypr_input_lua(str(body.get("content", ""))))
        except pointer.PointerError as e:
            return _err(str(e))

    @app.post("/api/pointer/<kind>")
    def api_pointer_set(kind):
        body = request.get_json(silent=True) or {}
        if "value" not in body:
            return _err("missing 'value'")
        try:
            return jsonify(pointer.set(kind, float(body["value"])))
        except (pointer.PointerError, TypeError, ValueError) as e:
            return _err(str(e))

    @app.get("/api/gpu/desktop-mode")
    def api_gpu_desktop_mode():
        return jsonify(gpu_mode.desktop_mode())

    @app.post("/api/gpu/desktop-mode")
    def api_gpu_desktop_mode_set():
        body = request.get_json(silent=True) or {}
        try:
            return jsonify(gpu_mode.set_desktop_mode(str(body.get("mode", "")).strip()))
        except gpu_mode.GpuModeError as e:
            return _err(str(e))

    @app.post("/api/gpu/desktop-mode/restart")
    def api_gpu_desktop_mode_restart():
        try:
            return jsonify(gpu_mode.restart_session())
        except gpu_mode.GpuModeError as e:
            return _err(str(e))

    @app.get("/api/monitors")
    def api_monitors():
        return jsonify(monitors.describe())

    @app.post("/api/monitors/arrange")
    def api_monitors_arrange():
        body = request.get_json(silent=True) or {}
        try:
            return jsonify(monitors.arrange(body.get("monitors", [])))
        except monitors.MonitorError as e:
            return _err(str(e))

    @app.get("/api/workspaces")
    def api_workspaces():
        return jsonify(workspaces.describe())

    @app.post("/api/workspaces/switch")
    def api_workspaces_switch():
        body = request.get_json(silent=True) or {}
        try:
            return jsonify(workspaces.switch(int(body["workspace"])))
        except (workspaces.WorkspaceError, KeyError, TypeError, ValueError) as e:
            return _err(str(e))

    @app.post("/api/workspaces/move")
    def api_workspaces_move():
        body = request.get_json(silent=True) or {}
        try:
            return jsonify(workspaces.move(str(body.get("address", "")),
                                           int(body["workspace"]), bool(body.get("follow", False))))
        except (workspaces.WorkspaceError, KeyError, TypeError, ValueError) as e:
            return _err(str(e))

    # ------------------------------------------------------------------ processes
    @app.get("/api/processes")
    def api_processes():
        limit = int(request.args.get("limit", "50"))
        procs = processes.get_processes(limit)
        swap = processes.get_swap_info()
        return jsonify({
            "processes": [
                {"pid": p.pid, "name": p.name, "rss_kb": p.rss_kb,
                 "rss_gb": p.rss_gb, "pct_mem": p.pct_mem, "cmdline": p.cmdline}
                for p in procs
            ],
            "swap": swap,
        })

    @app.post("/api/processes/clean")
    def api_processes_clean():
        body = request.get_json(silent=True) or {}
        compact = bool(body.get("compact", False))
        try:
            result = processes.drop_caches(compact)
        except RuntimeError as e:
            return _err(str(e))
        return jsonify(result)

    # ------------------------------------------------------------------ docker
    @app.get("/api/docker/containers")
    def api_docker_containers():
        all_param = request.args.get("all", "true").lower() == "true"
        try:
            containers = docker.list_containers(all_param)
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify([c.to_dict() for c in containers])

    @app.get("/api/docker/containers/<container_id>")
    def api_docker_inspect(container_id):
        try:
            info = docker.inspect_container(container_id)
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify(info)

    @app.post("/api/docker/containers/<container_id>/start")
    def api_docker_start(container_id):
        try:
            result = docker.start_container(container_id)
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify(result)

    @app.post("/api/docker/containers/<container_id>/stop")
    def api_docker_stop(container_id):
        timeout = int(request.args.get("timeout", "10"))
        try:
            result = docker.stop_container(container_id, timeout)
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify(result)

    @app.post("/api/docker/containers/<container_id>/restart")
    def api_docker_restart(container_id):
        try:
            result = docker.restart_container(container_id)
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify(result)

    @app.post("/api/docker/containers/<container_id>/restart-policy")
    def api_docker_restart_policy(container_id):
        body = request.get_json(silent=True) or {}
        policy = str(body.get("policy", "unless-stopped"))
        try:
            result = docker.set_restart_policy(container_id, policy)
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify(result)

    @app.get("/api/docker/stats")
    def api_docker_stats():
        try:
            stats = docker.get_stats()
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify([s.to_dict() for s in stats])

    @app.get("/api/docker/available")
    def api_docker_available():
        return jsonify({"available": docker.available()})

    def _sh(cmd, timeout=30):
        return subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)

    def _docker_init():
        if shutil.which("systemctl"):
            return "systemd"
        if shutil.which("rc-service"):
            return "openrc"
        return None

    def _docker_daemon_state():
        init = _docker_init()
        if init == "systemd":
            def q(verb, unit):
                return _sh(["systemctl", verb, unit], 5).stdout.strip()
            running = q("is-active", "docker") == "active"
            socket_active = q("is-active", "docker.socket") == "active"
            # "enabled" = comes up at boot (service itself, or via socket activation)
            enabled = any(q("is-enabled", u) == "enabled" for u in ("docker", "docker.socket"))
        elif init == "openrc":
            running = "started" in _sh(["rc-service", "docker", "status"], 5).stdout
            socket_active = False
            enabled = "docker" in _sh(["rc-update", "show", "default"], 5).stdout
        else:
            running = socket_active = enabled = False
        return {"running": running, "socket_active": socket_active,
                "enabled": enabled, "init": init}

    def _docker_service(action: str):
        """start/stop act now; enable/disable control start-at-boot.

        docker.socket is handled alongside docker.service: left enabled, any
        `docker` call after boot would socket-activate the daemon again; left
        running, stopping the service would be undone immediately.
        """
        init = _docker_init()
        if init is None:
            return _err("No supported init system found")
        if init == "systemd":
            cmds = {
                "start": [["systemctl", "start", "docker.socket"], ["systemctl", "start", "docker"]],
                "stop": [["systemctl", "stop", "docker"], ["systemctl", "stop", "docker.socket"]],
                "enable": [["systemctl", "enable", "docker"], ["systemctl", "enable", "docker.socket"]],
                "disable": [["systemctl", "disable", "docker"], ["systemctl", "disable", "docker.socket"]],
            }[action]
        else:
            cmds = {
                "start": [["rc-service", "docker", "start"]],
                "stop": [["rc-service", "docker", "stop"]],
                "enable": [["rc-update", "add", "docker", "default"]],
                "disable": [["rc-update", "del", "docker", "default"]],
            }[action]
        # docker.socket is best-effort (some distros have no such unit); the
        # docker service itself must succeed.
        for cmd in cmds:
            optional = cmd[-1] == "docker.socket"
            try:
                r = _sh(cmd)
            except Exception as e:
                if optional:
                    continue
                return _err(f"Docker {action} failed: {e}")
            if r.returncode != 0 and not optional:
                return _err(f"Docker {action} failed: {(r.stderr or r.stdout).strip()}")
        return jsonify({"ok": True, **_docker_daemon_state()})

    @app.get("/api/docker/daemon/status")
    def api_docker_daemon_status():
        try:
            return jsonify(_docker_daemon_state())
        except Exception as e:
            return _err(f"Failed to get Docker daemon status: {e}")

    @app.post("/api/docker/daemon/<action>")
    def api_docker_daemon_action(action):
        if action not in ("start", "stop", "enable", "disable"):
            return _err("not found", 404)
        return _docker_service(action)

    # ------------------------------------------------------------------ docker advanced
    @app.post("/api/docker/containers/<container_id>/pause")
    def api_docker_pause(container_id):
        try:
            result = docker.pause_container(container_id)
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify(result)

    @app.post("/api/docker/containers/<container_id>/unpause")
    def api_docker_unpause(container_id):
        try:
            result = docker.unpause_container(container_id)
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify(result)

    @app.post("/api/docker/containers/<container_id>/kill")
    def api_docker_kill(container_id):
        body = request.get_json(silent=True) or {}
        signal = str(body.get("signal", "SIGKILL"))
        try:
            result = docker.kill_container(container_id, signal)
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify(result)

    @app.post("/api/docker/containers/<container_id>/remove")
    def api_docker_remove(container_id):
        body = request.get_json(silent=True) or {}
        force = bool(body.get("force", False))
        volumes = bool(body.get("volumes", False))
        try:
            result = docker.remove_container(container_id, force, volumes)
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify(result)

    @app.post("/api/docker/containers/<container_id>/update")
    def api_docker_update(container_id):
        body = request.get_json(silent=True) or {}
        try:
            result = docker.update_container(container_id, **body)
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify(result)

    @app.get("/api/docker/containers/<container_id>/logs")
    def api_docker_logs(container_id):
        tail = int(request.args.get("tail", "100"))
        follow = request.args.get("follow", "false").lower() == "true"
        since = request.args.get("since", "")
        until = request.args.get("until", "")
        try:
            result = docker.get_container_logs(container_id, tail, follow, since, until)
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify(result)

    @app.post("/api/docker/containers/<container_id>/exec")
    def api_docker_exec(container_id):
        body = request.get_json(silent=True) or {}
        cmd = body.get("cmd", [])
        detach = bool(body.get("detach", False))
        tty = bool(body.get("tty", False))
        user = str(body.get("user", ""))
        if not cmd:
            return _err("cmd is required")
        try:
            result = docker.exec_in_container(container_id, cmd, detach, tty, user)
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify(result)

    @app.get("/api/docker/containers/<container_id>/details")
    def api_docker_details(container_id):
        try:
            result = docker.get_container_details(container_id)
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify(result)

    @app.post("/api/docker/containers/<container_id>/enable")
    def api_docker_enable(container_id):
        try:
            result = docker.set_restart_policy(container_id, "always")
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify(result)

    @app.post("/api/docker/containers/<container_id>/disable")
    def api_docker_disable(container_id):
        try:
            result = docker.set_restart_policy(container_id, "no")
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify(result)

    # --- Images ---
    @app.get("/api/docker/images")
    def api_docker_images():
        try:
            images = docker.list_images()
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify([img.to_dict() for img in images])

    @app.post("/api/docker/images/pull")
    def api_docker_pull():
        body = request.get_json(silent=True) or {}
        image = str(body.get("image", ""))
        if not image:
            return _err("image is required")
        try:
            result = docker.pull_image(image)
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify(result)

    @app.post("/api/docker/images/<image_id>/remove")
    def api_docker_remove_image(image_id):
        body = request.get_json(silent=True) or {}
        force = bool(body.get("force", False))
        try:
            result = docker.remove_image(image_id, force)
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify(result)

    @app.post("/api/docker/images/prune")
    def api_docker_prune_images():
        body = request.get_json(silent=True) or {}
        filters = body.get("filters", {})
        try:
            result = docker.prune_images(filters)
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify(result)

    # --- Networks ---
    @app.get("/api/docker/networks")
    def api_docker_networks():
        try:
            networks = docker.list_networks()
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify([n.to_dict() for n in networks])

    @app.post("/api/docker/networks")
    def api_docker_create_network():
        body = request.get_json(silent=True) or {}
        name = str(body.get("name", ""))
        driver = str(body.get("driver", "bridge"))
        options = body.get("options", {})
        if not name:
            return _err("name is required")
        try:
            result = docker.create_network(name, driver, options)
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify(result)

    @app.post("/api/docker/networks/<network_id>/remove")
    def api_docker_remove_network(network_id):
        try:
            result = docker.remove_network(network_id)
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify(result)

    @app.post("/api/docker/networks/<network_id>/connect")
    def api_docker_connect_network(network_id):
        body = request.get_json(silent=True) or {}
        container_id = str(body.get("container_id", ""))
        ip = str(body.get("ip", ""))
        if not container_id:
            return _err("container_id is required")
        try:
            result = docker.connect_network(network_id, container_id, ip)
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify(result)

    @app.post("/api/docker/networks/<network_id>/disconnect")
    def api_docker_disconnect_network(network_id):
        body = request.get_json(silent=True) or {}
        container_id = str(body.get("container_id", ""))
        force = bool(body.get("force", False))
        if not container_id:
            return _err("container_id is required")
        try:
            result = docker.disconnect_network(network_id, container_id, force)
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify(result)

    # --- Volumes ---
    @app.get("/api/docker/volumes")
    def api_docker_volumes():
        try:
            volumes = docker.list_volumes()
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify([v.to_dict() for v in volumes])

    @app.post("/api/docker/volumes")
    def api_docker_create_volume():
        body = request.get_json(silent=True) or {}
        name = str(body.get("name", ""))
        driver = str(body.get("driver", "local"))
        options = body.get("options", {})
        if not name:
            return _err("name is required")
        try:
            result = docker.create_volume(name, driver, options)
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify(result)

    @app.post("/api/docker/volumes/<volume_name>/remove")
    def api_docker_remove_volume(volume_name):
        body = request.get_json(silent=True) or {}
        force = bool(body.get("force", False))
        try:
            result = docker.remove_volume(volume_name, force)
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify(result)

    # --- System ---
    @app.get("/api/docker/system/df")
    def api_docker_system_df():
        try:
            result = docker.system_df()
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify(result)

    @app.post("/api/docker/system/prune")
    def api_docker_system_prune():
        body = request.get_json(silent=True) or {}
        containers = bool(body.get("containers", True))
        images = bool(body.get("images", True))
        volumes = bool(body.get("volumes", False))
        networks = bool(body.get("networks", True))
        builder = bool(body.get("builder", True))
        try:
            result = docker.system_prune(containers, images, volumes, networks, builder)
        except docker.DockerError as e:
            return _err(str(e))
        return jsonify(result)

    @app.get("/api/keyboard")
    def api_keyboard():
        return jsonify(keyboard_rgb.state())

    @app.post("/api/keyboard")
    def api_keyboard_set():
        body = request.get_json(silent=True) or {}
        try:
            rgb = tuple(int(c) for c in body.get("rgb", (255, 255, 255)))
            keyboard_rgb.set(str(body.get("mode")), rgb, int(body.get("speed", 0)))
        except (keyboard_rgb.KeyboardError, TypeError, ValueError) as e:
            return _err(str(e))
        return jsonify(keyboard_rgb.state())

    @app.get("/api/nightlight")
    def api_nightlight():
        return jsonify(night_light.describe())

    @app.post("/api/nightlight")
    def api_nightlight_set():
        body = request.get_json(silent=True) or {}
        try:
            return jsonify(night_light.set_mode(
                str(body.get("mode")),
                permanent_temp=body.get("permanent_temp"),
                day_temp=body.get("day_temp"), day_time=body.get("day_time"),
                night_temp=body.get("night_temp"), night_time=body.get("night_time")))
        except (night_light.NightLightError, TypeError, ValueError) as e:
            return _err(str(e))

    @app.post("/api/fans/<int:fan>")
    def api_fan(fan):
        body = request.get_json(silent=True) or {}
        try:
            if body.get("reset"):
                fans.reset(fan)
            elif "points" in body:
                fans.set_curve(fan, body["points"], enable=bool(body.get("custom", True)))
            elif "custom" in body:
                fans.set_mode(fan, bool(body["custom"]))
            else:
                return _err("nothing to do")
        except fans.FanError as e:
            return _err(str(e))
        fan_mode.remember_custom()  # hand edits become the "custom" fan mode and stick
        return jsonify({**fans.read_all(), **fan_mode.state()})

    # ------------------------------------------------------------------ profiles
    @app.get("/api/profiles")
    def api_profiles():
        return jsonify({"profiles": profiles.list_profiles(),
                        "config": {**config_store.config(), "stability_on": stability.is_on()}})

    @app.post("/api/profiles")
    def api_profile_save():
        body = request.get_json(silent=True) or {}
        try:
            profiles.save_current(str(body.get("name", "")), str(body.get("description", "")),
                                  bool(body.get("include_fans", True)))
        except ValueError as e:
            return _err(str(e))
        return api_profiles()

    @app.post("/api/profiles/<name>/apply")
    def api_profile_apply(name):
        try:
            results = profiles.apply(name)
        except ValueError as e:
            return _err(str(e), 404)
        return jsonify({"results": results})

    @app.post("/api/profiles/<name>/boot")
    def api_profile_boot(name):
        body = request.get_json(silent=True) or {}
        try:
            profiles.set_boot(name if body.get("enabled", True) else None)
        except ValueError as e:
            return _err(str(e), 404)
        return api_profiles()

    @app.delete("/api/profiles/<name>")
    def api_profile_delete(name):
        try:
            profiles.delete(name)
        except ValueError as e:
            return _err(str(e))
        return api_profiles()

    # ------------------------------------------------------------------ stability mode
    @app.get("/api/stability")
    def api_stability_state():
        return jsonify(stability.state())

    @app.post("/api/stability")
    def api_stability():
        on = bool((request.get_json(silent=True) or {}).get("enabled"))
        results = stability.turn_on() if on else stability.turn_off()
        return jsonify({"results": results, "config": config_store.config(), "state": stability.state()})

    @app.post("/api/stability/config")
    def api_stability_config():
        body = request.get_json(silent=True) or {}
        try:
            results = stability.update(body.get("items"), body.get("fans"))
        except ValueError as e:
            return _err(str(e))
        return jsonify({"results": results, "state": stability.state()})

    @app.post("/api/stability/reset")
    def api_stability_reset():
        key = (request.get_json(silent=True) or {}).get("key")
        try:
            results = stability.reset(key)
        except ValueError as e:
            return _err(str(e))
        return jsonify({"results": results, "state": stability.state()})

    @app.post("/api/stability/section")
    def api_stability_section():
        body = request.get_json(silent=True) or {}
        try:
            results = stability.set_section(str(body.get("section")), str(body.get("mode")))
        except ValueError as e:
            return _err(str(e))
        return jsonify({"results": results, "state": stability.state()})

    @app.post("/api/stability/boot")
    def api_stability_boot():
        stability.set_boot(bool((request.get_json(silent=True) or {}).get("enabled")))
        return jsonify(stability.state())

    # ------------------------------------------------------------------ diagnostics
    @app.get("/api/diag")
    def api_diag():
        return jsonify(crash_diagnostics.status())

    @app.post("/api/diag/start")
    def api_diag_start():
        body = request.get_json(silent=True) or {}
        try:
            return jsonify(crash_diagnostics.start(str(body.get("test")), int(body.get("minutes", 10))))
        except (crash_diagnostics.DiagError, ValueError, TypeError) as e:
            return _err(str(e))

    @app.post("/api/diag/stop")
    def api_diag_stop():
        return jsonify(crash_diagnostics.stop())

    @app.post("/api/diag/mark")
    def api_diag_mark():
        try:
            return jsonify(crash_diagnostics.mark(str((request.get_json(silent=True) or {}).get("area"))))
        except crash_diagnostics.DiagError as e:
            return _err(str(e))

    @app.get("/api/diag/logs")
    def api_diag_logs():
        return jsonify({"logs": crash_diagnostics.logs(), "results": crash_diagnostics.results()})

    @app.get("/api/diag/logs/<name>")
    def api_diag_log(name):
        try:
            return jsonify(crash_diagnostics.read_log(name))
        except crash_diagnostics.DiagError as e:
            return _err(str(e), 404)

    @app.get("/api/diag/report")
    def api_diag_report():
        try:
            return jsonify({"report": crash_diagnostics.report()})
        except crash_diagnostics.DiagError as e:
            return _err(str(e))

    @app.get("/api/diag/crashes")
    def api_diag_crashes():
        return jsonify({"boots": crash_diagnostics.crash_history(), "now": time.time()})

    # ------------------------------------------------------------------ Omo Agent (local LLM) setup
    @app.get("/api/omega-agent")
    def api_omega_agent():
        return jsonify(omo_agent.status())

    @app.post("/api/omega-agent/setup")
    def api_omega_agent_setup():
        body = request.get_json(silent=True) or {}
        # a whitelisted word and booleans only: nothing else from the request reaches the command line.
        # `variant` is the model choice (none/fast/quality/both); the older boolean `model` still works.
        if not all(isinstance(body.get(k, False), bool) for k in ("model", "cpu")):
            return _err("model and cpu must be true or false")
        variant = body.get("variant")
        if variant is None:
            variant = "fast" if body.get("model", True) else "none"
        if variant not in omo_agent.VARIANTS:
            return _err("variant must be one of: " + ", ".join(omo_agent.VARIANTS))
        try:
            return jsonify(omo_agent.start_setup(variant, body.get("cpu", False)))
        except omo_agent.OmoAgentError as e:
            return _err(str(e))

    @app.post("/api/omega-agent/default")
    def api_omega_agent_default():
        body = request.get_json(silent=True) or {}
        try:
            return jsonify(omo_agent.set_default_model(body.get("path")))
        except omo_agent.OmoAgentError as e:
            return _err(str(e))

    @app.post("/api/omega-agent/open")
    def api_omega_agent_open():
        try:
            return jsonify(omo_agent.open_app())
        except omo_agent.OmoAgentError as e:
            return _err(str(e))

    # ------------------------------------------------------------------ Wipe files (runs the helper as the desktop user)
    def _wipe(call, *args):
        try:
            return jsonify(call(*args))
        except wipe_files.WipeError as e:
            return _err(str(e))

    @app.get("/api/wipe-files")
    def api_wipe_files():
        return jsonify(wipe_files.service.status())

    @app.post("/api/wipe-files/add")
    def api_wipe_files_add():
        return _wipe(wipe_files.service.add, (request.get_json(silent=True) or {}).get("paths"))

    @app.post("/api/wipe-files/remove")
    def api_wipe_files_remove():
        return _wipe(wipe_files.service.remove, (request.get_json(silent=True) or {}).get("id"))

    @app.post("/api/wipe-files/clear")
    def api_wipe_files_clear():
        return _wipe(wipe_files.service.clear)

    @app.post("/api/wipe-files/wipe")
    def api_wipe_files_wipe():
        return _wipe(wipe_files.service.wipe, (request.get_json(silent=True) or {}).get("clear_read_only", False))

    @app.post("/api/wipe-files/stop")
    def api_wipe_files_stop():
        return _wipe(wipe_files.service.stop)

    @app.get("/api/wipe-files/browse")
    def api_wipe_files_browse():
        return _wipe(wipe_files.service.browse, request.args.get("path", ""))

    @app.get("/api/wipe-files/drives")
    def api_wipe_files_drives():
        return _wipe(wipe_files.service.drives)

    @app.post("/api/wipe-files/space")
    def api_wipe_files_space():
        return _wipe(wipe_files.service.start_space, (request.get_json(silent=True) or {}).get("folder"))

    @app.post("/api/wipe-files/find")
    def api_wipe_files_find():
        return _wipe(wipe_files.service.find_deleted, (request.get_json(silent=True) or {}).get("path"))

    @app.get("/api/wipe-files/trash")
    def api_wipe_files_trash():
        return _wipe(wipe_files.service.trash)

    @app.get("/api/wipe-files/leftovers")
    def api_wipe_files_leftovers():
        return _wipe(wipe_files.service.leftovers)

    @app.post("/api/wipe-files/leftovers/remove")
    def api_wipe_files_leftovers_remove():
        return _wipe(wipe_files.service.remove_leftovers)

    # ------------------------------------------------------------------ charge to 100% once
    @app.get("/api/battery/full-once")
    def api_full_once():
        return jsonify(charge_limit.full_once_state())

    @app.post("/api/battery/full-once")
    def api_full_once_set():
        try:
            if (request.get_json(silent=True) or {}).get("enabled", True):
                return jsonify(charge_limit.start_full_once())
            return jsonify(charge_limit.stop_full_once("cancelled"))
        except (charge_limit.ChargeLimitError, sysfs.SettingError) as e:
            return _err(str(e))

    # ------------------------------------------------------------------ cheap status (bar widget / CLI)
    @app.get("/api/status")
    def api_status():
        """Everything the bar needs, from sysfs only: never runs nvidia-smi, so polling
        it every few seconds doesn't keep a sleeping GPU awake."""
        cpu = next((d for d in map(sysfs.find_hwmon, sensors.CPU_TEMP_DRIVERS) if d), None)
        asus = sysfs.find_hwmon("asus")
        bat = sysfs.battery()
        last = blackbox._last or {}
        newest = _newest_crash() if request.args.get("crash") else None
        seen = config_store.config().get("crash_seen")
        return jsonify({
            "device": device_name(),
            "profile": sysfs.read("sys/firmware/acpi/platform_profile"),
            "profiles": sysfs.SETTINGS["platform_profile"].choices() if sysfs.SETTINGS["platform_profile"].available() else [],
            "stability": stability.is_on(),
            "cpu_temp": sensors.read_milli(f"{cpu}/temp1_input") if cpu else None,
            "cpu_mhz": sensors.cpu_mhz()["avg"],
            "gpu_state": gpu.power_state(),
            "gpu_temp": last.get("gpu_temp") if last.get("gpu_state") not in (None, "suspended") else None,
            "fans": [sysfs.read_int(f"{asus}/fan{i}_input") for i in (1, 2)] if asus else [],
            "fan_mode": fan_mode.mode(),
            "battery": sysfs.read_int(f"{bat}/capacity") if bat else None,
            "ac": sysfs.on_ac(),
            "charge_limit": sysfs.SETTINGS["charge_limit"].get() if sysfs.SETTINGS["charge_limit"].available() else None,
            "full_once": charge_limit.full_once_active() is not None,
            "new_crash": bool(newest and newest["boot"] != seen and time.time() - newest["end"] < 7 * 86400),
        })

    # ------------------------------------------------------------------ black box + history
    @app.get("/api/blackbox")
    def api_blackbox():
        return jsonify(blackbox.status())

    @app.post("/api/blackbox")
    def api_blackbox_toggle():
        config_store.update_config(blackbox=bool((request.get_json(silent=True) or {}).get("enabled")))
        return jsonify(blackbox.status())

    @app.get("/api/blackbox/crashes")
    def api_blackbox_crashes():
        return jsonify({"crashes": blackbox.crash_events(), "seen": config_store.config().get("crash_seen")})

    @app.get("/api/blackbox/crashes/<boot>")
    def api_blackbox_crash(boot):
        d = blackbox.crash_detail(boot) if re.fullmatch(r"[0-9a-f]{32}", boot) else None
        return jsonify(d) if d else _err("no recording for that session", 404)

    @app.post("/api/blackbox/seen")
    def api_blackbox_seen():
        boot = str((request.get_json(silent=True) or {}).get("boot", ""))
        if not re.fullmatch(r"[0-9a-f]{32}", boot):
            return _err("bad session id")
        config_store.update_config(crash_seen=boot)
        return jsonify({"seen": boot})

    @app.get("/api/history")
    def api_history():
        try:
            return jsonify(blackbox.history(request.args.get("range", "24h")))
        except ValueError as e:
            return _err(str(e))

    # ------------------------------------------------------------------ repair report
    @app.get("/api/report")
    def api_report():
        try:
            return jsonify(repair_report.build(int(request.args.get("days", 30))))
        except ValueError as e:
            return _err(str(e))

    @app.post("/api/report/exclude")
    def api_report_exclude():
        body = request.get_json(silent=True) or {}
        boot = str(body.get("boot", ""))
        if not re.fullmatch(r"[0-9a-f]{32}", boot):
            return _err("bad session id")
        return jsonify({"excluded": repair_report.set_excluded(boot, bool(body.get("excluded", True)))})

    @app.post("/api/report/symptoms")
    def api_report_symptoms():
        return jsonify(repair_report.save_symptoms((request.get_json(silent=True) or {}).get("symptoms", "")))

    # ------------------------------------------------------------------ alerts
    @app.get("/api/alerts")
    def api_alerts():
        return jsonify(alerts.state())

    @app.post("/api/alerts")
    def api_alerts_set():
        try:
            return jsonify(alerts.update(request.get_json(silent=True) or {}))
        except ValueError as e:
            return _err(str(e))

    @app.post("/api/alerts/test")
    def api_alerts_test():
        return jsonify(alerts.test())

    @app.delete("/api/alerts/recent")
    def api_alerts_clear():
        alerts.clear_recent()
        return jsonify(alerts.state())

    # ------------------------------------------------------------------ backup / restore
    @app.get("/api/backup")
    def api_backup():
        return jsonify(backup.export())

    @app.post("/api/backup/inspect")
    def api_backup_inspect():
        try:
            return jsonify(backup.inspect((request.get_json(silent=True) or {}).get("data")))
        except backup.BackupError as e:
            return _err(str(e))

    @app.post("/api/backup/restore")
    def api_backup_restore():
        body = request.get_json(silent=True) or {}
        parts = body.get("parts", list(backup.PARTS))
        if not isinstance(parts, list):
            return _err("parts must be a list")
        try:
            return jsonify(backup.restore(body.get("data"), parts))
        except backup.BackupError as e:
            return _err(str(e))

    @app.errorhandler(403)
    def _forbidden(e):
        return _err(getattr(e, "description", "forbidden"), 403)

    @app.errorhandler(413)
    def _too_big(e):
        return _err("that file is too big (2 MB at most)", 413)

    @app.errorhandler(500)
    def _internal_error(e):
        # Log the error for debugging
        import traceback
        traceback.print_exc()
        return _err("internal server error", 500)

    return app
