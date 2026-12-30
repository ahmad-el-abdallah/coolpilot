.pragma library
.import "WipeText.js" as Wipe

// The words of the Recover side: what a drive is likely to give back, and what is known about each found file.

var CHANCE_LABEL = { good: "Good chance", uncertain: "Uncertain", poor: "Poor chance", none: "Can't be opened" }
var CHANCE_TONE = { good: "good", uncertain: "warn", poor: "bad", none: "" }
function chanceWhy(d) {
    if (d.system) return "This computer runs from it. Turn it off, connect the drive to another computer, and open it there."
    if (d.chance === "poor") return "This SSD throws deleted data away by itself, often within minutes. Files deleted while it was in a computer that tells it to are gone for good."
    if (d.media === "ssd") return "An SSD may have thrown the data away already. Behind a USB adapter it is often still there."
    if (d.chance === "uncertain") return "This hard disk can throw deleted data away by itself, as SSDs do."
    return "What was deleted stays there until something new is written over it."
}
function driveDetails(d) {
    var kinds = []
    for (var i = 0; i < d.parts.length; ++i) {
        var p = d.parts[i]
        var words = (p.label ? p.label + ", " : "") + (FILESYSTEM[p.kind] || p.kind)
        if (words && kinds.indexOf(words) < 0) kinds.push(words)
    }
    return [Wipe.size(d.size), Wipe.driveKind(d), kinds.length ? kinds.join("; ") : "nothing on it that Linux recognises", d.mounted && !d.system ? "in use: it is closed before it is read" : ""]
        .filter(function (x) { return x !== "" }).join(" · ")
}
var FILESYSTEM = { ntfs: "NTFS (Windows)", vfat: "FAT", exfat: "exFAT", ext4: "ext4 (Linux)", ext3: "ext3 (Linux)", ext2: "ext2 (Linux)", btrfs: "btrfs (Linux)", xfs: "XFS (Linux)",
                   crypto_LUKS: "encrypted (LUKS)", BitLocker: "encrypted (BitLocker)", hfsplus: "HFS+ (Mac)", apfs: "APFS (Mac)", swap: "swap" }

var STATE_LABEL = { good: "Good", unknown: "Unchecked", damaged: "Damaged", lost: "Only the name" }
var STATE_TONE = { good: "good", unknown: "", damaged: "warn", lost: "" }
var STATES = ["usable", "good", "unknown", "damaged", "lost"]
var STATE_FILTER = { usable: "All that may come back", good: "Good", unknown: "Unchecked", damaged: "Damaged", lost: "Only the name" }
var KINDS = ["", "photo", "video", "music", "document", "archive", "other"]
var KIND_LABEL = { "": "Every type", photo: "Photos", video: "Videos", music: "Music", document: "Documents", archive: "Archives", other: "Other files" }
var KIND_ONE = { photo: "photo", video: "video", music: "music", document: "document", archive: "archive", other: "file" }
var SORTS = ["", "name", "size", "time"]
var SORT_LABEL = { "": "As found", name: "By name", size: "Largest first", time: "Newest first" }

var LEGEND = [
    { id: "good", text: "Nothing else uses its space, and it begins the way its type should." },
    { id: "unknown", text: "Nothing else uses its space, but this type of file has nothing that could be checked." },
    { id: "damaged", text: "Another file has used some of its space, or it doesn't begin the way it should. Part of it may still be readable." },
    { id: "lost", text: "The drive remembers the name, but the contents are gone." }
]

function working(st) {
    switch (st.state) {
    case "opening": return "Waiting for the password…"
    case "copying": return "Copying the drive. Bad places are left for last."
    case "quick": return "Reading what the drive remembers about deleted files…"
    case "deep": return "Reading the drive from end to end, looking for files by their contents…"
    case "restoring": return "Copying the files to their new place…"
    default: return ""
    }
}
// "1h 05m · about 2 hours left"; no guess in the first seconds
function timing(progress) {
    if (!progress) return ""
    var text = Wipe.seconds(progress.seconds)
    if (progress.fraction > 0.01 && progress.seconds >= 10) {
        var left = progress.seconds * (1 - progress.fraction) / progress.fraction
        text += " · about " + (left < 60 ? "a minute" : left < 5400 ? Wipe.plural(Math.round(left / 60), "minute") : Wipe.plural(Math.round(left / 3600), "hour")) + " left"
    }
    return text
}
function fileDetails(f) {
    var when = f.time > 0 ? "changed " + new Date(f.time * 1000).toLocaleDateString(Qt.locale(), Qt.locale().dateFormat(1)) : ""
    return [Wipe.size(f.size), f.named ? (f.folder || "top folder") : "name lost, found by its contents", when].filter(function (x) { return x !== "" }).join(" · ")
}
function foundSummary(counts) {
    var s = counts.states, usable = counts.total - (s.lost || 0)
    var parts = STATES.slice(1).filter(function (k) { return s[k] }).map(function (k) { return s[k] + " " + STATE_LABEL[k].toLowerCase() })
    return Wipe.plural(usable, "deleted file") + " that may come back" + (parts.length ? " (" + parts.join(", ") + ")" : "") + (counts.full ? ". The list is full: restore these first" : "") + "."
}
function restoredLines(r) {
    var lines = []
    if (r.verified) lines.push(Wipe.plural(r.verified, "file") + " verified: a checksum inside proves " + (r.verified === 1 ? "it is" : "they are") + " whole.")
    if (r.restored) lines.push(Wipe.plural(r.restored, "file") + " restored. This kind of file can't be proved whole, so open the important ones.")
    if (r.damaged) lines.push(Wipe.plural(r.damaged, "file") + " restored with damage. Part of " + (r.damaged === 1 ? "it is" : "them is") + " missing or belongs to another file.")
    if (r.failed) lines.push(Wipe.plural(r.failed, "file") + " could not be written.")
    if (r.stopped) lines.push("You stopped it, so the rest wasn't copied.")
    if (!lines.length) lines.push("No file was copied.")
    return lines
}
