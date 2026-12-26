#include "name_base_updater.h"

#include "gui_text.h"
#include "name_base_store.h"
#include "qt_text.h"
#include "version.h"

#include "core/name_bases.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkProxyFactory>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>

#include <algorithm>
#include <map>
#include <set>
#include <string_view>

namespace wq::gui {
namespace {

constexpr int kTransferTimeoutMs = 15000;
constexpr qint64 kMaxBaseSizeBytes = 16 * 1024 * 1024;
constexpr int kGitShaHexLength = 40;

const QString kContentsUrl =
    QStringLiteral("https://api.github.com/repos/qirashi/wave-quench/contents/data/names?ref=main");

bool is_hex_sha(const QString& sha) {
    if (sha.size() != kGitShaHexLength) {
        return false;
    }
    return std::all_of(sha.cbegin(), sha.cend(), [](QChar ch) {
        return (ch >= QLatin1Char('0') && ch <= QLatin1Char('9')) ||
               (ch >= QLatin1Char('a') && ch <= QLatin1Char('f')) || (ch >= QLatin1Char('A') && ch <= QLatin1Char('F'));
    });
}

bool data_matches_git_sha(const QByteArray& data, const QString& expected_sha) {
    const QString wanted = expected_sha.toLower();
    if (wanted.isEmpty()) {
        return false;
    }
    if (git_blob_sha1(data) == wanted) {
        return true;
    }
    if (data.contains("\r\n")) {
        QByteArray normalized = data;
        normalized.replace("\r\n", "\n");
        return git_blob_sha1(normalized) == wanted;
    }
    return false;
}

QByteArray user_agent() {
    return QByteArrayLiteral("WaveQuench/") + QByteArrayLiteral(WAVEQUENCH_VERSION);
}

QNetworkRequest make_request(const QUrl& url) {
    QNetworkRequest request(url);
    request.setRawHeader(QByteArrayLiteral("User-Agent"), user_agent());
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(kTransferTimeoutMs);
    return request;
}

void enable_system_proxy_once() {
    static const bool done = [] {
        QNetworkProxyFactory::setUseSystemConfiguration(true);
        return true;
    }();
    Q_UNUSED(done);
}

QString filename_of(const std::filesystem::path& file) {
    return qs(wwiser::path_to_utf8(file.filename()));
}

QString find_state_key_ci(const QMap<QString, UpdatedBaseRecord>& map, const QString& name) {
    if (map.contains(name)) {
        return name;
    }
    for (auto it = map.cbegin(); it != map.cend(); ++it) {
        if (it.key().compare(name, Qt::CaseInsensitive) == 0) {
            return it.key();
        }
    }
    return {};
}

bool can_use_cached_etag(const NameBaseUpdateState& state, const QMap<QString, QString>& current_bundled_shas,
                         const std::filesystem::path& updated_dir) {
    if (state.etag.isEmpty() || state.bundled_shas != current_bundled_shas) {
        return false;
    }
    const auto disk_files = wq::find_name_bases(updated_dir);
    std::set<QString> tracked_lower;
    for (auto it = state.files.cbegin(); it != state.files.cend(); ++it) {
        const QString full_path = QDir(qs(updated_dir)).filePath(it.key());
        if (!QFileInfo::exists(full_path) || !file_matches_git_sha(to_path(full_path), it.value().sha)) {
            return false;
        }
        tracked_lower.insert(it.key().toLower());
    }
    for (const auto& file : disk_files) {
        if (!tracked_lower.contains(filename_of(file).toLower())) {
            return false;
        }
    }
    return true;
}

}  // namespace

bool is_safe_wqn_filename(const QString& name) {
    if (name.isEmpty() || name.startsWith(QLatin1Char('.'))) {
        return false;
    }
    if (!name.endsWith(QStringLiteral(".wqn"), Qt::CaseInsensitive)) {
        return false;
    }
    if (name.contains(QLatin1Char('/')) || name.contains(QLatin1Char('\\')) || name.contains(QStringLiteral(".."))) {
        return false;
    }
    return QFileInfo(name).fileName() == name;
}

bool is_allowed_update_url(const QUrl& url) {
    if (!url.isValid() || url.scheme().compare(QStringLiteral("https"), Qt::CaseInsensitive) != 0) {
        return false;
    }
    const QString host = url.host().toLower();
    return host == QLatin1StringView("api.github.com") || host == QLatin1StringView("raw.githubusercontent.com") ||
           host == QLatin1StringView("github.com") || host == QLatin1StringView("objects.githubusercontent.com");
}

std::optional<std::vector<RemoteNameBase>> parse_github_contents_json(const QByteArray& json, QString& error) {
    QJsonParseError parse_error;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &parse_error);
    if (parse_error.error != QJsonParseError::NoError) {
        error = parse_error.errorString();
        return std::nullopt;
    }
    if (!doc.isArray()) {
        error = QStringLiteral("unexpected GitHub API response format");
        return std::nullopt;
    }
    std::vector<RemoteNameBase> items;
    const QJsonArray array = doc.array();
    for (const QJsonValue& value : array) {
        if (!value.isObject()) {
            continue;
        }
        const QJsonObject obj = value.toObject();
        if (obj.value(QStringLiteral("type")).toString() != QLatin1StringView("file")) {
            continue;
        }
        const QString name = obj.value(QStringLiteral("name")).toString();
        if (!is_safe_wqn_filename(name)) {
            continue;
        }
        const QString sha = obj.value(QStringLiteral("sha")).toString().toLower();
        if (!is_hex_sha(sha)) {
            continue;
        }
        const qint64 size = obj.value(QStringLiteral("size")).toInteger(-1);
        if (size < 0 || size > kMaxBaseSizeBytes) {
            continue;
        }
        const QUrl download_url(obj.value(QStringLiteral("download_url")).toString());
        if (!is_allowed_update_url(download_url)) {
            continue;
        }
        items.push_back({name, sha, download_url, size});
    }
    return items;
}

DownloadedBaseStatus validate_downloaded_base(const QByteArray& data, const QString& filename,
                                              const QString& expected_sha, int* found_version) {
    if (data.isEmpty() || data.size() > kMaxBaseSizeBytes) {
        return DownloadedBaseStatus::InvalidContent;
    }
    if (!data_matches_git_sha(data, expected_sha)) {
        return DownloadedBaseStatus::ShaMismatch;
    }
    try {
        const auto parsed = wq::read_name_base_text(
            std::string_view(data.constData(), static_cast<std::size_t>(data.size())), to_path(filename));
        if (parsed.version && *parsed.version > wq::kSupportedNameBaseVersion) {
            if (found_version) {
                *found_version = *parsed.version;
            }
            return DownloadedBaseStatus::NewerVersion;
        }
        if (parsed.names.empty()) {
            return DownloadedBaseStatus::InvalidContent;
        }
        return DownloadedBaseStatus::Valid;
    } catch (...) {
        return DownloadedBaseStatus::InvalidContent;
    }
}

NameBaseUpdater::NameBaseUpdater(QObject* parent)
    : NameBaseUpdater(to_path(bundled_bases_folder()), to_path(updated_bases_folder()), parent) {}

NameBaseUpdater::NameBaseUpdater(std::filesystem::path bundled_dir, std::filesystem::path updated_dir, QObject* parent)
    : QObject(parent), bundled_dir_(std::move(bundled_dir)), updated_dir_(std::move(updated_dir)) {
    enable_system_proxy_once();
}

NameBaseUpdater::~NameBaseUpdater() {
    abort_active_reply();
}

void NameBaseUpdater::abort_active_reply() {
    if (active_reply_) {
        QNetworkReply* reply = active_reply_;
        active_reply_ = nullptr;
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
}

void NameBaseUpdater::start() {
    if (running_) {
        return;
    }
    running_ = true;
    cancelled_ = false;
    response_etag_.clear();
    current_bundled_shas_.clear();
    next_files_.clear();
    queue_.clear();
    download_index_ = 0;
    files_to_delete_.clear();
    result_ = {};

    for (const auto& file : wq::find_name_bases(bundled_dir_)) {
        const QString name = filename_of(file);
        const QString sha = file_raw_git_blob_sha1(file);
        if (!sha.isEmpty()) {
            current_bundled_shas_.insert(name, sha);
        }
    }

    const NameBaseUpdateState state = read_update_state(updated_dir_);
    next_files_ = state.files;

    const QUrl url(kContentsUrl);
    QNetworkRequest request = make_request(url);
    request.setRawHeader(QByteArrayLiteral("Accept"), QByteArrayLiteral("application/vnd.github+json"));
    request.setRawHeader(QByteArrayLiteral("X-GitHub-Api-Version"), QByteArrayLiteral("2022-11-28"));
    if (can_use_cached_etag(state, current_bundled_shas_, updated_dir_)) {
        request.setRawHeader(QByteArrayLiteral("If-None-Match"), state.etag.toUtf8());
    }

    emit progress(tx(Text::NameBasesCheckingUpdates));
    QNetworkReply* reply = manager_.get(request);
    active_reply_ = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply] { handle_listing_finished(reply); });
}

void NameBaseUpdater::cancel() {
    if (!running_) {
        return;
    }
    cancelled_ = true;
    running_ = false;
    abort_active_reply();
    NameBaseUpdateResult res;
    res.cancelled = true;
    emit finished(res);
}

void NameBaseUpdater::handle_listing_finished(QNetworkReply* reply) {
    active_reply_ = nullptr;
    reply->deleteLater();
    if (cancelled_ || !running_) {
        return;
    }

    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 304) {
        result_.ok = true;
        running_ = false;
        emit finished(result_);
        return;
    }

    if (reply->error() != QNetworkReply::NoError) {
        const QByteArray remaining = reply->rawHeader(QByteArrayLiteral("X-RateLimit-Remaining"));
        if (status == 403 && remaining == QByteArrayLiteral("0")) {
            finish_error(tx(Text::NameBasesUpdateRateLimit));
            return;
        }
        finish_error(reply->errorString());
        return;
    }

    if (!is_allowed_update_url(reply->url())) {
        finish_error(QStringLiteral("blocked redirect URL"));
        return;
    }

    if (status != 200) {
        finish_error(QStringLiteral("HTTP %1").arg(status));
        return;
    }

    response_etag_ = QString::fromUtf8(reply->rawHeader(QByteArrayLiteral("ETag")));
    const QByteArray body = reply->read(kMaxBaseSizeBytes + 1);
    if (body.size() > kMaxBaseSizeBytes) {
        finish_error(QStringLiteral("response too large"));
        return;
    }

    QString parse_error;
    const auto remote_list = parse_github_contents_json(body, parse_error);
    if (!remote_list) {
        finish_error(parse_error);
        return;
    }

    std::map<QString, std::filesystem::path> bundled_map;
    for (const auto& file : wq::find_name_bases(bundled_dir_)) {
        bundled_map[filename_of(file).toLower()] = file;
    }
    std::map<QString, std::filesystem::path> updated_map;
    for (const auto& file : wq::find_name_bases(updated_dir_)) {
        updated_map[filename_of(file).toLower()] = file;
    }

    std::set<QString> remote_lower;
    for (const RemoteNameBase& remote : *remote_list) {
        const QString low = remote.name.toLower();
        remote_lower.insert(low);

        const auto bundled_it = bundled_map.find(low);
        const bool has_bundled = bundled_it != bundled_map.end();
        const QString bundled_raw_sha = has_bundled ? file_raw_git_blob_sha1(bundled_it->second) : QString();

        const auto updated_it = updated_map.find(low);
        const bool has_updated = updated_it != updated_map.end();

        if (has_bundled && file_matches_git_sha(bundled_it->second, remote.sha)) {
            if (has_updated) {
                files_to_delete_.push_back(filename_of(updated_it->second));
            }
            const QString state_key = find_state_key_ci(next_files_, remote.name);
            if (!state_key.isEmpty()) {
                next_files_.remove(state_key);
            }
            continue;
        }

        if (has_updated && file_matches_git_sha(updated_it->second, remote.sha)) {
            const QString state_key = find_state_key_ci(next_files_, remote.name);
            if (!state_key.isEmpty() && next_files_.value(state_key).baseline_sha == bundled_raw_sha) {
                continue;
            }
        }

        queue_.push_back({remote, bundled_raw_sha, !has_bundled && !has_updated});
    }

    for (const auto& [low, path] : updated_map) {
        if (!remote_lower.contains(low)) {
            const QString name = filename_of(path);
            files_to_delete_.push_back(name);
            if (!bundled_map.contains(low)) {
                result_.removed.push_back(name);
            }
        }
    }

    download_next();
}

void NameBaseUpdater::download_next() {
    if (cancelled_ || !running_) {
        return;
    }
    if (download_index_ >= queue_.size()) {
        finalize();
        return;
    }

    const DownloadItem item = queue_[download_index_];
    emit progress(tx(Text::NameBasesDownloading).arg(item.remote.name).arg(download_index_ + 1).arg(queue_.size()));

    if (!is_allowed_update_url(item.remote.download_url)) {
        result_.failed_files.push_back(item.remote.name);
        ++download_index_;
        download_next();
        return;
    }

    QNetworkRequest request = make_request(item.remote.download_url);
    QNetworkReply* reply = manager_.get(request);
    active_reply_ = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, item] { handle_download_finished(reply, item); });
}

void NameBaseUpdater::handle_download_finished(QNetworkReply* reply, const DownloadItem& item) {
    active_reply_ = nullptr;
    reply->deleteLater();
    if (cancelled_ || !running_) {
        return;
    }

    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (reply->error() != QNetworkReply::NoError || status != 200 || !is_allowed_update_url(reply->url())) {
        result_.failed_files.push_back(item.remote.name);
        ++download_index_;
        download_next();
        return;
    }

    const QByteArray data = reply->read(kMaxBaseSizeBytes + 1);
    const DownloadedBaseStatus validation = validate_downloaded_base(data, item.remote.name, item.remote.sha);
    if (validation == DownloadedBaseStatus::NewerVersion) {
        result_.skipped_newer.push_back(item.remote.name);
    } else if (validation != DownloadedBaseStatus::Valid) {
        result_.failed_files.push_back(item.remote.name);
    } else {
        const QString folder = qs(updated_dir_);
        QSaveFile out(QDir(folder).filePath(item.remote.name));
        if (QDir().mkpath(folder) && out.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
            out.write(data) == data.size() && out.commit()) {
            const QString old_key = find_state_key_ci(next_files_, item.remote.name);
            if (!old_key.isEmpty() && old_key != item.remote.name) {
                next_files_.remove(old_key);
            }
            next_files_.insert(item.remote.name, {item.remote.sha, item.bundled_raw_sha});
            if (item.is_new) {
                result_.added.push_back(item.remote.name);
            } else {
                result_.updated.push_back(item.remote.name);
            }
        } else {
            result_.failed_files.push_back(item.remote.name);
        }
    }

    ++download_index_;
    download_next();
}

void NameBaseUpdater::finalize() {
    const QDir dir(qs(updated_dir_));
    for (const QString& name : files_to_delete_) {
        if (!is_safe_wqn_filename(name)) {
            continue;
        }
        QFile::remove(dir.filePath(name));
        const QString state_key = find_state_key_ci(next_files_, name);
        if (!state_key.isEmpty()) {
            next_files_.remove(state_key);
        }
    }

    NameBaseUpdateState state;
    state.bundled_shas = current_bundled_shas_;
    state.files = next_files_;
    if (result_.failed_files.isEmpty() && result_.skipped_newer.isEmpty()) {
        state.etag = response_etag_;
    }

    if (dir.exists() || !state.files.isEmpty() || !state.etag.isEmpty()) {
        write_update_state(updated_dir_, state);
    }

    result_.ok = true;
    running_ = false;
    emit finished(result_);
}

void NameBaseUpdater::finish_error(const QString& message) {
    result_.ok = false;
    result_.error = message;
    running_ = false;
    emit finished(result_);
}

}  // namespace wq::gui
