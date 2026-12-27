#include "base/timestamp.h"

#include <QDateTime>

namespace timestamp {

double now() { return static_cast<double>(QDateTime::currentMSecsSinceEpoch()) / 1000.0; }

} // namespace timestamp
