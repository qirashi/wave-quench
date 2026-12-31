#include "audio_playback.h"

#include "application.h"
#include "qt_text.h"

#include "audio/decoder.h"
#include "core/files.h"

#include <QFileInfo>
#include <QSettings>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <cmath>
#include <exception>
#include <string>
#include <utility>

namespace wq::player {
namespace {

constexpr int kTickMs = 40;
constexpr int kDefaultVolume = 70;
const QString kVolumeKey = QStringLiteral("audio/volume");
const QString kRepeatKey = QStringLiteral("player/repeat");

float gain(int percent) {
    const float level = static_cast<float>(percent) / 100.0f;
    return level * level;
}

std::string decoder_name(const QString& path) {
    return QFileInfo(path).fileName().toUtf8().toStdString();
}

}  // namespace

AudioPlayback::AudioPlayback(QObject* parent) : QObject(parent) {
    timer_.setInterval(kTickMs);
    connect(&timer_, &QTimer::timeout, this, &AudioPlayback::tick);
    connect(&load_watcher_, &QFutureWatcher<LoadedTrack>::finished, this, &AudioPlayback::on_track_loaded);
    connect(&wave_watcher_, &QFutureWatcher<WaveResult>::finished, this, &AudioPlayback::on_wave_ready);

    volume_ = std::clamp(wq::gui::settings().value(kVolumeKey, kDefaultVolume).toInt(), 0, 100);
    unmuted_volume_ = volume_ > 0 ? volume_ : kDefaultVolume;
    repeat_ = wq::gui::settings().value(kRepeatKey, false).toBool();
    player_.set_volume(gain(volume_));
}

AudioPlayback::~AudioPlayback() {
    ++generation_;
    wave_stop_.request_stop();
    load_watcher_.waitForFinished();
    wave_watcher_.waitForFinished();
    player_.stop();
}

void AudioPlayback::load_file(const QString& path, bool auto_play) {
    const std::uint64_t generation = ++generation_;
    cancel_wave();
    timer_.stop();
    player_.stop();
    bytes_.reset();
    format_ = {};
    path_ = path;
    loading_ = true;
    emit state_changed();
    emit position_changed(0.0);

    load_watcher_.setFuture(QtConcurrent::run([path, auto_play, generation] {
        LoadedTrack result;
        result.generation = generation;
        result.path = path;
        result.auto_play = auto_play;
        try {
            auto raw = wq::read_bytes(wq::gui::to_path(path));
            auto bytes = std::make_shared<const std::vector<std::uint8_t>>(std::move(raw));
            auto decoder = std::make_unique<wq::audio::Decoder>(*bytes, decoder_name(path));
            result.format = decoder->format();
            result.bytes = std::move(bytes);
            result.sound = std::move(decoder);
        } catch (const std::exception& e) {
            result.error = wq::gui::qs(e.what());
        }
        return result;
    }));
}

void AudioPlayback::unload() {
    ++generation_;
    cancel_wave();
    timer_.stop();
    player_.stop();
    bytes_.reset();
    format_ = {};
    path_.clear();
    loading_ = false;
    emit state_changed();
    emit position_changed(0.0);
}

void AudioPlayback::on_track_loaded() {
    LoadedTrack loaded = load_watcher_.future().takeResult();
    if (loaded.generation != generation_) {
        return;
    }
    loading_ = false;
    if (!loaded.sound || !loaded.bytes) {
        bytes_.reset();
        format_ = {};
        path_.clear();
        emit failed(loaded.path, loaded.error);
        emit state_changed();
        emit position_changed(0.0);
        return;
    }

    path_ = loaded.path;
    bytes_ = std::move(loaded.bytes);
    format_ = loaded.format;

    if (loaded.auto_play) {
        try {
            player_.play(std::move(loaded.sound));
            timer_.start();
        } catch (const std::exception& e) {
            emit failed(path_, wq::gui::qs(e.what()));
            emit state_changed();
            emit position_changed(0.0);
            return;
        }
    }

    emit track_loaded(path_, format_);
    emit state_changed();
    emit position_changed(position());
    start_wave(bytes_, path_, loaded.generation);
}

void AudioPlayback::start_wave(const std::shared_ptr<const std::vector<std::uint8_t>>& bytes, const QString& path,
                               std::uint64_t generation) {
    wave_stop_ = std::stop_source{};
    const auto stop = wave_stop_.get_token();
    const std::string name = decoder_name(path);
    wave_watcher_.setFuture(QtConcurrent::run([bytes, name, stop, generation] {
        WaveResult result;
        result.generation = generation;
        result.data =
            wq::gui::analyze_wave([&] { return std::make_unique<wq::audio::Decoder>(*bytes, name); }, false, stop);
        return result;
    }));
}

void AudioPlayback::cancel_wave() {
    wave_stop_.request_stop();
}

void AudioPlayback::on_wave_ready() {
    const WaveResult result = wave_watcher_.result();
    if (result.generation != generation_) {
        return;
    }
    emit wave_ready(result.data);
}

void AudioPlayback::toggle_play_pause() {
    if (loading_) {
        return;
    }
    if (player_.loaded()) {
        try {
            if (player_.finished()) {
                player_.seek(0);
                player_.set_paused(false);
                timer_.start();
                emit position_changed(0.0);
            } else {
                const bool next_paused = !player_.paused();
                player_.set_paused(next_paused);
                if (next_paused) {
                    timer_.stop();
                } else {
                    timer_.start();
                }
            }
            emit state_changed();
        } catch (const std::exception& e) {
            emit failed(path_, wq::gui::qs(e.what()));
            stop();
        }
        return;
    }
    if (bytes_) {
        play_from(0.0);
    }
}

void AudioPlayback::play_from(double seconds) {
    if (!bytes_) {
        return;
    }
    try {
        auto decoder = std::make_unique<wq::audio::Decoder>(*bytes_, decoder_name(path_));
        const auto& fmt = decoder->format();
        if (seconds > 0.0 && fmt.sample_rate > 0) {
            const auto target =
                std::clamp<std::int64_t>(static_cast<std::int64_t>(seconds * fmt.sample_rate), 0, fmt.samples);
            decoder->seek(target);
        }
        player_.play(std::move(decoder));
        timer_.start();
        emit state_changed();
        emit position_changed(position());
    } catch (const std::exception& e) {
        emit failed(path_, wq::gui::qs(e.what()));
        stop();
    }
}

void AudioPlayback::stop() {
    const bool was_active = player_.loaded();
    timer_.stop();
    player_.stop();
    if (was_active) {
        emit state_changed();
    }
    emit position_changed(0.0);
}

void AudioPlayback::seek(double seconds) {
    const double total = duration();
    if (total <= 0.0) {
        return;
    }
    const double clamped = std::clamp(seconds, 0.0, total);
    if (player_.loaded()) {
        if (const auto* fmt = player_.format()) {
            player_.seek(static_cast<std::int64_t>(clamped * fmt->sample_rate));
            emit position_changed(position());
        }
    } else if (bytes_) {
        play_from(clamped);
    }
}

void AudioPlayback::set_volume(int percent) {
    percent = std::clamp(percent, 0, 100);
    if (percent == volume_) {
        return;
    }
    volume_ = percent;
    if (percent > 0) {
        unmuted_volume_ = percent;
    }
    player_.set_volume(gain(percent));
    wq::gui::settings().setValue(kVolumeKey, percent);
    emit volume_changed(percent);
}

void AudioPlayback::toggle_mute() {
    set_volume(volume_ > 0 ? 0 : unmuted_volume_);
}

void AudioPlayback::set_repeat(bool repeat) {
    if (repeat_ == repeat) {
        return;
    }
    repeat_ = repeat;
    wq::gui::settings().setValue(kRepeatKey, repeat_);
    wq::gui::settings().sync();
}

double AudioPlayback::position() const {
    const auto* fmt = player_.format();
    return fmt && fmt->sample_rate > 0 ? static_cast<double>(player_.position()) / fmt->sample_rate : 0.0;
}

double AudioPlayback::duration() const {
    if (const auto* fmt = player_.format()) {
        return fmt->seconds();
    }
    return format_.seconds();
}

wq::audio::Player::Peaks AudioPlayback::take_peaks() {
    auto peaks = player_.take_peaks();
    const float level = gain(volume_);
    return {peaks.left * level, peaks.right * level};
}

std::optional<std::array<float, wq::audio::kSpectrumBands>> AudioPlayback::take_spectrum() const {
    if (!playing()) {
        return std::nullopt;
    }
    std::array<float, wq::audio::kSpectrumFftSize> samples{};
    int sample_rate = 0;
    if (!player_.copy_recent_samples(samples, sample_rate)) {
        return std::nullopt;
    }
    return wq::audio::compute_spectrum(samples, sample_rate);
}

void AudioPlayback::tick() {
    if (player_.finished()) {
        if (repeat_) {
            player_.seek(0);
            emit position_changed(0.0);
            return;
        }
        stop();
        emit track_finished();
        return;
    }
    emit position_changed(position());
}

}  // namespace wq::player
