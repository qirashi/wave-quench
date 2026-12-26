#pragma once

#include "xorpad_store.h"

#include <QByteArray>
#include <QMap>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <filesystem>
#include <optional>
#include <vector>

class QNetworkReply;

namespace wq::gui {

struct RemoteXorpad {
    QString name;
    QString sha;
    QUrl download_url;
    qint64 size = 0;
};

struct XorpadUpdateResult {
    bool ok = false;
    bool cancelled = false;
    QString error;
    QStringList updated;
    QStringList added;
    QStringList removed;
    QStringList failed_files;
};

enum class DownloadedXorpadStatus {
    Valid,
    InvalidContent,
    ShaMismatch,
};

std::optional<std::vector<RemoteXorpad>> parse_github_xorpads_tree_json(const QByteArray& json, QString& error);
DownloadedXorpadStatus validate_downloaded_xorpad(const QByteArray& data, const QString& expected_sha);

class XorpadUpdater final : public QObject {
    Q_OBJECT

public:
    explicit XorpadUpdater(QObject* parent = nullptr);
    XorpadUpdater(std::filesystem::path bundled_dir, std::filesystem::path updated_dir, QObject* parent = nullptr);
    ~XorpadUpdater() override;

    bool running() const noexcept { return running_; }
    void start();
    void cancel();

signals:
    void progress(const QString& message);
    void finished(const XorpadUpdateResult& result);

private:
    struct DownloadItem {
        RemoteXorpad remote;
        QString bundled_raw_sha;
        bool is_new = false;
    };

    void handle_listing_finished(QNetworkReply* reply);
    void download_next();
    void handle_download_finished(QNetworkReply* reply, const DownloadItem& item);
    void finalize();
    void finish_error(const QString& message);
    void abort_active_reply();

    std::filesystem::path bundled_dir_;
    std::filesystem::path updated_dir_;
    QNetworkAccessManager manager_;
    QPointer<QNetworkReply> active_reply_;
    bool running_ = false;
    bool cancelled_ = false;

    QString response_etag_;
    QMap<QString, QString> current_bundled_shas_;
    QMap<QString, UpdatedBaseRecord> next_files_;
    std::vector<DownloadItem> queue_;
    std::size_t download_index_ = 0;
    QStringList folders_to_delete_;
    XorpadUpdateResult result_;
};

}  // namespace wq::gui
