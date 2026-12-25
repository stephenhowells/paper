#include "instance.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QStandardPaths>

namespace {
constexpr int Timeout = 1000;
}

Instance::Instance(const QString &path, QObject *parent) : QObject(parent), m_path(path) {
    if (m_path.isEmpty()) {
        const QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
        if (!runtime.isEmpty())
            m_path = runtime + "/paper-reader.socket";
    }
}

bool Instance::forward(const QVariantMap &request) const {
    if (m_path.isEmpty())
        return false;
    QLocalSocket socket;
    socket.connectToServer(m_path);
    if (!socket.waitForConnected(Timeout))
        return false;
    socket.write(QJsonDocument(QJsonObject::fromVariantMap(request)).toJson(QJsonDocument::Compact) + '\n');
    // Answered once the running one has it, so a launcher never waits on a
    // window that has gone.
    return socket.waitForBytesWritten(Timeout) && socket.waitForReadyRead(Timeout) && socket.readAll().startsWith("ok");
}

bool Instance::listen() {
    if (m_path.isEmpty())
        return false;
    m_server = new QLocalServer(this);
    m_server->setSocketOptions(QLocalServer::UserAccessOption);
    // Nobody answered, so a socket left there is from a Paper that crashed.
    QLocalServer::removeServer(m_path);
    if (!m_server->listen(m_path))
        return false;
    connect(m_server, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket *socket = m_server->nextPendingConnection()) {
            connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
            connect(socket, &QLocalSocket::readyRead, socket, [this, socket] {
                if (!socket->canReadLine())
                    return;
                const QJsonObject request = QJsonDocument::fromJson(socket->readLine()).object();
                socket->write("ok\n");
                socket->disconnectFromServer();
                emit requested(request.toVariantMap());
            });
        }
    });
    return true;
}

QString Instance::feedAddress(const QString &link) {
    const QString trimmed = link.trimmed();
    if (!trimmed.startsWith("feed:", Qt::CaseInsensitive))
        return trimmed;
    const QString rest = trimmed.mid(5);
    // feed:https://host/rss names its scheme; feed://host/rss leaves it to us.
    if (rest.startsWith("http://", Qt::CaseInsensitive) || rest.startsWith("https://", Qt::CaseInsensitive))
        return rest;
    return "http:" + (rest.startsWith("//") ? rest : "//" + rest);
}
