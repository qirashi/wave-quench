#include "sound_converter.h"

#include "blocks.h"
#include "encode_settings.h"
#include "gui_text.h"
#include "layout_memory.h"
#include "qt_text.h"
#include "title_bar.h"

#include "audio/replacement.h"
#include "core/files.h"

#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <exception>

namespace wq::gui {
namespace {

const QString kInputKey = QStringLiteral("converter/input");
const QString kOutputKey = QStringLiteral("converter/output");
constexpr int kMaxFailuresShown = 200;

QString extensions_text() {
    QStringList list{QStringLiteral("wem")};
    for (const auto extension : wq::audio::sound_extensions()) {
        list << qs(extension);
    }
    return list.join(QStringLiteral(", "));
}

QLabel* section_title(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setObjectName(QStringLiteral("sectionTitle"));
    return label;
}

}  // namespace

SoundConverter::SoundConverter(QWidget* parent) : QDialog(parent) {
    setWindowTitle(tx(Text::ConverterSoundConverter));
    setAttribute(Qt::WA_DeleteOnClose);
    resize(640, 600);

    input_ = new QLineEdit(this);
    input_->setText(settings().value(kInputKey).toString());
    output_ = new QLineEdit(this);
    output_->setText(settings().value(kOutputKey).toString());

    auto* folders = new QFormLayout;
    folders->addRow(tx(Text::ConverterFrom), folder_row(input_, QStringLiteral("converter-input"), tx(Text::ConverterFolderWithSounds)));
    folders->addRow(tx(Text::ConverterTo), folder_row(output_, QStringLiteral("converter-output"), tx(Text::ConverterFolderForTheResult)));
    auto* readable = new QLabel(tx(Text::ConverterRead).arg(extensions_text()), this);
    readable->setObjectName(QStringLiteral("muted"));
    readable->setWordWrap(true);

    encoding_ = new EncodeSettingsWidget(false, QStringLiteral("converter"), this);

    progress_ = new QProgressBar(this);
    progress_->setTextVisible(false);
    progress_->setFixedHeight(8);
    progress_->setValue(0);
    log_ = new QPlainTextEdit(this);
    log_->setReadOnly(true);
    log_->setPlaceholderText(tx(Text::ConverterTheReportGoesHereHowMany));

    start_ = new QPushButton(tx(Text::ConverterConvert), this);
    start_->setObjectName(QStringLiteral("primaryButton"));
    start_->setDefault(true);
    stop_ = new QPushButton(tx(Text::CommonStop), this);
    open_ = new QPushButton(tx(Text::ConverterOpenTheResultFolder), this);
    auto* close = new QPushButton(tx(Text::CommonClose), this);
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(open_);
    buttons->addStretch();
    buttons->addWidget(stop_);
    buttons->addWidget(start_);
    buttons->addWidget(close);

    auto* content = new QVBoxLayout;
    content->setContentsMargins(12, 10, 12, 12);
    content->setSpacing(10);
    content->addWidget(section_title(tx(Text::ConverterFolders), this));
    content->addLayout(folders);
    content->addWidget(readable);
    content->addWidget(section_title(tx(Text::CommonFormat), this));
    content->addWidget(encoding_);
    content->addWidget(progress_);
    content->addWidget(text_block(log_, this), 1);
    content->addLayout(buttons);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    outer->addWidget(install_title_bar(this));
    outer->addLayout(content, 1);
    remember_geometry(this, QStringLiteral("converter"));

    connect(start_, &QPushButton::clicked, this, &SoundConverter::start);
    connect(stop_, &QPushButton::clicked, this, &SoundConverter::stop);
    connect(close, &QPushButton::clicked, this, &QDialog::close);
    connect(open_, &QPushButton::clicked, this, [this] {
        if (QDir(output_->text()).exists()) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(output_->text()));
        }
    });
    connect(&watcher_, &QFutureWatcherBase::finished, this, &SoundConverter::finished);
    set_running(false);
}

SoundConverter::~SoundConverter() {
    stop_source_.request_stop();
    watcher_.waitForFinished();
}

QWidget* SoundConverter::folder_row(QLineEdit* edit, const QString& kind, const QString& title) {
    auto* row = new QWidget(this);
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* browse = new QPushButton(tx(Text::CommonBrowse), row);
    layout->addWidget(edit, 1);
    layout->addWidget(browse);
    connect(browse, &QPushButton::clicked, this, [this, edit, kind, title] {
        const QString start = edit->text().isEmpty() ? last_folder(kind) : edit->text();
        const QString folder = QFileDialog::getExistingDirectory(this, title, start);
        if (!folder.isEmpty()) {
            remember_folder(kind, folder);
            edit->setText(QDir::toNativeSeparators(folder));
        }
    });
    return row;
}

void SoundConverter::start() {
    const QString input = input_->text().trimmed();
    const QString output = output_->text().trimmed();
    if (input.isEmpty() || !QDir(input).exists()) {
        log(tx(Text::ConverterSelectTheFolderWithSounds));
        return;
    }
    if (output.isEmpty()) {
        log(tx(Text::ConverterSelectTheFolderForTheResult));
        return;
    }
    const auto settings = encoding_->settings();
    if (!settings) {
        return;
    }
    const QString like = encoding_->wem_like();
    if (!like.isEmpty() && !QFileInfo(like).isFile()) {
        log(tx(Text::ConverterNoSampleWem).arg(QDir::toNativeSeparators(like)));
        return;
    }
    wq::gui::settings().setValue(kInputKey, input);
    wq::gui::settings().setValue(kOutputKey, output);
    encoding_->save();

    log_->clear();
    const QString format = qs(wq::audio::extension(settings->format)).toUpper();
    log(QStringLiteral("%1 → %2, %3…")
            .arg(QDir::toNativeSeparators(input), QDir::toNativeSeparators(output),
                 like.isEmpty() ? format : tx(Text::ConverterLikeSample).arg(format, QFileInfo(like).fileName())));
    progress_->setRange(0, 0);
    stop_source_ = std::stop_source();
    set_running(true);

    const auto in = to_path(input);
    const auto out = to_path(output);
    const auto like_path = to_path(like);
    const std::stop_token token = stop_source_.get_token();
    watcher_.setFuture(QtConcurrent::run([this, in, out, like_path, encode = *settings, token]() mutable -> Result {
        try {
            if (!like_path.empty()) {
                encode.wem_like = wq::read_bytes(like_path);
            }
            const auto jobs = wq::audio::plan_folder(in, out, encode.format, true);
            return wq::audio::convert_files(jobs, encode, true,
                                                 [this](std::size_t done, std::size_t total) {
                                                     QMetaObject::invokeMethod(
                                                         progress_,
                                                         [bar = progress_, done, total] {
                                                             bar->setRange(0, static_cast<int>(total));
                                                             bar->setValue(static_cast<int>(done));
                                                         },
                                                         Qt::QueuedConnection);
                                                 },
                                                 token);
        } catch (const std::exception& e) {
            return std::string(e.what());
        }
    }));
}

void SoundConverter::stop() {
    stop_source_.request_stop();
    stop_->setEnabled(false);
    log(tx(Text::CommonStoppingTheFilesAlreadyInWork));
}

void SoundConverter::finished() {
    set_running(false);
    if (close_when_done_) {
        close();
        return;
    }
    const Result result = watcher_.result();
    if (const auto* error = std::get_if<std::string>(&result)) {
        progress_->setRange(0, 1);
        progress_->setValue(0);
        log(tx(Text::ConverterError).arg(qs(*error)));
        return;
    }
    const auto& report = std::get<wq::audio::ConvertReport>(result);
    int shown = 0;
    for (const auto& failure : report.failures) {
        if (++shown > kMaxFailuresShown) {
            log(tx(Text::ConverterAndMoreWithErrors).arg(report.failures.size() - kMaxFailuresShown));
            break;
        }
        log(tx(Text::ConverterNotConverted).arg(QDir::toNativeSeparators(qs(failure.source)), qs(failure.error)));
    }
    if (report.converted + report.skipped + report.failures.size() == 0 && !report.cancelled) {
        progress_->setRange(0, 1);
        log(tx(Text::ConverterNoSoundsInTheFolder));
        return;
    }
    log(tx(Text::ConverterConvertedSkippedAlreadyThereWithErrors)
            .arg(report.cancelled ? tx(Text::CommonStopped) : QString())
            .arg(report.converted)
            .arg(report.skipped)
            .arg(report.failures.size()));
}

void SoundConverter::set_running(bool running) {
    start_->setEnabled(!running);
    stop_->setEnabled(running);
    input_->setEnabled(!running);
    output_->setEnabled(!running);
    encoding_->setEnabled(!running);
}

void SoundConverter::log(const QString& line) {
    log_->appendPlainText(line);
}

// While it works the window stops it and closes when the files in work are
// written.
void SoundConverter::closeEvent(QCloseEvent* event) {
    if (watcher_.isRunning()) {
        close_when_done_ = true;
        stop();
        event->ignore();
        return;
    }
    QDialog::closeEvent(event);
}

void SoundConverter::reject() {
    if (watcher_.isRunning()) {
        close_when_done_ = true;
        stop();
        return;
    }
    QDialog::reject();
}

}  // namespace wq::gui
