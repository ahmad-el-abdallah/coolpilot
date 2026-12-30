.pragma library
// What Ctrl+K finds besides the pages and the laptop's settings.
// `page`: where it goes (and `anchor`, the part of the page to scroll to); `action`: what it does
// on the laptop right away, and `done` what it says afterwards.

var PAGE_KEYWORDS = {
    dashboard: "home overview sensors temperature live stability",
    stability: "stability safe workaround freeze crash protect configure preset cool",
    power: "silent quiet mode ghz frequency boost watts tdp",
    fans: "fan curve rpm noise cooling",
    gpu: "nvidia rtx graphics",
    battery: "charge limit brightness keyboard backlight screen",
    input: "touchpad mouse pointer speed sensitivity keyboard rgb color backlight lighting aura effect",
    displays: "monitor screen resolution scale refresh rate arrangement position primary main mirror duplicate extend project external hdmi",
    workspaces: "workspace switch move window desktop hyprland",
    nightlight: "blue light filter hyprsunset warm screen color temperature schedule night",
    processes: "memory ram process top htop clean drop caches",
    docker: "container docker compose start stop restart logs resources cpu memory",
    vibe: "vibe code projects development github git repositories repos clone folder icon install setup gh",
    vms: "virtual machine vm virtualbox vbox kali linux windows 10 11 iso install aborted crash snapshot memory resize screen window size",
    "omega-agent": "omega agent llm ai model qwen cuda setup install local chat gguf",
    wipe: "wipe shred secure delete erase overwrite files folders free space privacy recover recovery undelete restore lost deleted photos ssd drive usb hdd",
    profiles: "save preset boot startup backup restore export import file reinstall",
    alerts: "alerts notifications notify desktop popup warning hot temperature battery",
    system: "serial bios warranty info model"
}
// Which page shows the settings of each group.
var GROUP_PAGE = { power: "power", cpu: "power", gpu: "gpu", battery: "battery", display: "battery" }

function go(id, title, hint, keywords, page, anchor) { return { id: id, title: title, hint: hint, keywords: keywords, page: page, anchor: anchor || "" } }
function act(id, title, keywords, method, path, body, done) { return { id: id, title: title, hint: "Action", keywords: keywords, action: { method: method, path: path, body: body || {}, done: done } } }

function extras() {
    const items = [
        act("a-stab-on", "Turn Stability mode on", "crash freeze workaround safe cool", "POST", "/stability", { enabled: true }, "Stability mode on"),
        act("a-stab-off", "Turn Stability mode off", "restore normal", "POST", "/stability", { enabled: false }, "Stability mode off")
    ]
    for (const p of ["Quiet", "Balanced", "Performance", "Gaming", "Factory defaults"])
        items.push(act("a-prof-" + p, "Apply " + p + " profile",
            "profile preset mode " + (p === "Quiet" ? "silent" : "") + " " + (p === "Performance" ? "turbo" : "") + " " + (p === "Gaming" ? "game games fps best performance max" : "") + " reset",
            "POST", "/profiles/" + encodeURIComponent(p) + "/apply", {}, p + " applied"))
    items.push(go("fan-mode", "Fan mode: Default / Stability / Performance", "Fans", "fan default factory stability performance curve noise freeze", "fans"))
    items.push(go("factory-reset", "Reset everything to default", "Dashboard", "factory reset default first boot undo restore", "dashboard", "factory-reset"))
    items.push(go("fan-1", "CPU fan curve", "Fans", "fan curve noise rpm", "fans", "fan-1"))
    items.push(go("fan-2", "GPU fan curve", "Fans", "fan curve noise rpm", "fans", "fan-2"))
    items.push(go("pointer-touchpad", "Touchpad speed", "Input & Keyboard", "touchpad pointer sensitivity slow fast", "input", "pointer-touchpad"))
    items.push(go("pointer-mouse", "Mouse speed", "Input & Keyboard", "mouse pointer sensitivity slow fast", "input", "pointer-mouse"))
    items.push(go("keyboard-rgb", "Keyboard lighting color & effect", "Input & Keyboard", "rgb color effect static breathing strobe aura", "input", "keyboard-rgb"))
    items.push(go("hypr-input-lua", "Edit, apply or download Hyprland input.lua", "Input & Keyboard", "hyprland lua edit apply replace export share omarchy config download", "input", "hypr-input-lua"))
    items.push(go("display-canvas", "Arrange displays", "Displays", "monitor screen resolution refresh rate scale orientation drag position mirror duplicate extend second main primary project", "displays", "display-canvas"))
    items.push(go("workspace-grid", "Switch or move windows between workspaces", "Workspaces", "workspace window move switch desktop", "workspaces", "workspace-grid"))
    items.push(go("nightlight-page", "Night Light (blue light filter)", "Night Light", "blue light filter hyprsunset warm temperature schedule night", "nightlight"))
    items.push(act("a-full-once", "Charge to 100% once", "battery full trip charge limit 100", "POST", "/battery/full-once", { enabled: true }, "Charging to 100% once"))
    items.push(go("backup", "Export or import settings (backup)", "Profiles & backup", "backup restore export import file save reinstall distro", "profiles", "backup"))
    items.push(go("alerts-test", "Send a test alert", "Alerts", "notification desktop popup test", "alerts"))
    items.push(act("a-alerts-on", "Turn desktop alerts on", "notifications enable", "POST", "/alerts", { enabled: true }, "Desktop alerts on"))
    items.push(act("a-alerts-clear", "Clear recent alerts", "notifications history delete remove", "DELETE", "/alerts/recent", {}, "Recent alerts cleared"))
    items.push(act("a-alerts-off", "Turn desktop alerts off", "notifications disable mute silence", "POST", "/alerts", { enabled: false }, "Desktop alerts off"))
    items.push(go("processes-page", "Memory processes & clean RAM", "Processes", "memory ram process top htop clean drop caches free", "processes"))
    items.push(act("a-clean-ram", "Clean RAM (drop caches)", "memory ram clean drop caches free", "POST", "/processes/clean", {}, "RAM caches dropped"))
    items.push(go("docker-page", "Docker containers", "Docker", "container docker compose start stop restart logs resources cpu memory", "docker"))
    items.push(go("docker-stats", "Docker resource usage", "Docker", "docker stats cpu memory network disk", "docker"))
    items.push(go("vm-kali", "Set up Kali Linux in a virtual machine", "Virtual machines", "virtualbox vm kali linux install create new iso", "vms", "vm-create"))
    items.push(go("vm-windows", "Set up Windows in a virtual machine", "Virtual machines", "virtualbox vm windows 10 11 install create new iso", "vms", "vm-create"))
    items.push(go("vm-size", "Change a virtual machine's screen size or settings", "Virtual machines", "virtualbox vm window resize resolution memory processors ram cpu snapshot start stop", "vms"))
    items.push(go("vibe-setup", "Set up or repair Vibe", "Set up Vibe", "vibe code projects development github git repositories clone install update folder icon", "vibe"))
    items.push(act("vibe-open", "Open Vibe", "vibe code projects github repositories", "POST", "/vibe/open", {}, "Opening Vibe"))
    items.push(go("omega-agent-setup", "Set up Omo Agent (local AI)", "Omo Agent", "omega agent llm ai model qwen cuda install setup repair reinstall distro", "omega-agent"))
    items.push(go("omega-agent-open", "Open Omo Agent", "Omo Agent", "omega agent llm ai chat qwen", "omega-agent"))
    items.push(go("wipe-files", "Wipe files securely", "Wipe & recover", "wipe shred secure delete erase overwrite files folders privacy", "wipe", "wipe"))
    items.push(go("wipe-space", "Wipe free space of a drive", "Wipe & recover", "wipe free space deleted files overwrite drive ssd hdd usb", "wipe", "wipe"))
    items.push(go("recover-files", "Recover deleted files", "Wipe & recover", "recover recovery undelete restore bring back lost deleted files photos folders old hard disk drive usb stick formatted", "wipe", "recover"))
    return items
}

// The words typed match when every one is somewhere in the item; a hit in the title counts double.
function search(items, query) {
    const words = query.toLowerCase().split(/\s+/).filter(w => w !== "")
    if (!words.length) return items.slice(0, 12)
    const hits = []
    for (const it of items) {
        const hay = (it.title + " " + it.hint + " " + it.keywords).toLowerCase()
        const title = it.title.toLowerCase()
        let score = 0, all = true
        for (const w of words) {
            if (hay.indexOf(w) < 0) { all = false; break }
            score += title.indexOf(w) >= 0 ? 2 : 1
        }
        if (all) hits.push({ it: it, score: score })
    }
    hits.sort((a, b) => b.score - a.score)
    return hits.slice(0, 12).map(h => h.it)
}
