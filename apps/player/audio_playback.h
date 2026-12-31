#pragma once

#include "audio/player.h"
#include "audio/spectrum.h"
#include "transport_parts.h"

#include <QFutureWatcher>
#include <QObject>
#include <QString>
#include <QTimer>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <stop_token>
#include <vector>

namespace wq::player {

class AudioPlayback final : public QObject {
    Q_OBJECT

public:
    explicit AudioPlayback(QObject* parent = nullptr);
    ~AudioPlayback() override;

    void load_file(const QString& path, bool auto_play = true);
    void unload();

    void toggle_play_pause();
    void play_from(double seconds);
    void stop();
    void seek(double seconds);

    void set_volume(int percent);
    void toggle_mute();
    int volume() const noexcept { return volume_; }
    bool muted() const noexcept { return volume_ == 0; }

    void set_repeat(bool repeat);
    bool repeat() const noexcept { return repeat_; }

    bool has_track() const noexcept { return bytes_ != nullptr; }
    bool loading() const noexcept { return loading_; }
    bool active() const noexcept { return player_.loaded() || loading_; }
    bool playing() const noexcept { return player_.loaded() && !player_.paused() && !player_.finished(); }
    bool paused() const noexcept { return player_.loaded() && player_.paused(); }

    double position() const;
    double duration() const;

    const QString& path() const noexcept { return path_; }
    const wq::audio::StreamFormat& format() const noexcept { return format_; }

    wq::audio::Player::Peaks take_peaks();
    std::optional<std::array<float, wq::audio::kSpectrumBands>> take_spectrum() const;

signals:
    void track_loaded(const QString& path, const wq::audio::StreamFormat& format);
    void wave_ready(const wq::gui::WaveData& data);
    void failed(const QString& path, const QString& error);
    void state_changed();
    void position_changed(double seconds);
    void volume_changed(int percent);
    void track_finished();

private:
    struct LoadedTrack {
        std::uint64_t generation = 0;
        QString path;
        bool auto_play = true;
        std::shared_ptr<const std::vector<std::uint8_t>> bytes;
        std::unique_ptr<wq::audio::SoundSource> sound;
        wq::audio::StreamFormat format;
        QString error;
    };

    struct WaveResult {
        std::uint64_t generation = 0;
        wq::gui::WaveData data;
    };

    void start_wave(const std::shared_ptr<const std::vector<std::uint8_t>>& bytes, const QString& path,
                    std::uint64_t generation);
    void cancel_wave();
    void on_track_loaded();
    void on_wave_ready();
    void tick();

    wq::audio::Player player_;
    QTimer timer_;
    QFutureWatcher<LoadedTrack> load_watcher_;
    QFutureWatcher<WaveResult> wave_watcher_;
    std::stop_source wave_stop_;

    std::uint64_t generation_ = 0;
    QString path_;
    std::shared_ptr<const std::vector<std::uint8_t>> bytes_;
    wq::audio::StreamFormat format_;
    bool loading_ = false;
    int volume_ = 70;
    int unmuted_volume_ = 70;
    bool repeat_ = false;
};

}  // namespace wq::player
