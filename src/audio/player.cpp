#include "audio/player.h"

#include <miniaudio.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <exception>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>

namespace wq::audio {

struct Player::Device {
    ma_device device{};
    bool initialized = false;
    bool paused = false;
    std::unique_ptr<Decoder> decoder;
    std::optional<Loop> loop;
    std::mutex mutex;  // the decoder and the loop, between the device thread and the caller
    std::atomic<bool> finished = false;
    std::atomic<float> peak_left = 0.0f;
    std::atomic<float> peak_right = 0.0f;

    explicit Device(std::unique_ptr<Decoder> sound) : decoder(std::move(sound)) {}
    ~Device() {
        if (initialized) {
            ma_device_uninit(&device);  // waits for the callback
        }
    }
    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;

    // On the device thread. A sound that fails to decode further ends there:
    // nothing can be reported from here.
    static void pull(ma_device* device, void* output, const void* /*input*/, ma_uint32 frames) {
        auto& self = *static_cast<Device*>(device->pUserData);
        const std::span out(static_cast<float*>(output), std::size_t{frames} * device->playback.channels);
        std::size_t written = 0;
        {
            const std::lock_guard lock(self.mutex);
            if (!self.finished) {
                try {
                    written = self.read(out, device->playback.channels);
                } catch (const std::exception&) {
                    // anything escaping a callback of the device thread ends the program
                    self.finished = true;
                }
            }
        }
        std::fill(out.begin() + static_cast<std::ptrdiff_t>(written), out.end(), 0.0f);
        self.keep_peaks(out.first(written), device->playback.channels);
    }

    // Samples read into `out`; at the end of the loop it goes on from its
    // start. Under the mutex.
    std::size_t read(std::span<float> out, std::size_t channels) {
        std::size_t written = 0;
        int empty_reads = 0;  // a loop with nothing to read in it
        while (written < out.size() && empty_reads < 2) {
            std::span<float> rest = out.subspan(written);
            if (loop) {
                const std::int64_t left = loop->end - decoder->position();
                if (left <= 0) {
                    decoder->seek(loop->start);
                    ++empty_reads;
                    continue;
                }
                rest = rest.first(std::min(rest.size(), static_cast<std::size_t>(left) * channels));
            }
            const std::size_t frames = decoder->read(rest);
            written += frames * channels;
            empty_reads = frames == 0 ? empty_reads + 1 : 0;
            if (!loop) {
                finished = decoder->done();
                break;
            }
            if (decoder->done()) {
                decoder->seek(loop->start);  // the loop ends past the sound
            }
        }
        if (empty_reads >= 2) {
            finished = true;
        }
        return written;
    }

    void keep_peaks(std::span<const float> samples, ma_uint32 channels) {
        float left = 0.0f;
        float right = 0.0f;
        for (std::size_t i = 0; i < samples.size(); ++i) {
            const float level = std::abs(samples[i]);
            float& side = channels > 1 && i % channels % 2 == 1 ? right : left;
            side = std::max(side, level);
        }
        if (channels == 1) {
            right = left;
        }
        // Only this thread raises them; the caller takes them away.
        peak_left = std::max(peak_left.load(), left);
        peak_right = std::max(peak_right.load(), right);
    }
};

Player::Player() = default;
Player::~Player() = default;

void Player::play(std::unique_ptr<Decoder> decoder) {
    device_.reset();
    const auto& format = decoder->format();
    auto device = std::make_unique<Device>(std::move(decoder));
    device->loop = loop_;

    ma_device_config config = ma_device_config_init(ma_device_type_playback);
    config.playback.format = ma_format_f32;
    config.playback.channels = static_cast<ma_uint32>(format.channels);
    config.sampleRate = static_cast<ma_uint32>(format.sample_rate);
    config.dataCallback = &Device::pull;
    config.pUserData = device.get();
    if (const ma_result result = ma_device_init(nullptr, &config, &device->device); result != MA_SUCCESS) {
        throw std::runtime_error(std::string("no sound device: ") + ma_result_description(result));
    }
    device->initialized = true;
    ma_device_set_master_volume(&device->device, volume_);
    if (const ma_result result = ma_device_start(&device->device); result != MA_SUCCESS) {
        throw std::runtime_error(std::string("the sound device doesn't start: ") + ma_result_description(result));
    }
    device_ = std::move(device);
}

void Player::replace(std::unique_ptr<Decoder> decoder, std::optional<Loop> loop) {
    if (loop && loop->end <= loop->start) {
        loop.reset();
    }
    loop_ = loop;
    const auto& format = decoder->format();
    if (!device_ || static_cast<int>(device_->device.playback.channels) != format.channels ||
        static_cast<int>(device_->device.sampleRate) != format.sample_rate) {
        const bool paused = device_ && device_->paused;
        play(std::move(decoder));
        set_paused(paused);
        return;
    }
    std::unique_ptr<Decoder> old;
    {
        const std::lock_guard lock(device_->mutex);
        old = std::exchange(device_->decoder, std::move(decoder));
        device_->loop = loop;
        device_->finished = device_->decoder->done();
    }
}

void Player::stop() {
    device_.reset();
}

void Player::set_paused(bool paused) {
    if (!device_ || device_->paused == paused) {
        return;
    }
    const ma_result result = paused ? ma_device_stop(&device_->device) : ma_device_start(&device_->device);
    if (result != MA_SUCCESS) {
        throw std::runtime_error(std::string("the sound device: ") + ma_result_description(result));
    }
    device_->paused = paused;
}

void Player::set_volume(float volume) {
    volume_ = std::clamp(volume, 0.0f, 1.0f);
    if (device_) {
        ma_device_set_master_volume(&device_->device, volume_);
    }
}

void Player::set_loop(std::optional<Loop> loop) {
    if (loop && loop->end <= loop->start) {
        loop.reset();
    }
    loop_ = loop;
    if (!device_) {
        return;
    }
    const std::lock_guard lock(device_->mutex);
    device_->loop = loop;
    if (loop && device_->finished) {  // played to the end: on from the loop
        device_->decoder->seek(loop->start);
        device_->finished = false;
    }
}

bool Player::loaded() const noexcept {
    return device_ != nullptr;
}

bool Player::paused() const noexcept {
    return device_ && device_->paused;
}

bool Player::finished() const noexcept {
    return device_ && device_->finished;
}

const StreamFormat* Player::format() const noexcept {
    return device_ ? &device_->decoder->format() : nullptr;
}

std::int64_t Player::position() const {
    if (!device_) {
        return 0;
    }
    const std::lock_guard lock(device_->mutex);
    return device_->decoder->position();
}

Player::Peaks Player::take_peaks() noexcept {
    if (!device_) {
        return {};
    }
    return {device_->peak_left.exchange(0.0f), device_->peak_right.exchange(0.0f)};
}

void Player::seek(std::int64_t frame) {
    if (!device_) {
        return;
    }
    const std::lock_guard lock(device_->mutex);
    device_->decoder->seek(frame);
    device_->finished = device_->decoder->done();
}

}  // namespace wq::audio
