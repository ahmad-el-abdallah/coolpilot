#pragma once
// The time as the answers and the history carry it: seconds since 1970, with a fraction.
#include <QDate>
#include <QTime>

namespace timestamp {

double now();
// The local time `time` on `date`
double local(const QDate &date, const QTime &time);

}  // namespace timestamp
