# Recovering deleted files: the plan and what was found out

Status (2026-12-28): **phase 1 is built and tested on disk images**, on the branch `file-recovery`. It has not been tried on a real drive, and
phases 2 to 4 are still a plan. What the page does now is in [pages.md](pages.md) §18; the helper has its own [README](../recover/README.md).

**Goal:** plug in an old hard drive or USB stick, see what was deleted, and get as much of it as possible back, with names and folders where
they still exist.

## Before anything is built: protect the old drives

- **Don't use them.** Don't save, install, format, "repair" (`chkdsk`, `fsck`) or defragment anything on them. Deleted files are lost when
  something else is written in their place.
- Leave them unplugged until recovery is ready. Plugging one in can mount it, and a mounted drive can be written to.
- Don't run *Wipe free space* on them. That destroys exactly what this plan wants back.
- A drive that clicks, disappears or is very slow is failing: every hour of running can make it worse. If its data matters, take it to a
  recovery lab before trying any software.

## What is possible

| Case | Chance | Why |
|---|---|---|
| Hard disk or USB stick, deleted, little used since | Good | The contents stay until they are overwritten |
| Same, used a lot since | Partial | Some of the space has been reused |
| Quick-formatted, or the partition is lost | Often good for contents, fewer names | A quick format mostly writes new, empty records |
| Fully formatted (Windows Vista or newer) | None | It writes zeros over the drive |
| SSD | Usually none | TRIM tells the SSD to discard deleted data. Exceptions: TRIM off, or a USB adapter that doesn't pass it on |
| Newer "shingled" (SMR) hard disk | Uncertain | Some also take TRIM and then return zeros |
| Encrypted (LUKS, BitLocker, VeraCrypt) | As above, with the password | None without it |
| Overwritten, or wiped by CoolPilot | None | No software can bring it back |

The page must say this per drive before a scan. It must never promise "any file".

## What was tested

Tried on 2026-12-28 on 512 MB image files in a virtual machine: 8 photos, a 3 MB zip and the same zip stored in pieces, written by the Linux
drivers. Six photos, both folders of files and two zips were then deleted. No real drive was touched. The test is small and
**ideal**: nothing was written after the delete. It shows what a method can do, not how often it works on an old drive.

| Method | ext4 | NTFS | exFAT | FAT32 | NTFS after quick format |
|---|---|---|---|---|---|
| The Sleuth Kit (today's scan) | nothing | all contents, **no names** | all, with names | all, with names (one folder lost its first letter) | nothing |
| PhotoRec (by content) | all contents, no names | all contents, no names | all contents, no names | all contents, no names | all contents, no names |
| Reading the ext4 journal (test script) | **all, with file names**, also the one in pieces | – | – | – | – |

That was the trial before building. Phase 1 as built is tested with nine files of eight types (`recover/tests/disk-proof`), each compared by checksum:

| Drive | Quick scan | Deep scan |
|---|---|---|
| ext4 | nothing | 8 of 9, no names (not the one in pieces) |
| NTFS, deleted by Linux | 9 of 9, no names | 9 of 9, no names |
| exFAT, FAT32, and a disk with one partition of each | 9 of 9, with names | 9 of 9, with names |
| NTFS after a quick format | nothing | 7 of 9, no names (not the one in pieces, nor the text after it), and also files that were never deleted |

What follows from it:

- **ext4 can give names back.** The Sleuth Kit lists nothing there, but older copies of the file records are still
  in the journal. This worked with `64bit` and `metadata_csum`, which `ext4magic`'s author said in 2016 its tool can't handle, so we write our own reader.
  The journal is a ring: on a drive used for long after the delete, the old copies are gone and only PhotoRec is left.
- **NTFS names depend on who deleted the file.** Linux's `ntfs3` driver removed them. Windows is reported to leave them. **Not tested**: it needs an
  image made and deleted from by Windows.
- **PhotoRec should skip space that is still in use** when the filesystem is readable. On NTFS, exFAT and FAT32 that restored the zip stored in pieces, which a
  search of the whole drive did not.
- **PhotoRec runs without its menus** (`/cmd`), as a normal user, on an image.
- **A normal user's tools can read a protected drive safely.** A tool can't reopen a file handle it was given (`Permission denied`), but a 25-line
  FUSE program that shows the handle as one read-only file works: PhotoRec and ddrescue both read through it, and a write was refused.

Not tested: XFS, btrfs, HFS+, APFS, real drives, damaged sectors, the password prompt, speed on a large drive.

## How it will work

### For the user

The page is called *Wipe & recover* and has two sides, **Wipe** and **Recover deleted files**, so the button that destroys is never next to the
one that rescues. The page id stays `wipe`. Built, except for the parts marked *(later)*.

1. **Choose the drive.** Every drive and stick, with model, size, filesystem and an honest chance ("Hard disk, NTFS: good", "SSD: little hope").
   A drive appears when it is plugged in.
2. **Make it safe.** If it is mounted, it is unmounted. The system asks for the password; the drive is opened for reading only.
3. **Copy first, for a drive that is failing:** the whole drive goes into an image on another drive, and everything after that works on the
   image. It can be stopped and continued. It needs up to the drive's full size, so scanning the drive directly works just as well.
4. **Quick scan** (minutes): names, folders and dates from the filesystem's own records.
5. **Deep scan** (hours): searches the contents by file type. Its results join the same list.
6. **Look through the results:** folder, type, size, date, search, and a label for each file. Thumbnails *(later)*.
7. **Restore** the ticked files, or everything a filter shows, to **another** drive. Existing files are never replaced. A report says what was restored and how sure it is.

### Labels

Before restoring: **Good** (its space isn't used by another file and it begins as its type should), **Unchecked** (the same, but nothing about its type can
be checked), **Damaged** (part of its space is used, or it begins wrong), **Only the name** (zeros, or wiped by CoolPilot).
After restoring: **verified** (a checksum inside the file proves it is whole: PNG, ZIP, office documents, gzip), **restored** (written completely, but this
type can't be proved), **damaged**, **failed**. "Complete" was dropped as a label: for a JPEG nobody can know.

### The smart part

Built: the methods, one list, and names kept over made-up ones. The rest is for phase 4.

- **It picks the methods** from the drive type, filesystem and state, and says why. Nobody has to know what "carving" is.
- **Cheap places first:** the trash, and btrfs or Snapper snapshots, where a file may be whole.
- **One list, no doubles:** a file found by name and by content at the same place on the drive is one result, keeping the name.
- **Names from the contents** when the real one is gone: the date and camera of a photo, artist and title of a song, title of a document.
- **"What are you looking for?"** (photos, documents, videos, a name, a year) puts those results first.

### Methods

| Method | Gives back | Used for |
|---|---|---|
| The Sleuth Kit's library | Names, folders, contents | NTFS, FAT32, exFAT, HFS+, APFS |
| Our ext4 journal reader | Names and contents, also in pieces | ext3, ext4 |
| Our NTFS record search | Names, folders, contents | Formatted or damaged NTFS, lost partitions |
| PhotoRec | Contents of 480+ file types, no names | Everything, as the last resort |
| GNU ddrescue | A copy of a failing drive | Drives with read errors |
| `btrfs restore`, `xfs_undelete` | Older versions; contents without names | btrfs, XFS (phase 4) |

Considered and left out: `extundelete` and `ext4magic` (old, see above), `foremost` and `scalpel` (PhotoRec covers more), RecuperaBit (NTFS only, Python; its
idea is what our NTFS search follows), repairing a drive in place (it writes to the drive).

### Programs

```
window (user) ── JSON lines ── coolpilot-recover (user, new)
                                 ├─ UDisks2 OpenDevice("r")   the system asks for the password
                                 ├─ drive.img                 read-only FUSE file in /run/user/<uid>
                                 ├─ libtsk, ext4 and NTFS readers
                                 └─ photorec, ddrescue        run on drive.img or on the copy
```

- **A new helper, `recover/` (C++20, Qt Core + DBus)**, not part of `coolpilot-wipe`: the program that destroys data should never hold an old drive open.
- **Never root, and not in the root service.** Rejected: running PhotoRec as root (a parser of damaged data with full rights), and the `disk` group (lasting access to every drive).
- PhotoRec and ddrescue are separate programs, optional packages (`testdisk`, `ddrescue`). `sleuthkit` and `fuse3` are needed to build the helper.
  Without them the rest of CoolPilot works and the page says what to install.
- PhotoRec writes a copy of every file it finds, which could fill the disk. The helper keeps only **where** each file is, deletes the copies at once, and reads the
  drive again to restore.
- PhotoRec's usual file types are searched, not all of them: with all, one 512 MB image gave thousands of false hits.
- The calls are under `/api/recover/…` ([pages.md](pages.md) §18). `/api/wipe-files/…` keeps working.

### Safety rules (each one gets a test)

1. The drive is opened with mode `r`, exclusively. No code path can open it for writing.
2. Restoring or copying **to the drive being recovered is refused**, also to another partition of the same disk.
3. *Wipe free space* can't reach a drive that is open in Recover: it is unmounted and held for one program only.
4. Names from an old drive are not trusted: no `..`, no absolute paths, no links, no "executable" bit.
5. Damaged data can crash a parser: reading the records runs in its own process with a memory limit, and a crash keeps the results so far.
6. A drive with read errors: the page counts the places that can't be read and says to copy first.
7. The results hold private file names. They live in the helper's memory only and are gone when the drive is closed.

## Phases

Each phase is useful alone, and ends with its tests and docs.

| Phase | What | Done when |
|---|---|---|
| **1. Get files back** (built) | The helper, drive list, password prompt, `drive.img`, copying with ddrescue, The Sleuth Kit, PhotoRec, one list, restore, the Recover side | **Still open:** a real stick with deleted files gives them back by checksum, and its own checksum is unchanged |
| **2. NTFS** | NTFS record search: names after a format, lost partitions; FAT32 files in pieces | A formatted NTFS image **made by Windows** gives back names and folders |
| **3. ext4** | The journal reader and folder names | The trial above passes, and older journals degrade to PhotoRec without wrong contents |
| **4. Finishing** | Thumbnails, names from contents, btrfs snapshots, `btrfs restore`, XFS, unlocking LUKS and BitLocker | Each has its own image test |

NTFS comes before ext4 because the drives may hold any system or none, and drives used only for files are mostly NTFS or exFAT.

**Not tried yet:** the password prompt and a real USB drive (the calls to UDisks2 are tested against a stand-in), a drive unplugged during a scan, bad sectors, and the speed on
a large drive.

**Known limits of phase 1:** some systems clear half of the first cluster number when they delete on FAT32, so on a stick larger than a few GB the quick scan
can point at the wrong place (the label then usually says Damaged; the deep scan isn't affected). On FAT and exFAT the quick scan doesn't look for files whose folder is gone, because that would read
the whole drive.

**Tests:** `recover/tests/disk-proof` (throwaway virtual machine) checks every restored file by checksum. To add with their phases: files written after the delete,
bad sectors, images made by Windows. The new readers are also to be fuzzed, with ASan and UBSan as in CI.

**Risks:** journal and NTFS reading are the hard parts, and a mistake shows as a wrong file, hence the checksums. Phase 1 doesn't depend on either.

## Decided (2026-12-28)

1. The old drives may be from Linux, from Windows, or without any system: the helper finds out by itself what is on them.
2. They may be up to 1 TB, and this laptop has about 610 GB free: scanning without a copy has to be as good as with one.
3. The page is called *Wipe & recover*.

## Sources

[PhotoRec's scripted runs](https://www.cgsecurity.org/testdisk_doc/scripted_run.html) · [PhotoRec](https://www.cgsecurity.org/wiki/PhotoRec) ·
[UDisks2 `OpenDevice`](https://storaged.org/udisks/docs/gdbus-org.freedesktop.UDisks2.Block.html) and [its password rules](https://storaged.org/udisks/docs/udisks-polkit-actions.html) ·
[The Sleuth Kit's filesystems](https://www.sleuthkit.org/sleuthkit/desc.php) · [ext4magic and 64bit](https://sourceforge.net/p/ext4magic/tickets/6) ·
[RecuperaBit](https://github.com/Lazza/RecuperaBit) · [xfs_undelete](https://github.com/ianka/xfs_undelete) · [`btrfs restore`](https://btrfs.readthedocs.io/en/latest/btrfs-restore.html) ·
[FAT32's cleared cluster number](https://www.forensicfocus.com/forums/general/deleted-fat-files-first-cluster-addr-high-word-gets-cleared/) ·
[NTFS after a quick format](https://www.r-tt.com/Articles/NTFS_Recovery_after_Quick_Format/) and [shingled disks](https://www.stellarinfo.com/article/how-smr-hard-drives-change-data-recovery.php)
(both from companies that sell recovery) · the GNU ddrescue 1.30 manual, "Important advice".
