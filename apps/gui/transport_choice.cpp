#include "transport.h"
#include "transport_parts.h"

#include "buttons.h"
#include "gui_text.h"
#include "icons.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"

#include "audio/decoder.h"
#include "audio/mixdown.h"
#include "audio/wav_file.h"

#include <QCheckBox>
#include <QListWidget>
#include <QScrollBar>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <exception>
#include <stdexcept>
#include <wwiser/wem.h>

namespace wq::gui {

namespace {

// A sound or a music track plays its own .wem; events and containers pick one.
bool plays_itself(const wwiser::Object& object) {
    return object.name() == "CAkSound" || object.name() == "CAkMusicTrack";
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

// What the event or container plays now, as the game would pick it, mixed
// into one sound.
std::optional<Transport::Choice> Transport::pick_choice(const wwiser::Object& start) {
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
    game_.parameter_defaults = wq::parameter_defaults(workspace.roots());
    auto pick = wq::pick_sound(workspace.hierarchy(), start, game_, length, memory_);
    // A state the event sets stays set in the game, for the next events too.
    for (const auto& [group, value] : pick.set.states) {
        game_.states[group] = value;
    }
    if (pick.voices.empty() && pick.steps.empty() && pick.groups.empty() && pick.parameters.empty()) {
        return std::nullopt;
    }
    QString where = QStringLiteral("%1 · %2 · %3")
                        .arg(object_kind_text(start), qs(start.root().filename()),
                             tx(Text::TransportSounds).arg(pick.voices.size()));
    if (pick.skipped_actions > 0) {
        where += QStringLiteral(" · ") + tx(Text::TransportSkippedActions).arg(pick.skipped_actions);
    }
    Choice choice;
    choice.title = object_title(start);
    choice.start = &start;
    if (pick.voices.empty()) {
        choice.sound = {QStringLiteral("none"), {}, [] { return std::vector<std::uint8_t>{}; }};
        choice.subtitle = QStringLiteral("%1 · %2").arg(where, tx(Text::TransportNothingLoadedPlays));
        choice.playable = false;
    } else {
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
    choice.pick = std::move(pick);
    return choice;
}

Playback::Sound Transport::mix_sound(const wq::Pick& pick, bool original, int serial) {
    std::vector<wq::audio::MixVoice> voices;
    std::vector<Playback::Sound> sources;
    for (const auto& voice : pick.voices) {
        const auto id = voice.media.source_id;
        sources.push_back(original ? playback_.original_media(id).value_or(playback_.media(id)) : playback_.media(id));
        voices.push_back({{}, sources.back().name.toStdString(), voice.start, voice.volume_db, voice.pitch_cents,
                          voice.offset, voice.plays, voice.fade_in, voice.fade_out, voice.end});
    }
    auto cache = std::make_shared<std::vector<std::uint8_t>>();
    const QString key = QStringLiteral("mix:%1:%2").arg(serial).arg(original ? 1 : 0);
    return {key, QStringLiteral("mix.wav"), [this, cache, voices = std::move(voices), sources = std::move(sources)] {
                if (cache->empty()) {
                    auto filled = voices;
                    for (std::size_t i = 0; i < filled.size(); ++i) {
                        filled[i].bytes = sources[i].bytes();
                    }
                    const auto mix = wq::audio::mix_voices(filled);
                    for (const auto& error : mix.errors) {
                        session_.log(wwiser::LogLevel::Error, tx(Text::PlaybackSound).arg(qs(error)));
                    }
                    if (mix.pcm.samples.empty()) {
                        throw std::runtime_error("no sound of the event could be decoded");
                    }
                    *cache = wq::audio::wav_file(mix.pcm, wq::audio::WavSample::Pcm16);
                }
                return *cache;
            },
            pick.loop};
}

std::optional<Transport::Choice> Transport::choice_for(const Target& target) {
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

void Transport::choose(const Target& target) {
    const bool playable = target.kind == Target::Kind::Media || target.kind == Target::Kind::PackageEntry ||
                          target.kind == Target::Kind::Object;
    if (!playable || same_choice(target)) {
        return;
    }
    auto choice = choice_for(target);
    if (!choice || (choice_ && !choice->start && !choice_->start && choice_->sound.key == choice->sound.key)) {
        return;
    }
    set_choice(std::move(*choice));
    if (follow_->isChecked() && choice_->playable) {
        playback_.play(chosen());
    }
}

void Transport::play(const Target& target) {
    if (same_choice(target)) {
        toggle();
        return;
    }
    auto choice = choice_for(target);
    if (!choice) {
        return;
    }
    if (choice_ && !choice->start && !choice_->start && choice_->sound.key == choice->sound.key) {
        toggle();
        return;
    }
    set_choice(std::move(*choice));
    if (choice_->playable) {
        playback_.play(chosen());
    }
}

void Transport::another_variant(bool play) {
    if (!choice_ || !choice_->start) {
        return;
    }
    const bool was_playing = play || (current() && playback_.playing());
    auto choice = pick_choice(*choice_->start);
    if (!choice) {
        return;
    }
    set_choice(std::move(*choice));
    if (was_playing && choice_->playable) {
        playback_.play(chosen());
    }
}

void Transport::repick() {
    if (!choice_ || !choice_->start) {
        return;
    }
    const bool was_playing = current() && playback_.playing();
    const double position = current() ? playback_.position() : 0.0;
    const int scroll = plan_->verticalScrollBar()->value();
    memory_ = memory_before_;
    auto choice = pick_choice(*choice_->start);
    if (!choice) {
        return;
    }
    set_choice(std::move(*choice));
    plan_->verticalScrollBar()->setValue(scroll);
    if (was_playing && choice_->playable) {
        playback_.play(chosen(), std::min(position, choice_->length.value_or(position)));
    }
}

void Transport::choose_group(bool state, std::int64_t group, std::optional<std::int64_t> value) {
    auto& values = state ? game_.states : game_.switches;
    if (value) {
        values[group] = *value;
    } else {
        values.erase(group);
    }
    repick_timer_->start();
}

}  // namespace wq::gui
