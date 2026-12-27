#include "base/timestamp.h"

#include <QDateTime>

#include <ctime>

namespace timestamp {

double now() { return static_cast<double>(QDateTime::currentMSecsSinceEpoch()) / 1000.0; }

double local(const QDate &date, const QTime &time) {
    std::tm tm{};
    tm.tm_year = date.year() - 1900;
    tm.tm_mon = date.month() - 1;
    tm.tm_mday = date.day();
    tm.tm_hour = time.hour();
    tm.tm_min = time.minute();
    tm.tm_sec = time.second();
    tm.tm_isdst = -1;
    return static_cast<double>(std::mktime(&tm));
}

}  // namespace timestamp
