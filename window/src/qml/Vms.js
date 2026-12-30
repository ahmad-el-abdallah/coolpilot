.pragma library
// The words and checks of the Virtual machines page.

var STATES = {
    running: ["running", "good"], paused: ["paused", "warn"], saved: ["saved", "info"], poweroff: ["off", ""], aborted: ["stopped unexpectedly", "bad"],
    inaccessible: ["files missing", "bad"], starting: ["starting…", "warn"], stopping: ["stopping…", "warn"], saving: ["saving…", "warn"], restoring: ["restoring…", "warn"]
}
function state(m) { return m.installing && m.state === "running" ? ["installing by itself…", "warn"] : STATES[m.state] || [m.state, "warn"] }

var FRONTENDS = { separate: "Protected window", gui: "Normal window", headless: "No window", "default": "VirtualBox's default" }
var AUDIO = { pulse: "PulseAudio / PipeWire", alsa: "ALSA", "default": "Automatic", "null": "No sound", none: "No sound" }
var NETWORKS = { nat: "NAT", bridged: "Bridged", none: "No network" }
var SHARING = { disabled: "Off", hosttoguest: "Into the machine", guesttohost: "Out of the machine", bidirectional: "Both ways" }
var GRAPHICS = { vmsvga: "VMSVGA (Linux)", vboxsvga: "VBoxSVGA (Windows)", vboxvga: "VBoxVGA (old systems)" }
var SIZES = ["1280x720", "1366x768", "1600x900", "1920x1080", "2560x1440"]
var WINDOWS_PAGE = "https://www.microsoft.com/en-us/software-download/windows10ISO"
var DOWNLOADS_PAGE = "https://www.virtualbox.org/wiki/Linux_Downloads"

function gb(mb) { return (mb / 1024).toFixed(mb % 1024 ? 1 : 0) + " GB" }
function bytes(n) { return n === null || n === undefined ? "—" : (n / 1e9).toFixed(n < 1e10 ? 1 : 0) + " GB" }

// What may go wrong with these choices, one sentence each. They stay possible.
function warnings(s, host, off) {
    const list = []
    if (s.frontend === "gui") list.push("Normal window: when VirtualBox's window crashes, the machine stops with it (\"Aborted\") and unsaved work is lost.")
    if (s.audio === "alsa") list.push("ALSA sound: it takes the sound card for itself and has been unreliable on desktops with PipeWire.")
    if (s.accelerate3d) list.push("3D acceleration: faster graphics, but a common cause of crashes and black screens.")
    if (host && s.cpus > host.cores) list.push("More processors than this computer has cores (" + host.cores + "): both get slower.")
    if (host && s.memory > host.memory * .6) list.push("More than half of this computer's memory (" + gb(host.memory) + "): it may freeze or end programs.")
    else if (host && off && s.memory > host.memory_free) list.push("Only " + gb(host.memory_free) + " of memory is free right now: close something before starting it.")
    return list
}

// "Windows 10", "Windows 10 2", ...: a name no machine has yet
function freeName(name, machines) {
    const taken = machines.map(m => (m.name || "").toLowerCase())
    let n = name
    for (let i = 2; taken.indexOf(n.toLowerCase()) >= 0; i++) n = name + " " + i
    return n
}

// The installer that most likely belongs to this system
function guessIso(preset, installers) {
    const looks = { kali: /^kali-linux.*installer(?!-netinst).*\.iso$/i, windows: /^win.*\.iso$/i }[preset]
    const found = looks ? installers.filter(i => looks.test(i.name)) : []
    return found.length ? found[found.length - 1].path : ""
}

// The offered size a screen has, give or take the pixels a scaled desktop rounds away, or ""
function sizeOf(w, h) { return SIZES.find(s => Math.abs(size(s)[0] - w) <= 8 && Math.abs(size(s)[1] - h) <= 8) || "" }

// "1280 x 720" -> [1280, 720], or null
function size(text) {
    const m = /^\s*(\d{3,4})\s*[x×*, ]\s*(\d{3,4})\s*$/i.exec(text)
    return m ? [Number(m[1]), Number(m[2])] : null
}
