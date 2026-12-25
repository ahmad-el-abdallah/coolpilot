"""Run the server: python -m coolpilot  (waitress, localhost only)."""
from waitress import serve

from .app import create_app
from .security import PORT

if __name__ == "__main__":
    from .desktop import monitors
    from .monitoring import blackbox
    from .tuning import charge_limit
    blackbox.install_shutdown_handler()  # marks a clean stop, for crash history with no journald
    blackbox.start()          # always-on recorder (only in the service, not in tests)
    charge_limit.start_watcher()   # ends "charge to 100% once" when the battery is full
    monitors.start_watcher()  # puts the display arrangement back when a monitor is plugged in or out
    serve(create_app(), host="127.0.0.1", port=PORT, threads=4)
