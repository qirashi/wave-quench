#pragma once

#include "name_base_store.h"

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

struct RemoteNameBase {
    QString name;
    QString sha;
    QUrl download_url;
    qint64 size = 0;
};

struct NameBaseUpdateResult {
    bool ok = false;
    bool cancelled = false;
    QString error;
    QStringList updated;
    QStringList added;
    QStringList removed;
    QStringList skipped_newer;
    QStringList failed_files;
};

enum class DownloadedBaseStatus {
    Valid,
    NewerVersion,
    InvalidContent,
    ShaMismatch,
};

bool is_safe_wqn_filename(const QString& name);
bool is_allowed_update_url(const QUrl& url);
std::optional<std::vector<RemoteNameBase>> parse_github_contents_json(const QByteArray& json, QString& error);
DownloadedBaseStatus validate_downloaded_base(const QByteArray& data, const QString& filename,
                                              const QString& expected_sha, int* found_version = nullptr);

class NameBaseUpdater final : public QObject {
    Q_OBJECT

public:
    explicit NameBaseUpdater(QObject* parent = nullptr);
    NameBaseUpdater(std::filesystem::path bundled_dir, std::filesystem::path updated_dir, QObject* parent = nullptr);
    ~NameBaseUpdater() override;

    bool running() const noexcept { return running_; }
    void start();
    void cancel();

signals:
    void progress(const QString& message);
    void finished(const NameBaseUpdateResult& result);

private:
    struct DownloadItem {
        RemoteNameBase remote;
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
    QStringList files_to_delete_;
    NameBaseUpdateResult result_;
};

}  // namespace wq::gui
