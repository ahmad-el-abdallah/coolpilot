// The CoolPilot window: Qt Quick, drawn by the integrated GPU or the CPU. The first pieces of the move
// away from a browser engine (docs/native-rewrite-plan.md); it talks to the running service.
//
//   coolpilot-window [--socket PATH | --port N] [--page ID]
//     --socket: the C++ service (default /run/coolpilot/socket when it is there); --port: the Python service over HTTP (default 8787)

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
#include <QtQml>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTextStream>
#include <QTimer>
#ifdef __GLIBC__
#include <malloc.h>
#endif

#include "client.h"
#include "dashboard.h"
#include "files.h"
#include "poller.h"
#include "icons.h"
#include "instance.h"
#include "theme.h"

namespace {

// On a laptop with two graphics chips the window is drawn on the integrated one, so opening it never
// wakes an NVIDIA card. Only for this window: the programs it starts keep the user's own settings.
// The variables this program set itself. Graphics libraries read them while the first frame is drawn;
// after that they are taken away again, so a browser the window starts doesn't inherit them.
QStringList &addedEnvironment() {
    static QStringList added;
    return added;
}

void useIntegratedGraphics() {
    bool nvidia = false, other = false;
    for (const QString &card : QDir(QStringLiteral("/sys/class/drm")).entryList({QStringLiteral("card?")}, QDir::Dirs)) {
        QFile vendor(QStringLiteral("/sys/class/drm/%1/device/vendor").arg(card));
        if (!vendor.open(QIODevice::ReadOnly))
            continue;
        const QByteArray id = vendor.readAll().trimmed();
        nvidia |= id == "0x10de";
        other |= id == "0x8086" || id == "0x1002";
    }
    const QByteArray mesa = "/usr/share/glvnd/egl_vendor.d/50_mesa.json";
    if (!nvidia || !other || !QFile::exists(QString::fromUtf8(mesa)) || qEnvironmentVariableIsSet("DRI_PRIME"))
        return;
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

// For tests and pictures: with OMARCHY_LOOK_SCREENSHOT set the window saves a picture once it has
// settled and quits. OMARCHY_LOOK_SIZE=WxH sets its size.
void lookHook(QQuickWindow *window) {
    // OMARCHY_LOOK_TOUR=power,fans,...: opens these pages one after the other (a second apart) and stays on the
    // last, so that measuring can see what a window costs after every page was opened.
    if (const QStringList tour = qEnvironmentVariable("OMARCHY_LOOK_TOUR").split(',', Qt::SkipEmptyParts); !tour.isEmpty()) {
        for (int i = 0; i < tour.size(); ++i)
            QTimer::singleShot(2000 + i * 1000, window, [window, name = tour[i]] { QMetaObject::invokeMethod(window, "go", Q_ARG(QVariant, name), Q_ARG(QVariant, QVariant())); });
    }
    const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT");
    if (shot.isEmpty())
        return;
    const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
    if (size.size() == 2)
        window->resize(size[0].toInt(), size[1].toInt());
    const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS") ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS") : 1800;
    // The tests set this to see what environment a program started from the window gets.
    if (const QString url = qEnvironmentVariable("OMARCHY_LOOK_OPEN"); !url.isEmpty())
        QTimer::singleShot(delay / 2, window, [url] { Client::openInBrowser(url); });
    // OMARCHY_LOOK_TYPE: keys sent to the window, as if typed ('\n' is Return). Sent once the first
    // "/" has opened the search.
    if (const QString typed = qEnvironmentVariable("OMARCHY_LOOK_TYPE"); !typed.isEmpty()) {
        auto key = [window](QChar c) {
            const int code = c == QLatin1Char('\n') ? Qt::Key_Return : c == QLatin1Char('/') ? Qt::Key_Slash : c == QLatin1Char(' ') ? Qt::Key_Space
                                                                                                                                      : Qt::Key_A + (c.toLower().unicode() - 'a');
            const QString text = c == QLatin1Char('\n') ? QString() : QString(c);
            QKeyEvent down(QEvent::KeyPress, code, Qt::NoModifier, text), up(QEvent::KeyRelease, code, Qt::NoModifier, text);
            QCoreApplication::sendEvent(window, &down);
            QCoreApplication::sendEvent(window, &up);
        };
        QTimer::singleShot(delay / 4, window, [key] { key(QLatin1Char('/')); });
        QTimer::singleShot(delay / 2, window, [key, typed] {
            for (QChar c : typed.mid(1))
                key(c);
        });
    }
    QTimer::singleShot(delay, window, [window, shot] {
        window->grabWindow().save(shot);
        QTextStream(stdout) << "page=" << window->property("page").toString() << "\n";
        QCoreApplication::exit(0);
    });
}

} // namespace

int main(int argc, char *argv[]) {
#ifdef __GLIBC__
    // Freed blocks of many megabytes would otherwise stay in the process.
    mallopt(M_ARENA_MAX, 2);
    mallopt(M_MMAP_THRESHOLD, 128 * 1024);
    mallopt(M_TRIM_THRESHOLD, 128 * 1024);
#endif
    // How to reach the service: --socket, then --port, then COOLPILOT_SOCKET, then COOLPILOT_PORT; with none of them
    // the socket of the C++ service if it is there, else the Python service on 8787 (until the switch).
    int port = 0;
    QString socket;
    QString page = QStringLiteral("dashboard");
    bool pageAsked = false;
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        if (arg == QLatin1String("--port") && i + 1 < argc)
            port = QString::fromLocal8Bit(argv[++i]).toInt();
        else if (arg == QLatin1String("--socket") && i + 1 < argc)
            socket = QString::fromLocal8Bit(argv[++i]);
        else if (arg == QLatin1String("--page") && i + 1 < argc)
            page = QString::fromLocal8Bit(argv[++i]), pageAsked = true;
        else {
            QTextStream(stderr) << "coolpilot-window: unknown option \"" << arg << "\"\nusage: coolpilot-window [--socket PATH | --port N] [--page ID]\n";
            return 2;
        }
    }
    if (socket.isEmpty() && port <= 0) {
        const QString fromEnvironment = qEnvironmentVariable("COOLPILOT_SOCKET");
        const int portFromEnvironment = qEnvironmentVariableIntValue("COOLPILOT_PORT");
        if (!fromEnvironment.isEmpty())
            socket = fromEnvironment;
        else if (portFromEnvironment > 0)
            port = portFromEnvironment;
        else if (QFileInfo(Client::defaultSocket()).exists())
            socket = Client::defaultSocket();
    }
    if (port <= 0 || port > 65535)
        port = 8787;

    useIntegratedGraphics();
    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("coolpilot"));
    app.setApplicationVersion(QStringLiteral(WINDOW_VERSION));
    app.setDesktopFileName(QStringLiteral("coolpilot"));
    // One window at a time: a second start tells the first (and the page it was asked for) and ends. Pictures for tests take no part.
    Instance instance;
    const bool single = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT").isEmpty();
    if (single && Instance::tellRunning(pageAsked ? page : QString()))
        return 0;
    if (single)
        instance.listen();
    app.setWindowIcon(QIcon::fromTheme(QStringLiteral("coolpilot"), QIcon(QStringLiteral(":/coolpilot.svg"))));
    for (const char *weight : {"Regular", "Medium", "SemiBold"})
        QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/Inter-%1.ttf").arg(QLatin1String(weight)));
    QFont font(QStringLiteral("Inter"));
    font.setPixelSize(14);
    app.setFont(font);
    QQuickStyle::setStyle(QStringLiteral("Basic"));

    QString mono = QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
    const QStringList families = QFontDatabase::families();
    for (const char *family : {"JetBrains Mono", "JetBrainsMono Nerd Font"})
        if (families.contains(QString::fromLatin1(family))) {
            mono = QString::fromLatin1(family);
            break;
        }

    Theme theme;
    Client client(port, socket);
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
    context->setContextProperty(QStringLiteral("monoFont"), mono);
    context->setContextProperty(QStringLiteral("startPage"), page);
    engine.load(QUrl(QStringLiteral("qrc:/qml/Main.qml")));
    if (engine.rootObjects().isEmpty())
        return 1;
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());

    QObject::connect(window, &QQuickWindow::frameSwapped, &app, [] {
        for (const QString &name : addedEnvironment())
            qunsetenv(name.toLocal8Bit().constData());
    }, Qt::ConnectionType(Qt::QueuedConnection | Qt::SingleShotConnection));
    WindowWatcher watcher(&dashboard, &client);
    window->installEventFilter(&watcher);
    lookHook(window);
    QObject::connect(&instance, &Instance::shown, window, [window](const QString &asked) {
        if (!asked.isEmpty())
            QMetaObject::invokeMethod(window, "go", Q_ARG(QVariant, asked), Q_ARG(QVariant, QVariant()));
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
