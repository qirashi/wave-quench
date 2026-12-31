#pragma once

#include <QLocalServer>
#include <QLockFile>
#include <QObject>
#include <QString>
#include <QStringList>

namespace wq::player {

class SingleInstance final : public QObject {
    Q_OBJECT

public:
    explicit SingleInstance(QString key, QObject* parent = nullptr);
    ~SingleInstance() override;

    // Returns true if this process became the primary instance (server listening).
    // Returns false if arguments were forwarded to an already-running instance.
    bool acquire_or_forward(const QStringList& args);

signals:
    void received(const QStringList& paths);

private:
    void accept_connections();
    bool forward_to_primary(const QStringList& args) const;

    QString key_;
    QLockFile lock_;
    QLocalServer server_;
};

}  // namespace wq::player
