#include "audio/sound_format.hpp"

#include "audio/decoder.hpp"
#include "audio/flac_encoder.hpp"
#include "audio/ogg_vorbis.hpp"
#include "audio/wav_file.hpp"

#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <utility>

namespace wwtools::audio {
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

}  // namespace

std::string_view extension(SoundFormat format) noexcept {
    switch (format) {
        case SoundFormat::Wav: return "wav";
        case SoundFormat::Flac: return "flac";
        case SoundFormat::Ogg: return "ogg";
    }
    return {};
}

std::optional<SoundFormat> parse_sound_format(std::string_view text) {
    if (text.starts_with('.')) {
        text.remove_prefix(1);
    }
    std::string lower(text);
    std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    for (const auto format : {SoundFormat::Wav, SoundFormat::Flac, SoundFormat::Ogg}) {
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
    const int channels = settings.channels > 0 ? settings.channels : pcm.channels;
    const int rate = settings.sample_rate > 0 ? settings.sample_rate : pcm.sample_rate;
    const Pcm sound = channels == pcm.channels && rate == pcm.sample_rate ? pcm : with_format(pcm, channels, rate);
    switch (settings.format) {
        case SoundFormat::Wav: return wav_file(sound, wav_sample(settings.bits));
        case SoundFormat::Flac: return flac_file(sound, settings.bits);
        case SoundFormat::Ogg: return ogg_vorbis_file(sound, settings.quality);
    }
    throw std::invalid_argument("unknown sound format");
}

std::vector<std::uint8_t> transcode(std::vector<std::uint8_t> file, const std::string& name,
                                    const EncodeSettings& settings) {
    Decoder decoder(std::move(file), name);
    return encode_sound(decode_all(decoder), settings);
}

}  // namespace wwtools::audio
