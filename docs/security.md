# Security Model

## Network

- **No network at all.** The service listens on a Unix socket, `/run/coolpilot/socket`; nothing listens on a TCP port. There is no
  web server, so DNS rebinding, CSRF and a token in a page do not exist any more.

## Who may talk to the service

- The socket file is open to everyone (mode 0777), and **who may talk is decided by the caller's user id**, read from the kernel
  with `SO_PEERCRED`: root and the account CoolPilot was installed for (`COOLPILOT_USER`, which the units set to the user who ran
  `sudo ./install.sh`). Anyone else gets a 403 on their first line and is cut off after a few seconds if they send nothing.
- One line is limited to 1 MiB, at most 64 connections are open at once, and a line that isn't JSON gets an error
  answer. `tests/contract/test_security_socket.py` checks these rules.
- `/etc/coolpilot/token` still exists (the installer makes it if missing) only so that going back to the Python version works;
  nothing in this version reads it.

## The window and the commands

`coolpilot-window`, `coolpilot` and `coolpilot bar` run as the desktop user, never root, and ask the service on the socket. The only
link the window opens in a browser is ASUS's warranty checker, started with the user's own environment.

## Wipe files runs as the desktop user

The service is root, so the **Wipe files** page never wipes from it, and the service doesn't serve it at all. the window (`window/src/tools/wipe.cpp`) starts `coolpilot-wipe worker` as the
logged-in desktop user (the window is already that user), so a wipe can only remove what that user could delete, and
the "system folder / home folder" refusals use that user's own home. The helper refuses to run as root. The API can only add
paths to a *review list* and then wipe that list: the wipe compares each file with how it looked at review (device, inode)
and keeps anything that changed. Free space can only be wiped on a drive the helper itself lists. Any local process of that user can still ask the helper, as it could run `rm`.

The **Trash** list is read by the helper, never by the root service. The uid it uses is the helper's own `getuid()`, never
one the page sends. `.Trash-<uid>` and `.Trash/<uid>` are used only when they are real folders (not links) owned by that
uid (`.Trash` also needs the sticky bit); other users' trash folders are never listed or opened. Records are read with
`O_NOFOLLOW` and an 8 KiB cap, only local `/dev/` drives are searched, and a trash record is wiped only after its item is
gone and only if it is still the file that was reviewed. See `docs/pages.md` §20 for the `$RECYCLE.BIN` rule.

**Find deleted files** only reads: the helper starts `fls` and `icat` (The Sleuth Kit) as the desktop user with no shell,
on a path that must be an absolute regular file or block device, and only inode numbers that `fls` printed are passed on.
It can't read a raw drive unless the user already could.

## Files in the user's home

The service is root and writes in the desktop user's home (`~/.config/hypr/input.lua`, `hyprsunset.conf`, `autostart.lua`, `monitors.lua`, the Sway
config). A user could make one of those a link to a file only root can touch, so every read, write and copy there runs **with the user's own file
rights** (`setfsuid` / `setfsgid`, for that thread and for the length of the call; the service also drops root's extra groups). The kernel then refuses what the user couldn't do, a link to the user's own files (dotfiles kept in a git
folder) works, and what is created belongs to the user. `service/src/desktop/userfiles.*` is the only way into the home.
**Not tested** (the tests don't run as root): that the rights really drop, and that a link to a root-only file or folder is refused.

## Sysfs Write Whitelist

Only settings listed in `service/src/hardware/settings.cpp` can be written, through `service/src/hardware/sysfs.cpp`:
- Each setting has a fixed key: no path from outside is ever used
- Writes are validated against the **live firmware min/max** (they change on battery vs AC)
- An unknown key, a value out of range or an unavailable setting is refused with an error

## Threat Model

| Threat | Mitigation |
|---|---|
| Remote access | No TCP port: a Unix socket only |
| Another local user | Peer user id check: only root and the installed-for user |
| Arbitrary sysfs writes | Whitelist-only, range-validated |
| Writing as root into the user's files | Done with the user's own file rights (see above) |
| Bad input on the socket | Size limit per line, argument lists instead of shell lines, JSON parsed strictly |
| A mouse or touchpad whose name contains quotes, to add lines to `input.lua`, Sway's config or the root-written Xorg file | The name is refused: nothing is written (`checkName()` in `pointer.cpp`) |
| A mistake in C++ code (here as root) | Every push runs all tests built with AddressSanitizer and UndefinedBehaviorSanitizer |

## Trust Assumptions

- Trusts the local machine and the account it was installed for (single-user laptop assumption): any process of that user can
  change the laptop's settings, as with the window itself
- Runs as root for hardware access; the socket check gates every call
