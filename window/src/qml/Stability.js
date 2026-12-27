.pragma library
// What the Stability page says about each protection, and its quick setups
// (frontend/src/features/power/stabilityContent.ts).

var MIN = "__min__" // "the lowest the firmware allows right now"

var INFO = {
    platform_profile: { title: "Silent power mode", short: "Mode",
        helps: "Firmware lowers its power targets and runs the fans slower — the base of Stability mode.",
        costs: "Lower sustained speed. Fans are quieter, so the laptop runs warmer under long heavy loads." },
    cpu_boost: { title: "No CPU boost", short: "Boost",
        helps: "Stops sudden jumps to ~4.5 GHz — the fastest way the chip heats up and cools down again.",
        costs: "Single-core work (opening apps, browsing, most everyday tasks) roughly 25–35% slower." },
    cpu_max_mhz: { title: "CPU speed cap", short: "Max speed",
        helps: "Hard ceiling on the CPU clock: less heat and less current through the chip.",
        costs: "The lower the cap, the slower. Below ~2.5 GHz everyday apps start to feel sluggish." },
    epp: { title: "Energy-saving CPU behaviour", short: "Energy pref.",
        helps: "The CPU only raises its clock when it really has to.",
        costs: "A small delay when opening apps or switching tasks." },
    ppt_pl1: { title: "CPU sustained power", short: "PL1",
        helps: "Caps long-term CPU watts — the main source of heat during long jobs.",
        costs: "Long multi-core jobs (compiling, video export, Docker builds) take longer." },
    ppt_pl2: { title: "CPU burst power", short: "PL2",
        helps: "Caps the ~2-minute bursts at the start of heavy work.",
        costs: "Short heavy tasks finish a bit slower." },
    ppt_pl3: { title: "CPU peak power", short: "PL3",
        helps: "Caps split-second current spikes through the CPU power connections.",
        costs: "Barely noticeable." },
    gpu_dynamic_boost: { title: "GPU Dynamic Boost", short: "Dynamic Boost",
        helps: "Stops the NVIDIA GPU borrowing extra watts from the CPU budget.",
        costs: "A few percent lower FPS in games. (The firmware already turns it off on battery.)" },
    gpu_temp_target: { title: "GPU temperature target", short: "Temp target",
        helps: "The GPU slows itself down earlier to stay cooler.",
        costs: "Lower FPS during long gaming sessions." },
    charge_limit: { title: "Battery charge limit", short: "Charge limit",
        helps: "Less battery wear and less heat while plugged in (see battery health on the Battery page).",
        costs: "About 20% less runtime off the charger. Switch it off before a long day away from power." }
}
var SECTION_TITLES = { heat: "Heat & power", cpu: "CPU", limits: "Power limits", gpu: "GPU", battery: "Battery" }
var POWER_DEPENDENT = ["ppt_pl1", "ppt_pl2", "ppt_pl3", "gpu_dynamic_boost", "gpu_temp_target"]

var PRESETS = [
    { id: "light", title: "Light", text: "Only silent mode, no boost and the charge limit. Smallest slowdown.",
      items: {
        platform_profile: { enabled: true, value: "quiet" }, cpu_boost: { enabled: true, value: false },
        charge_limit: { enabled: true, value: 80 }, cpu_max_mhz: { enabled: false }, epp: { enabled: false },
        ppt_pl1: { enabled: false }, ppt_pl2: { enabled: false }, ppt_pl3: { enabled: false },
        gpu_dynamic_boost: { enabled: false }, gpu_temp_target: { enabled: false } },
      fans: { enabled: false } },
    { id: "recommended", title: "Recommended", text: "Balanced protection for daily use until the repair." },
    { id: "max", title: "Maximum protection", text: "Coolest and slowest: 2.5 GHz cap, 25 W CPU, cooler fan curve.",
      items: {
        platform_profile: { enabled: true, value: "quiet" }, cpu_boost: { enabled: true, value: false },
        cpu_max_mhz: { enabled: true, value: 2500 }, epp: { enabled: true, value: "power" },
        ppt_pl1: { enabled: true, value: 25 }, ppt_pl2: { enabled: true, value: 35 }, ppt_pl3: { enabled: true, value: 35 },
        gpu_dynamic_boost: { enabled: true, value: MIN }, gpu_temp_target: { enabled: true, value: MIN },
        charge_limit: { enabled: true, value: 80 } },
      fans: { enabled: true, preset: "cool" } }
]

var MODE_LABELS = { quiet: "Silent", balanced: "Balanced", performance: "Turbo" }

// A setting's value the way the page writes it.
function formatValue(item, v) {
    const s = item.setting
    if (v === MIN) return item.target !== null && item.target !== undefined ? "lowest allowed (" + formatValue(item, item.target) + ")" : "lowest allowed"
    if (typeof v === "boolean") return v ? "on" : "off"
    if (s.unit === "MHz") return (Number(v) / 1000).toFixed(2) + " GHz"
    if (typeof v === "number") return v + (s.unit ? " " + s.unit : "")
    return MODE_LABELS[String(v)] || String(v).replace(/_/g, " ")
}
