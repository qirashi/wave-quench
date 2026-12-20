#include "transport.h"

#include "bank_reparse.h"
#include "transport_parts.h"

#include "buttons.h"
#include "gui_text.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"

#include "audio/convolution_ir.h"
#include "audio/decoder.h"
#include "audio/live_mix.h"
#include "audio/riff_loop.h"
#include "audio/riff_markers.h"
#include "audio/wav_file.h"
#include "core/event_reports.h"
#include "core/field_path.h"
#include "icons/icons.h"

#include <QCoreApplication>
#include <QListWidget>
#include <QPointer>
#include <QScrollBar>
#include <QStringList>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentRun>

#include <wwiser/hierarchy.h>
#include <wwiser/wem.h>
#include <algorithm>
#include <cstdint>
#include <exception>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace wq::gui {

namespace {

constexpr double kCutTolerance = 1e-3;      // seconds: an end at the loop's end isn't a cut
constexpr double kOneChangeSeconds = 0.25;  // changes of the game closer than this are one
constexpr double kFirstSeconds = 0.5;       // the sounds starting this soon are decoded before the mix plays

// Errors of decoding on a worker thread, told on the GUI thread while both
// the transport and its session are still alive.
void log_decode_errors(const std::shared_ptr<Transport::DecodeHub>& hub, const std::vector<std::string>& errors) {
    if (errors.empty() || !hub) {
        return;
    }
    const std::lock_guard lock(hub->mutex);
    if (!hub->session || hub->stop.stop_requested()) {
        return;
    }
    QMetaObject::invokeMethod(
        hub->session,
        [hub, errors] {
            const std::lock_guard inner(hub->mutex);
            if (!hub->session) {
                return;
            }
            for (const auto& error : errors) {
                hub->session->log(wwiser::LogLevel::Error, tx(Text::PlaybackSound).arg(qs(error)));
            }
        },
        Qt::QueuedConnection);
}

// The same sound of the pick in the next mix, matched in their order.
std::uint64_t voice_id(const wq::Voice& voice) {
    const auto object = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(voice.sound));
    return object * 0x9E3779B97F4A7C15ull ^ static_cast<std::uint64_t>(voice.media.source_id);
}

// A voice of the pick in the mix: an endless one repeats on its own through
// the loop, cut only where the pick cuts it before the loop's end.
wq::audio::MixVoice mix_voice(const wq::Voice& voice, const std::optional<wq::LoopRegion>& loop,
                              std::shared_ptr<wq::audio::MixSound> sound) {
    const bool cut = voice.end && (!loop || *voice.end < loop->end - kCutTolerance);
    return {voice_id(voice),      std::move(sound),
            voice.start,          voice.volume_db,
            voice.pitch_cents,    voice.offset,
            voice.plays,          voice.infinite,
            voice.wem_loop,       voice.fade_in,
            voice.fade_out,       voice.fade_in_shape,
            voice.fade_out_shape, voice.infinite && !cut ? std::nullopt : voice.end,
            voice.volume,         voice.pitch,
            voice.filters};
}

// The length of a .wem and its loop by its header (a prefetched start has them too).
wq::MediaTime media_time(std::span<const std::uint8_t> wem) {
    wq::MediaTime time;
    const auto info = wwiser::read_wem_info(wem);
    if (!info) {
        return time;
    }
    time.seconds = info->seconds().value_or(0.0);
    const auto loop = wq::audio::read_riff_loop(wem);
    if (loop && info->sample_rate > 0) {
        const double rate = info->sample_rate;
        time.loop = wq::LoopRegion{static_cast<double>(loop->start) / rate, static_cast<double>(loop->end) / rate};
    }
    if (info->sample_rate > 0) {
        for (const auto& marker : wq::audio::read_riff_markers(wem)) {
            time.markers.push_back(static_cast<double>(marker.frame) / info->sample_rate);
        }
    }
    return time;
}

// These objects own a .wem; a missing source leaves nothing to play.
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
    const auto same_pass = [&same_point](const wq::PlaybackPassFilter& x, const wq::PlaybackPassFilter& y) {
        return x.amount == y.amount && std::ranges::equal(x.states.points, y.states.points, same_point) &&
               std::ranges::equal(x.clip.points, y.clip.points, same_point);
    };
    const auto same_voice = [&same_point, &same_pass](const wq::Voice& x, const wq::Voice& y) {
        return x.media.source_id == y.media.source_id && x.start == y.start && x.length == y.length &&
               std::ranges::equal(x.volume.points, y.volume.points, same_point) &&
               std::ranges::equal(x.pitch.points, y.pitch.points, same_point) && x.offset == y.offset &&
               x.volume_db == y.volume_db && x.pitch_cents == y.pitch_cents && x.plays == y.plays &&
               x.infinite == y.infinite && x.wem_loop == y.wem_loop && x.fade_in == y.fade_in &&
               x.fade_out == y.fade_out && x.fade_in_shape == y.fade_in_shape && x.fade_out_shape == y.fade_out_shape &&
               x.end == y.end && same_pass(x.filters.lowpass, y.filters.lowpass) &&
               same_pass(x.filters.highpass, y.filters.highpass) && x.filters.eq == y.filters.eq;
    };
    return loop(a) == loop(b) && std::ranges::equal(a.voices, b.voices, same_voice);
}

// A bank among the open files: banks read from one package share its path.
std::string bank_key(const wwiser::Root& bank) {
    return bank.path() + '|' + bank.filename();
}

bool picks(const wwiser::Object& object) {
    const auto category = object_category(object);
    return object.name() == "CAkSound" ||
           (!plays_itself(object) && (category == Category::Events || category == Category::Actions ||
                                      category == Category::Sounds || category == Category::Music));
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
    const wq::MediaLength length = [&workspace](std::int64_t id) -> std::optional<wq::MediaTime> {
        const auto copy = workspace.preferred_copy(id);
        if (!copy) {
            return std::nullopt;
        }
        try {
            return media_time(workspace.media_bytes(*copy));
        } catch (const std::exception&) {
            return wq::MediaTime{};  // unknown length: the mix finds it when decoding, or reports the error
        }
    };
    memory_before_ = memory_;
    wq::read_game_settings(workspace.roots(), game_);
    auto pick = wq::pick_sound(workspace.hierarchy(), start, game_, length, memory_, history_);
    // A state the event sets stays set in the game, for the next events too.
    for (const auto& [group, value] : pick.set.states) {
        game_.states[group] = value;
    }
    const QString compact = QStringLiteral("%1 · %2").arg(object_kind_text(start), qs(start.root().filename()));
    QString where = compact + QStringLiteral(" · ") + tx(Text::TransportSounds).arg(pick.voices.size());
    if (pick.skipped_actions > 0) {
        where += QStringLiteral(" · ") + tx(Text::TransportSkippedActions).arg(pick.skipped_actions);
    }
    Choice choice;
    bool duration_differs = false;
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
        MixSounds used;
        choice.sound = mix_sound(pick, end, false, serial, used);
        if (replaced) {
            choice.original = mix_sound(pick, end, true, serial, used);
        }
        sounds_ = std::move(used);  // the sounds of other events are let go
        choice.subtitle = where;
        choice.length = end;
        if (start.name() == "CAkEvent" && !replaced &&
            std::ranges::all_of(pick.voices, [](const wq::Voice& voice) { return voice.length > 0; })) {
            if (const auto id = wwiser::Hierarchy::id(start)) {
                const auto report = session_.report_duration(static_cast<std::uint32_t>(*id));
                duration_differs = report && wq::report_duration_differs(*report, end, pick.loop.has_value());
            }
        }
    }
    choice.start = &start;
    choice.compact_subtitle = compact;
    if (duration_differs) {
        choice.compact_subtitle += QStringLiteral(" · ") + tx(Text::TransportDurationDiffers);
        choice.subtitle += QStringLiteral("\n") + tx(Text::TransportDurationDiffersTip);
    }
    if (!choice.playable) {
        choice.compact_subtitle += QStringLiteral(" · ") + tx(Text::TransportNothingLoadedPlays);
    }
    choice.start_bank = bank_key(start.root());
    choice.start_id = wwiser::Hierarchy::id(start).value_or(0);
    choice.pick = std::move(pick);
    return choice;
}

Playback::Sound Transport::mix_sound(const wq::Pick& pick, double seconds, bool original, int serial, MixSounds& used) {
    std::vector<wq::audio::MixVoice> voices;
    for (const auto& voice : pick.voices) {
        const auto id = voice.media.source_id;
        const auto source = original ? playback_.original_media(id).value_or(playback_.media(id)) : playback_.media(id);
        voices.push_back(mix_voice(voice, pick.loop, mix_source(source, used)));
    }
    std::optional<wq::audio::MixLoop> loop;
    if (pick.loop) {
        loop = wq::audio::MixLoop{pick.loop->start, pick.loop->end};
    }
    const QString key = QStringLiteral("mix:%1:%2").arg(serial).arg(original ? 1 : 0);
    Playback::Sound sound{key, QStringLiteral("mix"), {}};
    // In place of a mix playing, this one goes on from where that one gets to.
    const double from = playback_.active() ? playback_.position() + playback_.load_seconds() : 0.0;
    sound.make = [voices = std::move(voices), seconds, loop, from, hub = decode_hub_](
                     std::optional<std::stop_token> waveform) -> std::unique_ptr<wq::audio::SoundSource> {
        // What plays at once is decoded now, the rest while the mix plays.
        std::vector<std::shared_ptr<wq::audio::MixSound>> first;
        std::vector<std::shared_ptr<wq::audio::MixSound>> later;
        for (const auto& voice : voices) {
            (waveform || voice.start < from + kFirstSeconds ? first : later).push_back(voice.sound);
        }
        log_decode_errors(hub, wq::audio::decode_sounds(first, waveform.value_or(std::stop_token{})));
        if (waveform && waveform->stop_requested()) {
            return nullptr;
        }
        if (later.empty() && std::ranges::none_of(first, [](const auto& sound) { return sound->pcm() != nullptr; })) {
            throw std::runtime_error("no sound of the event could be decoded");
        }
        if (!later.empty()) {
            std::stop_token stop;
            bool start = false;
            {
                const std::lock_guard lock(hub->mutex);
                if (hub->session && !hub->stop.stop_requested()) {
                    hub->batch_stop.request_stop();
                    hub->batch_stop = std::stop_source{};
                    stop = hub->batch_stop.get_token();
                    start = true;
                }
            }
            if (start) {
                hub->pool.start([later = std::move(later), hub, stop] {
                    log_decode_errors(hub, wq::audio::decode_sounds(later, stop));
                });
            }
        }
        return std::make_unique<wq::audio::LiveMix>(voices, seconds, loop);
    };
    sound.any_thread = true;
    return sound;
}

// The .wem of a mix: decoded before if the last mixes had it; read now
// otherwise, the error told when it's decoded.
std::shared_ptr<wq::audio::MixSound> Transport::mix_source(const Playback::Sound& source, MixSounds& used) const {
    auto& slot = used[source.key];
    if (slot) {
        return slot;
    }
    if (const auto known = sounds_.value(source.key)) {
        slot = known;
        return slot;
    }
    const std::string name = source.name.toStdString();
    try {
        slot = std::make_shared<wq::audio::MixSound>(name, source.bytes());
    } catch (const std::exception& e) {
        slot = wq::audio::MixSound::unreadable(name, e.what());
    }
    return slot;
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
            return media_choice(target.media, owners.empty()
                                                  ? qs(workspace.location_name(*copy))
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
            choice.subtitle = QStringLiteral("%1 · %2").arg(
                qs(file.input.file.filename()),
                qs(workspace.language_name({wq::FileKind::Package, package}, entry.language_id)));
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

void Transport::play_impulse(const wwiser::Object& effect, std::int64_t media) {
    const auto key = QStringLiteral("impulse:%1:%2:%3")
                         .arg(qs(bank_key(effect.root())))
                         .arg(object_id(effect).value_or(0))
                         .arg(media);
    if (playback_.is_current(key)) {
        playback_.stop();
        return;
    }

    const auto& workspace = session_.workspace();
    const auto copies = workspace.locate_media(media);
    const auto local = std::ranges::find_if(copies, [&](const wq::MediaLocation& copy) {
        return !copy.prefetch && copy.file.kind == wq::FileKind::Bank &&
               workspace.banks()[copy.file.index].root.get() == &effect.root();
    });
    const auto copy = local != copies.end() ? std::optional(*local) : workspace.preferred_copy(media);
    if (!copy || copy->prefetch) {
        session_.log(wwiser::LogLevel::Warning, tx(Text::TransportImpulseMissing).arg(media));
        return;
    }

    Choice choice;
    choice.title = object_title(effect);
    choice.subtitle = tx(Text::TransportImpulseResponse).arg(media);
    choice.sound.key = key;
    choice.sound.name = QStringLiteral("%1.wav").arg(media);
    choice.sound.any_thread = true;
    try {
        choice.sound.make = [bytes = workspace.media_bytes(*copy),
                             error = tx(Text::TransportImpulseInvalid).arg(media).toStdString(),
                             name = choice.sound.name.toStdString()](std::optional<std::stop_token>) {
            auto response = wq::audio::decode_convolution_ir(bytes);
            if (!response) {
                throw std::runtime_error(error);
            }
            if (response->channels > 2) {
                *response = wq::audio::with_channels(*response, response->ambisonic ? 1 : 2);
            }
            return std::make_unique<wq::audio::Decoder>(wq::audio::wav_file(*response, wq::audio::WavSample::Float32),
                                                        name);
        };
    } catch (const std::exception& e) {
        session_.log(wwiser::LogLevel::Warning, qs(e.what()));
        return;
    }
    set_choice(std::move(choice));
    play_from_start();
}

// The same variants with the new game values. What plays goes on from the
// same place with no gap, a pause stays; a value that changes nothing in the
// mix doesn't touch it.
void Transport::repick() {
    const bool remix = std::exchange(remix_, false);
    if (!choice_ || !choice_->start) {
        return;
    }
    const bool was_current = current();
    const int scroll = plan_->verticalScrollBar()->value();
    memory_ = memory_before_;
    auto choice = pick_choice(*choice_->start);
    const bool same = !remix && choice.playable && choice_->playable && same_mix(choice.pick, choice_->pick);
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
    schedule_repick();
}

// A game parameter: a switch group on it may change with it.
void Transport::choose_parameter(std::int64_t parameter, double value) {
    const wq::GameValues before = game_;
    game_.parameters[parameter] = value;
    note_change(before, 0);
    schedule_repick();
    session_.note_game_parameter(parameter, value);
}

void Transport::refresh_properties(const BankReparse& banks) {
    if (choice_ && choice_->start) {
        choice_->start = banks.object(choice_->start);
        controls_start_ = banks.object(controls_start_);
        for (auto& row : controls_) {
            if (auto* group = std::get_if<wq::GroupUse>(&row.control)) {
                for (auto& value : group->values) {
                    value.plays = banks.object(value.plays);
                }
            }
        }
        repick_timer_->stop();
        repick();
    }
}

// The bytes of a .wem may have changed too: read and decoded again. A sound
// of a .wem chosen alone stops.
void Transport::content_changed() {
    sounds_.clear();
    if (!choice_ || !choice_->start) {
        playback_.stop();
        return;
    }
    remix_ = true;
    schedule_repick();  // the fields of a drag come together
}

// The object of the bank the choice was picked from, by its id; nullptr if
// that bank is closed or has it no more.
const wwiser::Object* Transport::start_again(const Choice& choice) const {
    for (const auto& bank : session_.workspace().banks()) {
        if (bank.root && bank_key(*bank.root) == choice.start_bank) {
            return wq::hirc_object(*bank.root, choice.start_id);
        }
    }
    return nullptr;
}

// Soon, and no more often than the timer goes: a slider being dragged is
// heard as it moves, with the values it has then.
void Transport::schedule_repick() {
    if (!repick_timer_->isActive()) {
        repick_timer_->start();
    }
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
    // A slider dragged changes the values again and again: one change, from
    // when it began.
    auto& last = history_.back();
    if (history_.size() > 1 && trigger == 0 && last.trigger == 0 && at - last.at < kOneChangeSeconds) {
        last.values = game_;
        return;
    }
    history_.push_back({at, game_, trigger});
}

}  // namespace wq::gui
