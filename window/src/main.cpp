// The CoolPilot window: Qt Quick, drawn by the integrated GPU or the CPU. It talks to the running service on its Unix
// socket.
//
//   coolpilot-window [--socket PATH] [--page ID]
//     --socket: the service's socket (default: COOLPILOT_SOCKET, else /run/coolpilot/socket)

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QKeyEvent>
#include <QKeySequence>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStyleHints>
#include <QTextStream>
#include <QTimer>
#include <QWheelEvent>
#include <QtQml>

#include <optional>

#ifdef __GLIBC__
#include <malloc.h>
#endif

#include "client.h"
#include "dashboard.h"
#include "files.h"
#include "icons.h"
#include "instance.h"
#include "poller.h"
#include "theme.h"

namespace {

// The variables this program set itself. Graphics libraries read them while the first frame is drawn;
// after that they are taken away again, so a browser the window starts doesn't inherit them.
QStringList &addedEnvironment() {
    static QStringList added;
    return added;
}

// On a laptop with two graphics chips the window is drawn on the integrated one, so opening it never
// wakes an NVIDIA card. Only for this window: the programs it starts keep the user's own settings.
void useIntegratedGraphics() {
    bool nvidia = false, other = false;
    for (const QString &card :
         QDir(QStringLiteral("/sys/class/drm")).entryList({QStringLiteral("card?")}, QDir::Dirs)) {
        QFile vendor(QStringLiteral("/sys/class/drm/%1/device/vendor").arg(card));
        if (!vendor.open(QIODevice::ReadOnly)) continue;
        const QByteArray id = vendor.readAll().trimmed();
        nvidia |= id == "0x10de";
        other |= id == "0x8086" || id == "0x1002";
    }
    const QByteArray mesa = "/usr/share/glvnd/egl_vendor.d/50_mesa.json";
    if (!nvidia || !other || !QFile::exists(QString::fromUtf8(mesa)) || qEnvironmentVariableIsSet("DRI_PRIME")) return;
    if (!qEnvironmentVariableIsSet("__EGL_VENDOR_LIBRARY_FILENAMES")) {
        qputenv("__EGL_VENDOR_LIBRARY_FILENAMES", mesa);
        addedEnvironment() << QStringLiteral("__EGL_VENDOR_LIBRARY_FILENAMES");
    }
    if (!qEnvironmentVariableIsSet("__GLX_VENDOR_LIBRARY_NAME")) {
        qputenv("__GLX_VENDOR_LIBRARY_NAME", "mesa");
        addedEnvironment() << QStringLiteral("__GLX_VENDOR_LIBRARY_NAME");
    }
}

// Numbers are only kept fresh while the window can be seen.
class WindowWatcher : public QObject {
public:
    WindowWatcher(Dashboard *dashboard, Client *client) : m_dashboard(dashboard), m_client(client) {}
    bool eventFilter(QObject *object, QEvent *event) override {
        if (event->type() == QEvent::Expose) {
            const bool seen = static_cast<QQuickWindow *>(object)->isExposed();
            m_dashboard->setSeen(seen);
            m_client->setSeen(seen);
        }
        return false;
    }

private:
    Dashboard *m_dashboard;
    Client *m_client;
};

// How much further everything in the window scrolls than Qt's own distance
constexpr double SCROLL_FACTOR = 2;

// A touchpad says how many pixels to move, and Qt has no setting for that: each of those events is replaced by a larger
// one. A mouse wheel counts notches instead, and main() sets how far a notch goes.
class FasterTouchpad : public QObject {
public:
    bool eventFilter(QObject *object, QEvent *event) override {
        if (event->type() != QEvent::Wheel || m_sending) return false;
        auto *wheel = static_cast<QWheelEvent *>(event);
        if (wheel->phase() == Qt::ScrollBegin) m_rest = {};
        // The same question Flickable asks before it goes by the pixels
        if (wheel->source() == Qt::MouseEventNotSynthesized || wheel->pixelDelta().isNull() ||
            wheel->phase() == Qt::NoScrollPhase)
            return false;
        // Slow movements are one or two pixels at a time: what rounding leaves over goes to the next event.
        const QPointF wanted = QPointF(wheel->pixelDelta()) * SCROLL_FACTOR + m_rest;
        const QPoint pixels = wanted.toPoint();
        m_rest = wanted - pixels;
        QWheelEvent larger(wheel->position(), wheel->globalPosition(), pixels, wheel->angleDelta() * SCROLL_FACTOR,
                           wheel->buttons(), wheel->modifiers(), wheel->phase(), wheel->inverted(), wheel->source(),
                           wheel->pointingDevice());
        larger.setTimestamp(wheel->timestamp());
        m_sending = true;
        QCoreApplication::sendEvent(object, &larger);
        m_sending = false;
        wheel->setAccepted(larger.isAccepted());
        return true;
    }

private:
    QPointF m_rest;
    bool m_sending = false;
};

void openPage(QQuickWindow *window, const QString &page) {
    QMetaObject::invokeMethod(window, "go", Q_ARG(QVariant, page), Q_ARG(QVariant, QVariant()));
}

// For tests: opens these pages one after the other (a second apart) and stays on the last, so that
// measuring can see what a window costs after every page was opened.
void tourPages(QQuickWindow *window, const QStringList &pages) {
    for (int i = 0; i < pages.size(); ++i)
        QTimer::singleShot(2000 + i * 1000, window, [window, name = pages[i]] { openPage(window, name); });
}

// One key pressed and let go, as if typed ('\n' is Return)
void typeKey(QQuickWindow *window, QChar c) {
    int code = Qt::Key_A + (c.toLower().unicode() - 'a');
    if (c == QLatin1Char('\n'))
        code = Qt::Key_Return;
    else if (c == QLatin1Char('/'))
        code = Qt::Key_Slash;
    else if (c == QLatin1Char(' '))
        code = Qt::Key_Space;
    const QString text = c == QLatin1Char('\n') ? QString() : QString(c);
    QKeyEvent down(QEvent::KeyPress, code, Qt::NoModifier, text), up(QEvent::KeyRelease, code, Qt::NoModifier, text);
    QCoreApplication::sendEvent(window, &down);
    QCoreApplication::sendEvent(window, &up);
}

// For tests and pictures (docs/development.md lists the OMARCHY_LOOK_ variables): with OMARCHY_LOOK_SCREENSHOT
// set the window saves a picture once it has settled and quits.
void lookHook(QQuickWindow *window) {
    tourPages(window, qEnvironmentVariable("OMARCHY_LOOK_TOUR").split(',', Qt::SkipEmptyParts));
    const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT");
    if (shot.isEmpty()) return;
    const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
    if (size.size() == 2) window->resize(size[0].toInt(), size[1].toInt());
    const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS")
                          ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS")
                          : 1800;
    // The tests set this to see what environment a program started from the window gets.
    if (const QString url = qEnvironmentVariable("OMARCHY_LOOK_OPEN"); !url.isEmpty())
        QTimer::singleShot(delay / 2, window, [url] { Client::openInBrowser(url); });
    // The first "/" opens the search; the rest is typed once it is open.
    if (const QString typed = qEnvironmentVariable("OMARCHY_LOOK_TYPE"); !typed.isEmpty()) {
        QTimer::singleShot(delay / 4, window, [window] { typeKey(window, QLatin1Char('/')); });
        QTimer::singleShot(delay / 2, window, [window, typed] {
            for (QChar c : typed.mid(1)) typeKey(window, c);
        });
    }
    QTimer::singleShot(delay, window, [window, shot] {
        window->grabWindow().save(shot);
        QTextStream(stdout) << "page=" << window->property("page").toString() << "\n";
        QCoreApplication::exit(0);
    });
}

struct Options {
    QString socket;
    std::optional<QString> page; // the one asked for
};

// None (and the usage printed) when there is something it doesn't know
std::optional<Options> readOptions(int argc, char *argv[]) {
    Options options;
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        if (arg == QLatin1String("--socket") && i + 1 < argc)
            options.socket = QString::fromLocal8Bit(argv[++i]);
        else if (arg == QLatin1String("--page") && i + 1 < argc)
            options.page = QString::fromLocal8Bit(argv[++i]);
        else {
            QTextStream(stderr) << "coolpilot-window: unknown option \"" << arg
                                << "\"\nusage: coolpilot-window [--socket PATH] [--page ID]\n";
            return std::nullopt;
        }
    }
    if (options.socket.isEmpty()) options.socket = Client::defaultSocket();
    return options;
}

void useOwnFont() {
    for (const char *weight : {"Regular", "Medium", "SemiBold"})
        QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/Inter-%1.ttf").arg(QLatin1String(weight)));
    QFont font(QStringLiteral("Inter"));
    font.setPixelSize(14);
    QGuiApplication::setFont(font);
}

QString monospaceFamily() {
    const QStringList families = QFontDatabase::families();
    for (const char *family : {"JetBrains Mono", "JetBrainsMono Nerd Font"})
        if (families.contains(QString::fromLatin1(family))) return QString::fromLatin1(family);
    return QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
}

} // namespace

int main(int argc, char *argv[]) {
#ifdef __GLIBC__
    // Freed blocks of many megabytes would otherwise stay in the process.
    mallopt(M_ARENA_MAX, 2);
    mallopt(M_MMAP_THRESHOLD, 128 * 1024);
    mallopt(M_TRIM_THRESHOLD, 128 * 1024);
#endif
    const auto options = readOptions(argc, argv);
    if (!options) return 2;

    useIntegratedGraphics();
    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("coolpilot"));
    app.setApplicationVersion(QStringLiteral(WINDOW_VERSION));
    app.setDesktopFileName(QStringLiteral("coolpilot"));
    // One window at a time: a second start tells the first (and the page it was asked for) and ends. Pictures for tests
    // take no part.
    Instance instance;
    const bool single = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT").isEmpty();
    if (single && Instance::tellRunning(options->page.value_or(QString()))) return 0;
    if (single) instance.listen();
    app.setWindowIcon(QIcon::fromTheme(QStringLiteral("coolpilot"), QIcon(QStringLiteral(":/coolpilot.svg"))));
    useOwnFont();
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    // Before the pages are made: each one reads it once.
    app.styleHints()->setWheelScrollLines(qRound(app.styleHints()->wheelScrollLines() * SCROLL_FACTOR));

    Theme theme;
    Client client(options->socket);
    Dashboard dashboard(&client);

    QQmlApplicationEngine engine;
    client.setEngine(&engine);
    Poller::client = &client;
    qmlRegisterType<Poller>("CoolPilot", 1, 0, "Poller");
    engine.addImageProvider(QStringLiteral("icon"), new IconProvider);
    QQmlContext *context = engine.rootContext();
    context->setContextProperty(QStringLiteral("theme"), &theme);
    context->setContextProperty(QStringLiteral("client"), &client);
    Files files;
    context->setContextProperty(QStringLiteral("files"), &files);
    context->setContextProperty(QStringLiteral("dash"), &dashboard);
    context->setContextProperty(QStringLiteral("monoFont"), monospaceFamily());
    context->setContextProperty(QStringLiteral("startPage"), options->page.value_or(QStringLiteral("dashboard")));
    engine.load(QUrl(QStringLiteral("qrc:/qml/Main.qml")));
    if (engine.rootObjects().isEmpty()) return 1;
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());

    QObject::connect(
        window, &QQuickWindow::frameSwapped, &app,
        [] {
            for (const QString &name : addedEnvironment()) qunsetenv(name.toLocal8Bit().constData());
        },
        Qt::ConnectionType(Qt::QueuedConnection | Qt::SingleShotConnection));
    WindowWatcher watcher(&dashboard, &client);
    window->installEventFilter(&watcher);
    FasterTouchpad touchpad;
    window->installEventFilter(&touchpad);
    lookHook(window);
    QObject::connect(&instance, &Instance::shown, window, [window](const QString &asked) {
        if (!asked.isEmpty()) openPage(window, asked);
        window->show();
        window->raise();
        window->requestActivate();
        Instance::focus();
    });
#ifdef __GLIBC__
    // Once, when opening has settled: hand back what only starting needed.
    QTimer::singleShot(6000, &engine, [&engine] {
        engine.collectGarbage();
        malloc_trim(0);
    });
#endif
    return app.exec();
}
