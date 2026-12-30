# coolpilot-wipe

The helper behind the **Wipe** side of CoolPilot's *Wipe & recover* page. It scans files, wipes them, and says how sure it is that they are gone.
Qt Core and D-Bus only: no window. It started life as the standalone app Omo Wipe Files.

- `coolpilot-wipe worker`: JSON lines on stdin and stdout. CoolPilot starts it **as the desktop user**. It refuses to run as root.
- `coolpilot-wipe check <paths> [--json]`: says what a wipe could promise, changing nothing.
- `coolpilot-wipe find <disk-image> [--json]`: lists deleted files that may still be there (needs `sleuthkit`), read-only. Everything the wipe writes carries a 16-byte `COOLWIPE` tag every 4 KiB, so a scan can tell a CoolPilot wipe from intact contents.

How a file is wiped: opened without following links, checked against what was reviewed (device and inode), its layout read
(compressed, shared and inlined extents lower the promise), the full length rounded up to the cluster overwritten with random
data, synced, read back, truncated, renamed, unlinked, and the folder synced. It never falls back to a plain delete.

```sh
cmake -S wipe -B wipe/build && cmake --build wipe/build
cd wipe/build && ctest          # temp files and a tiny tmpfs in a private namespace
wipe/tests/disk-proof           # qemu: ext4, NTFS, exFAT, FAT32, XFS, btrfs disk images; no real drive is touched
ONLY=find wipe/tests/disk-proof # also needs sleuthkit: what a read-only scan for deleted files can and can't tell
```

`src/worker.cpp` documents the protocol. Run only against temporary files and disk images when testing.

## Trying a free-space wipe on a small USB stick

Do this on a small stick (a few GB) with nothing on it you need, before a big drive. Nothing on the stick is changed
except that its free space is filled with random data and then freed again.

1. Plug it in and let the desktop mount it. Find it: `lsblk -o NAME,SIZE,FSTYPE,RM,TRAN,MOUNTPOINT` (look for `RM 1`,
   `TRAN usb`, and a mount point like `/run/media/<you>/<label>`). Call the partition `/dev/sdX1` below.
2. Put a known marker on it, delete it, and see that it is still on the raw stick (reading is safe, it needs `sudo`):
   ```sh
   yes COOLPILOT-USB-TEST-MARKER | head -c 20000000 > "/run/media/$USER/<label>/marker.bin"
   sync && rm "/run/media/$USER/<label>/marker.bin" && sync
   sudo grep -a -c COOLPILOT-USB-TEST-MARKER /dev/sdX1
   ```
   Expect a big number (about 770,000: one line per marker). If it prints `0`, the stick or its adapter discards freed
   blocks by itself and this test proves nothing; try another stick.
3. In CoolPilot: **Wipe & recover → Wipe free space…**, choose the stick. The dialog shows its filesystem (`vfat`/`exfat`),
   `flash` and `USB`, how much is free, and a time guess (a USB 2 stick manages about 15–30 MB/s, a USB 3 stick 50–150 MB/s,
   so 8 GB takes a few minutes). Press **Start**.
4. While it runs: a progress bar, MB written, speed and time. Do **not** unplug the stick: it is full until the end.
   *Stop* is safe and cleans up.
5. Expected at the end: the heading **Free space wiped on <label>**, the line *All of the free space was overwritten (N GB),
   then the temporary files were deleted.*, and *Not reached: small file remnants, old names in the filesystem's own
   records, and an SSD's hidden spare area.* A few MB of "At least … can't be reached" is normal on FAT.
6. Check it: `ls -a /run/media/$USER/<label>` shows no `.coolpilot-wipe-free-…` folder, `df -h` shows the free space back,
   and `sudo grep -a -c COOLPILOT-USB-TEST-MARKER /dev/sdX1` now prints `0` (or a handful at most).
7. If the page shows a *leftover folder* banner (an interrupted run), press **Remove** before using the stick.

The page uses the helper that `sudo ./install.sh` installed, so install first, or try the helper by hand with
`wipe/build/coolpilot-wipe check <a file on the stick>`, which only says what a wipe could promise and changes nothing.
