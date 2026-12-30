"""The two halves of disk-proof that run on this computer: `make` the files, and `check` what comes back."""

import collections
import hashlib
import json
import os
import random
import shutil
import subprocess
import sys
import time
import zipfile

# What has to come back whole from each drive, by its own records (quick) and by contents too (deep). "names" means with
# its folder and name. ext4 and a formatted drive keep nothing about deleted files, so only contents can come back.
EVERYTHING = {"photo1.jpg", "photo2.jpg", "photo3.png", "work.docx", "work.mp3", "work.mp4", "work.pdf", "work.txt", "pieces.zip"}
EXPECTED = {
    "ext4": {"quick": set(), "deep": EVERYTHING - {"pieces.zip"}, "names": False},
    "ntfs": {"quick": EVERYTHING, "deep": EVERYTHING, "names": False},  # Linux's NTFS driver erases the names
    "exfat": {"quick": EVERYTHING - {"pieces.zip"}, "deep": EVERYTHING, "names": True},
    "fat32": {"quick": EVERYTHING - {"pieces.zip"}, "deep": EVERYTHING, "names": True},
    # The text follows a file that lies in pieces: PhotoRec can't tell where that one ends, and doesn't see the text.
    "formatted": {"quick": set(), "deep": EVERYTHING - {"pieces.zip", "work.txt"}, "names": False},
    "parts": {"quick": EVERYTHING - {"pieces.zip"}, "deep": EVERYTHING, "names": True},
}


def digest(path):
    with open(path, "rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def make(folder):
    def run(*command):
        subprocess.run(command, cwd=folder, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    # Like a camera's: noisy, so every one is different and large
    for i, name in enumerate(["photo1.jpg", "photo2.jpg", "photo3.png", "kept1.jpg", "kept2.png"]):
        run("ffmpeg", "-f", "lavfi", "-i", f"mandelbrot=size=1600x1200:start_scale={0.5 + i / 3},noise=alls=30", "-frames:v", "1", name)
    run("ffmpeg", "-f", "lavfi", "-i", "testsrc2=size=640x480:rate=25", "-f", "lavfi", "-i", "sine", "-t", "4", "work.mp4")
    run("ffmpeg", "-f", "lavfi", "-i", "sine=frequency=300", "-t", "5", "work.mp3")
    noise = random.Random(4)
    with zipfile.ZipFile(f"{folder}/pieces.zip", "w") as z:
        z.writestr("a.bin", noise.randbytes(3_000_000))
    with zipfile.ZipFile(f"{folder}/work.docx", "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("[Content_Types].xml", '<?xml version="1.0"?><Types/>')
        z.writestr("_rels/.rels", "<Relationships/>")
        z.writestr("word/document.xml", "<w:document>" + "".join(f"<w:p>{noise.random()}</w:p>" for _ in range(9000)) + "</w:document>")
    # A real text: PhotoRec knows text by how its letters are spread
    shutil.copy(f"{os.path.dirname(__file__)}/../../docs/architecture.md", f"{folder}/work.txt")
    page = b"%PDF-1.4\n1 0 obj<</Type/Catalog/Pages 2 0 R>>endobj\n2 0 obj<</Type/Pages/Count 0/Kids[]>>endobj\n"
    page += b"3 0 obj<</Length 200000>>stream\n" + noise.randbytes(200_000).hex().encode()[:200_000] + b"\nendstream endobj\n"
    page += b"trailer<</Root 1 0 R>>\nstartxref\n0\n%%EOF\n"
    with open(f"{folder}/work.pdf", "wb") as f:
        f.write(page)


class Helper:
    def __init__(self, program, cache):
        self.process = subprocess.Popen(
            [program, "worker"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, env=dict(os.environ, XDG_CACHE_HOME=cache)
        )
        self.count = 0
        self.status = {}

    def ask(self, **command):
        self.count += 1
        self.process.stdin.write(json.dumps({**command, "req": self.count}) + "\n")
        self.process.stdin.flush()
        while True:
            event = json.loads(self.process.stdout.readline())
            if event["event"] == "status":
                self.status = event
            elif event["req"] == self.count:
                assert "error" not in event, event["error"]
                return event

    def settled(self):
        while self.status["state"] not in ("open", "idle"):
            self.status = json.loads(self.process.stdout.readline())
        assert not self.status["error"], self.status["error"]
        return self.status


def check(work, program):
    files = {digest(f.path): f.name for f in os.scandir(f"{work}/app/files")}
    wrong = False
    for image, expected in EXPECTED.items():
        path = f"{work}/{image}.img"
        before = digest(path)
        helper = Helper(program, f"{work}/cache")
        helper.ask(cmd="open", image=path)
        helper.settled()
        print(f"== {image}")
        for scan in ("quick", "deep"):
            started = time.monotonic()
            helper.ask(cmd="scan", deep=scan == "deep")
            status = helper.settled()
            seconds = time.monotonic() - started
            out = f"{work}/restored"
            os.mkdir(out)
            back, unknown, named, report = collections.Counter(), [], 0, {}
            if status["counts"]["total"]:
                helper.ask(cmd="restore", folder=out, state="usable")
                report = helper.settled()["restored"]
            for folder, _, names in os.walk(out):
                for name in names:
                    if name == "CoolPilot report.txt":
                        continue
                    original = files.get(digest(f"{folder}/{name}"))
                    if original:
                        back[original] += 1
                        named += name == original
                    else:
                        unknown.append(name)
            shutil.rmtree(out)
            missing = sorted(expected[scan] - set(back))
            kept = sorted(n for n in back if n.startswith("kept"))
            counts = {k: report.get(k, 0) for k in ("verified", "restored", "damaged", "failed")}
            print(f"  {scan}: {len(set(back) & EVERYTHING)} of {len(EVERYTHING)} whole, {named} with their names, {seconds:.1f} s; {counts}")
            print(f"    lists {len(unknown)} files that aren't whole {unknown[:5] or ''}")
            if missing or len(unknown) > 3 or (expected["names"] and named < len(expected["quick"])):
                wrong = True
                print(f"    WRONG: not back: {missing}, with names: {named}")
            if kept:
                print(f"    also lists files that were never deleted: {kept}")
            for note in status["notes"]:
                print(f"    says: {note}")
        helper.process.stdin.close()
        helper.process.wait(20)
        if digest(path) != before:
            wrong = True
            print("  WRONG: the drive was changed")
    print("SOMETHING IS WRONG" if wrong else "EVERYTHING CAME BACK AS EXPECTED")
    return wrong


if __name__ == "__main__":
    if sys.argv[1] == "make":
        make(sys.argv[2])
    else:
        sys.exit(check(sys.argv[2], sys.argv[3]))
