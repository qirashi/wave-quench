#pragma once

#include "audio/batch_convert.h"

#include <QDialog>
#include <QFutureWatcher>

#include <stop_token>
#include <string>
#include <variant>

class QLineEdit;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;

// Utilities: the sound files of one folder converted into another, in WAV,
// FLAC, Ogg Vorbis, MP3 or a new .wem (also like a sample .wem), with the
// subfolders and their structure; existing files are replaced. Reads what the decoder reads:
// .wem, WAV, Ogg, FLAC, MP3, M4A, Opus... A window of its own, apart from
// the open banks.

namespace wq::gui {

class EncodeSettingsWidget;

class SoundConverter : public QDialog {
public:
    explicit SoundConverter(QWidget* parent);
    ~SoundConverter() override;

protected:
    void closeEvent(QCloseEvent* event) override;
    void reject() override;

private:
    using Result = std::variant<wq::audio::ConvertReport, std::string>;

    QWidget* folder_row(QLineEdit* edit, const QString& kind, const QString& title);
    void start();
    void stop();
    void finished();
    void set_running(bool running);
    void log(const QString& line);

    QLineEdit* input_ = nullptr;
    QLineEdit* output_ = nullptr;
    EncodeSettingsWidget* encoding_ = nullptr;
    QProgressBar* progress_ = nullptr;
    QPlainTextEdit* log_ = nullptr;
    QPushButton* start_ = nullptr;
    QPushButton* stop_ = nullptr;
    QPushButton* open_ = nullptr;

    QFutureWatcher<Result> watcher_;
    std::stop_source stop_source_;
    bool close_when_done_ = false;
};

}  // namespace wq::gui
