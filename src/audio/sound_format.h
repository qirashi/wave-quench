#pragma once

#include "audio/mp3_encoder.h"
#include "audio/pcm.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The formats a sound is written in: WAV, FLAC, Ogg Vorbis, a new .wem
// (Wwise Vorbis) and MP3, with the sample rate and channels kept or changed.

namespace wq::audio {

// The numbers are kept in the settings of the GUI: new formats go last.
enum class SoundFormat : std::uint8_t { Wav, Flac, Ogg, Wem, Mp3 };

struct SoundFormatInfo {
    SoundFormat format;
    std::string_view extension;
};

inline constexpr std::array kSoundFormats{
    SoundFormatInfo{SoundFormat::Wav, "wav"}, SoundFormatInfo{SoundFormat::Flac, "flac"},
    SoundFormatInfo{SoundFormat::Ogg, "ogg"}, SoundFormatInfo{SoundFormat::Mp3, "mp3"},
    SoundFormatInfo{SoundFormat::Wem, "wem"}};

struct EncodeSettings {
    SoundFormat format = SoundFormat::Wav;
    int bits = 16;            // WAV: 16, 24 or 32 (float); FLAC: 16 or 24
    float quality = 6.0f;     // Ogg Vorbis from -1 to 10 as in oggenc; .wem 0..10 whole, as in Wwise
    Mp3Settings mp3;
    int sample_rate = 0;      // 0: the source's
    int channels = 0;         // 0: the source's
    // .wem: if not empty, the sound is encoded like this .wem (wem_encoder.h)
    // in its codec, rate and channels; the quality, rate and channels above
    // aren't used.
    std::vector<std::uint8_t> wem_like;
};

// "wav", "flac", "ogg", "wem", "mp3".
std::string_view extension(SoundFormat format) noexcept;

// By the extension, any case, with or without the dot.
std::optional<SoundFormat> parse_sound_format(std::string_view text);

// Ogg Vorbis 6 as oggenc; .wem 7, the quality of most of the games' sounds.
float default_quality(SoundFormat format) noexcept;

// Throws std::invalid_argument with what is wrong.
void validate(const EncodeSettings& settings);

// The sound converted to the settings' rate and channels and encoded.
std::vector<std::uint8_t> encode_sound(const Pcm& pcm, const EncodeSettings& settings);

// Any file the decoder reads (.wem, WAV, Ogg, FLAC, MP3...); `name` gives
// its format by the extension. Throws std::runtime_error if it can't be
// decoded.
std::vector<std::uint8_t> transcode(std::vector<std::uint8_t> file, const std::string& name,
                                    const EncodeSettings& settings);

}  // namespace wq::audio
