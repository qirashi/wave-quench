#pragma once

#include "audio/media_export.hpp"

#include <QString>

#include <cstddef>
#include <optional>

class QWidget;

// Where and how sounds are taken out of the open files: the folder, the
// format (the .wem as it is, WAV, FLAC, Ogg Vorbis) and the file names.

namespace wwgui {

// None if the dialog is closed. Remembers the choice.
std::optional<wwtools::audio::MediaExportOptions> ask_extract_options(QWidget* parent, const QString& title,
                                                                      std::size_t count);

}  // namespace wwgui
