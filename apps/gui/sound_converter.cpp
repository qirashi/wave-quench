#include "sound_converter.hpp"

#include "blocks.hpp"
#include "encode_settings.hpp"
#include "qt_text.hpp"
#include "title_bar.hpp"

#include "audio/replacement.hpp"

#include <QCloseEvent>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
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

namespace wwgui {
namespace {

const QString kInputKey = QStringLiteral("converter/input");
const QString kOutputKey = QStringLiteral("converter/output");
constexpr int kMaxFailuresShown = 200;

QString extensions_text() {
    QStringList list{QStringLiteral("wem")};
    for (const auto extension : wwtools::audio::sound_extensions()) {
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
    setWindowTitle(tr("Конвертер звука"));
    setAttribute(Qt::WA_DeleteOnClose);
    resize(640, 600);

    input_ = new QLineEdit(this);
    input_->setText(settings().value(kInputKey).toString());
    output_ = new QLineEdit(this);
    output_->setText(settings().value(kOutputKey).toString());

    auto* folders = new QFormLayout;
    folders->addRow(tr("Откуда:"), folder_row(input_, QStringLiteral("converter-input"), tr("Папка со звуками")));
    folders->addRow(tr("Куда:"), folder_row(output_, QStringLiteral("converter-output"), tr("Папка для результата")));
    auto* readable = new QLabel(tr("Читаются: %1.").arg(extensions_text()), this);
    readable->setObjectName(QStringLiteral("muted"));
    readable->setWordWrap(true);

    encoding_ = new EncodeSettingsWidget(false, QStringLiteral("converter"), this);

    progress_ = new QProgressBar(this);
    progress_->setTextVisible(false);
    progress_->setFixedHeight(8);
    progress_->setValue(0);
    log_ = new QPlainTextEdit(this);
    log_->setReadOnly(true);
    log_->setPlaceholderText(tr("Здесь будет отчёт: сколько файлов переведено и что не получилось."));

    start_ = new QPushButton(tr("Конвертировать"), this);
    start_->setObjectName(QStringLiteral("primaryButton"));
    start_->setDefault(true);
    stop_ = new QPushButton(tr("Остановить"), this);
    open_ = new QPushButton(tr("Открыть папку результата"), this);
    auto* close = new QPushButton(tr("Закрыть"), this);
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(open_);
    buttons->addStretch();
    buttons->addWidget(stop_);
    buttons->addWidget(start_);
    buttons->addWidget(close);

    auto* content = new QVBoxLayout;
    content->setContentsMargins(12, 10, 12, 12);
    content->setSpacing(10);
    content->addWidget(section_title(tr("Папки"), this));
    content->addLayout(folders);
    content->addWidget(readable);
    content->addWidget(section_title(tr("Формат"), this));
    content->addWidget(encoding_);
    content->addWidget(progress_);
    content->addWidget(text_block(log_, this), 1);
    content->addLayout(buttons);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    outer->addWidget(installTitleBar(this));
    outer->addLayout(content, 1);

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
    auto* browse = new QPushButton(tr("Обзор…"), row);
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
        log(tr("Выберите папку со звуками."));
        return;
    }
    if (output.isEmpty()) {
        log(tr("Выберите папку для результата."));
        return;
    }
    const auto settings = encoding_->settings();
    if (!settings) {
        return;
    }
    wwgui::settings().setValue(kInputKey, input);
    wwgui::settings().setValue(kOutputKey, output);
    encoding_->save();

    log_->clear();
    log(tr("%1 → %2, %3…")
            .arg(QDir::toNativeSeparators(input), QDir::toNativeSeparators(output),
                 qs(wwtools::audio::extension(settings->format)).toUpper()));
    progress_->setRange(0, 0);
    stop_source_ = std::stop_source();
    set_running(true);

    const auto in = to_path(input);
    const auto out = to_path(output);
    const std::stop_token token = stop_source_.get_token();
    watcher_.setFuture(QtConcurrent::run([this, in, out, encode = *settings,
                                          token]() -> Result {
        try {
            const auto jobs = wwtools::audio::plan_folder(in, out, encode.format, true);
            return wwtools::audio::convert_files(jobs, encode, true,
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
    log(tr("Останавливается: файлы, что уже в работе, допишутся…"));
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
        log(tr("Ошибка: %1").arg(qs(*error)));
        return;
    }
    const auto& report = std::get<wwtools::audio::ConvertReport>(result);
    int shown = 0;
    for (const auto& failure : report.failures) {
        if (++shown > kMaxFailuresShown) {
            log(tr("…и ещё %1 с ошибками").arg(report.failures.size() - kMaxFailuresShown));
            break;
        }
        log(tr("Не переведён %1: %2").arg(QDir::toNativeSeparators(qs(failure.source)), qs(failure.error)));
    }
    if (report.converted + report.skipped + report.failures.size() == 0 && !report.cancelled) {
        progress_->setRange(0, 1);
        log(tr("В папке нет звуков."));
        return;
    }
    log(tr("%1Переведено %2, пропущено (уже были) %3, с ошибками %4.")
            .arg(report.cancelled ? tr("Остановлено. ") : QString())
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

}  // namespace wwgui
