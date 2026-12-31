#pragma once

#include <QFont>
#include <QLabel>
#include <QString>
#include <QWidget>

#include <algorithm>
#include <functional>
#include <memory>
#include <span>
#include <stop_token>
#include <vector>

// The pieces of the transport (transport.h): its wave, level meter and
// elided title, and the text helpers its files share.

namespace wq::audio {
class SoundSource;
}

namespace wq::gui {

enum class VisualMode : int { Wave = 0, Spectrum = 1, Envelope = 2 };

VisualMode visual_mode();
void set_visual_mode(VisualMode mode);

struct WaveData {
    std::vector<float> peaks_left;
    std::vector<float> peaks_right;
    std::vector<float> envelope;
    std::vector<float> spectrum;
    bool stereo = false;
};

// Computes stereo L/R peaks, smoothed peak-contour envelope, and averaged
// spectrum on a worker thread; a sound that can't be made returns empty data.
WaveData analyze_wave(const std::function<std::unique_ptr<wq::audio::SoundSource>()>& make, bool in_parts,
                      std::stop_token stop);

// "1:05.3": tenths matter, most sounds are short.
QString time_text(double seconds);

QFont scaled_font(const QFont& base, double scale, bool bold = false);

// Sound visualization (wave peaks, frequency spectrum, or RMS envelope).
// Clicking seeks in Wave and Envelope modes; right-clicking switches view.
class Waveform final : public QWidget {
    Q_OBJECT

public:
    explicit Waveform(QWidget* parent);

    void set_data(WaveData wave_data);
    void set_mode(VisualMode mode);
    VisualMode mode() const noexcept { return mode_; }
    void set_playable(bool playable);
    void set_progress(double progress);
    void push_live_spectrum(std::span<const float> bands);
    void decay_live_spectrum();

signals:
    void seek(double fraction);
    void mode_changed(VisualMode mode);

protected:
    void contextMenuEvent(QContextMenuEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void paintEvent(QPaintEvent*) override;

private:
    void update_mode_chrome();
    void paint_wave(QPainter& painter, const QRectF& area, const QColor& played) const;
    void paint_spectrum(QPainter& painter, const QRectF& area, const QColor& accent) const;
    void paint_envelope(QPainter& painter, const QRectF& area, const QColor& accent) const;

    WaveData data_;
    VisualMode mode_ = VisualMode::Wave;
    bool playable_ = false;
    double progress_ = 0.0;
    std::vector<float> live_spectrum_;
    bool live_active_ = false;
    float live_blend_ = 0.0f;
};

// Peak levels of the left and right channels in dB, falling back slowly.
class LevelMeter final : public QWidget {
public:
    // The space above and below the bars: the volume slider beside them
    // keeps it too, so both are as long.
    static constexpr int kInset = 6;

    explicit LevelMeter(QWidget* parent);

    void push(float left, float right);

protected:
    void paintEvent(QPaintEvent*) override;

private:
    float left_ = 0.0f;
    float right_ = 0.0f;
};

// One line cut in the middle to the width, so a long name doesn't widen
// the dock; the whole of it is in the tooltip.
class ElidedLabel final : public QLabel {
public:
    explicit ElidedLabel(QWidget* parent);

    void set_full_text(const QString& text);

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    void elide() { setText(fontMetrics().elidedText(full_, Qt::ElideMiddle, std::max(width(), 20))); }

    QString full_;
};

}  // namespace wq::gui
