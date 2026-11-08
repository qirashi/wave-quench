#pragma once

#include "audio/sound_format.hpp"

#include <QString>
#include <QWidget>

#include <optional>

class QComboBox;
class QDoubleSpinBox;
class QFormLayout;

// The format a sound is written in and its options: bits for WAV and FLAC,
// quality for Ogg Vorbis, the sample rate and the channels. Remembered in
// the settings under its own key.

namespace wwgui {

class EncodeSettingsWidget : public QWidget {
public:
    // With `allow_wem` the first format is the .wem as it is.
    EncodeSettingsWidget(bool allow_wem, const QString& key, QWidget* parent);

    // None for the .wem as it is.
    std::optional<wwtools::audio::EncodeSettings> settings() const;
    void save() const;

private:
    void restore();
    void format_changed();
    void fill_bits(int keep);

    QString key_;
    QFormLayout* layout_ = nullptr;
    QComboBox* format_ = nullptr;
    QComboBox* bits_ = nullptr;
    QDoubleSpinBox* quality_ = nullptr;
    QComboBox* rate_ = nullptr;
    QComboBox* channels_ = nullptr;
};

}  // namespace wwgui
