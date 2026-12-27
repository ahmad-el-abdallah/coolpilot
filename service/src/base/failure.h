#pragma once
// How the service says no.
#include <QString>

// A refusal with words for the person: the API answers it with a 400 (or the 404 the call says).
struct Failure {
    QString message;
};

// The hardware can't do what was asked, or a value is out of its range
struct HardwareError {
    QString message;
};
