# Pages Reference (19)

All pages accessible via sidebar navigation or `Ctrl+K` search.

---

## 1. Dashboard
**Live overview** with sparklines (90s history):
- **Stability mode** hero card — toggle on/off
- **CPU** — temp, clock, usage, load
- **GPU** — temp, power, usage (shows 💤 when suspended)
- **Battery** — charge, draw, health, "Charge to 100% once" widget
- **Cooling** — CPU/GPU fan RPM, SSD temp
- **Memory (RAM)** — used/total/available %, module temps, usage sparkline
- **Quick mode switch** — Stability, Quiet, Balanced, Performance, Gaming
- **Factory reset** — modal with options

---

## 2. Stability Mode
**Configurable protections** against freezes/resets:
- **Sections**: Heat, CPU, Limits, GPU, Battery, Fans
- Each item: enable/disable, customize value, see recommended
- **Live apply**: changes take effect immediately while Stability is on
- **Disable item** → restores pre-Stability value
- **Fans**: enable/disable + choose preset (stability/silent/balanced/performance/cool/max)
- **Boot toggle**: apply Stability at startup
- **Status badges**: applied / different / off / firmware / unsupported

---

## 3. Power & CPU
**Performance mode & CPU tuning**:
- Platform profile (Silent/Quiet/Balanced/Performance/Turbo)
- CPU boost on/off
- CPU max/min frequency (MHz)
- CPU energy preference (power/balance_performance/performance)
- CPU power limits (PL1/PL2/PL3 in watts) — from asus-armoury
- Shows 🔒 when firmware locks range (on battery)

---

## 4. Fans
**Custom fan curves** (ASUS hwmon `asus_custom_fan_curve`):
- **2 fans**: CPU fan, GPU fan
- **8-point curves**: temp (°C) vs PWM (0-255), must be monotonic
- **Presets**: stability, silent, balanced, performance, cool, max
- **Modes**: Default (factory), Stability (anti-freeze), Performance (faster, for long heavy loads), Custom (user)
- **Visual editor**: drag points, real-time preview
- **Reset** → factory curves

---

## 5. GPU
**NVIDIA GPU limits** (asus-armoury):
- GPU Dynamic Boost (watts) — extra power borrowed from CPU budget
- GPU temperature target (°C) — throttles to stay under
- Shows current power state, temp, watts, usage, P-state
- 🔒 when locked on battery (Dynamic Boost = 0W)

---

## 6. Battery & Display
- **Charge limit** (20-100%) — extends battery life when plugged in
- **Charge to 100% once** — temporary override for trips
- **Screen brightness** (sysfs backlight)
- **Keyboard backlight** (0-max brightness)
- **Panel overdrive** (on/off) — faster pixel response

---

## 7. Input & Keyboard
- **Touchpad speed** (-1.0 to 1.0) — Hyprland/Sway/GNOME/KDE/X11
- **Mouse speed** (-1.0 to 1.0) — same backends
- **Keyboard RGB**: mode (static/breathing/color_cycle/strobe), color, speed
- **Hyprland input.lua**: shows `~/.config/hypr/input.lua` in an editor. **Apply changes** replaces the file with what the editor holds,
  **Apply a file…** with another file. Both ask first, back up the old one (`input.lua.bak.<time>`) and run `hyprctl reload`, so no restart
  is needed. If Hyprland then reports a new error, the old file is put back and the reason stays under the editor, with the text still
  there to correct. **Download** and **Copy** share the file as it is saved. A file changed elsewhere never replaces what is being typed

---

## 8. Displays
**Like Windows' display settings**, on Hyprland, GNOME, KDE Plasma, Sway and X11 desktops:
- **Numbered displays** on a canvas: click one to select it, drag it to where it stands, *Apply*. A display always lands against
  another one, never apart or on top. **Identify** shows each number on its display.
- **Multiple displays**: *Duplicate*, *Extend* or *Show only on N*. Extend goes back to the last extended arrangement.
- **Selected display**: main display, scale (Windows' steps, moved to the nearest that divides the screen into whole pixels),
  resolution, refresh rate, orientation. With 3 or more: duplicate or disconnect just this one.
- **Keep these display settings?** The service undoes a change after 15 s unless it's kept, also when the page is on the display
  that went dark. GNOME asks this itself. A change the desktop doesn't carry out is undone at once, with a message.
- **Plugging in and out**: each set of monitors gets its own arrangement back, and if the only display that was on is unplugged,
  the others are switched on. GNOME and Plasma do this themselves.
- **Per desktop**: Sway duplicates with the package `wl-mirror`. X11 has no scale per display. GNOME and X11 duplicate at the
  largest resolution both displays have. Not supported: other Wayland compositors (niri, COSMIC, labwc, ...).
- API: `GET /api/monitors`, `POST /api/monitors/arrange` (`{monitors: [{name, ...only what changes}], confirm}`),
  `/project` (`{mode: extend|duplicate|only, name, confirm}`), `/keep`, `/revert`, `/identify`. CLI: `coolpilot display`.

---

## 9. Workspaces (Hyprland only)
**Live workspace switcher** (10 fixed slots):
- Shows windows per workspace (title, class, floating)
- Click to switch workspace
- Drag window → move to workspace (with follow option)
- Uses `hyprctl dispatch hl.dsp.focus/move` (Lua expressions)

---

## 10. Night Light (Hyprland only)
**Blue-light filter** via `hyprsunset` daemon:
- **Modes**: Off, Permanent, Schedule (day/night temps + times)
- Config: `~/.config/hypr/hyprsunset.conf` (profile blocks)
- Live IPC: `hyprctl hyprsunset temperature <N>` / `identity`
- **Any config change restarts daemon** (config only read at startup)
- Autostart via `o.launch_on_start("hyprsunset")` in `autostart.lua`
- Foreign profiles (e.g., Omarchy default) commented out when active

---

## 11. Processes
**Memory process viewer & cache cleaner**:
- **Table**: PID, Name, RSS (GB), %MEM, Command (sortable, filterable)
- **Swap info**: used/total/free + percentage
- **Clean RAM button**: drops caches (`echo 3 > /proc/sys/vm/drop_caches`)
- **Compact memory option**: also runs `compact_memory` (may stall briefly)
- **Safe**: only frees cached pages (pagecache, dentries, inodes), not app memory
- Accessible from Dashboard RAM card + Ctrl+K search

---

## 12. Alerts
**Desktop notifications** for:
- CPU hot (configurable threshold)
- Battery low (configurable 5–50 %, only while unplugged, once per discharge)
- Stability mode off
- **Per-user delivery** (finds all logged-in sessions)
- **Test button** — sends test notification
- **Backends**: `notify-send` (libnotify), GNOME/KDE native, mako/dunst/swaync

---

## 13. Profiles & Backup
- **Built-in profiles**: Stability, Quiet, Balanced, Performance, Gaming, Factory defaults
- **Save current** as named profile (optional: include fans)
- **Apply** profile — sets all settings + fan mode + charge limit
- **Boot profile** — apply at startup
- **Export/Import** — full settings backup (JSON)
- **Factory reset** — everything to first-boot state (optionally delete profiles)

---

## 14. System & Warranty
- **Device info**: model, vendor, serial, BIOS, CPU, kernel, uptime
- **CPU driver/governor** (amd_pstate, intel_pstate, etc.)
- **GPU state** (active/suspended)
- **Conflicting tools** warning (asusd, TLP, etc.)
- **Warranty tracker**: start/end date, territory, notes
- **Feature availability** badges (fan curves, GPU mode switch)

---

## 15. Docker
- **Daemon**: *Now* — Start / Stop; *On boot* — "Start at boot" switch (`systemctl enable/disable docker docker.socket`, OpenRC `rc-update`)
- **Containers**: grouped by app (Docker Compose project) in collapsible sections with Start/Restart/Stop-all per app, plus a flat "All" view; start/stop/restart/pause/remove, per-container **Auto-start** switch (restart policy `unless-stopped`/`no`), detail drawer (config, network, storage, limits, logs, exec)
- **Resources**: live CPU/memory/net/disk (polled only while this tab is open)
- **Images / Networks / Volumes**: list, pull/create, remove
- **System**: disk usage and prune

## 16. Set up Vibe
Installs [Vibe](https://github.com/ahmad-el-abdallah/vibe), a native desktop app that shows all your GitHub repositories and clones
them into one folder. Same pattern as Omo Agent.
- **Status badges**: Vibe folder, folder icon, Git, GitHub CLI, GitHub account (only the name, from `gh config get`), Vibe app
- **Set up or repair**: opens Vibe's `install.sh` **in a terminal in your desktop session** (`xdg-terminal-exec`, as your user, not root).
  Uses `~/Documents/vibe/install.sh` when it is there, else the one on GitHub. Options: the folder for clones (`--folder`), its icon in the
  file manager (`--no-folder-icon`), and keeping Vibe's own code in `~/Documents/vibe` (`--source`).
- **The folder** must be inside your home, also after following links; it is checked in `vibe_app.check_folder` and quoted. It is the only
  text from the page that reaches a command line.
- **Progress** comes from `~/.local/share/vibe/setup.status` (`running|ok|failed`) and `install.log`, polled every 2 s. A `running` status
  older than 2 h counts as a leftover.
- **Open Vibe** starts the installed command in your session. That is `vibe`, or `vibe-app` when another program already had the name:
  only a command listed in `~/.local/share/vibe/installed` counts as ours.
- **Remove** runs Vibe's own `uninstall.sh` as your user. It removes only what the installer made; the folder and every project stay.
- API: `GET /api/vibe`, `POST /api/vibe/setup` (`{folder, folder_icon, source}`), `POST /api/vibe/open`, `POST /api/vibe/remove`.

## 17. Omo Agent
Sets up Omo Agent (a local LLM engine) with the public installer
[ahmad-el-abdallah/omo-agent](https://github.com/ahmad-el-abdallah/omo-agent).
- **Status badges**: NVIDIA driver, CUDA toolkit (`/opt/cuda/bin/nvcc`), engine built, default model, Omo Agent app, running now
- **Models**: every model in `~/omo-models` (the folder the installer imports into and the Omo Agent window's picker lists), with
  the picker's name (`omega_gguf.name` in its `config.json`), its size, a **default** badge (the window's `model` in
  `~/.config/omo-agent/config.json`) and a **running now** badge (from `/tmp/omega-serve-<port>.pid`, `<pid> <model>`, checked
  against `/proc/<pid>/cmdline` holding `serve` or `web`; it follows a switch in the window's picker). **Make default** rewrites
  only that config's `model` (atomically, other keys kept, owned by your user) and only to one of the listed folders; it applies
  the next time the window starts.
- **Set up / repair**: opens the installer **in a terminal in your desktop session** (`xdg-terminal-exec`, as your user, not root), so
  the sudo password prompt works. Options: which model to download (`install.sh --model`: **Fast** IQ2_XS 24 GB, about 31 tok/s on
  this laptop, default; **Quality** IQ3_S 31 GB, about 11 tok/s; **Both** 44 GB, one 11.5 GB file shared; **No model**), shown with
  a table of the differences, and CPU only.
  Progress comes from `~/.local/share/omo-agent/setup.status` (`running|ok|failed`) and `install.log`, polled every 2 s.
  A `running` status older than 6 h counts as a leftover. Uses the local `~/omo-agent` (or `~/Vibe/omo-agent`, `~/Documents/omo-agent`),
  else downloads the installer from GitHub.
- **Open Omo Agent**: starts `~/.local/bin/omo-agent` in your session
- API: `GET /api/omega-agent`, `POST /api/omega-agent/setup` (`{variant, cpu}`: `variant` one of `none|fast|quality|both`, `cpu` a boolean;
  the older `{model: bool}` still means fast/none), `POST /api/omega-agent/default` (`{path}` of a listed model), `POST /api/omega-agent/open`.
  Set up needs an installer that knows `--model` (Omo Agent): the local checkout, else the one on GitHub.

---

## 18. Wipe & recover
Two sides, chosen at the top: **Wipe** and **Recover deleted files**. The page id is `wipe`.

### Wipe
Overwrites files and folders where they are stored, then deletes them, and tells you **before** you confirm how sure it can be that they are gone.
- **Add** files and folders with the built-in browser (the window picks real paths) or by pasting a path. Every line is reviewed first: nothing changes until you confirm.
- **Badges**: *Wiped* (overwritten in place on a drive that keeps nothing else), *Cleaned* (overwritten, but the drive may keep a hidden copy: SSD, USB stick or adapter, snapshot, small file, attached data), *Deleted* (only deleted: copy-on-write, compressed, shared or network storage), *Blocked* (system files, the home folder, a mounted drive). After the wipe the badge shows what was kept, and anything left behind is listed with the reason.
- **Cautions** before confirming: other names (hard links) that share the contents, programs that have it open, read-only items (ticking the box deletes them too), items inside a folder that will be kept.
- **Wipe free space**: fills a drive with random data in a hidden `.coolpilot-wipe-free-XXXXXXXX` folder and deletes it again, which overwrites what deleted files left behind. The system drive keeps 5 GiB free; btrfs stops when its metadata runs low; the computer is kept awake (logind inhibitor); *Stop* cleans up. Offered after a wipe that could not be sure. Hours on a big drive, and wear on an SSD.
- **Trash**: lists what is in the user's own trash: `~/.local/share/Trash`, each local drive's `.Trash-<uid>` (and `.Trash/<uid>` when `.Trash` is a real sticky folder), and `$RECYCLE.BIN`. Only the top level is read (file sizes, no folder totals), with where it came from and when it was deleted, from the `.trashinfo` or `$I` record. *Add* / *Add all* put items in the review list like any other. The matching record (`.trashinfo`, or the `$I` file) is reviewed with the item and wiped with it, **only once the item itself is gone** and only if the record is still the one that was reviewed; the result says *removed* (with how sure that wipe of the small record was), *kept* or *failed*. Tests set `COOLPILOT_WIPE_TRASH_TOPS` (colon-separated drives, empty for none) so they never read the real drives; the root service never sets it. Adding a trash folder as a whole (`Trash`, `files`, `info`, `.Trash…`, `$RECYCLE.BIN`) is refused, because it would leave the records behind. Limits: the home trash's `directorysizes` cache still names wiped folders; `$RECYCLE.BIN` accounts can't be told apart from Linux users, so every SID folder the user can read and write is listed and labelled by its SID; network drives are not searched. API: `GET /api/wipe-files/trash`.
- **Encrypted drives** (LUKS or VeraCrypt, as the helper detects): a banner above the list when any listed item is on one, and the free-space dialog for one, say plainly that encryption is the best protection for deleted data (unreadable without the key, only while locked), that *Cleaned* matters less there, and that the drive's own secure erase is the step before selling it. One text (`ENCRYPTED_NOTE` in `WipeText.js`).
- **Leftovers**: an interrupted free-space wipe leaves a folder that fills the drive; the page finds it and offers to remove it.
- **Find deleted files** (a card on the page; **disk images only**, one filesystem per image): a read-only scan with The Sleuth Kit (`fls`, `icat`, optional package `sleuthkit`; `coolpilot-wipe find <image> [--json]` does the same). It opens nothing for writing and the page can't make it wipe anything. For each deleted file it reads the first 64 KiB back and says **May still be there** (contents read back, nothing marks them wiped), **Partly overwritten**, **Wiped**, **Name only** (nothing readable) or **Too small to tell** (under 16 bytes). Proved in `ONLY=find wipe/tests/disk-proof` on ext4, NTFS, exFAT and FAT32 images: on NTFS, exFAT and FAT32 a deleted file is listed and reads back whole; after a free-space wipe it is still listed (names and sizes stay in the filesystem's records) but reads back as wiped (exFAT may say *partly*, where the filesystem reused a few blocks for its own records); on ext4 nothing is listed, because the kernel clears the inode on delete. **The wipe tag (a decision, and its price):** a scan can't tell random overwriting from real contents, so every write of CoolPilot's wipes (files and free space) stamps `COOLWIPE` plus its complement (16 bytes) at every 4 KiB of the file offset, the rest random (`noise.h`). A scan calls only space with that tag *Wiped*; space overwritten by another tool reads as *May still be there*, so it never claims the opposite of what it can show. Anyone who looks can also see that a drive was wiped with CoolPilot. "May still be there" is not a promise that a file can be restored. Not built: scanning a raw drive (needs root or the `disk` group, and the helper never runs as root; a separate read-only polkit helper would be needed), a deep scan by file type, partitioned images (scan one filesystem). Wiping a found file is "wipe the drive's free space", never a write to its old blocks.
- Backups, cloud copies, snapshots, thumbnails, remapped sectors and an SSD's spare area are never reached. Before selling an SSD, use the drive's own secure erase.

The service is root, but wiping is not: the window starts `coolpilot-wipe` (`wipe/`, C++ with Qt Core), started **as the logged-in desktop user** (`window/src/tools/wipe.cpp`). It speaks JSON lines, wipes only what it reviewed first (the page can't name a path to wipe), refuses system folders and the home folder, and is built by `install.sh` when CMake and Qt 6 are present. Without it the page says it isn't installed. `trash.cpp` finds the trash folders (see Trash above). `wipe/tests/disk-proof` proves the wipe on ext4, NTFS, exFAT, FAT32, XFS and btrfs disk images in a throwaway VM, never on real drives.

### Recover deleted files
Opens a hard disk, a USB stick or a disk image, lists deleted files that may come back, and copies them to **another** drive. It only ever reads the drive.
- **Drives** appear by themselves when plugged in, each with an honest chance: *Good* (hard disks, USB sticks), *Uncertain* (an SSD behind a USB adapter, a hard disk that takes TRIM), *Poor* (an SSD that gets TRIM). The drive this computer runs from can't be opened. **Open** unmounts the drive and asks for the password (UDisks2).
- **Quick scan**: what the filesystem remembers about deleted files, with names and folders (NTFS, FAT, exFAT; HFS+ untested). ext4 remembers nothing, and Linux's own NTFS driver erases the names. **Deep scan**: also reads the whole drive with PhotoRec and finds files by their contents, without names; hours on a large hard disk. A drive that was formatted, or whose filesystem isn't one of these, also lists files that were never deleted.
- **Copy the drive first**: for a failing drive, with GNU ddrescue, into an image on another drive. It can be stopped and goes on later; afterwards everything is read from the copy.
- **Labels** before restoring: *Good*, *Unchecked*, *Damaged*, *Only the name*. None is a promise. After restoring: *verified* (a checksum inside the file proves it whole: PNG, ZIP, office documents, gzip), *restored* (can't be proved, so open the important ones), *damaged*, *failed*. Each restore makes a new folder with a `CoolPilot report.txt`.
- **Refused**: writing to the drive that is being recovered. **Not possible yet**: encrypted parts (LUKS, BitLocker), names from ext4 or from a formatted drive ([file-recovery-plan.md](file-recovery-plan.md)).
- Closing the window while it copies, scans or restores asks first.
- API, answered by the window (`window/src/tools/recover.cpp`): `GET /api/recover` (the state), `GET /api/recover/drives`, `GET /api/recover/places` (where to restore to), `GET /api/recover/results?text=&kind=&state=&sort=&from=&count=`, and `POST /api/recover/` + `open` (`{drive}` or `{image}`), `scan` (`{deep}`), `copy` (`{folder}`), `restore` (`{folder, ids}` or `{folder, state, kind, text}`), `stop`, `close`.

The helper is `coolpilot-recover` (`recover/`, with its own README), started as the desktop user. `install.sh` builds it when The Sleuth Kit's library, libfuse 3 and zlib are there; the deep scan needs PhotoRec (`testdisk`) and copying needs `ddrescue`. The page says what is missing.

## 19. Virtual machines
Sets up and looks after VirtualBox's machines, as the desktop user. Page id `vms`.

- **Why machines crashed**: VirtualBox's window can crash (seen with 7.2.22, in its Qt code, a second after the window changed size). Started the normal way, window and machine are one process, so the machine is lost and shows *Aborted*. Here a machine starts as `separate`: it runs in `VBoxHeadless`, its window is another process, and **Open its window** brings back a window that crashed or was closed. *Aborted* also appears when the computer goes off while a machine runs.
- **Crash protection** per machine: *Protected window* (`separate`), *Normal window* (`gui`) or *No window* (`headless`). **Protect every machine by default** sets VirtualBox's own default, so machines started in VirtualBox itself are protected too. The normal window, ALSA sound, 3D acceleration and too much memory stay possible, with a warning.
- **Set up a new machine**: *Kali Linux* (the newest installer is downloaded from kali.org and checked against its SHA256SUMS, unless it is in Downloads; the installer then asks its questions), *Windows 10* (or 11; from an installer file, which only Microsoft's own page hands out; everything is answered by `VBoxManage unattended`, with Guest Additions, automatic sign-in and no sleep; not activated), or *another system*. Starting values: 4 GB of memory (2 GB on small computers), half of the cores, 100 or 60 GB of disk that grows as it fills. One at a time; a failure removes the unfinished machine, a stopped download goes on later.
- **Screen and window size**: presets or any size. Needs Guest Additions in the machine. On Hyprland the window floats and gets the size, and *Fill* puts it back in its tile; elsewhere the machine gets the size and its window follows. On other tiling desktops, float the window first.
- **Settings**: name, memory, processors, video memory, sound, network, graphics, 3D (only while it is off); disk (only larger, without snapshots); zoom, clipboard, drag and drop and the disc also while it runs. **Snapshots**: take, go back, delete. **Shut down** goes through Guest Additions, else through the power button.
- **VirtualBox missing, or its kernel module not loaded**: the page shows the command for this distribution (Arch, Ubuntu and its relatives, Kali, Fedora with RPM Fusion, openSUSE) and runs it in a terminal. Debian, RHEL and others don't have it in their packages: the page links to virtualbox.org and works with that too.
- Closing CoolPilot leaves machines running; while a machine is being set up it asks first.
- API, answered by the window (`window/src/tools/vms.cpp`; `vmcreate.cpp` makes machines, `vbox.cpp` runs `VBoxManage`): `GET /api/vms`, `GET /api/vms/<id>` (zoom, disk), `POST /api/vms/` + `create`, `stop`, `setup`, `protect` (`{on}`), `manager`, and `POST /api/vms/<id>/` + `start`, `window`, `shutdown`, `poweroff`, `reset`, `pause`, `resume`, `save`, `screen` (`{width, height}` or `{fill}`), `zoom` (`{percent}`), `settings`, `snapshot` (`{name}`), `restore` and `forget` (`{snapshot}`), `delete` (`{name}`).

## Search (Ctrl+K)

Searches across:
- **Pages** — by name, keywords
- **Settings** — by label, help, keywords, choices
- **Actions** — Stability on/off, profile apply, fan mode, charge full, clean RAM, etc.
