#include "audio/sound_format.h"

#include "audio/decoder.h"
#include "audio/flac_encoder.h"
#include "audio/ogg_vorbis.h"
#include "audio/wav_file.h"
#include "audio/wem_encoder.h"
#include "audio/wem_format.h"
#include "core/strings.h"

#include <algorithm>
#include <cmath>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>

namespace wq::audio {
namespace {

constexpr int kMaxSampleRate = 384000;
constexpr int kMaxChannels = 8;

WavSample wav_sample(int bits) {
    switch (bits) {
        case 16: return WavSample::Pcm16;
        case 24: return WavSample::Pcm24;
        default: return WavSample::Float32;
    }
}

// A .wem keeps the source's rate within what Wwise's Vorbis takes, as Wwise
// itself does with a higher one.
int target_rate(const EncodeSettings& settings, int source_rate) {
    if (settings.sample_rate > 0) {
        return settings.sample_rate;
    }
    if (settings.format == SoundFormat::Wem) {
        return std::clamp(source_rate, kMinWemSampleRate, kMaxWemSampleRate);
    }
    return source_rate;
}

void check_mono_or_stereo(const EncodeSettings& settings, const char* format) {
    if (settings.channels > 2) {
        throw std::invalid_argument(std::string(format) + " is mono or stereo");
    }
}

void validate_wem(const EncodeSettings& settings) {
    if (!(settings.quality >= kMinWemQuality && settings.quality <= kMaxWemQuality) ||
        settings.quality != std::floor(settings.quality)) {
        throw std::invalid_argument("the .wem quality is a whole number from 0 to 10, as in Wwise");
    }
    if (settings.sample_rate != 0 &&
        (settings.sample_rate < kMinWemSampleRate || settings.sample_rate > kMaxWemSampleRate)) {
        throw std::invalid_argument("a .wem is from 8000 to 48000 Hz (0 keeps the source's)");
    }
    check_mono_or_stereo(settings, "a .wem");
}

// Throws std::runtime_error if the sample isn't a .wem.
void validate_wem_like(const EncodeSettings& settings) {
    replacement_target(settings.wem_like);
}

std::vector<std::uint8_t> encode_wem_like(const Pcm& pcm, std::span<const std::uint8_t> like) {
    const WemTarget target = replacement_target(like);
    return encode_like(like, with_format(pcm, target.channels, target.sample_rate));
}

void validate_mp3(const EncodeSettings& settings) {
    if (settings.mp3.bitrate < 0 || settings.mp3.bitrate > 320) {
        throw std::invalid_argument("the MP3 bitrate is up to 320 kbps (0: variable)");
    }
    if (settings.mp3.vbr < 0 || settings.mp3.vbr > 9) {
        throw std::invalid_argument("the MP3 VBR quality is from 0 (best) to 9");
    }
    check_mono_or_stereo(settings, "MP3");
}

}  // namespace

std::string_view extension(SoundFormat format) noexcept {
    switch (format) {
        case SoundFormat::Wav: return "wav";
        case SoundFormat::Flac: return "flac";
        case SoundFormat::Ogg: return "ogg";
        case SoundFormat::Wem: return "wem";
        case SoundFormat::Mp3: return "mp3";
    }
    return {};
}

float default_quality(SoundFormat format) noexcept {
    constexpr float kOgg = 6.0f;
    constexpr float kWem = 7.0f;
    return format == SoundFormat::Wem ? kWem : kOgg;
}

std::optional<SoundFormat> parse_sound_format(std::string_view text) {
    if (text.starts_with('.')) {
        text.remove_prefix(1);
    }
    const std::string lower = lowercase(text);
    for (const auto format : {SoundFormat::Wav, SoundFormat::Flac, SoundFormat::Ogg, SoundFormat::Wem, SoundFormat::Mp3}) {
        if (lower == extension(format)) {
            return format;
        }
    }
    return std::nullopt;
}

void validate(const EncodeSettings& settings) {
    switch (settings.format) {
        case SoundFormat::Wav:
            if (settings.bits != 16 && settings.bits != 24 && settings.bits != 32) {
                throw std::invalid_argument("WAV is written with 16, 24 or 32 (float) bits");
            }
            break;
        case SoundFormat::Flac:
            if (settings.bits != 16 && settings.bits != 24) {
                throw std::invalid_argument("FLAC is written with 16 or 24 bits");
            }
            break;
        case SoundFormat::Ogg:
            if (!(settings.quality >= -1.0f && settings.quality <= 10.0f)) {
                throw std::invalid_argument("Ogg Vorbis quality is from -1 to 10");
            }
            break;
        case SoundFormat::Wem:
            if (settings.wem_like.empty()) {
                validate_wem(settings);
            } else {
                validate_wem_like(settings);
            }
            break;
        case SoundFormat::Mp3: validate_mp3(settings); break;
    }
    if (settings.sample_rate < 0 || settings.sample_rate > kMaxSampleRate) {
        throw std::invalid_argument("the sample rate is from 1 to 384000 Hz (0 keeps the source's)");
    }
    if (settings.channels < 0 || settings.channels > kMaxChannels) {
        throw std::invalid_argument("the channels are from 1 to 8 (0 keeps the source's)");
    }
}

std::vector<std::uint8_t> encode_sound(const Pcm& pcm, const EncodeSettings& settings) {
    validate(settings);
    if (settings.format == SoundFormat::Wem && !settings.wem_like.empty()) {
        return encode_wem_like(pcm, settings.wem_like);
    }
    const int channels = settings.channels > 0 ? settings.channels : pcm.channels;
    const int rate = target_rate(settings, pcm.sample_rate);
    const Pcm sound = channels == pcm.channels && rate == pcm.sample_rate ? pcm : with_format(pcm, channels, rate);
    switch (settings.format) {
        case SoundFormat::Wav: return wav_file(sound, wav_sample(settings.bits));
        case SoundFormat::Flac: return flac_file(sound, settings.bits);
        case SoundFormat::Ogg: return ogg_vorbis_file(sound, settings.quality);
        case SoundFormat::Wem: return encode_wem(sound, static_cast<int>(settings.quality));
        case SoundFormat::Mp3: return mp3_file(sound, settings.mp3);
    }
    throw std::invalid_argument("unknown sound format");
}

std::vector<std::uint8_t> transcode(std::vector<std::uint8_t> file, const std::string& name,
                                    const EncodeSettings& settings) {
    return encode_sound(decode_sound(std::move(file), name), settings);
}

}  // namespace wq::audio
