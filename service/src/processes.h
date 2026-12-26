#pragma once
// Memory by process (from /proc, no ps) and freeing the page cache.
#include <QJsonObject>

namespace processes {

// {processes: [...top `limit` by resident memory], swap: {...}}
QJsonObject list(int limit);
// Drop the page cache, dentries and inodes (and compact memory when asked). Throws Failure.
QJsonObject dropCaches(bool compact);

}  // namespace processes
