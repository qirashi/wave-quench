#include "single_instance.h"

#include <QByteArray>
#include <QDataStream>
#include <QDir>
#include <QFileInfo>
#include <QIODevice>
#include <QLocalSocket>
#include <QThread>

#include <memory>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#endif

namespace wq::player {
namespace {

constexpr int kConnectRetries = 20;
constexpr int kRetryDelayMs = 50;
constexpr int kIoTimeoutMs = 1000;
constexpr quint32 kMaxPayloadBytes = 16u * 1024u * 1024u;

QStringList normalize_paths(const QStringList& args) {
    QStringList out;
    out.reserve(args.size());
    for (const QString& arg : args) {
        if (arg.isEmpty()) {
            continue;
        }
        const QFileInfo info(arg);
        out << (info.exists() ? info.absoluteFilePath() : arg);
    }
    return out;
}

QByteArray encode_message(const QStringList& args) {
    QByteArray payload;
    QDataStream payload_stream(&payload, QIODevice::WriteOnly);
    payload_stream.setVersion(QDataStream::Qt_6_0);
    payload_stream << args;

    QByteArray packet;
    packet.reserve(static_cast<qsizetype>(sizeof(quint32)) + payload.size());
    QDataStream header_stream(&packet, QIODevice::WriteOnly);
    header_stream.setVersion(QDataStream::Qt_6_0);
    header_stream << static_cast<quint32>(payload.size());
    packet.append(payload);
    return packet;
}

bool try_decode_message(const QByteArray& buffer, QStringList& out, bool& invalid) {
    invalid = false;
    if (static_cast<std::size_t>(buffer.size()) < sizeof(quint32)) {
        return false;
    }
    QDataStream header_stream(buffer);
    header_stream.setVersion(QDataStream::Qt_6_0);
    quint32 payload_size = 0;
    header_stream >> payload_size;
    if (payload_size > kMaxPayloadBytes) {
        invalid = true;
        return false;
    }
    if (static_cast<quint64>(buffer.size()) < sizeof(quint32) + static_cast<quint64>(payload_size)) {
        return false;
    }
    const QByteArray payload =
        buffer.mid(static_cast<qsizetype>(sizeof(quint32)), static_cast<qsizetype>(payload_size));
    QDataStream payload_stream(payload);
    payload_stream.setVersion(QDataStream::Qt_6_0);
    payload_stream >> out;
    if (payload_stream.status() != QDataStream::Ok) {
        invalid = true;
        return false;
    }
    return true;
}

}  // namespace

SingleInstance::SingleInstance(QString key, QObject* parent)
    : QObject(parent), key_(std::move(key)), lock_(QDir::temp().filePath(key_ + QStringLiteral(".lock"))) {
    lock_.setStaleLockTime(0);
}

SingleInstance::~SingleInstance() {
    server_.close();
    if (lock_.isLocked()) {
        lock_.unlock();
    }
}

bool SingleInstance::acquire_or_forward(const QStringList& args) {
    const QStringList normalized = normalize_paths(args);
    if (lock_.tryLock(0)) {
        QLocalServer::removeServer(key_);
        connect(&server_, &QLocalServer::newConnection, this, &SingleInstance::accept_connections);
        server_.listen(key_);
        return true;
    }
    if (forward_to_primary(normalized)) {
        return false;
    }
    // Fallback if the existing owner could not be reached.
    return true;
}

void SingleInstance::accept_connections() {
    while (QLocalSocket* socket = server_.nextPendingConnection()) {
        auto buffer = std::make_shared<QByteArray>();
        auto handled = std::make_shared<bool>(false);
        connect(socket, &QLocalSocket::readyRead, this, [this, socket, buffer, handled] {
            if (*handled) {
                return;
            }
            buffer->append(socket->readAll());
            QStringList paths;
            bool invalid = false;
            if (try_decode_message(*buffer, paths, invalid)) {
                *handled = true;
                socket->write("OK", 2);
                socket->flush();
                socket->disconnectFromServer();
                socket->deleteLater();
                emit received(paths);
            } else if (invalid) {
                *handled = true;
                socket->disconnectFromServer();
                socket->deleteLater();
            }
        });
        connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
    }
}

bool SingleInstance::forward_to_primary(const QStringList& args) const {
    const QByteArray packet = encode_message(args);
    for (int attempt = 0; attempt < kConnectRetries; ++attempt) {
        QLocalSocket socket;
        socket.connectToServer(key_);
        if (socket.waitForConnected(kIoTimeoutMs)) {
#ifdef _WIN32
            AllowSetForegroundWindow(ASFW_ANY);
#endif
            socket.write(packet);
            socket.flush();
            if (socket.waitForBytesWritten(kIoTimeoutMs)) {
                socket.waitForReadyRead(kIoTimeoutMs);
            }
            socket.disconnectFromServer();
            return true;
        }
        QThread::msleep(kRetryDelayMs);
    }
    return false;
}

}  // namespace wq::player
