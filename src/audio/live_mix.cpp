#include "audio/live_mix.h"

#include "audio/decoder.h"
#include "audio/riff_loop.h"
#include "core/parallel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <limits>
#include <numbers>
#include <unordered_set>
#include <utility>

namespace wq::audio {
namespace {

struct Frame {
    float left = 0;
    float right = 0;
};

struct Biquad {
    double b0 = 1;
    double b1 = 0;
    double b2 = 0;
    double a1 = 0;
    double a2 = 0;
};

struct StereoFilter {
    Biquad coefficients;
    std::array<double, 2> z1{};
    std::array<double, 2> z2{};

    void reset() {
        z1 = {};
        z2 = {};
    }

    float process(float input, std::size_t channel) {
        const auto& c = coefficients;
        const double output = c.b0 * input + z1[channel];
        z1[channel] = c.b1 * input - c.a1 * output + z2[channel];
        z2[channel] = c.b2 * input - c.a2 * output;
        return static_cast<float>(output);
    }

    Frame process(Frame input) { return {process(input.left, 0), process(input.right, 1)}; }
};

// RBJ Audio EQ Cookbook. Use unity slope for the shelving bands.
Biquad biquad(EqBand band) {
    const double omega = 2 * std::numbers::pi * std::clamp(band.frequency, 10.0, 20000.0) / kMixRate;
    const double cosine = std::cos(omega);
    const double sine = std::sin(omega);
    const double alpha = sine / (2 * std::clamp(band.q, 0.1, 100.0));
    double a0 = 1 + alpha;
    Biquad c{1, -2 * cosine, 1, -2 * cosine, 1 - alpha};
    switch (band.type) {
        case EqFilterType::Lowpass:
        case EqFilterType::Highpass: {
            const double sign = band.type == EqFilterType::Lowpass ? 1 : -1;
            c.b0 = c.b2 = (1 - sign * cosine) / 2;
            c.b1 = 2 * sign * c.b0;
            break;
        }
        case EqFilterType::Bandpass:
            c.b0 = alpha;
            c.b1 = 0;
            c.b2 = -alpha;
            break;
        case EqFilterType::Notch: break;
        case EqFilterType::Peaking: {
            const double a = std::pow(10.0, std::clamp(band.gain_db, -24.0, 24.0) / 40);
            c.b0 = 1 + alpha * a;
            c.b2 = 1 - alpha * a;
            a0 = 1 + alpha / a;
            c.a2 = 1 - alpha / a;
            break;
        }
        case EqFilterType::LowShelf:
        case EqFilterType::HighShelf: {
            const double a = std::pow(10.0, std::clamp(band.gain_db, -24.0, 24.0) / 40);
            const double sign = band.type == EqFilterType::LowShelf ? 1 : -1;
            const double sum = a + 1;
            const double difference = a - 1;
            const double beta = std::sqrt(2 * a) * sine;
            c.b0 = a * (sum - sign * difference * cosine + beta);
            c.b1 = 2 * sign * a * (difference - sign * sum * cosine);
            c.b2 = a * (sum - sign * difference * cosine - beta);
            a0 = sum + sign * difference * cosine + beta;
            c.a1 = -2 * sign * (difference + sign * sum * cosine);
            c.a2 = sum + sign * difference * cosine - beta;
            break;
        }
    }
    return {c.b0 / a0, c.b1 / a0, c.b2 / a0, c.a1 / a0, c.a2 / a0};
}

double cutoff(EqFilterType type, double amount) {
    if (type == EqFilterType::Highpass) {
        return 20 * std::pow(1000.0, amount / 100);
    }
    // Wwise's LPF reference table is linear to 30%, then logarithmic.
    if (amount <= 30) {
        return std::lerp(20000.0, 7000.0, amount / 30);
    }
    return 7000 * std::pow(17.0 / 7000, (amount - 30) / 70);
}

struct PassFilter {
    StereoFilter filter;
    std::optional<double> amount;

    void update(EqFilterType type, const PlaybackPassFilter& source, double time, double seconds) {
        if (!amount && source.amount == 0 && source.states.points.empty() && source.clip.points.empty()) {
            return;
        }
        const double target = source.amount + curve_value(source.states, time) + curve_value(source.clip, time);
        const double value = std::isfinite(target) ? std::clamp(target, 0.0, 100.0) : 0;
        double next = amount ? std::lerp(*amount, value, std::min(seconds / 0.005, 1.0)) : value;
        if (std::abs(next - value) < 0.01) {
            next = value;
        }
        if (amount && next == *amount) {
            return;
        }
        amount = next;
        if (next > 0) {
            filter.coefficients = biquad({type, cutoff(type, next), std::numbers::sqrt2 / 2, 0});
        } else {
            filter.reset();
        }
    }

    Frame process(Frame input) {
        if (!amount || *amount == 0) {
            return input;
        }
        const Frame wet = filter.process(input);
        if (*amount >= 1) {
            return wet;
        }
        const auto blend = static_cast<float>(*amount);
        return {std::lerp(input.left, wet.left, blend), std::lerp(input.right, wet.right, blend)};
    }
};

}  // namespace

// A voice of the mix and where it has got to.
struct LiveMix::Voice {
    enum class State : std::uint8_t { Waiting, Playing, Done };

    MixVoice mix;
    const Pcm* pcm = nullptr;
    State state = State::Waiting;
    double cursor = 0;         // frames of the source from the start of its first play
    std::int64_t elapsed = 0;  // frames of the mix it has played
    float gain = 0;            // at the end of the last block
    int release = 0;           // blocks left of fading out; 0: in the mix
    PassFilter lowpass;
    PassFilter highpass;
    std::vector<StereoFilter> eq;
};

namespace {

using Voice = LiveMix::Voice;
using State = Voice::State;

constexpr int kChannels = 2;
constexpr std::size_t kBlock = 64;  // frames the volume and pitch hold for, ramped from block to block
constexpr int kReleaseBlocks = 8;   // a voice left out fades out over them (about 10 ms)

std::int64_t frames_of(double seconds) {
    if (!std::isfinite(seconds) || seconds <= 0.0) {
        return 0;
    }
    return std::llround(std::min(seconds, 1e9) * kMixRate);
}

double seconds_of(std::int64_t frame) {
    return static_cast<double>(frame) / kMixRate;
}

// Frames of the source a frame of the mix moves on by, at `frame` of the mix.
double step_at(const Voice& voice, std::int64_t frame) {
    const double cents = voice.mix.pitch_cents +
                         (voice.mix.pitch.points.empty() ? 0.0 : curve_value(voice.mix.pitch, seconds_of(frame)));
    const double safe = std::isfinite(cents) ? cents : 0.0;
    return std::exp2(safe / 1200.0) * voice.pcm->sample_rate / kMixRate;
}

double source_frames(const Voice& voice) {
    return static_cast<double>(voice.pcm->frames());
}

bool repeats(const Voice& voice) {
    return voice.mix.endless || voice.mix.plays > 1;
}

// The frames that repeat after the first play: the loop of the sound, or all of it.
PcmLoop round_of(const Voice& voice) {
    if (voice.mix.sound_loop && voice.pcm->loop) {
        return *voice.pcm->loop;
    }
    return {0, static_cast<std::int64_t>(voice.pcm->frames())};
}

// Where the source ends: never for an endless voice.
double source_end(const Voice& voice) {
    if (voice.mix.endless) {
        return std::numeric_limits<double>::infinity();
    }
    const PcmLoop round = round_of(voice);
    return source_frames(voice) + static_cast<double>(round.end - round.start) * (std::max(voice.mix.plays, 1) - 1);
}

// The first frame of the source it plays: its offset, at the pitch it starts with.
double first_cursor(const Voice& voice) {
    const double frames = static_cast<double>(frames_of(voice.mix.offset)) * step_at(voice, frames_of(voice.mix.start));
    if (voice.mix.sound_loop && voice.pcm->loop) {
        return std::min(frames, source_end(voice));
    }
    return std::fmod(frames, source_frames(voice));
}

// The frame of the source at `frame` of its plays: up to the end of the
// first round, then round and round, then the rest of the sound after the
// last; -1 outside the sound.
std::int64_t source_frame(const Voice& voice, std::int64_t frame) {
    const auto frames = static_cast<std::int64_t>(voice.pcm->frames());
    const PcmLoop round = round_of(voice);
    if (frame < 0) {
        return -1;
    }
    if (frame < round.end || !repeats(voice)) {
        return frame < frames ? frame : -1;
    }
    const std::int64_t length = round.end - round.start;
    const std::int64_t after = frame - round.end;
    if (voice.mix.endless || after < length * (voice.mix.plays - 1)) {
        return round.start + after % length;
    }
    const std::int64_t rest = frame - length * (voice.mix.plays - 1);
    return rest < frames ? rest : -1;
}

// An endless voice's cursor kept within its first rounds.
void wrap_endless(Voice& voice) {
    const PcmLoop round = round_of(voice);
    const auto length = static_cast<double>(round.end - round.start);
    const auto end = static_cast<double>(round.end);
    if (voice.cursor >= end + length) {
        voice.cursor = end + std::fmod(voice.cursor - end, length);
    }
}

// Released voices are past their cut: only the fade ends them.
std::optional<std::int64_t> end_frame(const Voice& voice) {
    if (!voice.mix.end || voice.release > 0) {
        return std::nullopt;
    }
    return frames_of(*voice.mix.end);
}

bool finished(const Voice& voice, std::int64_t frame) {
    const auto end = end_frame(voice);
    return (end && frame >= *end) || voice.cursor >= source_end(voice);
}

// The voice as it is at `frame` of the mix, with its pitch then all along.
// One that plays already comes in over a block.
void place(Voice& voice, std::int64_t frame) {
    const std::int64_t start = frames_of(voice.mix.start);
    voice.release = 0;
    voice.gain = 0;
    voice.lowpass = {};
    voice.highpass = {};
    for (StereoFilter& filter : voice.eq) {
        filter.reset();
    }
    if (frame <= start) {
        voice.state = State::Waiting;
        voice.elapsed = 0;
        voice.cursor = 0;
        return;
    }
    voice.elapsed = frame - start;
    voice.cursor = first_cursor(voice) + static_cast<double>(voice.elapsed) * step_at(voice, frame);
    voice.state = finished(voice, frame) ? State::Done : State::Playing;
}

// Volume at `frame` of the mix, after `elapsed` frames of it, at `cursor` of
// the source: its own, the curve, the fades, a fade out of a released one.
float level(const Voice& voice, std::int64_t frame, std::int64_t elapsed, double cursor, double step) {
    const MixVoice& mix = voice.mix;
    double db = mix.volume_db;
    if (!mix.volume.points.empty()) {
        db += curve_value(mix.volume, seconds_of(frame));
    }
    double gain = std::isfinite(db) ? std::pow(10.0, db / 20.0) : 0.0;
    const auto fade_in = static_cast<double>(frames_of(mix.fade_in));
    if (fade_in > 0 && static_cast<double>(elapsed) < fade_in) {
        gain *= curve_ratio(mix.fade_in_shape, static_cast<double>(elapsed) / fade_in);
    }
    const auto fade_out = static_cast<double>(frames_of(mix.fade_out));
    if (fade_out > 0) {
        double left = (source_end(voice) - cursor) / step;
        if (const auto end = end_frame(voice)) {
            left = std::min(left, static_cast<double>(*end - frame));
        }
        if (left < fade_out) {
            gain *= 1 - curve_ratio(mix.fade_out_shape, 1 - std::max(left, 0.0) / fade_out);
        }
    }
    if (voice.release > 0) {
        gain *= static_cast<double>(voice.release - 1) / kReleaseBlocks;
    }
    return std::isfinite(gain) ? static_cast<float>(gain) : 0.0f;
}

// Cubic Hermite through b and c, `t` of the way from b.
float hermite(float a, float b, float c, float d, float t) {
    const float c1 = 0.5f * (c - a);
    const float c2 = a - 2.5f * b + 2.0f * c - 0.5f * d;
    const float c3 = 0.5f * (d - a) + 1.5f * (b - c);
    return ((c3 * t + c2) * t + c1) * t + b;
}

// A sample at `frame` of its plays (source_frame); silent outside the sound.
float sample(const Voice& voice, std::int64_t frame, int channel) {
    const std::int64_t at = source_frame(voice, frame);
    if (at < 0) {
        return 0.0f;
    }
    const int channels = voice.pcm->channels;
    return voice.pcm->samples[static_cast<std::size_t>(at * channels + std::min(channel, channels - 1))];
}

// The source between its frames, at `cursor` of its plays.
Frame sample_at(const Voice& voice, double cursor) {
    const double whole = std::floor(cursor);
    const auto at = static_cast<std::int64_t>(whole);
    const auto t = static_cast<float>(cursor - whole);
    const int channels = voice.pcm->channels;
    const std::int64_t first = source_frame(voice, at - 1);
    if (first >= 0 && source_frame(voice, at + 2) == first + 3) {  // not across a round: most of the time
        const float* p = voice.pcm->samples.data() + static_cast<std::size_t>(first * channels);
        if (channels == 1) {
            const float value = hermite(p[0], p[1], p[2], p[3], t);
            return {value, value};
        }
        return {hermite(p[0], p[2], p[4], p[6], t), hermite(p[1], p[3], p[5], p[7], t)};
    }
    const auto channel = [&](int c) {
        return hermite(sample(voice, at - 1, c), sample(voice, at, c), sample(voice, at + 1, c),
                       sample(voice, at + 2, c), t);
    };
    return {channel(0), channel(1)};
}

// A voice whose sound has been decoded since: placed where it is at `frame`.
bool decoded_now(Voice& voice, std::int64_t frame) {
    voice.pcm = voice.mix.sound->pcm();
    if (voice.pcm) {
        place(voice, frame);
    }
    return voice.pcm != nullptr;
}

// Adds the voice to `out`, `count` frames of the mix from `frame`.
void render(Voice& voice, std::span<float> out, std::int64_t frame, std::size_t count) {
    if (voice.state == State::Done) {
        return;
    }
    std::size_t first = 0;
    const bool starting = voice.state == State::Waiting;
    if (starting) {
        const std::int64_t start = frames_of(voice.mix.start);
        if (frame + static_cast<std::int64_t>(count) <= start) {
            return;
        }
        first = static_cast<std::size_t>(std::max<std::int64_t>(start - frame, 0));
        voice.state = State::Playing;
        voice.elapsed = 0;
        voice.cursor = first_cursor(voice);
    }
    const std::int64_t from_frame = frame + static_cast<std::int64_t>(first);
    const double step = step_at(voice, from_frame);
    const auto frames = count - first;
    const double filter_time = seconds_of(from_frame);
    const double filter_seconds = seconds_of(static_cast<std::int64_t>(frames));
    voice.lowpass.update(EqFilterType::Lowpass, voice.mix.filters.lowpass, filter_time, filter_seconds);
    voice.highpass.update(EqFilterType::Highpass, voice.mix.filters.highpass, filter_time, filter_seconds);
    const float from = starting ? level(voice, from_frame, 0, voice.cursor, step) : voice.gain;
    const float to =
        level(voice, frame + static_cast<std::int64_t>(count), voice.elapsed + static_cast<std::int64_t>(frames),
              voice.cursor + static_cast<double>(frames) * step, step);
    const double end = source_end(voice);
    const auto cut = end_frame(voice);
    for (std::size_t i = first; i < count; ++i) {
        if ((cut && frame + static_cast<std::int64_t>(i) >= *cut) || voice.cursor >= end) {
            voice.state = State::Done;
            return;
        }
        const float gain = from + (to - from) * static_cast<float>(i - first + 1) / static_cast<float>(frames);
        Frame value = voice.highpass.process(voice.lowpass.process(sample_at(voice, voice.cursor)));
        for (StereoFilter& filter : voice.eq) {
            value = filter.process(value);
        }
        out[i * kChannels] += value.left * gain;
        out[i * kChannels + 1] += value.right * gain;
        voice.cursor += step;
        ++voice.elapsed;
    }
    if (voice.mix.endless) {
        wrap_endless(voice);
    }
    voice.gain = to;
    if (voice.release > 0 && --voice.release == 0) {
        voice.state = State::Done;
    }
}

}  // namespace

MixSound::MixSound(std::string name, std::vector<std::uint8_t> bytes)
    : name_(std::move(name)), bytes_(std::move(bytes)) {}

std::shared_ptr<MixSound> MixSound::unreadable(std::string name, std::string error) {
    auto sound = std::make_shared<MixSound>(std::move(name), std::vector<std::uint8_t>{});
    sound->error_ = std::move(error);
    return sound;
}

const Pcm* MixSound::pcm() const noexcept {
    return decoded_.load(std::memory_order_acquire) && error_.empty() ? &pcm_ : nullptr;
}

bool MixSound::decode_failed() {
    bool failed = false;
    std::call_once(once_, [this, &failed] {
        if (error_.empty()) {
            try {
                const auto loop = read_riff_loop(bytes_);
                Decoder decoder(std::move(bytes_), name_);
                Pcm pcm = decode_all(decoder);
                pcm.loop = loop_within(loop, pcm.frames());
                pcm_ = pcm.channels > kChannels ? with_channels(pcm, kChannels) : std::move(pcm);
                if (pcm_.frames() == 0 || pcm_.sample_rate <= 0) {
                    error_ = "no sound in it";
                }
            } catch (const std::exception& e) {
                error_ = e.what();
            }
        }
        bytes_ = {};
        decoded_.store(true, std::memory_order_release);
        failed = !error_.empty();
    });
    return failed;
}

std::vector<std::string> decode_sounds(std::span<const std::shared_ptr<MixSound>> sounds, std::stop_token stop) {
    std::vector<MixSound*> unique;
    std::unordered_set<const MixSound*> seen;
    for (const auto& sound : sounds) {
        if (sound && !sound->decoded_.load(std::memory_order_acquire) && seen.insert(sound.get()).second) {
            unique.push_back(sound.get());
        }
    }
    std::vector<char> failed(unique.size(), 0);
    parallel_for(unique.size(), [&](std::size_t i) { failed[i] = unique[i]->decode_failed() ? 1 : 0; }, stop);
    std::vector<std::string> errors;
    for (std::size_t i = 0; i < unique.size(); ++i) {
        if (failed[i] != 0) {
            errors.push_back(unique[i]->name_ + ": " + unique[i]->error_);
        }
    }
    return errors;
}

LiveMix::LiveMix(std::vector<MixVoice> voices, double seconds, std::optional<MixLoop> loop) {
    format_.channels = kChannels;
    format_.sample_rate = kMixRate;
    format_.samples = frames_of(std::isfinite(seconds) ? std::clamp(seconds, 0.0, kMaxMixSeconds) : 0.0);
    format_.codec = "mix";
    if (loop && std::isfinite(loop->start) && std::isfinite(loop->end)) {
        const std::int64_t start = frames_of(loop->start);
        const std::int64_t end = std::min(frames_of(loop->end), frames_of(kMaxMixSeconds));
        if (end > start) {
            loop_start_ = start;
            format_.samples = end;
        }
    }
    for (MixVoice& mix : voices) {
        if (mix.sound) {
            const Pcm* pcm = mix.sound->pcm();
            Voice& voice = voices_.emplace_back(std::move(mix), pcm);
            voice.eq.reserve(voice.mix.filters.eq.size());
            for (const EqBand& band : voice.mix.filters.eq) {
                voice.eq.push_back({biquad(band)});
            }
        }
    }
}

LiveMix::~LiveMix() = default;

std::size_t LiveMix::read(std::span<float> out) {
    const std::size_t frames = out.size() / kChannels;
    std::size_t written = 0;
    while (written < frames) {
        if (loop_start_ && position_ >= format_.samples) {
            wrap();
        }
        if (position_ >= format_.samples) {
            break;
        }
        const auto count = std::min({kBlock, frames - written, static_cast<std::size_t>(format_.samples - position_)});
        const auto block = out.subspan(written * kChannels, count * kChannels);
        std::ranges::fill(block, 0.0f);
        for (Voice& voice : voices_) {
            if (voice.pcm || decoded_now(voice, position_)) {
                render(voice, block, position_, count);
            }
        }
        for (Voice& voice : released_) {
            render(voice, block, position_, count);
        }
        position_ += static_cast<std::int64_t>(count);
        written += count;
    }
    return written;
}

bool LiveMix::done() const noexcept {
    return !loop_start_ && position_ >= format_.samples;
}

void LiveMix::seek(std::int64_t frame) {
    position_ = std::clamp<std::int64_t>(frame, 0, format_.samples);
    for (Voice& voice : voices_) {
        if (voice.pcm) {
            place(voice, position_);
        }
    }
    for (Voice& voice : released_) {
        voice.state = State::Done;
    }
}

// Back to the start of the loop: the voices play from there again, but an
// endless one goes on, so that the loops of different lengths don't break.
void LiveMix::wrap() {
    position_ = *loop_start_;
    for (Voice& voice : voices_) {
        if (voice.pcm && !(voice.mix.endless && !voice.mix.end && voice.state == State::Playing)) {
            place(voice, position_);
        }
    }
}

// Voices of the same id, in their order, go on from where they have got to;
// one this mix cuts already fades out, as do those it leaves out.
void LiveMix::continue_from(SoundSource& playing) {
    seek(playing.position());
    auto* old = dynamic_cast<LiveMix*>(&playing);
    if (!old) {
        return;
    }
    const std::size_t old_count = old->voices_.size();
    std::array<bool, 64> stack_taken{};
    std::vector<bool> heap_taken;
    bool* taken = stack_taken.data();
    if (old_count > stack_taken.size()) {
        heap_taken.assign(old_count, false);
    }
    const auto is_taken = [&](std::size_t i) { return old_count > stack_taken.size() ? heap_taken[i] : taken[i]; };
    const auto mark_taken = [&](std::size_t i) {
        if (old_count > stack_taken.size()) {
            heap_taken[i] = true;
        } else {
            taken[i] = true;
        }
    };
    released_.reserve(released_.size() + old_count + old->released_.size());
    for (Voice& voice : voices_) {
        if (!voice.pcm && !decoded_now(voice, position_)) {
            continue;  // comes in when decoded; the old one fades out
        }
        for (std::size_t i = 0; i < old_count; ++i) {
            if (is_taken(i) || old->voices_[i].mix.id != voice.mix.id) {
                continue;
            }
            mark_taken(i);
            Voice& before = old->voices_[i];
            if (before.state == State::Playing) {
                double cursor = before.cursor;
                if (before.pcm && voice.pcm && before.pcm->sample_rate > 0 &&
                    before.pcm->sample_rate != voice.pcm->sample_rate) {
                    cursor *= static_cast<double>(voice.pcm->sample_rate) / before.pcm->sample_rate;
                }
                voice.state = State::Playing;
                voice.cursor = cursor;
                voice.elapsed = before.elapsed;
                voice.gain = before.gain;
                voice.lowpass = before.lowpass;
                voice.highpass = before.highpass;
                if (voice.mix.filters.eq == before.mix.filters.eq) {
                    std::ranges::copy(before.eq, voice.eq.begin());
                }
                if (finished(voice, position_)) {
                    released_.push_back(std::move(before));
                    released_.back().release = kReleaseBlocks;
                    voice.state = State::Done;
                }
            }
            break;
        }
    }
    for (std::size_t i = 0; i < old_count; ++i) {
        if (!is_taken(i) && old->voices_[i].state == State::Playing) {
            released_.push_back(std::move(old->voices_[i]));
            released_.back().release = kReleaseBlocks;
        }
    }
    for (Voice& voice : old->released_) {
        if (voice.state != State::Done) {
            released_.push_back(std::move(voice));
        }
    }
}

}  // namespace wq::audio
