#include "itemjson.h"

#include <QJsonArray>

namespace {

QString typeId(Node::Type type) {
    switch (type) {
    case Node::Type::File: return "file";
    case Node::Type::Folder: return "folder";
    case Node::Type::Link: return "link";
    case Node::Type::Special: break;
    }
    return "special";
}

}  // namespace

QString mediaId(Media media) {
    switch (media) {
    case Media::Hdd: return "hdd";
    case Media::Ssd: return "ssd";
    case Media::Flash: return "flash";
    case Media::Memory: return "memory";
    case Media::Unknown: break;
    }
    return "unknown";
}

void addContents(QJsonObject &object, const ScanItem &item) {
    object["type"] = typeId(item.root.type);
    object["bytes"] = item.bytes;
    object["files"] = item.files;
    object["folders"] = item.folders;
    object["hidden"] = item.hidden;
    object["links"] = item.links;
    object["readOnly"] = item.readOnly;
    object["otherNames"] = item.namesElsewhere;
    object["openIn"] = QJsonArray::fromStringList(item.openIn);
    object["keptCount"] = item.skipped;
}
