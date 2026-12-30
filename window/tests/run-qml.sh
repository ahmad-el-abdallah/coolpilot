#!/bin/sh
# Mouse and keyboard tests of the controls and some pages, without a desktop or the service. imports/ stands in for
# what the window's own C++ gives its pages.
#   window/tests/run-qml.sh
cd "$(dirname "$0")" || exit 1
QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software QT_FORCE_STDERR_LOGGING=1 \
    "${QMLTESTRUNNER:-$(command -v qmltestrunner6 || command -v qmltestrunner-qt6 || echo /usr/lib/qt6/bin/qmltestrunner)}" -import imports -input qml
