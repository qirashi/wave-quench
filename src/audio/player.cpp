#include "audio/player.hpp"

#include <miniaudio.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>

namespace wwtools::audio {

struct Player::Device {
    ma_device device{};
    bool initialized = false;
    bool paused = false;
    std::unique_ptr<Decoder> decoder;
    std::mutex mutex;  // the decoder, between the device thread and the caller
    std::atomic<bool> finished = false;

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
                    written = self.decoder->read(out) * device->playback.channels;
                    self.finished = self.decoder->done();
                } catch (const std::runtime_error&) {
                    self.finished = true;
                }
            }
        }
        std::fill(out.begin() + static_cast<std::ptrdiff_t>(written), out.end(), 0.0f);
    }
};

Player::Player() = default;
Player::~Player() = default;

void Player::play(std::unique_ptr<Decoder> decoder) {
    device_.reset();
    const auto& format = decoder->format();
    auto device = std::make_unique<Device>(std::move(decoder));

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

void Player::seek(std::int64_t frame) {
    if (!device_) {
        return;
    }
    const std::lock_guard lock(device_->mutex);
    device_->decoder->seek(frame);
    device_->finished = device_->decoder->done();
}

}  // namespace wwtools::audio
