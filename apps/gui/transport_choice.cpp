#include "transport.h"
#include "transport_parts.h"

#include "buttons.h"
#include "gui_text.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"

#include "audio/decoder.h"
#include "audio/mixdown.h"
#include "audio/wav_file.h"
#include "icons/icons.h"

#include <QListWidget>
#include <QScrollBar>
#include <QStringList>
#include <QtConcurrent/QtConcurrentRun>

#include <wwiser/wem.h>
#include <algorithm>
#include <exception>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace wq::gui {

namespace {

// The voices of a pick with their .wem, mixed once: for the wave on a worker
// thread or by the first play, whichever comes first.
struct PickMix {
    std::mutex mutex;
    std::vector<wq::audio::MixVoice> voices;
    QStringList errors;  // .wem that could not be read
    std::vector<std::uint8_t> wav;

    std::vector<std::uint8_t> wav_file(Session& session) {
        const std::lock_guard lock(mutex);
        if (wav.empty()) {
            const auto made = wq::audio::mix_voices(voices);
            for (const auto& error : errors) {
                session.log(wwiser::LogLevel::Error, tx(Text::PlaybackSound).arg(error));
            }
            for (const auto& error : made.errors) {
                session.log(wwiser::LogLevel::Error, tx(Text::PlaybackSound).arg(qs(error)));
            }
            if (made.pcm.samples.empty()) {
                throw std::runtime_error("no sound of the event could be decoded");
            }
            wav = wq::audio::wav_file(made.pcm, wq::audio::WavSample::Pcm16);
            voices.clear();  // mixed: the .wem are not needed any more
        }
        return wav;
    }
};

// A sound or a music track plays its own .wem; events and containers pick one.
bool plays_itself(const wwiser::Object& object) {
    return object.name() == "CAkSound" || object.name() == "CAkMusicTrack";
}

// The same sounds the same way: the mix made for one is the other's too.
bool same_mix(const wq::Pick& a, const wq::Pick& b) {
    const auto loop = [](const wq::Pick& pick) {
        return pick.loop ? std::pair{pick.loop->start, pick.loop->end} : std::pair{-1.0, -1.0};
    };
    const auto same_point = [](const wq::CurvePoint& p, const wq::CurvePoint& q) {
        return p.x == q.x && p.y == q.y && p.shape == q.shape;
    };
    const auto same_voice = [&same_point](const wq::Voice& x, const wq::Voice& y) {
        return x.media.source_id == y.media.source_id && x.start == y.start && x.length == y.length &&
               std::ranges::equal(x.volume.points, y.volume.points, same_point) && x.offset == y.offset &&
               x.volume_db == y.volume_db && x.pitch_cents == y.pitch_cents && x.plays == y.plays &&
               x.infinite == y.infinite && x.fade_in == y.fade_in && x.fade_out == y.fade_out &&
               x.fade_in_shape == y.fade_in_shape && x.fade_out_shape == y.fade_out_shape && x.end == y.end;
    };
    return loop(a) == loop(b) && std::ranges::equal(a.voices, b.voices, same_voice);
}

bool picks(const wwiser::Object& object) {
    const auto category = object_category(object);
    return !plays_itself(object) && (category == Category::Events || category == Category::Actions ||
                                     category == Category::Sounds || category == Category::Music);
}

}  // namespace

std::optional<Transport::Choice> Transport::media_choice(std::int64_t id, const QString& subtitle) const {
    const auto& workspace = session_.workspace();
    const auto copy = workspace.preferred_copy(id);
    if (!copy) {
        return std::nullopt;
    }
    Choice choice{playback_.media(id), playback_.original_media(id), QStringLiteral("%1.wem").arg(id), subtitle,
                  std::nullopt};
    try {
        if (const auto info = wwiser::read_wem_info(workspace.media_bytes(*copy))) {
            choice.length = info->seconds();
        }
    } catch (const std::exception& e) {
        choice.subtitle = qs(e.what());
    }
    if (copy->prefetch && !choice.original) {
        choice.subtitle += tx(Text::TransportOnlyTheStartIsInThe);
    }
    return choice;
}

Transport::Choice Transport::silent_choice(const wwiser::Object& object, QString subtitle) {
    Choice choice;
    choice.sound = {QStringLiteral("none:%1").arg(reinterpret_cast<quintptr>(&object)), {}, [] {
                        return std::vector<std::uint8_t>{};
                    }};
    choice.title = object_title(object);
    choice.subtitle = std::move(subtitle);
    choice.playable = false;
    return choice;
}

// What the event or container plays now, as the game would pick it, mixed
// into one sound.
Transport::Choice Transport::pick_choice(const wwiser::Object& start) {
    const auto& workspace = session_.workspace();
    const wq::MediaLength length = [&workspace](std::int64_t id) -> std::optional<double> {
        const auto copy = workspace.preferred_copy(id);
        if (!copy) {
            return std::nullopt;
        }
        try {
            if (const auto info = wwiser::read_wem_info(workspace.media_bytes(*copy))) {
                return info->seconds().value_or(0.0);
            }
        } catch (const std::exception&) {
            return 0.0;  // unknown length: the mix finds it when decoding, or reports the error
        }
        return 0.0;
    };
    memory_before_ = memory_;
    wq::read_game_settings(workspace.roots(), game_);
    auto pick = wq::pick_sound(workspace.hierarchy(), start, game_, length, memory_, history_);
    // A state the event sets stays set in the game, for the next events too.
    for (const auto& [group, value] : pick.set.states) {
        game_.states[group] = value;
    }
    QString where = QStringLiteral("%1 · %2 · %3")
                        .arg(object_kind_text(start), qs(start.root().filename()),
                             tx(Text::TransportSounds).arg(pick.voices.size()));
    if (pick.skipped_actions > 0) {
        where += QStringLiteral(" · ") + tx(Text::TransportSkippedActions).arg(pick.skipped_actions);
    }
    Choice choice;
    if (pick.voices.empty()) {
        choice = silent_choice(start, QStringLiteral("%1 · %2").arg(where, tx(Text::TransportNothingLoadedPlays)));
    } else {
        choice.title = object_title(start);
        double end = 0;
        bool replaced = false;
        for (const auto& voice : pick.voices) {
            end = std::max(end, voice.stop());
            replaced = replaced || playback_.original_media(voice.media.source_id).has_value();
        }
        const int serial = ++mix_serial_;
        choice.sound = mix_sound(pick, false, serial);
        if (replaced) {
            choice.original = mix_sound(pick, true, serial);
        }
        choice.subtitle = where;
        choice.length = end;
    }
    choice.start = &start;
    choice.pick = std::move(pick);
    return choice;
}

Playback::Sound Transport::mix_sound(const wq::Pick& pick, bool original, int serial) {
    auto mix = std::make_shared<PickMix>();
    for (const auto& voice : pick.voices) {
        const auto id = voice.media.source_id;
        const auto source = original ? playback_.original_media(id).value_or(playback_.media(id)) : playback_.media(id);
        try {
            mix->voices.push_back({source.bytes(), source.name.toStdString(), voice.start, voice.volume_db,
                                   voice.pitch_cents, voice.offset, voice.plays, voice.fade_in, voice.fade_out,
                                   voice.fade_in_shape, voice.fade_out_shape, voice.end, voice.volume});
        } catch (const std::exception& e) {
            mix->errors << QStringLiteral("%1: %2").arg(source.name, qs(e.what()));
        }
    }
    const QString key = QStringLiteral("mix:%1:%2").arg(serial).arg(original ? 1 : 0);
    Playback::Sound sound{key, QStringLiteral("mix.wav"),
                          [mix, session = &session_] { return mix->wav_file(*session); }, pick.loop};
    sound.any_thread = true;
    return sound;
}

std::optional<Transport::Choice> Transport::choice_for(const Target& target) {
    history_.clear();  // another sound: from its start
    const auto& workspace = session_.workspace();
    switch (target.kind) {
        case Target::Kind::Media: {
            const auto copy = workspace.preferred_copy(target.media);
            if (!copy) {
                return std::nullopt;
            }
            const auto owners = workspace.media_owners(target.media);
            return media_choice(target.media, owners.empty() ? qs(workspace.location_name(*copy))
                                                             : QStringLiteral("%1 · %2").arg(object_kind_text(*owners.front()),
                                                                                 object_title(*owners.front())));
        }
        case Target::Kind::Object: {
            if (picks(*target.object)) {
                return pick_choice(*target.object);
            }
            // The first .wem it plays that is loaded.
            for (const auto& ref : workspace.hierarchy().media(*target.object)) {
                if (workspace.preferred_copy(ref.source_id)) {
                    return media_choice(ref.source_id, QStringLiteral("%1 · %2").arg(object_kind_text(*ref.owner),
                                                                         object_title(*ref.owner)));
                }
            }
            if (plays_itself(*target.object)) {
                return silent_choice(*target.object,
                                     QStringLiteral("%1 · %2").arg(object_kind_text(*target.object),
                                                                   tx(Text::TransportNothingLoadedPlays)));
            }
            return std::nullopt;
        }
        case Target::Kind::PackageEntry: {
            if (target.table != wwiser::PackageTable::Sounds || !target.entry) {
                return std::nullopt;
            }
            const auto entry = *target.entry;
            const auto package = target.package;
            const auto& file = workspace.packages()[package];
            Choice choice;
            choice.sound = {QStringLiteral("pck:%1:%2:%3").arg(package).arg(entry.language_id).arg(entry.id),
                            QStringLiteral("%1.wem").arg(entry.id), [&workspace, package, entry] {
                                return workspace.packages().at(package).package->bytes(entry);
                            }};
            choice.title = QStringLiteral("%1.wem").arg(entry.id);
            choice.subtitle = QStringLiteral("%1 · %2").arg(qs(file.input.file.filename()),
                                                qs(workspace.language_name({wq::FileKind::Package, package},
                                                                           entry.language_id)));
            try {
                if (const auto info = wwiser::read_wem_info(file.package->bytes(entry))) {
                    choice.length = info->seconds();
                }
            } catch (const std::exception& e) {
                choice.subtitle = qs(e.what());
            }
            return choice;
        }
        default: return std::nullopt;
    }
}

// The same event or container is chosen again: it keeps the variant picked.
bool Transport::same_choice(const Target& target) const {
    return choice_ && choice_->start && target.kind == Target::Kind::Object && choice_->start == target.object;
}

// The same .wem chosen again from another place.
bool Transport::same_sound(const Choice& choice) const {
    return choice_ && !choice.start && !choice_->start && choice_->sound.key == choice.sound.key;
}

void Transport::choose(const Target& target) {
    const bool playable = target.kind == Target::Kind::Media || target.kind == Target::Kind::PackageEntry ||
                          target.kind == Target::Kind::Object;
    if (!playable || same_choice(target)) {
        return;
    }
    auto choice = choice_for(target);
    if (!choice || same_sound(*choice)) {
        return;
    }
    set_choice(std::move(*choice));
    // Never two sounds at once, nor one playing that isn't shown.
    if (play_on_select()) {
        play_from_start();
    } else {
        playback_.stop();
    }
}

void Transport::play(const Target& target) {
    if (!same_choice(target)) {
        auto choice = choice_for(target);
        if (!choice) {
            return;
        }
        if (!same_sound(*choice)) {
            set_choice(std::move(*choice));
            play_from_start();
            return;
        }
    }
    stop_or_play();
}

// The same variants with the new game values. What plays goes on from the
// same place with no gap, a pause stays; a value that changes nothing in the
// mix doesn't touch it.
void Transport::repick() {
    if (!choice_ || !choice_->start) {
        return;
    }
    const bool was_current = current();
    const int scroll = plan_->verticalScrollBar()->value();
    memory_ = memory_before_;
    auto choice = pick_choice(*choice_->start);
    const bool same = choice.playable && choice_->playable && same_mix(choice.pick, choice_->pick);
    if (same) {
        choice.sound = choice_->sound;
        choice.original = choice_->original;
        choice.length = choice_->length;
        choice.played = choice_->played;
    }
    set_choice(std::move(choice));
    plan_->verticalScrollBar()->setValue(scroll);
    if (!was_current || same) {
        return;
    }
    if (!choice_->playable) {
        playback_.stop();
        return;
    }
    choice_->played = true;
    playback_.replace(chosen());
}

void Transport::choose_group(bool state, std::int64_t group, std::optional<std::int64_t> value) {
    const wq::GameValues before = game_;
    auto& values = state ? game_.states : game_.switches;
    if (value) {
        values[group] = *value;
    } else {
        values.erase(group);
    }
    note_change(before, 0);
    repick_timer_->start();
}

// A game parameter: a switch group on it may change with it.
void Transport::choose_parameter(std::int64_t parameter, double value) {
    const wq::GameValues before = game_;
    game_.parameters[parameter] = value;
    note_change(before, 0);
    repick_timer_->start();
}

// The stinger of the trigger over the music playing, from now.
void Transport::post_trigger(std::int64_t trigger) {
    if (!current()) {
        return;
    }
    note_change(game_, trigger);
    repick();
}

// What plays keeps what came before; a sound not playing takes the values
// from its start. A position before the last change: the sound went round
// its loop, the later changes are behind.
void Transport::note_change(const wq::GameValues& before, std::int64_t trigger) {
    if (!current()) {
        history_.clear();
        return;
    }
    // The new mix takes a while: the change comes in where it can be heard.
    const double at = playback_.position() + (playback_.playing() ? playback_.load_seconds() : 0.0);
    if (history_.empty()) {
        history_.push_back({0.0, before, 0});
    }
    std::erase_if(history_, [at](const wq::GameChange& change) { return change.at > at; });
    history_.push_back({at, game_, trigger});
}

}  // namespace wq::gui
