#include "encode_settings.h"

#include "application.h"
#include "gui_text.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QSettings>

namespace wwgui {
namespace {

using wwtools::audio::SoundFormat;

constexpr int kWem = -1;  // the format combo's data for the .wem as it is

int format_code(SoundFormat format) {
    return static_cast<int>(format);
}

void select_data(QComboBox* combo, int value) {
    const int index = combo->findData(value);
    if (index >= 0) {
        combo->setCurrentIndex(index);
    }
}

}  // namespace

EncodeSettingsWidget::EncodeSettingsWidget(bool allow_wem, const QString& key, QWidget* parent)
    : QWidget(parent), key_(key) {
    format_ = new QComboBox(this);
    if (allow_wem) {
        format_->addItem(tx(Text::EncodeWEMAsItIsNotRe), kWem);
    }
    format_->addItem(tx(Text::EncodeWAV), format_code(SoundFormat::Wav));
    format_->addItem(tx(Text::EncodeFLACLosslessHalfTheSizeOf), format_code(SoundFormat::Flac));
    format_->addItem(tx(Text::EncodeOggVorbisLossy), format_code(SoundFormat::Ogg));

    bits_ = new QComboBox(this);

    quality_ = new QDoubleSpinBox(this);
    quality_->setRange(-1.0, 10.0);
    quality_->setSingleStep(0.5);
    quality_->setDecimals(1);
    quality_->setValue(6.0);
    quality_->setToolTip(tx(Text::EncodeAsInOggencFrom1Smallest));

    rate_ = new QComboBox(this);
    rate_->addItem(tx(Text::EncodeAsTheSource), 0);
    for (const int rate : {22050, 24000, 32000, 44100, 48000, 96000}) {
        rate_->addItem(tx(Text::CommonHz).arg(rate), rate);
    }

    channels_ = new QComboBox(this);
    channels_->addItem(tx(Text::EncodeAsTheSource), 0);
    channels_->addItem(tx(Text::EncodeMono), 1);
    channels_->addItem(tx(Text::EncodeStereo), 2);

    layout_ = new QFormLayout(this);
    layout_->setContentsMargins(0, 0, 0, 0);
    layout_->addRow(tx(Text::EncodeFormat), format_);
    layout_->addRow(tx(Text::EncodeBitDepth), bits_);
    layout_->addRow(tx(Text::EncodeQuality), quality_);
    layout_->addRow(tx(Text::EncodeSampleRate), rate_);
    layout_->addRow(tx(Text::EncodeChannels), channels_);

    restore();
    connect(format_, &QComboBox::currentIndexChanged, this, [this] { format_changed(); });
}

std::optional<wwtools::audio::EncodeSettings> EncodeSettingsWidget::settings() const {
    const int format = format_->currentData().toInt();
    if (format == kWem) {
        return std::nullopt;
    }
    wwtools::audio::EncodeSettings settings;
    settings.format = static_cast<SoundFormat>(format);
    settings.bits = bits_->currentData().toInt();
    settings.quality = static_cast<float>(quality_->value());
    settings.sample_rate = rate_->currentData().toInt();
    settings.channels = channels_->currentData().toInt();
    return settings;
}

void EncodeSettingsWidget::save() const {
    QSettings& store = wwgui::settings();
    store.setValue(key_ + QStringLiteral("/format"), format_->currentData());
    store.setValue(key_ + QStringLiteral("/bits"), bits_->currentData());
    store.setValue(key_ + QStringLiteral("/quality"), quality_->value());
    store.setValue(key_ + QStringLiteral("/rate"), rate_->currentData());
    store.setValue(key_ + QStringLiteral("/channels"), channels_->currentData());
}

void EncodeSettingsWidget::restore() {
    const QSettings& store = wwgui::settings();
    select_data(format_, store.value(key_ + QStringLiteral("/format"), format_->itemData(0)).toInt());
    fill_bits(store.value(key_ + QStringLiteral("/bits"), 16).toInt());
    quality_->setValue(store.value(key_ + QStringLiteral("/quality"), 6.0).toDouble());
    select_data(rate_, store.value(key_ + QStringLiteral("/rate"), 0).toInt());
    select_data(channels_, store.value(key_ + QStringLiteral("/channels"), 0).toInt());
    format_changed();
}

void EncodeSettingsWidget::format_changed() {
    const int format = format_->currentData().toInt();
    const bool encoded = format != kWem;
    const bool ogg = format == format_code(SoundFormat::Ogg);
    fill_bits(bits_->currentData().toInt());
    layout_->setRowVisible(bits_, encoded && !ogg);
    layout_->setRowVisible(quality_, ogg);
    layout_->setRowVisible(rate_, encoded);
    layout_->setRowVisible(channels_, encoded);
}

// The bits the format has, keeping the chosen ones if it has them.
void EncodeSettingsWidget::fill_bits(int keep) {
    const bool wav = format_->currentData().toInt() == format_code(SoundFormat::Wav);
    const QSignalBlocker blocker(bits_);
    bits_->clear();
    bits_->addItem(tx(Text::Encode16Bit), 16);
    bits_->addItem(tx(Text::Encode24Bit), 24);
    if (wav) {
        bits_->addItem(tx(Text::Encode32BitFloatingPoint), 32);
    }
    select_data(bits_, keep);
}

}  // namespace wwgui
