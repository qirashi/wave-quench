#pragma once

#include "playback.hpp"
#include "target.hpp"

#include <QFutureWatcher>
#include <QWidget>

#include <optional>
#include <vector>

class QCheckBox;
class QLabel;
class QSlider;
class QToolButton;

// The transport widget, as Wwise's Transport Control with its meter: the
// sound chosen last, its wave with the position, play and stop, loop, the
// replacement or the original, and the volume with the levels of the channels.

namespace wwgui {

class LevelMeter;
class Session;
class Waveform;

class Transport final : public QWidget {
    Q_OBJECT

public:
    Transport(Session& session, Playback& playback, QWidget* parent = nullptr);

    // The sound of a .wem, a sound object or a package entry becomes the one
    // to play; with "play on select" it starts at once. Other things are ignored.
    void choose(const Target& target);
    // Chooses it and plays it (Space in the lists).
    void play(const Target& target);
    void rebuild();  // files changed: the chosen sound is gone

private:
    struct Choice {
        Playback::Sound sound;
        std::optional<Playback::Sound> original;
        QString title;
        QString subtitle;
        std::optional<double> length;  // from the header, until it plays
    };

    std::optional<Choice> choice_for(const Target& target) const;
    void set_choice(Choice choice);
    const Playback::Sound& chosen() const;
    bool current() const;
    void toggle();
    void choose_original(bool original);
    void update_state();
    void update_position(double seconds);
    void update_levels();
    void load_wave();
    QWidget* make_volume();

    Session& session_;
    Playback& playback_;
    std::optional<Choice> choice_;
    bool use_original_ = false;
    QLabel* title_ = nullptr;
    QLabel* subtitle_ = nullptr;
    Waveform* wave_ = nullptr;
    QLabel* time_ = nullptr;
    QToolButton* stop_ = nullptr;
    QToolButton* play_ = nullptr;
    QToolButton* loop_ = nullptr;
    QToolButton* replacement_ = nullptr;
    QToolButton* original_ = nullptr;
    QCheckBox* follow_ = nullptr;
    LevelMeter* meter_ = nullptr;
    QTimer* meter_timer_ = nullptr;
    QFutureWatcher<std::vector<float>>* wave_watcher_ = nullptr;
    QString wave_key_;
};

}  // namespace wwgui
