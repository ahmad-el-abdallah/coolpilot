#include "fsscan.h"

#include "filetype.h"
#include "judge.h"

#include <QJsonDocument>

#include <algorithm>
#include <cstdio>
#include <memory>
#include <tsk/libtsk.h>

namespace {

struct Close {
    void operator()(TSK_IMG_INFO *p) const { tsk_img_close(p); }
    void operator()(TSK_FS_INFO *p) const { tsk_fs_close(p); }
    void operator()(TSK_VS_INFO *p) const { tsk_vs_close(p); }
    void operator()(TSK_FS_FILE *p) const { tsk_fs_file_close(p); }
};
using Image = std::unique_ptr<TSK_IMG_INFO, Close>;
using FileSystem = std::unique_ptr<TSK_FS_INFO, Close>;
using Partitions = std::unique_ptr<TSK_VS_INFO, Close>;
using File = std::unique_ptr<TSK_FS_FILE, Close>;

void say(const QJsonObject &line) {
    const QByteArray text = QJsonDocument(line).toJson(QJsonDocument::Compact) + '\n';
    fwrite(text.constData(), 1, size_t(text.size()), stdout);
}

// What to call a volume The Sleuth Kit can't open, from its first bytes.
QString otherKind(TSK_IMG_INFO *image, qint64 at) {
    const auto has = [&](qint64 offset, const QByteArray &magic) {
        QByteArray found(magic.size(), '\0');
        return tsk_img_read(image, at + offset, found.data(), size_t(found.size())) == found.size() && found == magic;
    };
    if (has(0, QByteArray("LUKS\xba\xbe"))) return "luks";
    if (has(3, "-FVE-FS-")) return "bitlocker";
    if (has(0x10040, "_BHRfS_M")) return "btrfs";
    if (has(0, "XFSB")) return "xfs";
    if (has(0x218, "LABELONE") || has(0x18, "LVM2")) return "lvm";
    return {};
}

QString kindName(TSK_FS_TYPE_ENUM type) {
    if (TSK_FS_TYPE_ISNTFS(type)) return "ntfs";
    if (type == TSK_FS_TYPE_EXFAT) return "exfat";
    if (TSK_FS_TYPE_ISFAT(type)) return "fat";
    if (TSK_FS_TYPE_ISEXT(type)) return "ext";
    if (TSK_FS_TYPE_ISHFS(type)) return "hfs";
    return QString::fromLatin1(tsk_fs_type_toname(type));
}

struct Walk {
    TSK_IMG_INFO *image;
    TSK_FS_INFO *fs;
    qint64 volume;
    qint64 size;
    ReadAt read;
};

bool overwrittenIn(TSK_FS_INFO *fs, const TSK_FS_ATTR_RUN *run) {
    for (TSK_DADDR_T b = 0; b < run->len; ++b)
        if (fs->block_getflags(fs, run->addr + b) & TSK_FS_BLOCK_FLAG_ALLOC) return true;
    return false;
}

TSK_WALK_RET_ENUM found(TSK_FS_FILE *file, const char *path, void *pointer) {
    const Walk &walk = *static_cast<Walk *>(pointer);
    TSK_FS_INFO *fs = walk.fs;
    const TSK_FS_META *meta = file->meta;
    if (!meta || !file->name || !(meta->flags & TSK_FS_META_FLAG_UNALLOC) || meta->type != TSK_FS_META_TYPE_REG)
        return TSK_WALK_CONT; // a name whose record belongs to a newer file says nothing about the old one
    const TSK_FS_ATTR *contents = tsk_fs_file_attr_get(file);
    if (!contents || contents->size <= 0) return TSK_WALK_CONT;

    Entry e;
    e.volume = walk.volume;
    e.size = contents->size;
    e.time = meta->mtime > 0 ? qint64(meta->mtime) : 0;
    e.folder = QString::fromUtf8(path);
    while (e.folder.endsWith('/')) e.folder.chop(1);
    e.name = QString::fromUtf8(file->name->name);
    if (e.folder.startsWith("$Extend") || (e.folder.isEmpty() && e.name.startsWith('$'))) return TSK_WALK_CONT;
    if (e.folder.startsWith("$OrphanFiles")) {
        // The folder it was in is gone. NTFS may still know its own name.
        e.folder = QString();
        e.named = meta->name2 && meta->name2->name[0];
        e.name = e.named ? QString::fromUtf8(meta->name2->name) : QString("file-%1").arg(quint64(meta->addr));
    }

    bool overwritten = false;
    if (contents->flags & TSK_FS_ATTR_RES) {
        e.inlined = QByteArray(reinterpret_cast<const char *>(contents->rd.buf),
                               qsizetype(std::min<qint64>(e.size, qint64(contents->rd.buf_size))));
        e.size = e.inlined.size();
        if (e.size == 0) return TSK_WALK_CONT;
    } else {
        qint64 known = -qint64(contents->nrd.skiplen);
        for (const TSK_FS_ATTR_RUN *r = contents->nrd.run; r && known < e.size; r = r->next) {
            const qint64 length = qint64(r->len) * fs->block_size;
            if (r->flags & TSK_FS_ATTR_RUN_FLAG_FILLER) {
                overwritten = true; // where this piece was isn't known any more
                e.runs << Run{-1, length};
            } else if (r->flags & TSK_FS_ATTR_RUN_FLAG_SPARSE) {
                e.runs << Run{-1, length};
            } else {
                const qint64 from = walk.volume + qint64(r->addr) * fs->block_size;
                if (length <= 0 || from < walk.volume || from + length > walk.size) {
                    overwritten = true; // a record made of leftovers points outside the drive
                    break;
                }
                overwritten = overwritten || overwrittenIn(fs, r);
                e.runs << Run{from, length};
            }
            known += length;
        }
        if (contents->nrd.skiplen && !e.runs.isEmpty() && e.runs.first().from >= 0) {
            e.runs.first().from += contents->nrd.skiplen;
            e.runs.first().length -= contents->nrd.skiplen;
        }
        if (e.runs.isEmpty()) return TSK_WALK_CONT;
        if (known < e.size) overwritten = true;
    }

    if (contents->flags & TSK_FS_ATTR_COMP) {
        // Its beginning can't be compared with its type here; restoring checks it.
        e.compressedId = qint64(meta->addr);
        e.state = overwritten ? Entry::State::Damaged : Entry::State::Unknown;
    } else {
        QByteArray head;
        e.state = judge(e, overwritten, walk.read, &head);
        const QString type = filetype::sniff(head);
        if (!e.named && !type.isEmpty()) {
            e.name += '.' + type;
            if (e.state == Entry::State::Unknown) e.state = Entry::State::Good;
        }
    }
    if (contents->flags & TSK_FS_ATTR_ENC) e.state = Entry::State::Damaged; // Windows' own file encryption
    say({{"file", e.toJson()}});
    return TSK_WALK_CONT;
}

void scanVolume(TSK_IMG_INFO *image, qint64 at, qint64 length, FileSystem fs) {
    if (!fs) fs.reset(tsk_fs_open_img(image, at, TSK_FS_TYPE_DETECT));
    if (!fs) {
        tsk_error_reset();
        say({{"volume", QJsonObject{{"from", at}, {"size", length}, {"kind", otherKind(image, at)}, {"read", false}}}});
        return;
    }
    const QString kind = kindName(fs->ftype);
    say({{"volume", QJsonObject{{"from", at}, {"size", length}, {"kind", kind}, {"read", true}}}});
    fflush(stdout);
    Walk walk{image, fs.get(), at, image->size, [image](qint64 offset, qint64 want) {
                  QByteArray bytes(want, Qt::Uninitialized);
                  const ssize_t got = tsk_img_read(image, offset, bytes.data(), size_t(want));
                  bytes.resize(std::max<ssize_t>(got, 0));
                  return bytes;
              }};
    int flags = TSK_FS_DIR_WALK_FLAG_UNALLOC | TSK_FS_DIR_WALK_FLAG_RECURSE;
    // On FAT, files without a folder can only be found by reading the whole drive, and leftovers of other files look
    // like them. The deep scan finds those files by their contents.
    if (TSK_FS_TYPE_ISFAT(fs->ftype)) flags |= TSK_FS_DIR_WALK_FLAG_NOORPHAN;
    if (tsk_fs_dir_walk(fs.get(), fs->root_inum, TSK_FS_DIR_WALK_FLAG_ENUM(flags), found, &walk)) {
        const char *why = tsk_error_get();
        say({{"trouble", QString::fromUtf8(why ? why : "")}});
        tsk_error_reset();
    }
}

} // namespace

int runScan(const QByteArray &path) {
    const Image image(tsk_img_open_utf8_sing(path.constData(), TSK_IMG_TYPE_RAW, 0));
    if (!image) return 1;
    // A stick is often one filesystem without a partition table, and some of those look like a table too.
    if (FileSystem whole{tsk_fs_open_img(image.get(), 0, TSK_FS_TYPE_DETECT)}) {
        scanVolume(image.get(), 0, image->size, std::move(whole));
    } else {
        tsk_error_reset();
        const Partitions table(tsk_vs_open(image.get(), 0, TSK_VS_TYPE_DETECT));
        tsk_error_reset();
        bool any = false;
        for (const TSK_VS_PART_INFO *p = table ? table->part_list : nullptr; p; p = p->next) {
            if (!(p->flags & TSK_VS_PART_FLAG_ALLOC) || (p->flags & TSK_VS_PART_FLAG_META)) continue;
            const qint64 at = qint64(p->start) * table->block_size;
            const qint64 length = std::min<qint64>(qint64(p->len) * table->block_size, image->size - at);
            if (length < 1024 * 1024) continue;
            any = true;
            scanVolume(image.get(), at, length, {});
        }
        if (!any) scanVolume(image.get(), 0, image->size, {});
    }
    say({{"done", true}});
    return fflush(stdout) == 0 ? 0 : 1;
}

int runCat(const QByteArray &path, qint64 volume, quint64 id) {
    const Image image(tsk_img_open_utf8_sing(path.constData(), TSK_IMG_TYPE_RAW, 0));
    if (!image) return 1;
    const FileSystem fs(tsk_fs_open_img(image.get(), volume, TSK_FS_TYPE_DETECT));
    if (!fs) return 1;
    const File file(tsk_fs_file_open_meta(fs.get(), nullptr, id));
    const TSK_FS_ATTR *contents = file ? tsk_fs_file_attr_get(file.get()) : nullptr;
    if (!contents) return 1;
    QByteArray buffer(1 << 16, Qt::Uninitialized);
    for (qint64 at = 0; at < contents->size;) {
        const size_t want = size_t(std::min<qint64>(buffer.size(), contents->size - at));
        const ssize_t got = tsk_fs_attr_read(contents, at, buffer.data(), want, TSK_FS_FILE_READ_FLAG_NONE);
        if (got <= 0 || fwrite(buffer.constData(), 1, size_t(got), stdout) != size_t(got)) return 1;
        at += got;
    }
    return fflush(stdout) == 0 ? 0 : 1;
}
