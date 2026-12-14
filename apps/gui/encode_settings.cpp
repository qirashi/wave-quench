#include "encode_settings.h"

#include "application.h"
#include "audio/wem_encoder.h"
#include "gui_text.h"
#include "qt_text.h"

#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>

#include <utility>

namespace wq::gui {
namespace {

using wq::audio::SoundFormat;

constexpr int kWem = -1;  // the format combo's data for the .wem as it is

// The MP3 combo's data: a constant bitrate in kbps, or -1 - V for LAME's
// variable -V.
constexpr int kDefaultMp3 = -3;  // V2

const QString kWemLikeFolder = QStringLiteral("wem-like");

int format_code(SoundFormat format) {
    return static_cast<int>(format);
}

QString format_label(SoundFormat format) {
    switch (format) {
        case SoundFormat::Wav: return tx(Text::EncodeWAV);
        case SoundFormat::Flac: return tx(Text::EncodeFLACLosslessHalfTheSizeOf);
        case SoundFormat::Ogg: return tx(Text::EncodeOggVorbisLossy);
        case SoundFormat::Mp3: return tx(Text::EncodeMp3Lossy);
        case SoundFormat::Wem: return tx(Text::EncodeWemWwiseVorbis);
    }
    return {};
}

void select_data(QComboBox* combo, int value) {
    const int index = combo->findData(value);
    if (index >= 0) {
        combo->setCurrentIndex(index);
    }
}

void fill_mp3(QComboBox* combo) {
    // LAME's documented average bitrates of -V.
    for (const auto& [vbr, kbps] : {std::pair{0, 245}, {2, 190}, {4, 165}, {6, 130}}) {
        combo->addItem(tx(Text::EncodeMp3Variable).arg(vbr).arg(kbps), -1 - vbr);
    }
    for (const int kbps : {128, 192, 256, 320}) {
        combo->addItem(tx(Text::EncodeMp3Constant).arg(kbps), kbps);
    }
}

wq::audio::Mp3Settings mp3_settings(int data) {
    wq::audio::Mp3Settings settings;
    if (data > 0) {
        settings.bitrate = data;
    } else {
        settings.vbr = -1 - data;
    }
    return settings;
}

}  // namespace

EncodeSettingsWidget::EncodeSettingsWidget(bool allow_wem, const QString& key, QWidget* parent)
    : QWidget(parent), key_(key) {
    format_ = new QComboBox(this);
    if (allow_wem) {
        format_->addItem(tx(Text::EncodeWEMAsItIsNotRe), kWem);
    }
    for (const auto& info : wq::audio::kSoundFormats) {
        const auto format = info.format;
        if (format != SoundFormat::Wem || !allow_wem) {
            format_->addItem(format_label(format), format_code(format));
        }
    }

    bits_ = new QComboBox(this);

    quality_ = new QDoubleSpinBox(this);
    quality_->setRange(-1.0, 10.0);
    quality_->setSingleStep(0.5);
    quality_->setDecimals(1);
    quality_->setValue(wq::audio::default_quality(SoundFormat::Ogg));
    localized(quality_, Text::EncodeAsInOggencFrom1Smallest, &QWidget::setToolTip);

    wem_quality_ = new QSpinBox(this);
    wem_quality_->setRange(wq::audio::kMinWemQuality, wq::audio::kMaxWemQuality);
    wem_quality_->setValue(static_cast<int>(wq::audio::default_quality(SoundFormat::Wem)));
    localized(wem_quality_, Text::EncodeWemQualityTip, &QWidget::setToolTip);

    mp3_ = new QComboBox(this);
    fill_mp3(mp3_);
    localized(mp3_, Text::EncodeMp3BitrateTip, &QWidget::setToolTip);

    wem_like_row_ = wem_like_row();

    rate_ = new QComboBox(this);

    channels_ = new QComboBox(this);
    channels_->addItem(tx(Text::EncodeAsTheSource), 0);
    channels_->addItem(tx(Text::EncodeMono), 1);
    channels_->addItem(tx(Text::EncodeStereo), 2);

    layout_ = new QFormLayout(this);
    layout_->setContentsMargins(0, 0, 0, 0);
    add_localized_row(*layout_, Text::EncodeFormat, format_);
    add_localized_row(*layout_, Text::EncodeWemLike, wem_like_row_);
    add_localized_row(*layout_, Text::EncodeBitDepth, bits_);
    add_localized_row(*layout_, Text::EncodeQuality, quality_);
    add_localized_row(*layout_, Text::EncodeQuality, wem_quality_);
    add_localized_row(*layout_, Text::EncodeMp3Bitrate, mp3_);
    add_localized_row(*layout_, Text::EncodeSampleRate, rate_);
    add_localized_row(*layout_, Text::EncodeChannels, channels_);

    restore();
    connect(format_, &QComboBox::currentIndexChanged, this, [this] { format_changed(); });
    connect(wem_like_, &QLineEdit::textChanged, this, [this] { format_changed(); });
}

QWidget* EncodeSettingsWidget::wem_like_row() {
    auto* row = new QWidget(this);
    wem_like_ = new QLineEdit(row);
    localized(wem_like_, Text::EncodeWemLikePlaceholder, &QLineEdit::setPlaceholderText);
    wem_like_->setClearButtonEnabled(true);
    localized(wem_like_, Text::EncodeWemLikeTip, &QWidget::setToolTip);
    auto* browse = localized(new QPushButton(row), Text::CommonBrowse);
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(wem_like_, 1);
    layout->addWidget(browse);
    connect(browse, &QPushButton::clicked, this, [this] { browse_wem_like(); });
    return row;
}

void EncodeSettingsWidget::browse_wem_like() {
    const QString start = wem_like_->text().isEmpty() ? last_folder(kWemLikeFolder) : wem_like_->text();
    const QString file =
        QFileDialog::getOpenFileName(this, tx(Text::EncodeWemLike), start, tx(Text::EncodeWemLikeFilter));
    if (!file.isEmpty()) {
        remember_folder(kWemLikeFolder, file);
        wem_like_->setText(QDir::toNativeSeparators(file));
    }
}

QString EncodeSettingsWidget::wem_like() const {
    return format() == format_code(SoundFormat::Wem) ? wem_like_->text().trimmed() : QString();
}

int EncodeSettingsWidget::format() const {
    return format_->currentData().toInt();
}

std::optional<wq::audio::EncodeSettings> EncodeSettingsWidget::settings() const {
    if (format() == kWem) {
        return std::nullopt;
    }
    wq::audio::EncodeSettings settings;
    settings.format = static_cast<SoundFormat>(format());
    settings.bits = bits_->currentData().toInt();
    settings.quality = settings.format == SoundFormat::Wem ? static_cast<float>(wem_quality_->value())
                                                           : static_cast<float>(quality_->value());
    settings.mp3 = mp3_settings(mp3_->currentData().toInt());
    settings.sample_rate = rate_->currentData().toInt();
    settings.channels = channels_->currentData().toInt();
    return settings;
}

void EncodeSettingsWidget::save() const {
    QSettings& store = wq::gui::settings();
    store.setValue(key_ + QStringLiteral("/format"), format_->currentData());
    store.setValue(key_ + QStringLiteral("/bits"), bits_->currentData());
    store.setValue(key_ + QStringLiteral("/quality"), quality_->value());
    store.setValue(key_ + QStringLiteral("/wem_quality"), wem_quality_->value());
    store.setValue(key_ + QStringLiteral("/wem_like"), wem_like_->text().trimmed());
    store.setValue(key_ + QStringLiteral("/mp3"), mp3_->currentData());
    store.setValue(key_ + QStringLiteral("/rate"), rate_->currentData());
    store.setValue(key_ + QStringLiteral("/channels"), channels_->currentData());
}

void EncodeSettingsWidget::restore() {
    const QSettings& store = wq::gui::settings();
    select_data(format_, store.value(key_ + QStringLiteral("/format"), format_->itemData(0)).toInt());
    fill_bits(store.value(key_ + QStringLiteral("/bits"), 16).toInt());
    quality_->setValue(store.value(key_ + QStringLiteral("/quality"), quality_->value()).toDouble());
    wem_quality_->setValue(store.value(key_ + QStringLiteral("/wem_quality"), wem_quality_->value()).toInt());
    wem_like_->setText(store.value(key_ + QStringLiteral("/wem_like")).toString());
    select_data(mp3_, store.value(key_ + QStringLiteral("/mp3"), kDefaultMp3).toInt());
    fill_rates(store.value(key_ + QStringLiteral("/rate"), 0).toInt());
    select_data(channels_, store.value(key_ + QStringLiteral("/channels"), 0).toInt());
    format_changed();
}

void EncodeSettingsWidget::format_changed() {
    const int current = format();
    const bool encoded = current != kWem;
    const bool ogg = current == format_code(SoundFormat::Ogg);
    const bool new_wem = current == format_code(SoundFormat::Wem);
    const bool mp3 = current == format_code(SoundFormat::Mp3);
    const bool like = new_wem && !wem_like_->text().trimmed().isEmpty();
    fill_bits(bits_->currentData().toInt());
    fill_rates(rate_->currentData().toInt());
    layout_->setRowVisible(bits_, encoded && !ogg && !new_wem && !mp3);
    layout_->setRowVisible(quality_, ogg);
    layout_->setRowVisible(wem_like_row_, new_wem);
    layout_->setRowVisible(wem_quality_, new_wem && !like);
    layout_->setRowVisible(mp3_, mp3);
    layout_->setRowVisible(rate_, encoded && !like);
    layout_->setRowVisible(channels_, encoded && !like);
}

// The bits the format has, keeping the chosen ones if it has them.
void EncodeSettingsWidget::fill_bits(int keep) {
    const bool wav = format() == format_code(SoundFormat::Wav);
    const QSignalBlocker blocker(bits_);
    bits_->clear();
    bits_->addItem(tx(Text::Encode16Bit), 16);
    bits_->addItem(tx(Text::Encode24Bit), 24);
    if (wav) {
        bits_->addItem(tx(Text::Encode32BitFloatingPoint), 32);
    }
    select_data(bits_, keep);
}

// The rates the format takes (a .wem up to 48000 Hz), keeping the chosen one
// if it has it.
void EncodeSettingsWidget::fill_rates(int keep) {
    const bool new_wem = format() == format_code(SoundFormat::Wem);
    const QSignalBlocker blocker(rate_);
    rate_->clear();
    rate_->addItem(tx(Text::EncodeAsTheSource), 0);
    for (const int rate : {16000, 22050, 24000, 32000, 44100, 48000, 96000}) {
        if (!new_wem || rate <= wq::audio::kMaxWemSampleRate) {
            rate_->addItem(tx(Text::CommonHz).arg(rate), rate);
        }
    }
    select_data(rate_, keep);
}

}  // namespace wq::gui
