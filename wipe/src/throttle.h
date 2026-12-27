#pragma once

#include <QtGlobal>

#include <chrono>

// Keeps progress reports from coming more often than every 100 ms.
class Throttle {
public:
    bool due(bool always) {
        const qint64 now =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
                .count();
        if (!always && now - m_last < 100) return false;
        m_last = now;
        return true;
    }

private:
    qint64 m_last = 0;
};
