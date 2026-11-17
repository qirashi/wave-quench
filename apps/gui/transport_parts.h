#pragma once

#include <QFont>
#include <QLabel>
#include <QString>
#include <QWidget>

#include <algorithm>
#include <vector>

// The pieces of the transport (transport.h): its wave, level meter and
// elided title, and the text helpers its files share.

namespace wq::gui {

// "1:05.3": tenths matter, most sounds are short.
QString time_text(double seconds);

QFont scaled_font(const QFont& base, double scale, bool bold = false);

// The wave of the sound with the played part in the accent; a click seeks.
class Waveform final : public QWidget {
    Q_OBJECT

public:
    explicit Waveform(QWidget* parent);

    void set_peaks(std::vector<float> peaks);
    void set_progress(double progress);

signals:
    void seek(double fraction);

protected:
    void mousePressEvent(QMouseEvent* event) override;
    void paintEvent(QPaintEvent*) override;

private:
    std::vector<float> peaks_;
    double progress_ = 0.0;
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
