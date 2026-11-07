#pragma once

#include "core/workspace.hpp"

#include <wwiser/log.hpp>

#include <QFutureWatcher>
#include <QObject>
#include <QString>
#include <QStringList>

#include <filesystem>
#include <memory>
#include <optional>

// The workspace of the window. Files are read and names loaded on a worker
// thread; edits are refused meanwhile, as the worker reads the open banks.

namespace wwgui {

struct LoadJob;

class Session final : public QObject {
    Q_OBJECT

public:
    explicit Session(QObject* parent = nullptr);
    ~Session() override;

    const wwtools::Workspace& workspace() const noexcept { return workspace_; }
    bool busy() const noexcept { return watcher_ != nullptr; }

    // Files and folders; queued while a load is running.
    void open(const QStringList& paths);
    void close_all();

    // Edits. Errors are returned as text and logged.
    // Every copy of the .wem, or only those of one language in packages. A
    // sound that isn't a .wem is encoded like the original.
    std::optional<QString> replace_media(std::int64_t id, const QString& wem_file,
                                         std::optional<std::uint32_t> language = std::nullopt);
    std::optional<QString> set_field(wwiser::Field& field, wwiser::FieldValue value);
    void revert(std::size_t change);
    void revert_media(std::int64_t id);
    wwtools::SaveReport save(const wwtools::SaveOptions& options);

    void log(wwiser::LogLevel level, const QString& message);

signals:
    void busy_changed(bool busy);
    void files_changed();    // files were added or closed: rebuild the views
    void content_changed();  // an edit, a revert or a save: refresh them
    void message(wwiser::LogLevel level, const QString& text);

private:
    void start_load(QStringList paths);
    void finish_load();
    wwiser::Logger thread_logger();
    bool refuse_while_busy();

    wwtools::Workspace workspace_;
    std::shared_ptr<const wwiser::NameDb> name_db_;
    bool name_db_loaded_ = false;
    QStringList queued_;
    std::unique_ptr<QFutureWatcher<std::shared_ptr<LoadJob>>> watcher_;
};

}  // namespace wwgui
