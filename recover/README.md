# coolpilot-recover

The helper behind the **Recover deleted files** side of CoolPilot's *Wipe & recover* page. It finds deleted files on a drive or a disk image and copies
them to another drive. It **never writes to the drive it reads**, and it refuses to run as root.
Qt Core and D-Bus, The Sleuth Kit's library, libfuse 3 and zlib. PhotoRec (`testdisk`) and GNU `ddrescue` are started as programs when they are there.

- `coolpilot-recover worker`: JSON lines on stdin and stdout, the commands are in `src/worker.h`. CoolPilot starts it as the desktop user.
- `coolpilot-recover scan` and `cat`: what `worker` starts to read a filesystem's records, so that damaged data can only crash these.

How a drive is read:

1. UDisks2 unmounts it, asks for the password and hands over a file handle for reading only, for nobody else at the same time (`drives.*`).
2. FUSE shows that handle as `drive.img` in `/run/user/<uid>/coolpilot-recover/<pid>/`, also read-only, so that ordinary programs can read it (`drivefile.*`).
3. The quick scan lists what the filesystem remembers about deleted files (`fsscan.*`: NTFS, FAT, exFAT, ext, HFS+). `judge.*` and `filetype.*` say what is likely left of each.
4. The deep scan runs PhotoRec over the free space, or over everything when the filesystem can't be read. Its copies are deleted at once; only the places are kept (`carver.*`).
5. Restoring reads those places again and checks each file afterwards (`restorer.*`). Names from the drive aren't trusted.

Work files are in `~/.cache/coolpilot/recover/<pid>/` and go away with the helper. The list of what was found is only in memory.

```sh
cmake -S recover -B recover/build && cmake --build recover/build
cd recover/build && ctest       # small images made by the tests, and a stand-in for UDisks2; the ddrescue test is skipped without it
recover/tests/disk-proof        # qemu, ffmpeg, PhotoRec: files deleted on real filesystems come back, compared by checksum; no real drive is touched
```

## Trying it on a USB stick first

Use a stick with nothing on it you need, before any drive that matters. PhotoRec and ddrescue have to be installed (`sudo pacman -S testdisk ddrescue` on Arch).

1. Copy a few photos and documents to the stick, plus one you can compare later: `sha256sum` it and note the result. Delete them all, with the file manager's
   *Delete permanently* or `rm` (the trash doesn't count), and unmount the stick.
2. Open CoolPilot → **Wipe & recover → Recover deleted files**. The stick appears by itself. Press **Open** and give your password.
3. **Quick scan**: on exFAT and FAT the files are listed with their names. Then **Deep scan**: a 32 GB stick takes minutes to half an hour.
4. Tick the files, **Restore selected…**, choose the home folder, and open the new folder. `sha256sum` the file from step 1: the result has to be the same.
5. Press **Close** before unplugging.

The window that was built in this folder finds the helper that was built here, so this works before installing: close CoolPilot, then run
`window/build/coolpilot-window --page wipe`.
