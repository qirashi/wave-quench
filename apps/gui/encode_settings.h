#pragma once

#include "audio/sound_format.h"

#include <QString>
#include <QWidget>

#include <optional>

class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QSpinBox;

// The format a sound is written in and its options: bits for WAV and FLAC,
// quality for Ogg Vorbis and a new .wem, the bitrate of MP3, the sample rate
// and the channels. Remembered in the settings under its own key.

namespace wq::gui {

class EncodeSettingsWidget : public QWidget {
public:
    // With `allow_wem` the first format is the .wem as it is (extracting);
    // without it a new .wem is one of the formats (converting).
    EncodeSettingsWidget(bool allow_wem, const QString& key, QWidget* parent);

    // None for the .wem as it is.
    std::optional<wq::audio::EncodeSettings> settings() const;
    void save() const;

private:
    void restore();
    void format_changed();
    void fill_bits(int keep);
    void fill_rates(int keep);
    int format() const;

    QString key_;
    QFormLayout* layout_ = nullptr;
    QComboBox* format_ = nullptr;
    QComboBox* bits_ = nullptr;
    QDoubleSpinBox* quality_ = nullptr;
    QSpinBox* wem_quality_ = nullptr;
    QComboBox* mp3_ = nullptr;
    QComboBox* rate_ = nullptr;
    QComboBox* channels_ = nullptr;
};

}  // namespace wq::gui
