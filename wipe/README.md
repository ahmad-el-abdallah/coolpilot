# coolpilot-wipe

The helper behind CoolPilot's **Wipe files** page. It scans files, wipes them, and says how sure it is that they are gone.
Qt Core and D-Bus only: no window. It started life as the standalone app Omo Wipe Files.

- `coolpilot-wipe worker`: JSON lines on stdin and stdout. CoolPilot starts it **as the desktop user**. It refuses to run as root.
- `coolpilot-wipe check <paths> [--json]`: says what a wipe could promise, changing nothing.

How a file is wiped: opened without following links, checked against what was reviewed (device and inode), its layout read
(compressed, shared and inlined extents lower the promise), the full length rounded up to the cluster overwritten with random
data, synced, read back, truncated, renamed, unlinked, and the folder synced. It never falls back to a plain delete.

```sh
cmake -S wipe -B wipe/build && cmake --build wipe/build
cd wipe/build && ctest          # temp files and a tiny tmpfs in a private namespace
wipe/tests/disk-proof           # qemu: ext4, NTFS, exFAT, FAT32, XFS, btrfs disk images; no real drive is touched
```

`src/worker.cpp` documents the protocol. Run only against temporary files and disk images when testing.
