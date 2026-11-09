#pragma once

#include "core/workspace.h"

#include <wwiser/log.h>

#include <QFutureWatcher>
#include <QObject>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <unordered_set>
#include <vector>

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
    // Some of the files (wwtools::Workspace::close); an error as text.
    std::optional<QString> close(std::span<const wwtools::FileRef> files);
    // The names of the open banks again, with the name bases that are on now.
    void reload_names();
    // What a name base can name in the open banks (wwtools::hashed_ids).
    const std::unordered_set<std::uint32_t>& hashed_ids() const noexcept { return hashed_ids_; }

    // Edits. Errors are returned as text and logged.
    // New .wem, already encoded (audio/batch_replace.h), for every copy of
    // each or only those of one language in packages; `copies` gets the
    // number of copies of each. After an error the ones before it stay.
    std::optional<QString> replace_media(std::vector<wwtools::MediaReplacement> replacements,
                                         std::vector<std::size_t>* copies = nullptr);
    std::optional<QString> set_field(wwiser::Field& field, wwiser::FieldValue value);
    // Structure edits (core/variants.h). The bank is parsed again: the views
    // are built anew (files_changed), then `focus` names the object to show.
    // The objects passed are stale after the call.
    std::optional<QString> add_variant(const wwiser::Object& container, const wwiser::Object& like,
                                       wwtools::MediaReplacement wem,
                                       const wwtools::Workspace::VariantOptions& options);
    // `dropped` gets the references of other objects removed with it.
    std::optional<QString> remove_variant(const wwiser::Object& container, const wwiser::Object& sound,
                                          bool drop_references,
                                          std::vector<wwtools::DroppedReference>* dropped = nullptr);
    void revert(std::size_t change);
    void revert_media(std::int64_t id);
    wwtools::SaveReport save(const wwtools::SaveOptions& options);

    void log(wwiser::LogLevel level, const QString& message);

signals:
    void busy_changed(bool busy);
    void files_changed();    // files were added, closed or parsed again: rebuild the views
    void focus(std::int64_t object);  // after a structure edit: the object to show
    void content_changed();  // an edit, a revert or a save: refresh them
    void message(wwiser::LogLevel level, const QString& text);

private:
    void start_load(QStringList paths);
    void start_job(std::vector<wwtools::InputFile> inputs);
    void finish_load();
    void start_queued();
    wwiser::Logger thread_logger();
    bool refuse_while_busy();
    // `edit` returns the id of the object to show after it.
    template <class Edit>
    std::optional<QString> edit_structure(Edit edit);

    wwtools::Workspace workspace_;
    std::shared_ptr<const wwiser::NameDb> name_db_;
    bool name_db_loaded_ = false;
    QStringList queued_;
    bool names_queued_ = false;
    std::unordered_set<std::uint32_t> hashed_ids_;
    std::unique_ptr<QFutureWatcher<std::shared_ptr<LoadJob>>> watcher_;
};

}  // namespace wwgui
