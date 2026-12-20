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
    std::unique_ptr<SoundSource> sound;
    std::mutex mutex;  // the sound, between the device thread and the caller
    std::atomic<bool> finished = false;
    std::atomic<std::int64_t> position = 0;
    std::atomic<float> peak_left = 0.0f;
    std::atomic<float> peak_right = 0.0f;

    explicit Device(std::unique_ptr<SoundSource> source)
        : sound(std::move(source)), position(sound ? sound->position() : 0) {}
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
            const std::unique_lock lock(self.mutex, std::try_to_lock);
            if (lock.owns_lock() && !self.finished) {
                try {
                    written = self.sound->read(out) * device->playback.channels;
                    self.position.store(self.sound->position(), std::memory_order_relaxed);
                    self.finished = self.sound->done();
                } catch (const std::exception&) {
                    // anything escaping a callback of the device thread ends the program
                    self.finished = true;
                }
            }
        }
        std::fill(out.begin() + static_cast<std::ptrdiff_t>(written), out.end(), 0.0f);
        self.keep_peaks(out.first(written), device->playback.channels);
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
        // Raise without losing a concurrent take_peaks() reset.
        const auto raise_peak = [](std::atomic<float>& target, float value) noexcept {
            float current = target.load(std::memory_order_relaxed);
            while (value > current && !target.compare_exchange_weak(current, value, std::memory_order_relaxed)) {
            }
        };
        raise_peak(peak_left, left);
        raise_peak(peak_right, right);
    }
};

Player::Player() = default;
Player::~Player() = default;

void Player::play(std::unique_ptr<SoundSource> sound) {
    device_.reset();
    const auto& format = sound->format();
    auto device = std::make_unique<Device>(std::move(sound));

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

void Player::replace(std::unique_ptr<SoundSource> sound) {
    const auto& format = sound->format();
    if (!device_ || static_cast<int>(device_->device.playback.channels) != format.channels ||
        static_cast<int>(device_->device.sampleRate) != format.sample_rate) {
        const bool paused = device_ && device_->paused;
        if (device_) {  // the same time at another rate
            sound->seek(position() * format.sample_rate / static_cast<std::int64_t>(device_->device.sampleRate));
        }
        play(std::move(sound));
        set_paused(paused);
        return;
    }
    std::unique_ptr<SoundSource> old;  // let go after the lock
    {
        const std::lock_guard lock(device_->mutex);
        sound->continue_from(*device_->sound);
        old = std::exchange(device_->sound, std::move(sound));
        device_->position.store(device_->sound->position(), std::memory_order_relaxed);
        device_->finished = device_->sound->done();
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
    return device_ ? &device_->sound->format() : nullptr;
}

std::int64_t Player::position() const {
    return device_ ? device_->position.load(std::memory_order_relaxed) : 0;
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
    device_->sound->seek(frame);
    device_->position.store(device_->sound->position(), std::memory_order_relaxed);
    device_->finished = device_->sound->done();
}

}  // namespace wq::audio
