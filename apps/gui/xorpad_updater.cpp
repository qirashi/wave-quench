#include "xorpad_updater.h"

#include "gui_text.h"
#include "name_base_updater.h"
#include "qt_text.h"
#include "version.h"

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

namespace wq::gui {
namespace {

constexpr int kTransferTimeoutMs = 15000;
constexpr qint64 kMaxXorpadSizeBytes = 65536;
constexpr qint64 kMaxTreeResponseBytes = 4 * 1024 * 1024;
constexpr int kGitShaHexLength = 40;

const QString kXorpadFileName = QStringLiteral("xorpad.bin");
const QString kTreeUrl =
    QStringLiteral("https://api.github.com/repos/qirashi/wave-quench/git/trees/main:data/xorpads?recursive=1");
const QByteArray kRawPrefix =
    QByteArrayLiteral("https://raw.githubusercontent.com/qirashi/wave-quench/main/data/xorpads/");
const QByteArray kRawSuffix = QByteArrayLiteral("/xorpad.bin");

bool is_hex_sha(const QString& sha) {
    if (sha.size() != kGitShaHexLength) {
        return false;
    }
    return std::all_of(sha.cbegin(), sha.cend(), [](QChar ch) {
        return (ch >= QLatin1Char('0') && ch <= QLatin1Char('9')) ||
               (ch >= QLatin1Char('a') && ch <= QLatin1Char('f')) || (ch >= QLatin1Char('A') && ch <= QLatin1Char('F'));
    });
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

std::map<QString, std::pair<QString, std::filesystem::path>> scan_folder_xorpads(const std::filesystem::path& folder) {
    std::map<QString, std::pair<QString, std::filesystem::path>> found;
    if (folder.empty()) {
        return found;
    }
    const QDir root(qs(folder));
    if (!root.exists()) {
        return found;
    }
    const auto dirs = root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::IgnoreCase);
    for (const QFileInfo& dir : dirs) {
        const QString name = dir.fileName();
        if (!is_safe_xorpad_name(name)) {
            continue;
        }
        const QFileInfo key(QDir(dir.absoluteFilePath()).filePath(kXorpadFileName));
        if (!key.isFile() || !key.isReadable() || key.size() <= 0) {
            continue;
        }
        found.emplace(name.toLower(), std::pair{name, to_path(key.absoluteFilePath())});
    }
    return found;
}

bool can_use_cached_etag(const XorpadUpdateState& state, const QMap<QString, QString>& current_bundled_shas,
                         const std::filesystem::path& updated_dir) {
    if (state.etag.isEmpty() || state.bundled_shas != current_bundled_shas) {
        return false;
    }
    const auto disk_files = scan_folder_xorpads(updated_dir);
    std::set<QString> tracked_lower;
    for (auto it = state.files.cbegin(); it != state.files.cend(); ++it) {
        const QString full_path = QDir(QDir(qs(updated_dir)).filePath(it.key())).filePath(kXorpadFileName);
        if (!QFileInfo::exists(full_path) || file_raw_git_blob_sha1(to_path(full_path)) != it.value().sha) {
            return false;
        }
        tracked_lower.insert(it.key().toLower());
    }
    for (const auto& [low, _] : disk_files) {
        if (!tracked_lower.contains(low)) {
            return false;
        }
    }
    return true;
}

}  // namespace

std::optional<std::vector<RemoteXorpad>> parse_github_xorpads_tree_json(const QByteArray& json, QString& error) {
    QJsonParseError parse_error;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &parse_error);
    if (parse_error.error != QJsonParseError::NoError) {
        error = parse_error.errorString();
        return std::nullopt;
    }
    if (!doc.isObject()) {
        error = QStringLiteral("unexpected GitHub API response format");
        return std::nullopt;
    }
    const QJsonObject root = doc.object();
    if (root.value(QStringLiteral("truncated")).toBool()) {
        error = QStringLiteral("GitHub tree response is truncated");
        return std::nullopt;
    }
    const QJsonValue tree_value = root.value(QStringLiteral("tree"));
    if (!tree_value.isArray()) {
        error = QStringLiteral("unexpected GitHub API response format");
        return std::nullopt;
    }

    std::vector<RemoteXorpad> items;
    std::set<QString> seen_lower;
    for (const QJsonValue& value : tree_value.toArray()) {
        if (!value.isObject()) {
            continue;
        }
        const QJsonObject obj = value.toObject();
        if (obj.value(QStringLiteral("type")).toString() != QLatin1StringView("blob")) {
            continue;
        }
        const QString path = obj.value(QStringLiteral("path")).toString();
        const QStringList parts = path.split(QLatin1Char('/'));
        if (parts.size() != 2 || parts.at(1) != kXorpadFileName) {
            continue;
        }
        const QString folder_name = parts.at(0);
        if (!is_safe_xorpad_name(folder_name)) {
            continue;
        }
        const QString low = folder_name.toLower();
        if (seen_lower.contains(low)) {
            continue;
        }
        const QString sha = obj.value(QStringLiteral("sha")).toString().toLower();
        if (!is_hex_sha(sha)) {
            continue;
        }
        const qint64 size = obj.value(QStringLiteral("size")).toInteger(-1);
        if (size <= 0 || size > kMaxXorpadSizeBytes) {
            continue;
        }
        const QUrl download_url =
            QUrl::fromEncoded(kRawPrefix + QUrl::toPercentEncoding(folder_name) + kRawSuffix, QUrl::StrictMode);
        if (!is_allowed_update_url(download_url)) {
            continue;
        }
        seen_lower.insert(low);
        items.push_back({folder_name, sha, download_url, size});
    }
    return items;
}

DownloadedXorpadStatus validate_downloaded_xorpad(const QByteArray& data, const QString& expected_sha) {
    if (data.isEmpty() || data.size() > kMaxXorpadSizeBytes) {
        return DownloadedXorpadStatus::InvalidContent;
    }
    const QString wanted = expected_sha.toLower();
    if (wanted.isEmpty() || git_blob_sha1(data) != wanted) {
        return DownloadedXorpadStatus::ShaMismatch;
    }
    return DownloadedXorpadStatus::Valid;
}

XorpadUpdater::XorpadUpdater(QObject* parent)
    : XorpadUpdater(to_path(bundled_xorpads_folder()), to_path(updated_xorpads_folder()), parent) {}

XorpadUpdater::XorpadUpdater(std::filesystem::path bundled_dir, std::filesystem::path updated_dir, QObject* parent)
    : QObject(parent), bundled_dir_(std::move(bundled_dir)), updated_dir_(std::move(updated_dir)) {
    enable_system_proxy_once();
}

XorpadUpdater::~XorpadUpdater() {
    abort_active_reply();
}

void XorpadUpdater::abort_active_reply() {
    if (active_reply_) {
        QNetworkReply* reply = active_reply_;
        active_reply_ = nullptr;
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
}

void XorpadUpdater::start() {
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
    folders_to_delete_.clear();
    result_ = {};

    for (const auto& [_, item] : scan_folder_xorpads(bundled_dir_)) {
        const QString sha = file_raw_git_blob_sha1(item.second);
        if (!sha.isEmpty()) {
            current_bundled_shas_.insert(item.first, sha);
        }
    }

    const XorpadUpdateState state = read_xorpad_update_state(updated_dir_);
    next_files_ = state.files;

    QNetworkRequest request = make_request(QUrl(kTreeUrl));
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

void XorpadUpdater::cancel() {
    if (!running_) {
        return;
    }
    cancelled_ = true;
    running_ = false;
    abort_active_reply();
    XorpadUpdateResult res;
    res.cancelled = true;
    emit finished(res);
}

void XorpadUpdater::handle_listing_finished(QNetworkReply* reply) {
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
    const QByteArray body = reply->read(kMaxTreeResponseBytes + 1);
    if (body.size() > kMaxTreeResponseBytes) {
        finish_error(QStringLiteral("response too large"));
        return;
    }

    QString parse_error;
    const auto remote_list = parse_github_xorpads_tree_json(body, parse_error);
    if (!remote_list) {
        finish_error(parse_error);
        return;
    }

    const auto bundled_map = scan_folder_xorpads(bundled_dir_);
    const auto updated_map = scan_folder_xorpads(updated_dir_);

    std::set<QString> remote_lower;
    for (const RemoteXorpad& remote : *remote_list) {
        const QString low = remote.name.toLower();
        remote_lower.insert(low);

        const auto bundled_it = bundled_map.find(low);
        const bool has_bundled = bundled_it != bundled_map.end();
        const QString bundled_raw_sha = has_bundled ? file_raw_git_blob_sha1(bundled_it->second.second) : QString();

        const auto updated_it = updated_map.find(low);
        const bool has_updated = updated_it != updated_map.end();

        if (has_bundled && bundled_raw_sha == remote.sha) {
            if (has_updated) {
                folders_to_delete_.push_back(updated_it->second.first);
            }
            const QString state_key = find_state_key_ci(next_files_, remote.name);
            if (!state_key.isEmpty()) {
                next_files_.remove(state_key);
            }
            continue;
        }

        if (has_updated && file_raw_git_blob_sha1(updated_it->second.second) == remote.sha) {
            const QString state_key = find_state_key_ci(next_files_, remote.name);
            if (!state_key.isEmpty() && next_files_.value(state_key).baseline_sha == bundled_raw_sha) {
                continue;
            }
        }

        queue_.push_back({remote, bundled_raw_sha, !has_bundled && !has_updated});
    }

    for (const auto& [low, item] : updated_map) {
        if (!remote_lower.contains(low)) {
            folders_to_delete_.push_back(item.first);
            if (!bundled_map.contains(low)) {
                result_.removed.push_back(item.first);
            }
        }
    }

    download_next();
}

void XorpadUpdater::download_next() {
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

void XorpadUpdater::handle_download_finished(QNetworkReply* reply, const DownloadItem& item) {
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

    const QByteArray data = reply->read(kMaxXorpadSizeBytes + 1);
    if (validate_downloaded_xorpad(data, item.remote.sha) != DownloadedXorpadStatus::Valid) {
        result_.failed_files.push_back(item.remote.name);
    } else {
        const QString target_folder = QDir(qs(updated_dir_)).filePath(item.remote.name);
        QSaveFile out(QDir(target_folder).filePath(kXorpadFileName));
        if (QDir().mkpath(target_folder) && out.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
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

void XorpadUpdater::finalize() {
    const QDir dir(qs(updated_dir_));
    for (const QString& name : folders_to_delete_) {
        if (!is_safe_xorpad_name(name)) {
            continue;
        }
        const QDir sub(dir.filePath(name));
        QFile::remove(sub.filePath(kXorpadFileName));
        dir.rmdir(name);
        const QString state_key = find_state_key_ci(next_files_, name);
        if (!state_key.isEmpty()) {
            next_files_.remove(state_key);
        }
    }

    XorpadUpdateState state;
    state.bundled_shas = current_bundled_shas_;
    state.files = next_files_;
    if (result_.failed_files.isEmpty()) {
        state.etag = response_etag_;
    }

    if (dir.exists() || !state.files.isEmpty() || !state.etag.isEmpty()) {
        write_xorpad_update_state(updated_dir_, state);
    }

    result_.ok = true;
    running_ = false;
    emit finished(result_);
}

void XorpadUpdater::finish_error(const QString& message) {
    result_.ok = false;
    result_.error = message;
    running_ = false;
    emit finished(result_);
}

}  // namespace wq::gui
