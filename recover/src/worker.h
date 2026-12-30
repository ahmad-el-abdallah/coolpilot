#pragma once

// The helper CoolPilot's window runs as the desktop user. One JSON command per line on stdin; answers and the state of
// the work as JSON lines on stdout. When stdin closes, it stops what it is doing and closes the drive.
//
// Commands ({"cmd", "req", ...}; each is answered with {"event": "reply", "req", "ok" or "error", ...}):
//   drives                       the drives: {drives: [...]}
//   open     {drive} or {image}  opens a drive (asks for the password) or a disk image
//   copy     {folder}            copies the open drive into a file there, and goes on with that copy
//   scan     {deep}              looks for deleted files; deep also by contents
//   results  {text, kind, state, sort, from, count}
//   restore  {folder, ids} or {folder, text, kind, state}
//   places                       folders to restore to, with their free space
//   stop, close
// {"event": "status", ...} is sent when something changed: a new state at once and before the reply that caused it, the
// rest at most twice a second.
int runWorker();
