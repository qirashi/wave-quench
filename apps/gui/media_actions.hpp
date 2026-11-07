#pragma once

#include <wwiser/node.hpp>
#include <wwiser/package.hpp>

#include <QString>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

class QWidget;

// What can be done with .wem, banks and packages from any view: the file
// dialogs, the work and its report in the log.

namespace wwgui {

class Session;

namespace media_actions {

// Every copy of the .wem, or only those of one language in packages.
void replace(QWidget* parent, Session& session, std::int64_t id, std::optional<std::uint32_t> language = {});
void replace_with(QWidget* parent, Session& session, std::int64_t id, const QString& file,
                  std::optional<std::uint32_t> language = {});
void revert(Session& session, std::int64_t id);

// The whole copy if one is loaded, else the start a bank keeps.
void extract(QWidget* parent, Session& session, std::int64_t id);
void extract_all(QWidget* parent, Session& session, std::span<const std::int64_t> ids, const QString& name);

// The .wem of banks, each bank into a folder of its own.
void extract_banks(QWidget* parent, Session& session, std::span<const wwiser::Root* const> banks);
void dump_xml(QWidget* parent, Session& session, std::span<const wwiser::Root* const> banks);

void extract_package(QWidget* parent, Session& session, std::size_t package);
void extract_entries(QWidget* parent, Session& session, std::size_t package,
                     std::span<const wwiser::PackageEntry> entries);

}  // namespace media_actions
}  // namespace wwgui
