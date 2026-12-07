#pragma once

#include "audio/pcm.h"
#include "audio/sound_source.h"
#include "core/playback_filters.h"
#include "core/rtpc.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <vector>

// Several sounds mixed into one while it plays, as they would sound
// together: each at its start, volume and pitch (a faster or slower play,
// as the engine does it), its loops (all of the sound or the loop of its
// "smpl"), fades and volume and pitch curves.
// Stereo, 48 kHz. Another mix of the same voices takes over with no gap:
// the voices playing go on from where they have got to with their new
// volume and pitch, those left out fade out in a moment. An endless voice
// repeats on its own: the loop of the mix doesn't restart it.

namespace wq::audio {

constexpr int kMixRate = 48000;
constexpr double kMaxMixSeconds = 180;  // the mix stops here

// A source of the mix, decoded once, by the first thread that needs it.
class MixSound {
public:
    // `name` tells the decoder the format ("123.wem").
    MixSound(std::string name, std::vector<std::uint8_t> bytes);
    // A sound whose bytes couldn't be read: the error comes with its decoding.
    static std::shared_ptr<MixSound> unreadable(std::string name, std::string error);

    // Mono or stereo at its own rate, with the loop of its "smpl"; nullptr
    // before decode_sounds, or if it can't be decoded.
    const Pcm* pcm() const noexcept;

private:
    friend std::vector<std::string> decode_sounds(std::span<const std::shared_ptr<MixSound>> sounds,
                                                  std::stop_token stop);
    // True if this call decoded it and that failed.
    bool decode_failed();

    std::string name_;
    std::vector<std::uint8_t> bytes_;  // until decoded
    std::once_flag once_;
    Pcm pcm_;
    std::string error_;
    std::atomic<bool> decoded_ = false;  // pcm_ and error_ are set: the mix may read them
};

// Decodes the sounds not decoded yet, on all cores. The errors of those that
// failed now ("123.wem: why"); a sound that failed before isn't told again.
std::vector<std::string> decode_sounds(std::span<const std::shared_ptr<MixSound>> sounds, std::stop_token stop = {});

struct MixVoice {
    std::uint64_t id = 0;  // the same in another mix: the same voice, it goes on where it is
    std::shared_ptr<MixSound> sound;
    double start = 0;  // seconds
    double volume_db = 0;
    double pitch_cents = 0;
    double offset = 0;  // seconds into the first play, at its pitch
    int plays = 1;
    bool endless = false;  // repeats until the mix stops; `plays` are left out
    // The plays after the first repeat the loop of the sound if it has one
    // (a sound of Wwise); `offset` may then go past the first.
    bool sound_loop = false;
    double fade_in = 0;
    double fade_out = 0;  // before the end
    CurveShape fade_in_shape = CurveShape::Linear;
    CurveShape fade_out_shape = CurveShape::Linear;
    std::optional<double> end;  // cut here, seconds from the start of the mix
    Curve volume;               // dB by seconds of the mix; none: 0 dB
    Curve pitch;                // cents by seconds of the mix, added; none: 0
    PlaybackFilters filters;
};

// Seconds of the mix that repeat until it is stopped.
struct MixLoop {
    double start = 0;
    double end = 0;
};

class LiveMix final : public SoundSource {
public:
    // Plays `seconds` (at most kMaxMixSeconds), with a loop to its end.
    // A voice whose sound isn't decoded yet (decode_sounds on another
    // thread) comes in when it is, where it would be by then; one that
    // can't be decoded is left out.
    LiveMix(std::vector<MixVoice> voices, double seconds, std::optional<MixLoop> loop);
    ~LiveMix() override;
    LiveMix(const LiveMix&) = delete;
    LiveMix& operator=(const LiveMix&) = delete;

    const StreamFormat& format() const noexcept override { return format_; }
    std::size_t read(std::span<float> out) override;
    bool done() const noexcept override;
    void seek(std::int64_t frame) override;
    std::int64_t position() const noexcept override { return position_; }
    // From another LiveMix: its voices go on in this one.
    void continue_from(const SoundSource& playing) override;

    struct Voice;

private:
    void wrap();

    StreamFormat format_;
    std::vector<Voice> voices_;
    std::vector<Voice> released_;  // left out of the mix: fading out
    std::int64_t position_ = 0;
    std::optional<std::int64_t> loop_start_;  // the loop ends at format_.samples
};

}  // namespace wq::audio
