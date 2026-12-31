#pragma once

#include "playback.h"
#include "target.h"

#include "audio/live_mix.h"
#include "core/event_pick.h"

#include <QFutureWatcher>
#include <QHash>
#include <QThreadPool>
#include <QWidget>

#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <variant>
#include <vector>

class QListWidget;
class QLabel;
class QSlider;
class QToolButton;
class QVBoxLayout;
class QGridLayout;

// The player widget with its meter: the
// sound chosen last, its wave with the position, stop, play and pause as in
// Wwise (Space stops, or plays from the start), the replacement or the
// original, and the volume with the levels of the channels. Something chosen
// with nothing to play is shown too, its buttons off.
// An event or a container plays its sounds mixed into one while it plays,
// chosen as the game would (wq::pick_sound): each play from the start after
// the first picks again. Under the wave, in one list: the switch and state
// groups and the game parameters the event depends on, to choose (a change
// keeps the variants picked), the triggers of the stingers of its music, the
// containers on the way, the transitions of the music and the sounds with
// their start. A change while it plays is heard at once, a game parameter
// while its slider is dragged: the sounds playing go on with their new
// volume and pitch. A switch or state changed while the music plays, or a
// trigger, comes from that moment: music switches go over by their
// transition rules. An edit is heard at once too: the event is picked again
// with the same variants and what plays goes on in the new mix.

namespace wq::gui {

class BankReparse;

class ElidedLabel;
class LevelMeter;
class Session;
class Waveform;
enum class VisualMode : int;
struct WaveData;

class Transport final : public QWidget {
    Q_OBJECT

public:
    explicit Transport(Session& session, Playback& playback, QWidget* parent = nullptr);
    ~Transport() override;

    struct DecodeHub {
        std::mutex mutex;
        Session* session = nullptr;
        std::stop_source stop;
        std::stop_source batch_stop;
        QThreadPool pool;

        explicit DecodeHub(Session* owner) : session(owner) { pool.setMaxThreadCount(1); }
    };

    // The sound of a .wem, a sound object, a package entry, an event or a
    // container becomes the one to play; with "play on select" it starts at
    // once. Other things are ignored.
    void choose(const Target& target);
    // Space in the lists: plays it from the start, or stops it if it's the
    // one playing.
    void play(const Target& target);
    void play_impulse(const wwiser::Object& effect, std::int64_t media);
    // Space in the panel and elsewhere in the window: stops the sound
    // playing, else plays the chosen one from the start.
    void stop_or_play();
    // Files changed: the trees are new. The event or container chosen is
    // picked again from its bank, if it is still there; anything else
    // chosen is gone.
    void rebuild(const wwiser::Object* replacement = nullptr);
    void refresh_properties(const BankReparse& banks);
    // A sound or its wave is being made on a worker thread.
    bool working() const noexcept { return working_; }
    void set_visual_mode(VisualMode mode);

signals:
    void working_changed(bool working);

protected:
    void changeEvent(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    struct Choice {
        Playback::Sound sound;
        std::optional<Playback::Sound> original;
        QString title;
        QString subtitle;
        std::optional<double> length;           // from the header, until it plays
        const wwiser::Object* start = nullptr;  // the event or container it was picked from
        std::string start_bank;                 // its bank (bank_key) and its id: found again in a new tree
        std::int64_t start_id = 0;
        wq::Pick pick;
        bool playable = true;  // false: nothing loaded plays (a switch value may change it)
        bool played = false;   // the next play from the start picks again
        QString compact_subtitle;
    };

    std::optional<Choice> choice_for(const Target& target);
    std::optional<Choice> media_choice(std::int64_t id, const QString& subtitle) const;
    Choice pick_choice(const wwiser::Object& start);
    // Shown by its name, with nothing to play.
    static Choice silent_choice(const wwiser::Object& object, QString subtitle);
    // The sounds of the mixes, by the key of their Playback::Sound: decoded
    // once for the plays of the event and their wave.
    using MixSounds = QHash<QString, std::shared_ptr<wq::audio::MixSound>>;
    // The voices of the pick mixed into one sound while it plays. Their .wem
    // are read now, unless `sounds_` has them; they are decoded on a worker
    // thread, by the first play or for the wave.
    Playback::Sound mix_sound(const wq::Pick& pick, double seconds, bool original, int serial, MixSounds& used);
    std::shared_ptr<wq::audio::MixSound> mix_source(const Playback::Sound& source, MixSounds& used) const;
    bool same_choice(const Target& target) const;
    bool same_sound(const Choice& choice) const;
    // The same variants with the new game values; keeps playing from the same place.
    void repick();
    // The values of the files changed: picked again, the sounds made anew.
    void content_changed();
    const wwiser::Object* start_again(const Choice& choice) const;
    void schedule_repick();
    void choose_group(bool state, std::int64_t group, std::optional<std::int64_t> value);
    void choose_parameter(std::int64_t parameter, double value);
    // A value taken from elsewhere (a curve graph): on the slider of its row.
    void show_parameter(std::int64_t parameter, double value);
    void post_trigger(std::int64_t trigger);
    // The game changed while the sound plays: from now on in the history.
    void note_change(const wq::GameValues& before, std::int64_t trigger);
    // A trigger of the stingers of the music.
    struct TriggerUse {
        std::int64_t id = 0;
    };
    // A switch, state, game parameter or trigger row of the plan.
    using Control = std::variant<wq::GroupUse, wq::ParameterUse, TriggerUse>;
    // `idle`: the pick doesn't go by it with the values now; it stays, as a
    // game parameter may take the pick back to it.
    struct ControlRow {
        Control control;
        bool idle = false;
    };
    std::vector<Control> way_controls() const;
    std::vector<ControlRow> kept_controls(std::vector<Control> now) const;
    static bool same_control(const Control& a, const Control& b);
    static bool same_row(const ControlRow& a, const ControlRow& b);
    QWidget* control_row(const ControlRow& row);
    static void show_row_state(QWidget* widget, const ControlRow& row);
    void show_way();
    enum class PlanFilter { All, States, Switches, Rtpcs, Triggers, Plan };
    void filter_plan();
    void add_way_lines();
    void add_row(QWidget* row);
    QWidget* group_row(const wq::GroupUse& group);
    QWidget* parameter_row(const wq::ParameterUse& parameter);
    QWidget* trigger_row(const TriggerUse& trigger);
    void add_transition_lines();
    QString id_text(std::int64_t id) const;
    void set_choice(Choice choice);
    const Playback::Sound& chosen() const;
    bool current() const;
    void play_from_start();
    void play_at(double seconds);
    void resume_or_play();
    void choose_original(bool original);
    void update_state();
    void update_position(double seconds);
    void update_levels();
    void update_working();
    // `keep`: the wave shown stays until the new one is ready (the same event picked again).
    void load_wave(bool keep = false);
    void cancel_wave();
    QWidget* make_volume();

    Session& session_;
    Playback& playback_;
    std::optional<Choice> choice_;
    bool use_original_ = false;
    ElidedLabel* title_ = nullptr;
    ElidedLabel* subtitle_ = nullptr;
    QLabel* sounds_icon_ = nullptr;
    QLabel* sounds_count_ = nullptr;
    QLabel* actions_icon_ = nullptr;
    QLabel* actions_count_ = nullptr;
    void update_summary();
    QColor play_icon_color() const;
    Waveform* wave_ = nullptr;
    QLabel* time_ = nullptr;
    QToolButton* stop_ = nullptr;
    QToolButton* play_ = nullptr;
    QListWidget* plan_ = nullptr;
    PlanFilter plan_filter_ = PlanFilter::All;
    QWidget* plan_panel_ = nullptr;
    QWidget* filter_track_ = nullptr;
    QGridLayout* filter_layout_ = nullptr;
    int filter_columns_ = 3;
    void layout_filters();
    QWidget* player_panel_ = nullptr;
    QGridLayout* layout_ = nullptr;
    bool wide_ = false;
    std::vector<ControlRow> controls_;  // the rows at the top of the plan
    const wwiser::Object* controls_start_ = nullptr;
    QTimer* repick_timer_ = nullptr;
    bool remix_ = false;  // the next repick makes the sounds anew: the files changed
    int mix_serial_ = 0;
    QToolButton* replacement_ = nullptr;
    QToolButton* original_ = nullptr;
    LevelMeter* meter_ = nullptr;
    QTimer* meter_timer_ = nullptr;
    QFutureWatcher<WaveData>* wave_watcher_ = nullptr;
    QString wave_key_;
    std::stop_source wave_stop_;
    bool wave_pending_ = false;  // repicks of the same event wait for the canceled wave
    std::shared_ptr<DecodeHub> decode_hub_;
    MixSounds sounds_;         // of the mixes of the chosen sound
    bool working_ = false;
    wq::PickMemory memory_;
    wq::PickMemory memory_before_;  // before the last pick: the same variants again
    wq::GameValues game_;
    std::vector<wq::GameChange> history_;  // since the sound started playing
};

// Whether a sound chosen in a list starts playing.
bool play_on_select();
void set_play_on_select(bool on);

// Visualization mode of the transport graph (wave, spectrum, envelope).
VisualMode visual_mode();
void set_visual_mode(VisualMode mode);

}  // namespace wq::gui
