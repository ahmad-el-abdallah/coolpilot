// coolpilot-tools: the window's own routes (Vibe, Omo Agent, Wipe & recover, Virtual machines) on a Unix socket, the
// way the service answers: one JSON line in, one out. Not installed. It exists so the contract tests
// (tests/contract/test_vibe_app.py, test_omo_agent.py, test_wipe_files.py) can ask these routes like any other.
// coolpilot-tools --socket PATH
#include "usertools.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPointer>

#include <cstdio>

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    if (app.arguments().size() != 3 || app.arguments()[1] != QLatin1String("--socket")) {
        std::fputs("usage: coolpilot-tools --socket PATH\n", stderr);
        return 2;
    }
    const QString path = app.arguments()[2];
    QLocalServer::removeServer(path);
    QLocalServer server;
    if (!server.listen(path)) {
        std::fprintf(stderr, "coolpilot-tools: cannot listen: %s\n", qPrintable(server.errorString()));
        return 1;
    }
    QObject::connect(&server, &QLocalServer::newConnection, &app, [&server] {
        while (QLocalSocket *socket = server.nextPendingConnection()) {
            auto *buffer = new QByteArray;
            QObject::connect(socket, &QLocalSocket::disconnected, socket, [socket, buffer] {
                delete buffer;
                socket->deleteLater();
            });
            QObject::connect(socket, &QLocalSocket::readyRead, socket, [socket, buffer] {
                buffer->append(socket->readAll());
                int end;
                while ((end = buffer->indexOf('\n')) >= 0) {
                    const QByteArray line = buffer->left(end);
                    buffer->remove(0, end + 1);
                    const QJsonObject req = QJsonDocument::fromJson(line).object();
                    QJsonValue body = req.value(QStringLiteral("body"));
                    if (req.contains(QStringLiteral("text"))) {
                        const QJsonDocument inner =
                            QJsonDocument::fromJson(req.value(QStringLiteral("text")).toString().toUtf8());
                        body = inner.isObject() ? QJsonValue(inner.object()) : QJsonValue(QJsonValue::Null);
                    }
                    QString p = req.value(QStringLiteral("path")).toString();
                    if (p.startsWith(QLatin1String("/api/"))) p = p.mid(4);
                    QPointer<QLocalSocket> alive(socket);
                    auto send = [alive](int status, const QJsonValue &answer) {
                        if (alive)
                            alive->write(QJsonDocument(QJsonObject{{"status", status}, {"body", answer}})
                                             .toJson(QJsonDocument::Compact) +
                                         '\n');
                    };
                    if (!usertools::handle(req.value(QStringLiteral("method")).toString(), p, body,
                                           [send](const usertools::Reply &r) { send(r.status, r.body); }))
                        send(404, QJsonObject{{"error", "not found"}});
                }
            });
        }
    });
    return app.exec();
}
