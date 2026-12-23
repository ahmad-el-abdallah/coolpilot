"""The CoolPilot window: the same web UI in a small native window (GTK 3 + WebKitGTK).

Started by `coolpilot open` as the desktop user, with the *system* Python: the GTK
bindings (PyGObject) come from the distro's packages, not from the service's venv.
Because of that this file imports nothing from the rest of the app and sticks to
syntax that an older system Python understands.

    app_window.py <url>       open the window, or focus it if it's already open
    app_window.py --check     exit 0 if this system can show it

Prints "ready" once the window is up. If it can't be shown it exits with an error
before that, and the caller opens a browser instead.
"""
import os
import socket
import sys
from urllib.parse import urlsplit

APP_ID = "io.github.ahmad_el_abdallah.coolpilot"
NAME = "coolpilot"  # what the desktop matches with coolpilot.desktop, for the icon
RETRY_SECONDS = 2
OFFLINE_PAGE = """<!doctype html><meta name="color-scheme" content="light dark">
<style>body{font:15px system-ui,sans-serif;display:grid;place-content:center;height:90vh;text-align:center}
@media (prefers-color-scheme:dark){body{background:#0e0f12;color:#e6e7ea}} code{font-size:14px}</style>
<h2>CoolPilot isn't running</h2>
<p>This window connects by itself as soon as the service is back.</p>
<p><code>sudo systemctl restart coolpilot</code><br>or, on OpenRC,<br><code>sudo rc-service coolpilot restart</code></p>"""


def load_toolkit():
    """GTK 3 with WebKitGTK 4.1 (4.0 on older distros). Raises ImportError or ValueError without them."""
    import gi
    gi.require_version("Gdk", "3.0")  # or it loads GTK 4's where both are installed
    gi.require_version("Gtk", "3.0")
    try:
        gi.require_version("WebKit2", "4.1")
    except ValueError:
        gi.require_version("WebKit2", "4.0")
    from gi.repository import Gdk, Gio, GLib, Gtk, WebKit2
    return Gdk, Gio, GLib, Gtk, WebKit2


def is_internal(uri, base):
    """True for the panel's own pages. Anything else belongs in the real browser."""
    u, b = urlsplit(uri), urlsplit(base)
    if u.scheme in ("about", "blob", "data"):  # downloads and embedded documents the page makes itself
        return True
    return (u.scheme, u.netloc) == (b.scheme, b.netloc)


def is_listening(url):
    u = urlsplit(url)
    try:
        socket.create_connection((u.hostname, u.port or 80), timeout=1).close()
        return True
    except OSError:
        return False


def run(url):
    Gdk, Gio, GLib, Gtk, WebKit2 = load_toolkit()
    GLib.set_prgname(NAME)
    GLib.set_application_name("CoolPilot")
    Gdk.set_program_class(NAME)

    if not Gtk.init_check(None)[0]:
        print("no desktop to show the window on", file=sys.stderr)
        return 1

    def follow_dark_mode():
        """WebKitGTK takes light / dark from GTK, and GTK 3 doesn't follow the desktop's choice by itself."""
        def use(value):
            Gtk.Settings.get_default().set_property("gtk-application-prefer-dark-theme", value == 1)

        def changed(_proxy, _sender, signal, args):
            if signal == "SettingChanged":
                group, key, value = args.unpack()
                if (group, key) == ("org.freedesktop.appearance", "color-scheme"):
                    use(value)
        try:
            portal = Gio.DBusProxy.new_for_bus_sync(
                Gio.BusType.SESSION, Gio.DBusProxyFlags.DO_NOT_LOAD_PROPERTIES, None, "org.freedesktop.portal.Desktop",
                "/org/freedesktop/portal/desktop", "org.freedesktop.portal.Settings", None)
            portal.connect("g-signal", changed)
            args = GLib.Variant("(ss)", ("org.freedesktop.appearance", "color-scheme"))
            use(portal.call_sync("Read", args, Gio.DBusCallFlags.NONE, 2000, None).unpack()[0])
            return portal  # signals stop when it's freed
        except GLib.Error:
            return None    # no portal: the light theme, as a browser would

    def open_outside(uri):
        try:
            Gio.AppInfo.launch_default_for_uri(uri, None)
        except GLib.Error as e:
            print("can't open %s: %s" % (uri, e.message), file=sys.stderr)

    def on_policy(_view, decision, kind):
        if kind not in (WebKit2.PolicyDecisionType.NAVIGATION_ACTION, WebKit2.PolicyDecisionType.NEW_WINDOW_ACTION):
            return False
        uri = decision.get_navigation_action().get_request().get_uri()
        if kind == WebKit2.PolicyDecisionType.NAVIGATION_ACTION and is_internal(uri, url):
            return False
        decision.ignore()
        if urlsplit(uri).scheme in ("http", "https", "mailto"):
            open_outside(uri)
        return True

    def on_download(_context, download):
        def choose(_download, suggested):
            dialog = Gtk.FileChooserNative.new("Save file", window, Gtk.FileChooserAction.SAVE, None, None)
            dialog.set_do_overwrite_confirmation(True)
            folder = GLib.get_user_special_dir(GLib.UserDirectory.DIRECTORY_DOWNLOAD)
            if folder:
                dialog.set_current_folder(folder)
            dialog.set_current_name(suggested or "coolpilot")
            if dialog.run() == Gtk.ResponseType.ACCEPT:
                download.set_allow_overwrite(True)  # the dialog has asked
                download.set_destination(dialog.get_uri())
            else:
                download.cancel()
            dialog.destroy()
            return True
        download.connect("decide-destination", choose)

    def on_load_failed(view, _event, uri, _error):
        if is_listening(url):
            return False  # e.g. a cancelled load: the service itself is fine
        view.load_alternate_html(OFFLINE_PAGE, uri, None)

        def retry():
            if not is_listening(url):
                return True
            view.load_uri(url)
            return False
        GLib.timeout_add_seconds(RETRY_SECONDS, retry)
        return True

    def on_key(_window, event):
        ctrl = event.state & Gdk.ModifierType.CONTROL_MASK
        key = Gdk.keyval_name(event.keyval)
        if key == "F5" or (ctrl and key == "r"):
            view.reload()
        elif ctrl and key in ("q", "w"):
            window.close()
        elif ctrl and key in ("plus", "equal", "KP_Add"):
            view.set_zoom_level(min(view.get_zoom_level() + 0.1, 3))
        elif ctrl and key in ("minus", "KP_Subtract"):
            view.set_zoom_level(max(view.get_zoom_level() - 0.1, 0.5))
        elif ctrl and key in ("0", "KP_0"):
            view.set_zoom_level(1)
        else:
            return False
        return True

    window = view = portal = None

    def on_activate(app):  # also runs here when CoolPilot is opened a second time
        nonlocal window, view, portal
        if window:
            window.present()
            return
        portal = follow_dark_mode()
        folder = os.path.join(GLib.get_user_data_dir(), NAME)  # what the page remembers (localStorage)
        data = WebKit2.WebsiteDataManager(base_data_directory=folder,
                                          base_cache_directory=os.path.join(GLib.get_user_cache_dir(), NAME))
        context = WebKit2.WebContext(website_data_manager=data)
        context.set_cache_model(WebKit2.CacheModel.DOCUMENT_VIEWER)  # one local page: keep little in memory
        context.connect("download-started", on_download)
        view = WebKit2.WebView(web_context=context)
        # Drawn by the CPU: with acceleration WebKit opens the NVIDIA GPU and keeps it awake while the window is open
        # (and some NVIDIA drivers show an empty window on Wayland). These pages are light enough not to need it.
        view.get_settings().set_hardware_acceleration_policy(WebKit2.HardwareAccelerationPolicy.NEVER)
        view.connect("decide-policy", on_policy)
        view.connect("load-failed", on_load_failed)
        view.connect("web-process-terminated", lambda v, _reason: v.load_uri(url))
        window = Gtk.ApplicationWindow(application=app, title="CoolPilot", icon_name=NAME)
        window.set_default_size(1280, 860)
        window.connect("key-press-event", on_key)
        window.add(view)
        view.load_uri(url)
        window.show_all()
        print("ready", flush=True)

    # one window per address, so a development copy on another port gets its own
    port = urlsplit(url).port
    app = Gtk.Application(application_id=APP_ID if port == 8787 else "%s.port%s" % (APP_ID, port))
    app.connect("activate", on_activate)
    return app.run(None)


def main(argv):
    if len(argv) != 1:
        print(__doc__, file=sys.stderr)
        return 2
    try:
        load_toolkit()
    except (ImportError, ValueError) as e:
        print("WebKitGTK window not available: %s" % e, file=sys.stderr)
        return 1
    return 0 if argv[0] == "--check" else run(argv[0])


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
