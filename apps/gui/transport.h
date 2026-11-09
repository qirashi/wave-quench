#pragma once

#include "playback.h"
#include "target.h"

#include "core/event_pick.h"

#include <QFutureWatcher>
#include <QWidget>

#include <optional>
#include <vector>

class QCheckBox;
class QListWidget;
class QLabel;
class QSlider;
class QToolButton;
class QVBoxLayout;

// The preview widget, as Wwise's Transport Control with its meter: the
// sound chosen last, its wave with the position, play and stop, loop, the
// replacement or the original, and the volume with the levels of the channels.
// An event or a container plays its sounds mixed into one, chosen as the game
// would (wwtools::pick_sound): each new play picks again. Under the wave, in
// one list: the switch and state groups and the game parameters the event
// depends on, to choose (a change keeps the variants picked), the containers
// on the way and the sounds with their start.

namespace wwgui {

class ElidedLabel;
class LevelMeter;
class Session;
class Waveform;

class Transport final : public QWidget {
    Q_OBJECT

public:
    Transport(Session& session, Playback& playback, QWidget* parent = nullptr);

    // The sound of a .wem, a sound object, a package entry, an event or a
    // container becomes the one to play; with "play on select" it starts at
    // once. Other things are ignored.
    void choose(const Target& target);
    // Chooses it and plays it (Space in the lists).
    void play(const Target& target);
    void rebuild();  // files changed: the chosen sound is gone

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct Choice {
        Playback::Sound sound;
        std::optional<Playback::Sound> original;
        QString title;
        QString subtitle;
        std::optional<double> length;  // from the header, until it plays
        const wwiser::Object* start = nullptr;  // the event or container it was picked from
        wwtools::Pick pick;
        bool playable = true;  // false: nothing loaded plays (a switch value may change it)
    };

    std::optional<Choice> choice_for(const Target& target);
    std::optional<Choice> media_choice(std::int64_t id, const QString& subtitle) const;
    std::optional<Choice> pick_choice(const wwiser::Object& start);
    // The voices of the pick mixed into one sound, made when it's first played.
    Playback::Sound mix_sound(const wwtools::Pick& pick, bool original, int serial);
    bool same_choice(const Target& target) const;
    // Picks again from the same event or container; keeps playing if it played.
    void another_variant(bool play);
    // The same variants with the new game values; keeps playing from the same place.
    void repick();
    void choose_group(bool state, std::int64_t group, std::optional<std::int64_t> value);
    void show_way();
    void add_row(QWidget* row);
    QWidget* group_row(const wwtools::GroupUse& group);
    QWidget* parameter_row(const wwtools::ParameterUse& parameter);
    QString id_text(std::int64_t id) const;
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
    ElidedLabel* title_ = nullptr;
    QLabel* subtitle_ = nullptr;
    Waveform* wave_ = nullptr;
    QLabel* time_ = nullptr;
    QToolButton* stop_ = nullptr;
    QToolButton* play_ = nullptr;
    QToolButton* loop_ = nullptr;
    QToolButton* another_ = nullptr;
    QListWidget* plan_ = nullptr;
    QTimer* repick_timer_ = nullptr;
    int mix_serial_ = 0;
    QToolButton* replacement_ = nullptr;
    QToolButton* original_ = nullptr;
    QCheckBox* follow_ = nullptr;
    LevelMeter* meter_ = nullptr;
    QTimer* meter_timer_ = nullptr;
    QFutureWatcher<std::vector<float>>* wave_watcher_ = nullptr;
    QString wave_key_;
    wwtools::PickMemory memory_;
    wwtools::PickMemory memory_before_;  // before the last pick: the same variants again
    wwtools::GameValues game_;
};

}  // namespace wwgui
