#pragma once

#include "core/workspace.h"

#include <wwiser/node.h>
#include <wwiser/package.h>

#include <QString>
#include <QStringList>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

class QWidget;

// What can be done with .wem, banks and packages from any view: the file
// dialogs, the work and its report in the log.

namespace wq::gui {

class Session;

namespace media_actions {

// The copies the sound is replaced in where it is shown: in the language of
// that bank if it has one, else in the voice language (wq::ReplaceScope).
wq::ReplaceScope shown_in(const Session& session, const wwiser::Root* bank);
// " · language ru": the languages of the copies `scope` takes; empty if they
// are all SFX.
QString language_note(const Session& session, std::int64_t id, const wq::ReplaceScope& scope);

// The copies of the .wem `scope` takes; the file dialog names their language.
void replace(QWidget* parent, Session& session, std::int64_t id, const wq::ReplaceScope& scope = {});
void replace_with(QWidget* parent, Session& session, std::int64_t id, const QString& file,
                  const wq::ReplaceScope& scope = {});
// A sound for each .wem (several .wem may take the same file), encoded in
// the background; failures go to the log, the first one is shown.
struct FileForWem {
    std::int64_t id = 0;
    QString file;
};
void replace_each(QWidget* parent, Session& session, std::span<const FileForWem> replacements, const QString& title,
                  const wq::ReplaceScope& scope = {});
// Sounds of a folder in place of the .wem they name (core/replace_matching.h),
// after a report of what replaces what; encoded in the background.
void replace_from_folder(QWidget* parent, Session& session);
void revert(Session& session, std::int64_t id);

// Sounds chosen in a file dialog (several at once), or nothing.
QStringList choose_sounds(QWidget* parent, const QString& title);
// The sounds encoded like `like` (a .wem is taken as it is), in the
// background under the progress window: one MediaReplacement per file, with
// the id of `like`. Nothing if stopped or none could be encoded; failures
// are logged and the first one shown.
std::vector<wq::MediaReplacement> encode_like(QWidget* parent, Session& session, std::int64_t like,
                                              const QStringList& files, const QString& title,
                                              const wq::ReplaceScope& scope);

// The whole copy if one is loaded, else the start a bank keeps.
void extract(QWidget* parent, Session& session, std::int64_t id);
void extract(QWidget* parent, Session& session, const wq::MediaLocation& copy);

// Sounds into a folder, as .wem or in a usual format (the extraction
// dialog), with the progress and a report in the log.
void extract_all(QWidget* parent, Session& session, std::span<const std::int64_t> ids, const QString& name);
// Each bank into a folder of its own.
void extract_banks(QWidget* parent, Session& session, std::span<const wwiser::Root* const> banks);
// All banks, then what packages and loose .wem have besides.
void extract_everything(QWidget* parent, Session& session);
void export_xorpad(QWidget* parent, Session& session);
void dump_xml(QWidget* parent, Session& session, std::span<const wwiser::Root* const> banks);

void extract_package(QWidget* parent, Session& session, std::size_t package);
void extract_entries(QWidget* parent, Session& session, std::size_t package,
                     std::span<const wwiser::PackageEntry> entries);

}  // namespace media_actions
}  // namespace wq::gui
