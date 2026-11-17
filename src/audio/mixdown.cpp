#include "audio/mixdown.h"

#include "audio/decoder.h"
#include "core/parallel.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <map>
#include <string>
#include <tuple>

namespace wq::audio {
namespace {

constexpr int kChannels = 2;
constexpr double kMaxSeconds = 180;  // the mix stops here
constexpr std::size_t kCurveStep = 64;  // frames the volume curve holds for

std::size_t frames_of(double seconds) {
    return static_cast<std::size_t>(std::llround(std::max(seconds, 0.0) * kMixRate));
}

// The voice at the mix rate, stereo, played faster or slower by its pitch.
Pcm voice_sound(const MixVoice& voice) {
    Decoder decoder(voice.bytes, voice.name);
    const Pcm decoded = decode_all(decoder);
    if (decoded.frames() == 0 || decoded.sample_rate <= 0) {
        return {};
    }
    const Pcm stereo = with_channels(decoded, kChannels);
    // Played at rate * speed: the same as resampled to mix rate / speed.
    const double speed = std::exp2(voice.pitch_cents / 1200.0);
    const int rate = std::clamp(static_cast<int>(std::lround(kMixRate / speed)), 1000, 768000);
    Pcm out = rate == stereo.sample_rate ? stereo : resampled(stereo, rate);
    out.sample_rate = kMixRate;
    return out;
}

// Adds the voice to `out` from its start (and its offset into the sound), its
// loops, cut and fades.
void add_voice(const MixVoice& voice, const Pcm& sound, std::vector<float>& out) {
    const std::size_t length = sound.frames();
    const std::size_t start = frames_of(voice.start);
    const std::size_t offset = frames_of(voice.offset) % length;
    std::size_t total = length * static_cast<std::size_t>(std::max(voice.plays, 1)) - offset;
    if (voice.end) {
        total = std::min(total, frames_of(*voice.end - voice.start));
    }
    total = std::min(total, frames_of(kMaxSeconds) - std::min(start, frames_of(kMaxSeconds)));
    if (total == 0) {
        return;
    }
    if (out.size() < (start + total) * kChannels) {
        out.resize((start + total) * kChannels, 0.0f);
    }
    const float gain = static_cast<float>(std::pow(10.0, voice.volume_db / 20.0));
    const std::size_t fade_in = frames_of(voice.fade_in);
    const std::size_t fade_out = std::min(frames_of(voice.fade_out), total);
    float curve_gain = 1.0f;
    for (std::size_t frame = 0; frame < total; ++frame) {
        if (!voice.volume.points.empty() && frame % kCurveStep == 0) {
            const double seconds = static_cast<double>(start + frame) / kMixRate;
            curve_gain = static_cast<float>(std::pow(10.0, curve_value(voice.volume, seconds) / 20.0));
        }
        float level = gain * curve_gain;
        if (frame < fade_in) {
            const double t = static_cast<double>(frame) / static_cast<double>(fade_in);
            level *= static_cast<float>(curve_ratio(voice.fade_in_shape, t));
        }
        if (total - frame <= fade_out) {
            const double t = 1 - static_cast<double>(total - frame) / static_cast<double>(fade_out);
            level *= static_cast<float>(1 - curve_ratio(voice.fade_out_shape, t));
        }
        const std::size_t from = ((offset + frame) % length) * kChannels;
        const std::size_t to = (start + frame) * kChannels;
        for (std::size_t c = 0; c < kChannels; ++c) {
            out[to + c] += sound.samples[from + c] * level;
        }
    }
}

}  // namespace

Mix mix_voices(const std::vector<MixVoice>& voices) {
    // Each .wem at each pitch once, on all cores: the decoding is most of the work.
    std::map<std::tuple<std::string, std::size_t, double>, std::size_t> keys;
    std::vector<std::size_t> sound_of(voices.size());
    std::vector<const MixVoice*> firsts;
    for (std::size_t i = 0; i < voices.size(); ++i) {
        const auto& voice = voices[i];
        const auto [found, added] =
            keys.try_emplace(std::tuple{voice.name, voice.bytes.size(), voice.pitch_cents}, firsts.size());
        if (added) {
            firsts.push_back(&voice);
        }
        sound_of[i] = found->second;
    }
    std::vector<Pcm> sounds(firsts.size());
    std::vector<std::string> failures(firsts.size());
    parallel_for(firsts.size(), [&](std::size_t i) {
        try {
            sounds[i] = voice_sound(*firsts[i]);
        } catch (const std::exception& e) {
            failures[i] = e.what();
        }
    });

    Mix mix;
    mix.pcm.channels = kChannels;
    mix.pcm.sample_rate = kMixRate;
    for (std::size_t i = 0; i < voices.size(); ++i) {
        const std::size_t sound = sound_of[i];
        if (!failures[sound].empty()) {
            mix.errors.push_back(voices[i].name + ": " + failures[sound]);
        } else if (sounds[sound].frames() > 0) {
            add_voice(voices[i], sounds[sound], mix.pcm.samples);
        }
    }
    return mix;
}

}  // namespace wq::audio
