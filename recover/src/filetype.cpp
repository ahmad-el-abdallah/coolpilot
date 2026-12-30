#include "filetype.h"

#include <QFile>
#include <QHash>
#include <QStringList>
#include <QtEndian>

#include <algorithm>
#include <zlib.h>

namespace filetype {
namespace {

struct Signature {
    int at;
    QByteArray bytes;
    const char *family; // its first extension is what sniff() says
};

const QHash<QString, QStringList> &families() {
    static const QHash<QString, QStringList> f{
        {"jpg", {"jpg", "jpeg", "jpe", "jfif"}},
        {"png", {"png"}},
        {"gif", {"gif"}},
        {"bmp", {"bmp", "dib"}},
        {"tif", {"tif", "tiff", "nef", "cr2", "arw", "dng", "pef", "srw"}},
        {"webp", {"webp"}},
        {"avi", {"avi"}},
        {"wav", {"wav"}},
        {"mp4", {"mp4", "m4v", "mov", "m4a", "3gp", "3g2", "heic", "heif", "avif", "cr3", "qt"}},
        {"mkv", {"mkv", "webm", "mka"}},
        {"wmv", {"wmv", "wma", "asf"}},
        {"flv", {"flv"}},
        {"mpg", {"mpg", "mpeg", "vob"}},
        {"mp3", {"mp3"}},
        {"flac", {"flac"}},
        {"ogg", {"ogg", "oga", "ogv", "opus"}},
        {"mid", {"mid", "midi"}},
        {"pdf", {"pdf"}},
        {"zip",
         {"zip", "docx", "xlsx", "pptx", "docm", "xlsm", "odt", "ods", "odp", "epub", "jar", "apk", "kmz", "cbz", "xpi",
          "odg", "dotx"}},
        {"doc", {"doc", "xls", "ppt", "msi", "msg", "dot", "pps"}},
        {"rtf", {"rtf"}},
        {"psd", {"psd"}},
        {"rar", {"rar", "cbr"}},
        {"7z", {"7z"}},
        {"gz", {"gz", "tgz"}},
        {"bz2", {"bz2"}},
        {"xz", {"xz"}},
        {"sqlite", {"sqlite", "sqlite3"}},
        {"exe", {"exe", "dll", "sys", "scr", "ocx"}},
    };
    return f;
}

const QList<Signature> &signatures() {
    static const QList<Signature> s{
        {0, QByteArray("\xff\xd8\xff"), "jpg"},
        {0, QByteArray("\x89PNG\r\n\x1a\n"), "png"},
        {0, "GIF8", "gif"},
        {0, QByteArray("II*\0", 4), "tif"},
        {0, QByteArray("MM\0*", 4), "tif"},
        {8, "WEBP", "webp"},
        {8, "AVI ", "avi"},
        {8, "WAVE", "wav"},
        {4, "ftyp", "mp4"},
        {4, "moov", "mp4"},
        {4, "mdat", "mp4"},
        {0, QByteArray("\x1a\x45\xdf\xa3"), "mkv"},
        {0, QByteArray("\x30\x26\xb2\x75\x8e\x66\xcf\x11"), "wmv"},
        {0, QByteArray("FLV\x01"), "flv"},
        {0, QByteArray("\0\0\x01\xba", 4), "mpg"},
        {0, QByteArray("\0\0\x01\xb3", 4), "mpg"},
        {0, "ID3", "mp3"},
        {0, QByteArray("\xff\xfb"), "mp3"},
        {0, QByteArray("\xff\xf3"), "mp3"},
        {0, QByteArray("\xff\xfa"), "mp3"},
        {0, "fLaC", "flac"},
        {0, "OggS", "ogg"},
        {0, "MThd", "mid"},
        {0, "%PDF-", "pdf"},
        {0, QByteArray("PK\x03\x04"), "zip"},
        {0, QByteArray("PK\x05\x06"), "zip"},
        {0, QByteArray("\xd0\xcf\x11\xe0\xa1\xb1\x1a\xe1"), "doc"},
        {0, "{\\rtf", "rtf"},
        {0, "8BPS", "psd"},
        {0, "Rar!\x1a\x07", "rar"},
        {0, QByteArray("7z\xbc\xaf\x27\x1c"), "7z"},
        {0, QByteArray("\x1f\x8b\x08"), "gz"},
        {0, "BZh", "bz2"},
        {0,
         QByteArray("\xfd"
                    "7zXZ\0",
                    6),
         "xz"},
        {0, QByteArray("SQLite format 3\0", 16), "sqlite"},
        {0, "MZ", "exe"},
    };
    return s;
}

QString familyOf(const QByteArray &head) {
    for (const Signature &s : signatures())
        if (head.mid(s.at, s.bytes.size()) == s.bytes) return QString::fromLatin1(s.family);
    // "BM" alone is two letters of any text: the size in the header has to be sane too.
    if (head.startsWith("BM") && head.size() >= 18 && head.mid(6, 4) == QByteArray(4, '\0')) return "bmp";
    return {};
}

Check checkPng(QFile &f) {
    f.seek(8);
    QByteArray buffer(1 << 16, Qt::Uninitialized);
    for (;;) {
        const QByteArray head = f.read(8);
        if (head.size() != 8) return Check::Bad;
        const quint32 length = qFromBigEndian<quint32>(head.constData());
        if (length > 0x7fffffffu) return Check::Bad;
        uLong crc = crc32(0, reinterpret_cast<const Bytef *>(head.constData() + 4), 4);
        for (qint64 left = length; left > 0;) {
            const qint64 n = f.read(buffer.data(), std::min<qint64>(left, buffer.size()));
            if (n <= 0) return Check::Bad;
            crc = crc32(crc, reinterpret_cast<const Bytef *>(buffer.constData()), uInt(n));
            left -= n;
        }
        const QByteArray stored = f.read(4);
        if (stored.size() != 4 || qFromBigEndian<quint32>(stored.constData()) != quint32(crc)) return Check::Bad;
        if (head.mid(4) == "IEND") return Check::Good;
    }
}

Check checkJpeg(QFile &f) {
    // Every part before the picture says how long it is; the picture ends with FF D9. Missing either means it is cut.
    f.seek(2);
    for (;;) {
        QByteArray marker = f.read(2);
        if (marker.size() != 2 || uchar(marker[0]) != 0xff) return Check::Bad;
        while (uchar(marker[1]) == 0xff) { // padding
            const QByteArray next = f.read(1);
            if (next.isEmpty()) return Check::Bad;
            marker[1] = next[0];
        }
        const uchar kind = uchar(marker[1]);
        if (kind == 0xd9) return Check::Bad; // ends before any picture
        const QByteArray size = f.read(2);
        if (size.size() != 2) return Check::Bad;
        const int length = qFromBigEndian<quint16>(size.constData());
        if (length < 2 || !f.seek(f.pos() + length - 2) || f.pos() >= f.size()) return Check::Bad;
        if (kind == 0xda) break;
    }
    bool ended = false;
    char last = 0;
    while (!f.atEnd()) {
        const QByteArray part = f.read(1 << 16);
        if (part.isEmpty()) return Check::Bad;
        if ((uchar(last) == 0xff && uchar(part[0]) == 0xd9) || part.contains(QByteArray("\xff\xd9"))) ended = true;
        last = part.back();
    }
    return ended ? Check::CantTell : Check::Bad;
}

// One deflated or stored member at the file's position, compared with its checksum.
bool memberMatches(QFile &f, int method, quint64 packed, quint64 size, quint32 expected) {
    QByteArray in(1 << 16, Qt::Uninitialized), out(1 << 16, Qt::Uninitialized);
    uLong crc = crc32(0, nullptr, 0);
    quint64 made = 0;
    z_stream z{};
    if (method == 8 && inflateInit2(&z, -MAX_WBITS) != Z_OK) return false;
    bool good = true, ended = method == 0;
    while (good && packed > 0) {
        const qint64 n = f.read(in.data(), qint64(std::min<quint64>(packed, quint64(in.size()))));
        if (n <= 0) {
            good = false;
            break;
        }
        packed -= quint64(n);
        if (method == 0) {
            crc = crc32(crc, reinterpret_cast<const Bytef *>(in.constData()), uInt(n));
            made += quint64(n);
            continue;
        }
        z.next_in = reinterpret_cast<Bytef *>(in.data());
        z.avail_in = uInt(n);
        while (z.avail_in > 0 && !ended) {
            z.next_out = reinterpret_cast<Bytef *>(out.data());
            z.avail_out = uInt(out.size());
            const int r = inflate(&z, Z_NO_FLUSH);
            if (r != Z_OK && r != Z_STREAM_END) {
                good = false;
                break;
            }
            const uInt got = uInt(out.size()) - z.avail_out;
            crc = crc32(crc, reinterpret_cast<const Bytef *>(out.constData()), got);
            made += got;
            if (made > size) good = false; // more than it says: broken, or made to fill memory
            if (!good) break;
            ended = r == Z_STREAM_END;
        }
    }
    if (method == 8) inflateEnd(&z);
    return good && ended && made == size && quint32(crc) == expected;
}

Check checkZip(QFile &f) {
    // The list at the end names every member, with its place and checksum.
    const qint64 tailSize = std::min<qint64>(f.size(), 65557);
    f.seek(f.size() - tailSize);
    const QByteArray tail = f.read(tailSize);
    const qsizetype end = tail.lastIndexOf(QByteArray("PK\x05\x06"));
    if (end < 0 || end + 22 > tail.size()) return Check::Bad;
    const char *e = tail.constData() + end;
    const int count = qFromLittleEndian<quint16>(e + 10);
    qint64 at = qFromLittleEndian<quint32>(e + 16);
    if (count == 0xffff || at == 0xffffffffLL) return Check::CantTell; // ZIP64
    for (int i = 0; i < count; ++i) {
        f.seek(at);
        const QByteArray h = f.read(46);
        if (h.size() != 46 || !h.startsWith("PK\x01\x02")) return Check::Bad;
        const char *c = h.constData();
        const int flags = qFromLittleEndian<quint16>(c + 8), method = qFromLittleEndian<quint16>(c + 10);
        const quint32 crc = qFromLittleEndian<quint32>(c + 16), packed = qFromLittleEndian<quint32>(c + 20),
                      size = qFromLittleEndian<quint32>(c + 24), local = qFromLittleEndian<quint32>(c + 42);
        at += 46 + qFromLittleEndian<quint16>(c + 28) + qFromLittleEndian<quint16>(c + 30) +
              qFromLittleEndian<quint16>(c + 32);
        if (flags & 1 || (method != 0 && method != 8)) return Check::CantTell; // locked, or packed another way
        if (packed == 0xffffffffu || size == 0xffffffffu) return Check::CantTell;
        f.seek(local);
        const QByteArray l = f.read(30);
        if (l.size() != 30 || !l.startsWith("PK\x03\x04")) return Check::Bad;
        f.seek(qint64(local) + 30 + qFromLittleEndian<quint16>(l.constData() + 26) +
               qFromLittleEndian<quint16>(l.constData() + 28));
        if (!memberMatches(f, method, packed, size, crc)) return Check::Bad;
    }
    return Check::Good;
}

Check checkGzip(QFile &f) {
    z_stream z{};
    if (inflateInit2(&z, 16 + MAX_WBITS) != Z_OK) return Check::CantTell;
    QByteArray in(1 << 16, Qt::Uninitialized), out(1 << 16, Qt::Uninitialized);
    f.seek(0);
    int r = Z_OK;
    while (r == Z_OK) {
        const qint64 n = f.read(in.data(), in.size());
        if (n <= 0) break;
        z.next_in = reinterpret_cast<Bytef *>(in.data());
        z.avail_in = uInt(n);
        while (z.avail_in > 0 && r == Z_OK) {
            z.next_out = reinterpret_cast<Bytef *>(out.data());
            z.avail_out = uInt(out.size());
            r = inflate(&z, Z_NO_FLUSH);
        }
    }
    inflateEnd(&z);
    return r == Z_STREAM_END ? Check::Good : Check::Bad; // zlib has compared the checksum by then
}

} // namespace

QString sniff(const QByteArray &head) { return familyOf(head); }

Fit fits(const QString &extension, const QByteArray &head) {
    for (auto it = families().begin(); it != families().end(); ++it) {
        if (!it.value().contains(extension)) continue;
        const QString found = familyOf(head);
        if (found == it.key()) return Fit::Yes;
        // An .mp3 may begin in the middle of a stream, and old .mov files with any part.
        if (extension == "mp3" || extension == "mov" || extension == "mpg" || extension == "mpeg")
            return found.isEmpty() ? Fit::Unknown : Fit::No;
        // Programs save other formats under these names all the time.
        if (it.key() == "doc" && !found.isEmpty()) return Fit::Unknown;
        return Fit::No;
    }
    return Fit::Unknown;
}

QString extensionOf(const QString &name) {
    const qsizetype dot = name.lastIndexOf('.');
    return dot <= 0 || name.size() - dot > 12 ? QString() : name.mid(dot + 1).toLower();
}

QString kindOf(const QString &extension) {
    static const QHash<QString, QString> kinds = [] {
        QHash<QString, QString> k;
        const auto put = [&k](const char *kind, const char *list) {
            for (const QString &e : QString::fromLatin1(list).split(' ')) k.insert(e, QString::fromLatin1(kind));
        };
        put("photo",
            "jpg jpeg jpe jfif png gif bmp dib tif tiff webp heic heif avif nef cr2 cr3 arw dng pef srw orf rw2 "
            "raf psd xcf svg ico");
        put("video", "mp4 m4v mov qt 3gp 3g2 avi mkv webm wmv asf flv mpg mpeg vob ogv ts mts m2ts");
        put("music", "mp3 m4a aac wav flac ogg oga opus wma mid midi mka aif aiff amr");
        put("document",
            "pdf doc docx docm dot dotx xls xlsx xlsm ppt pptx pps odt ods odp odg rtf txt md csv epub html "
            "htm xml json tex msg eml pages numbers key");
        put("archive", "zip rar 7z gz tgz bz2 xz tar iso cab apk jar cbz cbr zst");
        return k;
    }();
    return kinds.value(extension, "other");
}

Check check(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return Check::CantTell;
    const QString family = familyOf(f.peek(HEAD));
    if (family == "png") return checkPng(f);
    if (family == "jpg") return checkJpeg(f);
    if (family == "zip") return checkZip(f);
    if (family == "gz") return checkGzip(f);
    return Check::CantTell;
}

} // namespace filetype
