"""The big number on each display for "Identify" on the Displays page.

Like app_window.py: runs as the desktop user on the *system* Python, because GTK
comes from the distro's packages, and imports nothing from the rest of the app.

    identify_window.py '[{"x": 0, "y": 0, "text": "1"}]' <seconds>
    identify_window.py --check     exit 0 if this system can show it

GTK can't place a window at a spot on Wayland, only full screen on a given
display, so each number sits in a corner of a see-through full-screen window.
"""
import json
import sys

CSS = b"""
window { background: transparent; }
label { background: rgba(20, 22, 28, 0.94); color: #fff; font: bold 120px sans-serif; padding: 24px 64px; border-radius: 16px; }
"""


def load_toolkit():
    import gi
    gi.require_version("Gdk", "3.0")
    gi.require_version("Gtk", "3.0")
    from gi.repository import Gdk, GLib, Gtk
    return Gdk, GLib, Gtk


def run(signs, seconds):
    Gdk, GLib, Gtk = load_toolkit()
    GLib.set_prgname("coolpilot-identify")
    if not Gtk.init_check(None)[0]:
        return 1
    screen, display = Gdk.Screen.get_default(), Gdk.Display.get_default()
    style = Gtk.CssProvider()
    style.load_from_data(CSS)
    Gtk.StyleContext.add_provider_for_screen(screen, style, Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION)
    places = [display.get_monitor(i).get_geometry() for i in range(display.get_n_monitors())]
    for sign in signs:
        if not places:
            break
        # the display whose corner is nearest: some desktops count positions a little differently
        index = min(range(len(places)), key=lambda i: abs(places[i].x - sign["x"]) + abs(places[i].y - sign["y"]))
        window = Gtk.Window(title="CoolPilot display number", decorated=False, accept_focus=False, skip_taskbar_hint=True)
        window.set_visual(screen.get_rgba_visual() or screen.get_system_visual())
        window.set_app_paintable(True)
        window.add(Gtk.Label(label=sign["text"], halign=Gtk.Align.START, valign=Gtk.Align.END, margin=48))
        window.fullscreen_on_monitor(screen, index)
        window.show_all()
    GLib.timeout_add(int(seconds * 1000), Gtk.main_quit)
    Gtk.main()
    return 0


if __name__ == "__main__":
    try:
        if sys.argv[1:] == ["--check"]:
            load_toolkit()
            sys.exit(0)
        sys.exit(run(json.loads(sys.argv[1]), float(sys.argv[2])))
    except (ImportError, ValueError, IndexError) as e:
        print(f"can't show the numbers: {e}", file=sys.stderr)
        sys.exit(1)
