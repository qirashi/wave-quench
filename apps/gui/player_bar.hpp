#pragma once

#include "playback.hpp"

#include <QWidget>

#include <optional>

class QLabel;
class QSlider;
class QToolButton;

// Play button, position and time of one sound in the inspector. With an
// original it can switch between the replacement and the original at the
// same position.

namespace wwgui {

class PlayerBar final : public QWidget {
    Q_OBJECT

public:
    // `length` is shown until the sound starts (vgmstream knows it exactly).
    PlayerBar(Playback& playback, Playback::Sound sound, std::optional<Playback::Sound> original,
              std::optional<double> length, QWidget* parent = nullptr);

private:
    QWidget* make_volume();
    const Playback::Sound& chosen() const;
    bool current() const;
    void toggle();
    void choose(bool original);
    void seek_to_slider();
    void update_state();
    void update_position(double seconds);

    Playback& playback_;
    Playback::Sound sound_;
    std::optional<Playback::Sound> original_;
    std::optional<double> length_;
    bool use_original_ = false;
    QToolButton* play_ = nullptr;
    QSlider* slider_ = nullptr;
    QLabel* time_ = nullptr;
};

}  // namespace wwgui
