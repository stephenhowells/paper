#include "instance.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QThread>
#include <QStandardPaths>

namespace {
constexpr int Timeout = 1000;
// How long a running Paper has to say it took a request.
constexpr int AnswerTimeout = 3000;
}

Instance::Instance(const QString &path, QObject *parent) : QObject(parent), m_path(path) {
    if (m_path.isEmpty()) {
        const QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
        if (!runtime.isEmpty())
            m_path = runtime + "/paper-reader.socket";
    }
}

Instance::~Instance() {
    delete m_server;
    delete m_lock;
}

Instance::Role Instance::claim(const QVariantMap &request) {
    if (m_path.isEmpty())
        return Primary;
    // Two launches at once: the lock decides which runs. One left by a
    // Paper that crashed is taken over.
    for (int attempt = 0; attempt < 20; ++attempt) {
        auto *lock = new QLockFile(m_path + ".lock");
        lock->setStaleLockTime(0);
        if (lock->tryLock(0)) {
            m_lock = lock;
            // Only the lock's holder clears a socket left behind.
            listen();
            return Primary;
        }
        delete lock;
        bool connected = false;
        if (forward(request, &connected))
            return Forwarded;
        if (connected)
            return Uncertain;
        // Held, but not listening yet: the other is starting.
        QThread::msleep(100);
    }
    return Uncertain;
}

bool Instance::forward(const QVariantMap &request, bool *connected) const {
    QLocalSocket socket;
    socket.connectToServer(m_path);
    *connected = socket.waitForConnected(Timeout);
    if (!*connected)
        return false;
    socket.write(QJsonDocument(QJsonObject::fromVariantMap(request)).toJson(QJsonDocument::Compact) + '\n');
    // Answered once the running one has it, so a launcher never waits on a
    // window that has gone.
    return socket.waitForBytesWritten(Timeout) && socket.waitForReadyRead(AnswerTimeout) && socket.readAll().startsWith("ok");
}

bool Instance::listen() {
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
