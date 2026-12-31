#include "transport_parts.h"

#include "application.h"
#include "buttons.h"
#include "gui_text.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"

#include "audio/decoder.h"
#include "audio/spectrum.h"
#include "core/parallel.h"
#include "icons/icons.h"

#include <QActionGroup>
#include <QContextMenuEvent>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSettings>
#include <QtConcurrent/QtConcurrentRun>

#include <wwiser/wem.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <exception>

namespace wq::gui {
namespace {

const QString kVisualModeKey = QStringLiteral("transport/visualMode");
constexpr int kWaveBuckets = 200;
constexpr std::size_t kWaveParts = 8;  // of a mix, made at once on several cores
constexpr float kMeterFall = 0.80f;  // per tick
constexpr double kMeterFloorDb = -48.0;

struct PartAnalysis {
    std::array<float, wq::audio::kSpectrumBands> spectrum_sum{};
    int fft_count = 0;
};

// Analyzes buckets [first, end) of the sound: left/right peak amplitude and
// averaged FFT spectrum windows.
void analyze_part(wq::audio::SoundSource& sound, std::size_t first, std::size_t end, std::vector<float>& peaks_left,
                  std::vector<float>& peaks_right, std::size_t max_windows, PartAnalysis& part, std::stop_token stop) {
    const auto& format = sound.format();
    if (format.channels <= 0) {
        return;
    }
    const auto total = std::max<std::int64_t>(format.samples, 1);
    const auto buckets = static_cast<std::int64_t>(peaks_left.size());
    const auto frame_of = [&](std::size_t bucket) {
        return (static_cast<std::int64_t>(bucket) * total + buckets - 1) / buckets;
    };
    const std::int64_t start_frame = frame_of(first);
    std::int64_t frame = start_frame;
    const std::int64_t last = frame_of(end);
    const std::int64_t span = std::max<std::int64_t>(last - start_frame, 1);
    if (frame > 0) {
        sound.seek(frame);
    }

    const auto channels = static_cast<std::size_t>(format.channels);
    const float inv_channels = channels > 0 ? 1.0f / static_cast<float>(channels) : 1.0f;
    std::vector<float> buffer(4096 * channels);

    const std::size_t fft_size = wq::audio::kSpectrumFftSize;
    std::array<float, wq::audio::kSpectrumFftSize> fft_buf{};
    std::size_t fft_fill = 0;
    const auto window_target = static_cast<std::size_t>(std::max<std::size_t>(
        1,
        std::min<std::size_t>(max_windows, static_cast<std::size_t>(span / static_cast<std::int64_t>(fft_size)) + 1)));
    const std::int64_t window_step = std::max<std::int64_t>(1, span / static_cast<std::int64_t>(window_target));
    std::int64_t next_window = start_frame;
    bool capturing = false;

    const auto flush_fft = [&] {
        if (fft_fill == 0) {
            return;
        }
        const auto bands =
            wq::audio::compute_spectrum(std::span<const float>(fft_buf).first(fft_fill), format.sample_rate);
        for (std::size_t b = 0; b < wq::audio::kSpectrumBands; ++b) {
            part.spectrum_sum[b] += bands[b];
        }
        ++part.fft_count;
        fft_fill = 0;
        capturing = false;
    };

    while (frame < last && !stop.stop_requested()) {
        const auto want = static_cast<std::size_t>(std::min<std::int64_t>(4096, last - frame));
        const auto frames = sound.read(std::span(buffer).first(want * channels));
        if (frames == 0) {
            break;
        }
        for (std::size_t i = 0; i < frames; ++i, ++frame) {
            const auto bucket = static_cast<std::size_t>(std::clamp<std::int64_t>(
                frame * buckets / total, static_cast<std::int64_t>(first), static_cast<std::int64_t>(end) - 1));
            float& peak_l = peaks_left[bucket];
            float& peak_r = peaks_right[bucket];
            float mono = 0.0f;
            for (std::size_t c = 0; c < channels; ++c) {
                const float sample = buffer[i * channels + c];
                const float abs_sample = std::abs(sample);
                if (channels == 1 || c % 2 == 0) {
                    peak_l = std::max(peak_l, abs_sample);
                } else {
                    peak_r = std::max(peak_r, abs_sample);
                }
                mono += sample;
            }
            if (channels == 1) {
                peak_r = peak_l;
            }
            mono *= inv_channels;

            if (!capturing && static_cast<std::size_t>(part.fft_count) < window_target && frame >= next_window) {
                capturing = true;
                fft_fill = 0;
                next_window += window_step;
            }
            if (capturing) {
                fft_buf[fft_fill++] = mono;
                if (fft_fill == fft_size) {
                    flush_fft();
                }
            }
        }
    }

    if (!stop.stop_requested() && capturing && fft_fill > 0) {
        flush_fft();
    }
}

double meter_height(float level) {
    if (level <= 0.0f) {
        return 0.0;
    }
    const double db = 20.0 * std::log10(level);
    return std::clamp((db - kMeterFloorDb) / -kMeterFloorDb, 0.0, 1.0);
}

}  // namespace

VisualMode visual_mode() {
    const QString value = settings().value(kVisualModeKey).toString();
    if (value == QLatin1StringView("spectrum")) {
        return VisualMode::Spectrum;
    }
    if (value == QLatin1StringView("envelope")) {
        return VisualMode::Envelope;
    }
    return VisualMode::Wave;
}

void set_visual_mode(VisualMode mode) {
    const QString value = mode == VisualMode::Spectrum   ? QStringLiteral("spectrum")
                          : mode == VisualMode::Envelope ? QStringLiteral("envelope")
                                                         : QStringLiteral("wave");
    settings().setValue(kVisualModeKey, value);
    settings().sync();
}

WaveData analyze_wave(const std::function<std::unique_ptr<wq::audio::SoundSource>()>& make, bool in_parts,
                      std::stop_token stop) {
    WaveData result;
    std::vector<float> peaks_left(kWaveBuckets, 0.0f);
    std::vector<float> peaks_right(kWaveBuckets, 0.0f);
    try {
        const std::size_t parts = in_parts ? kWaveParts : 1;
        const std::size_t max_windows = parts == 1 ? 32 : 8;
        std::vector<std::unique_ptr<wq::audio::SoundSource>> sounds;
        for (std::size_t part = 0; part < parts; ++part) {
            if (stop.stop_requested()) {
                return {};
            }
            auto sound = make();  // the first one decodes what a mix needs
            if (!sound) {
                return {};
            }
            sounds.push_back(std::move(sound));
        }
        result.stereo = sounds.front()->format().channels > 1;
        std::vector<PartAnalysis> part_results(parts);
        wq::parallel_for(
            parts,
            [&](std::size_t part) {
                analyze_part(*sounds[part], part * kWaveBuckets / parts, (part + 1) * kWaveBuckets / parts, peaks_left,
                             peaks_right, max_windows, part_results[part], stop);
            },
            stop);
        if (stop.stop_requested()) {
            return {};
        }

        std::vector<float> combined(kWaveBuckets, 0.0f);
        for (std::size_t b = 0; b < kWaveBuckets; ++b) {
            combined[b] = std::max(peaks_left[b], peaks_right[b]);
        }
        result.peaks_left = std::move(peaks_left);
        result.peaks_right = std::move(peaks_right);
        result.envelope = wq::audio::smooth_envelope(wq::audio::smooth_envelope(combined));

        std::array<float, wq::audio::kSpectrumBands> spectrum_sum{};
        int total_ffts = 0;
        for (const auto& part : part_results) {
            total_ffts += part.fft_count;
            for (std::size_t b = 0; b < wq::audio::kSpectrumBands; ++b) {
                spectrum_sum[b] += part.spectrum_sum[b];
            }
        }
        if (total_ffts > 0) {
            const float inv_count = 1.0f / static_cast<float>(total_ffts);
            result.spectrum.resize(wq::audio::kSpectrumBands);
            for (std::size_t b = 0; b < wq::audio::kSpectrumBands; ++b) {
                result.spectrum[b] = spectrum_sum[b] * inv_count;
            }
        }
    } catch (const std::exception&) {
        return {};
    }
    if (stop.stop_requested()) {
        return {};
    }
    return result;
}

// "1:05.3": tenths matter, most sounds are short.
QString time_text(double seconds) {
    const auto tenths = static_cast<long long>(std::floor(std::max(seconds, 0.0) * 10.0));
    return QStringLiteral("%1:%2.%3").arg(tenths / 600).arg(tenths / 10 % 60, 2, 10, QLatin1Char('0')).arg(tenths % 10);
}

QFont scaled_font(const QFont& base, double scale, bool bold) {
    QFont font = base;
    font.setPointSizeF(std::max(6.5, font.pointSizeF() * scale));
    font.setBold(bold);
    return font;
}

Waveform::Waveform(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(64);
    bind_ui_text(this, [this] { update_mode_chrome(); });
}

void Waveform::update_mode_chrome() {
    const bool seekable = playable_ && mode_ != VisualMode::Spectrum;
    setCursor(seekable ? Qt::PointingHandCursor : Qt::ArrowCursor);
    setToolTip(
        tx(mode_ == VisualMode::Spectrum ? Text::TransportVisualSpectrumTip : Text::TransportClickToGoToThePlace));
}

void Waveform::set_playable(bool playable) {
    if (playable_ == playable) {
        return;
    }
    playable_ = playable;
    update_mode_chrome();
    update();
}

void Waveform::set_data(WaveData wave_data) {
    data_ = std::move(wave_data);
    live_spectrum_.clear();
    live_active_ = false;
    live_blend_ = 0.0f;
    update();
}

void Waveform::set_mode(VisualMode mode) {
    if (mode_ == mode) {
        return;
    }
    mode_ = mode;
    if (mode_ != VisualMode::Spectrum) {
        live_spectrum_.clear();
        live_active_ = false;
        live_blend_ = 0.0f;
    }
    update_mode_chrome();
    update();
}

void Waveform::set_progress(double progress) {
    if (std::abs(progress - progress_) > 0.0005) {
        progress_ = progress;
        update();
    }
}

void Waveform::push_live_spectrum(std::span<const float> bands) {
    if (bands.empty()) {
        return;
    }
    if (live_spectrum_.size() != bands.size()) {
        live_spectrum_.assign(bands.size(), 0.0f);
    }
    for (std::size_t i = 0; i < bands.size(); ++i) {
        live_spectrum_[i] = std::max(bands[i], live_spectrum_[i] * 0.78f);
    }
    live_active_ = true;
    live_blend_ = 1.0f;
    update();
}

void Waveform::decay_live_spectrum() {
    if (!live_active_) {
        return;
    }
    live_blend_ = std::max(0.0f, live_blend_ - 0.12f);
    for (float& value : live_spectrum_) {
        value *= 0.80f;
    }
    if (live_blend_ <= 0.0f) {
        live_active_ = false;
        live_spectrum_.clear();
    }
    update();
}

void Waveform::contextMenuEvent(QContextMenuEvent* event) {
    QMenu menu(this);
    auto* group = new QActionGroup(&menu);
    group->setExclusive(true);

    const struct Item {
        Text label;
        VisualMode value;
    } items[] = {
        {Text::TransportVisualWave, VisualMode::Wave},
        {Text::TransportVisualSpectrum, VisualMode::Spectrum},
        {Text::TransportVisualEnvelope, VisualMode::Envelope},
    };
    for (const auto& item : items) {
        QAction* action = menu.addAction(tx(item.label));
        action->setCheckable(true);
        action->setChecked(mode_ == item.value);
        group->addAction(action);
        connect(action, &QAction::triggered, this, [this, value = item.value] {
            if (value != mode_) {
                set_mode(value);
                emit mode_changed(value);
            }
        });
    }

    menu.exec(event->globalPos());
}

void Waveform::mousePressEvent(QMouseEvent* event) {
    if (playable_ && mode_ != VisualMode::Spectrum && event->button() == Qt::LeftButton && width() > 0) {
        const double inner_w = width() - 8.0;
        const double fraction =
            inner_w > 0.0 ? (event->position().x() - 4.0) / inner_w : event->position().x() / width();
        emit seek(std::clamp(fraction, 0.0, 1.0));
    }
}

void Waveform::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    QPainterPath frame;
    frame.addRoundedRect(QRectF(rect()), 6, 6);
    painter.fillPath(frame, palette().color(QPalette::Base));

    const QRectF area = QRectF(rect()).adjusted(4.0, 4.0, -4.0, -4.0);
    if (area.width() <= 0.0 || area.height() <= 0.0) {
        return;
    }

    const QColor accent = (isEnabled() && playable_) ? palette().color(QPalette::Accent) : colors::muted();

    if (mode_ != VisualMode::Wave) {
        painter.save();
        painter.setRenderHint(QPainter::Antialiasing, false);
        QColor grid_color = palette().color(QPalette::WindowText);
        grid_color.setAlpha(18);
        painter.setPen(QPen(grid_color, 1));
        const int top = qRound(area.top());
        const int bottom = qRound(area.bottom());
        const int left = qRound(area.left());
        const int right = qRound(area.right());
        for (const double frac : {0.25, 0.5, 0.75}) {
            const int x = left + qRound((right - left) * frac);
            painter.drawLine(x, top, x, bottom);
        }
        const int mid_y = qRound(area.center().y());
        painter.drawLine(left, mid_y, right, mid_y);
        painter.restore();
    }

    painter.save();
    painter.setClipRect(area);
    switch (mode_) {
        case VisualMode::Wave: paint_wave(painter, area, accent); break;
        case VisualMode::Spectrum: paint_spectrum(painter, area, accent); break;
        case VisualMode::Envelope: paint_envelope(painter, area, accent); break;
    }
    painter.restore();
}

void Waveform::paint_wave(QPainter& painter, const QRectF& area, const QColor& played) const {
    painter.setRenderHint(QPainter::Antialiasing, false);

    QColor rest = colors::muted();
    rest.setAlpha(palette().color(QPalette::Window).lightnessF() < 0.5 ? 150 : 220);

    const int left_px = qRound(area.left());
    const int area_w = std::max(1, qRound(area.width()));
    const int mid_y = qRound(area.center().y());
    const auto& left_peaks = data_.peaks_left;
    const auto& right_peaks = data_.peaks_right.empty() ? data_.peaks_left : data_.peaks_right;

    if (left_peaks.empty()) {
        painter.fillRect(left_px, mid_y, area_w, 1, rest);
        return;
    }

    constexpr int kStep = 3;
    constexpr int kBarWidth = 2;
    const int bars = std::max(1, area_w / kStep);
    const std::size_t count = left_peaks.size();

    const auto bucket_peak = [&](const std::vector<float>& src, int bar) {
        const auto from = static_cast<std::size_t>(bar) * count / static_cast<std::size_t>(bars);
        const auto to =
            std::max(from + 1, (static_cast<std::size_t>(bar) + 1) * count / static_cast<std::size_t>(bars));
        float peak = 0.0f;
        for (std::size_t i = from; i < to && i < src.size(); ++i) {
            peak = std::max(peak, src[i]);
        }
        return peak;
    };

    const int half_h = qRound(area.height() / 2.0);
    for (int bar = 0; bar < bars; ++bar) {
        const float peak_l = bucket_peak(left_peaks, bar);
        const float peak_r = bucket_peak(right_peaks, bar);
        const QColor& color = static_cast<double>(bar) / bars < progress_ ? played : rest;
        const int x = left_px + bar * kStep;
        if (data_.stereo) {
            const int reach = std::max(2, half_h - 2);
            const int up = std::max(1, qRound(std::sqrt(peak_l) * reach));
            const int down = std::max(1, qRound(std::sqrt(peak_r) * reach));
            painter.fillRect(x, mid_y - up, kBarWidth, up, color);
            painter.fillRect(x, mid_y + 1, kBarWidth, down, color);
        } else {
            const int reach = std::max(2, half_h - 1);
            const int half = std::max(1, qRound(std::sqrt(peak_l) * reach));
            painter.fillRect(x, mid_y - half, kBarWidth, half * 2, color);
        }
    }

    if (progress_ > 0.0) {
        const int playhead_x = left_px + qRound(std::clamp(progress_, 0.0, 1.0) * (bars * kStep - 1));
        painter.fillRect(playhead_x, qRound(area.top()), 1, std::max(1, qRound(area.height())),
                         palette().color(QPalette::WindowText));
    }
}

void Waveform::paint_spectrum(QPainter& painter, const QRectF& area, const QColor& accent) const {
    painter.setRenderHint(QPainter::Antialiasing, false);

    const bool has_static = !data_.spectrum.empty();
    const bool has_live = live_active_ && !live_spectrum_.empty();
    const int left_px = qRound(area.left());
    const int bottom_y = qRound(area.bottom());
    const int area_w = std::max(1, qRound(area.width()));
    const int max_bar_h = std::max(2, qRound(area.height()) - 2);

    if (!has_static && !has_live) {
        QColor rest = colors::muted();
        rest.setAlpha(palette().color(QPalette::Window).lightnessF() < 0.5 ? 150 : 220);
        painter.fillRect(left_px, bottom_y - 1, area_w, 1, rest);
        return;
    }

    constexpr int kStep = 6;
    constexpr int kBarWidth = 4;
    const int bars = std::max(1, area_w / kStep);
    const int total_w = bars * kStep - (kStep - kBarWidth);
    const int start_x = left_px + std::max(0, (area_w - total_w) / 2);

    QColor bottom_color = accent;
    bottom_color.setAlpha(85);

    const auto sample_at = [&](const std::vector<float>& src, int bar) {
        if (src.empty()) {
            return 0.0f;
        }
        if (bars > static_cast<int>(src.size()) && src.size() > 1) {
            const double pos =
                static_cast<double>(bar) * static_cast<double>(src.size() - 1) / static_cast<double>(bars - 1);
            const auto lo = static_cast<std::size_t>(std::floor(pos));
            const std::size_t hi = std::min(lo + 1, src.size() - 1);
            const auto frac = static_cast<float>(pos - static_cast<double>(lo));
            return src[lo] * (1.0f - frac) + src[hi] * frac;
        }
        const std::size_t from = static_cast<std::size_t>(bar) * src.size() / static_cast<std::size_t>(bars);
        const std::size_t to =
            std::max(from + 1, (static_cast<std::size_t>(bar) + 1) * src.size() / static_cast<std::size_t>(bars));
        float peak = 0.0f;
        for (std::size_t i = from; i < to && i < src.size(); ++i) {
            peak = std::max(peak, src[i]);
        }
        return peak;
    };

    for (int bar = 0; bar < bars; ++bar) {
        float value = 0.0f;
        if (has_live && has_static) {
            const float live_val = sample_at(live_spectrum_, bar);
            const float static_val = sample_at(data_.spectrum, bar);
            value = live_val * live_blend_ + static_val * (1.0f - live_blend_);
        } else if (has_live) {
            value = sample_at(live_spectrum_, bar) * live_blend_;
        } else {
            value = sample_at(data_.spectrum, bar);
        }
        const int bar_h = std::max(1, qRound(std::clamp(value, 0.0f, 1.0f) * max_bar_h));
        const int top_y = bottom_y - bar_h;
        QLinearGradient fill(0.0, top_y, 0.0, bottom_y);
        fill.setColorAt(0.0, accent);
        fill.setColorAt(1.0, bottom_color);
        painter.fillRect(start_x + bar * kStep, top_y, kBarWidth, bar_h, fill);
    }
}

void Waveform::paint_envelope(QPainter& painter, const QRectF& area, const QColor& accent) const {
    if (data_.envelope.empty()) {
        painter.setRenderHint(QPainter::Antialiasing, false);
        QColor rest = colors::muted();
        rest.setAlpha(palette().color(QPalette::Window).lightnessF() < 0.5 ? 150 : 220);
        painter.fillRect(qRound(area.left()), qRound(area.bottom()) - 1, std::max(1, qRound(area.width())), 1, rest);
        return;
    }

    const std::size_t count = data_.envelope.size();
    const qreal usable_h = std::max<qreal>(1.0, area.height() - 4.0);
    qreal peak_y = area.bottom() - 1.0;
    QPainterPath curve;
    for (std::size_t i = 0; i < count; ++i) {
        const qreal t = count > 1 ? static_cast<qreal>(i) / static_cast<qreal>(count - 1) : 0.0;
        const qreal x = area.left() + t * area.width();
        const qreal val = std::sqrt(std::clamp(data_.envelope[i], 0.0f, 1.0f));
        const qreal y = area.bottom() - val * usable_h;
        peak_y = std::min(peak_y, y);
        if (i == 0) {
            curve.moveTo(x, y);
        } else {
            curve.lineTo(x, y);
        }
    }

    QPainterPath filled = curve;
    filled.lineTo(area.right(), area.bottom());
    filled.lineTo(area.left(), area.bottom());
    filled.closeSubpath();

    QColor bottom_color = accent;
    bottom_color.setAlpha(45);
    QLinearGradient fill(0.0, peak_y, 0.0, area.bottom());
    fill.setColorAt(0.0, accent);
    fill.setColorAt(1.0, bottom_color);

    const auto draw_curve = [&] {
        painter.save();
        painter.setOpacity(0.35);
        painter.fillPath(filled, fill);
        painter.restore();
        painter.strokePath(curve, QPen(accent, 2.0));
    };

    if (progress_ > 0.0) {
        const qreal progress_x = area.left() + std::clamp(progress_, 0.0, 1.0) * area.width();
        painter.save();
        painter.setClipRect(QRectF(area.left(), area.top(), progress_x - area.left(), area.height()),
                            Qt::IntersectClip);
        draw_curve();
        painter.restore();

        painter.save();
        painter.setClipRect(QRectF(progress_x, area.top(), area.right() - progress_x, area.height()),
                            Qt::IntersectClip);
        painter.setOpacity(0.45);
        draw_curve();
        painter.restore();

        painter.save();
        painter.setRenderHint(QPainter::Antialiasing, false);
        painter.fillRect(qRound(progress_x), qRound(area.top()), 1, std::max(1, qRound(area.height())),
                         palette().color(QPalette::WindowText));
        painter.restore();
    } else {
        draw_curve();
    }
}

LevelMeter::LevelMeter(QWidget* parent) : QWidget(parent) {
    setFixedWidth(44);
    setToolTip(tx(Text::TransportLeftAndRightChannelLevelDB));
}

void LevelMeter::push(float left, float right) {
    const float new_left = std::max(left, left_ * kMeterFall);
    const float new_right = std::max(right, right_ * kMeterFall);
    if (new_left != left_ || new_right != right_) {
        left_ = new_left < 0.001f ? 0.0f : new_left;
        right_ = new_right < 0.001f ? 0.0f : new_right;
        update();
    }
}

void LevelMeter::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF area(20, kInset, 22, height() - 2 * kInset);
    QFont small = font();
    small.setPointSizeF(std::max(6.5, small.pointSizeF() * 0.75));
    painter.setFont(small);
    painter.setPen(colors::muted());
    for (const int db : {0, -6, -12, -24, -48}) {
        const qreal y = area.bottom() - area.height() * (db - kMeterFloorDb) / -kMeterFloorDb;
        painter.drawText(QRectF(0, y - 7, 17, 14), Qt::AlignRight | Qt::AlignVCenter, QString::number(db));
    }
    const QColor track = palette().color(QPalette::Base);
    const auto bar = [&](qreal x, float level) {
        const QRectF whole(x, area.top(), 8, area.height());
        QPainterPath shape;
        shape.addRoundedRect(whole, 3, 3);
        painter.fillPath(shape, track);
        const qreal filled = area.height() * meter_height(level);
        if (filled <= 0) {
            return;
        }
        painter.save();
        painter.setClipPath(shape);
        QLinearGradient fill(whole.bottomLeft(), whole.topLeft());
        fill.setColorAt(0.0, colors::added());
        fill.setColorAt(0.80, colors::added());
        fill.setColorAt(0.88, colors::modified());
        fill.setColorAt(1.0, colors::error());
        painter.fillRect(QRectF(x, whole.bottom() - filled, 8, filled), fill);
        painter.restore();
    };
    bar(area.left(), left_);
    bar(area.left() + 11, right_);
}

ElidedLabel::ElidedLabel(QWidget* parent) : QLabel(parent) {
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
}

void ElidedLabel::set_full_text(const QString& text) {
    full_ = text;
    setToolTip(text);
    elide();
}

void ElidedLabel::resizeEvent(QResizeEvent* event) {
    QLabel::resizeEvent(event);
    elide();
}

}  // namespace wq::gui
