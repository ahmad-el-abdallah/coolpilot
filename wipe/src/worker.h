#pragma once

#include <QByteArray>

// The helper CoolPilot runs as the desktop user. It reads one JSON command
// per line on stdin and answers with one JSON event per line on stdout, so
// the window never gets to name a path to wipe: it can only wipe what it
// first asked to review.
//
// Commands: add, remove, clear, wipe, drives, space, stop, leftovers,
// removeLeftovers, browse, find, trash. See worker.cpp for the fields of each.
int runWorker();
