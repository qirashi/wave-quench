#include "fnv_dialog.h"
#include "core/fnv_search.h"
#include "gui_text.h"
#include "name_base_store.h"
#include "qt_text.h"
#include "session.h"

#include <wwiser/fnv.h>

#include <QApplication>
#include <QClipboard>
#include <QCheckBox>
#include <QElapsedTimer>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QFutureWatcher>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QTreeWidget>
#include <QProgressBar>
#include <QPushButton>
#include <QSpinBox>
#include <QTabBar>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <atomic>
#include <memory>
#include <thread>
#include <mutex>
#include <vector>
#include <algorithm>
#include <initializer_list>

namespace wq::gui {
namespace {
struct Search : FnvSearch {
    std::mutex mutex;
    QStringList matches;
    bool error = false;
};

void check(Search& job, const QByteArray& name, quint32 id) {
    ++job.checked;
    if (name.isEmpty() || wwiser::fnv::hash(std::string_view(name.constData(), name.size())) != id) {
        return;
    }
    const auto text = QString::fromUtf8(name);
    std::lock_guard lock(job.mutex);
    if (job.matches.size() < 1000 && !job.matches.contains(text, Qt::CaseInsensitive)) {
        job.matches.append(text);
        if (job.matches.size() >= 1000) {
            job.stop = true;
        }
    }
}

void scan(Search& job, const QString& path, quint32 id) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        job.error = true;
        return;
    }
    while (!job.stop && !file.atEnd()) {
        auto line = file.readLine().trimmed();
        if (line.startsWith("\xef\xbb\xbf")) {
            line.remove(0, 3);
        }
        if (!line.startsWith('@') && !line.startsWith('#')) {
            check(job, line, id);
        }
    }
}

}

void show_fnv_dialog(QWidget* parent, Session& session, const QString& initial) {
    QDialog dialog(parent);
    dialog.setWindowTitle(tx(Text::FnvTitle));
    dialog.resize(540, 560);
    auto* layout = new QVBoxLayout(&dialog);
    auto* tabs = new QTabBar(&dialog);
    tabs->setDrawBase(false);
    tabs->setExpanding(false);
    auto* pages = new QStackedWidget(&dialog);
    layout->setSpacing(6);
    layout->addWidget(tabs);
    layout->addWidget(pages, 1);
    QObject::connect(tabs, &QTabBar::currentChanged, pages, &QStackedWidget::setCurrentIndex);
    auto* hash_page = new QWidget(pages);
    auto* hash_form = new QFormLayout(hash_page);
    auto* name = new QLineEdit(hash_page);
    auto* dec = new QLineEdit(hash_page);
    auto* hex = new QLineEdit(hash_page);
    dec->setReadOnly(true);
    hex->setReadOnly(true);
    add_localized_row(*hash_form, Text::FnvName, name);
    hash_form->addRow(QStringLiteral("DEC"), dec);
    hash_form->addRow(QStringLiteral("HEX"), hex);
    auto* copy = new QPushButton(tx(Text::ContentsCopyId) + QStringLiteral(" (DEC)"), hash_page);
    auto* copy_hex = new QPushButton(tx(Text::ContentsCopyId) + QStringLiteral(" (HEX)"), hash_page);
    hash_form->addRow(copy, copy_hex);
    hash_form->addRow(new QLabel(QStringLiteral("Wwise · FNV-1 · 32 bit · ASCII lowercase"), hash_page));
    const auto update_hash = [=] {
        const auto bytes = name->text().toUtf8();
        const auto id = wwiser::fnv::hash(std::string_view(bytes.constData(), bytes.size()));
        dec->setText(QString::number(id));
        hex->setText(QStringLiteral("0x") + QString::number(id, 16).rightJustified(8, QLatin1Char('0')).toUpper());
    };
    QObject::connect(name, &QLineEdit::textChanged, &dialog, update_hash);
    QObject::connect(copy, &QPushButton::clicked, &dialog, [=] { QApplication::clipboard()->setText(dec->text()); });
    QObject::connect(copy_hex, &QPushButton::clicked, &dialog, [=] { QApplication::clipboard()->setText(hex->text()); });
    update_hash();
    pages->addWidget(hash_page);
    tabs->addTab(tx(Text::FnvHash));

    auto* page = new QWidget(pages);
    auto* form = new QFormLayout(page);
    auto* id_edit = new QLineEdit(initial, page);
    auto* prefix = new QLineEdit(page);
    auto* suffix = new QLineEdit(page);
    auto* minimum = new QSpinBox(page);
    auto* maximum = new QSpinBox(page);
    minimum->setRange(0, 12);
    maximum->setRange(0, 12);
    minimum->setValue(1);
    maximum->setValue(8);
    auto* lengths = new QWidget(page);
    auto* length_layout = new QHBoxLayout(lengths);
    length_layout->setContentsMargins(0, 0, 0, 0);
    length_layout->addWidget(minimum);
    length_layout->addWidget(new QLabel(QStringLiteral("—"), lengths));
    length_layout->addWidget(maximum);
    length_layout->addStretch();
    minimum->setFixedWidth(72);
    maximum->setFixedWidth(72);
    auto* letters = new QCheckBox(QStringLiteral("a–z"), page);
    auto* digits = new QCheckBox(QStringLiteral("0–9"), page);
    auto* underscore = new QCheckBox(QStringLiteral("_"), page);
    auto* alphabet = new QWidget(page);
    auto* alphabet_layout = new QHBoxLayout(alphabet);
    alphabet_layout->setContentsMargins(0, 0, 0, 0);
    for (auto* box : {letters, digits, underscore}) {
        box->setChecked(true);
        alphabet_layout->addWidget(box);
    }
    alphabet_layout->addStretch();
    auto* heuristic = localized(new QCheckBox(page), Text::FnvHeuristic);
    heuristic->setChecked(true);
    auto* bases = localized(new QCheckBox(page), Text::FnvBases);
    bases->setChecked(true);
    auto* generate = localized(new QCheckBox(page), Text::FnvBrute);
    generate->setChecked(true);
    auto* start = localized(new QPushButton(page), Text::FnvStart);
    auto* stop = localized(new QPushButton(page), Text::FnvStop);
    auto* progress = new QProgressBar(page);
    progress->setRange(0, 0);
    progress->hide();
    auto* status = new QLabel(page);
    auto* results = new QTreeWidget(page);
    results->setRootIsDecorated(false);
    bind_ui_text(results, [results] { results->setHeaderLabels({tx(Text::FnvName), tx(Text::FnvLength)}); });
    results->header()->setStretchLastSection(false);
    results->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    results->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    auto* save = localized(new QPushButton(page), Text::FnvSave);
    save->setText(tx(Text::FnvSave) + QStringLiteral(" — fnv-found.wqn"));
    save->setToolTip(QDir(user_bases_folder()).filePath(QStringLiteral("fnv-found.wqn")));
    auto* actions = new QWidget(page);
    auto* actions_layout = new QHBoxLayout(actions);
    actions_layout->setContentsMargins(0, 0, 0, 0);
    actions_layout->addWidget(start, 1);
    actions_layout->addWidget(stop, 1);
    add_localized_row(*form, Text::FnvId, id_edit);
    add_localized_row(*form, Text::FnvPrefix, prefix);
    add_localized_row(*form, Text::FnvSuffix, suffix);
    add_localized_row(*form, Text::FnvRange, lengths);
    add_localized_row(*form, Text::FnvAlphabet, alphabet);
    form->addRow(heuristic);
    form->addRow(bases);
    form->addRow(generate);
    form->addRow(actions);
    form->addRow(progress);
    form->addRow(status);
    form->addRow(results);
    form->addRow(save);
    auto* warning = new QLabel(tx(Text::FnvWarning) + QStringLiteral(" ") + tx(Text::FnvLimit), page);
    warning->setWordWrap(true);
    form->addRow(warning);
    pages->addWidget(page);
    tabs->addTab(tx(Text::FnvFind));
    if (!initial.isEmpty()) {
        tabs->setCurrentIndex(1);
    }
    std::shared_ptr<Search> job;
    QFutureWatcher<void> watcher;
    QTimer timer;
    QElapsedTimer elapsed;
    timer.setInterval(200);
    const auto refresh = [&] {
        if (!job) return;
        std::lock_guard lock(job->mutex);
        while (results->topLevelItemCount() < job->matches.size()) {
            const auto& match = job->matches.at(results->topLevelItemCount());
            new QTreeWidgetItem(results, {match, QString::number(match.size())});
        }
        const auto checked = job->checked.load();
        const auto speed = checked * 1000.0 / std::max<qint64>(1, elapsed.elapsed());
        const QLocale locale;
        status->setText(tx(Text::FnvDone).arg(locale.toString(static_cast<qulonglong>(checked)))
                            .arg(locale.toString(results->topLevelItemCount())) +
                        QStringLiteral(" · ") + tx(Text::FnvSpeed).arg(locale.toString(speed, 'f', 0)));
    };
    const auto running = [&](bool active) {
        for (QWidget* widget : std::initializer_list<QWidget*>{id_edit, prefix, suffix, lengths, alphabet, heuristic, bases, generate, start, save}) {
            widget->setEnabled(!active);
        }
        stop->setEnabled(active);
        progress->setVisible(active);
    };
    running(false);
    QObject::connect(&timer, &QTimer::timeout, &dialog, refresh);
    QObject::connect(&watcher, &QFutureWatcher<void>::finished, &dialog, [&] {
        timer.stop();
        refresh();
        running(false);
        if (job->error) QMessageBox::warning(&dialog, tx(Text::FnvTitle), tx(Text::FnvFileError));
    });
    QObject::connect(stop, &QPushButton::clicked, &dialog, [&] { if (job) job->stop = true; });
    QObject::connect(start, &QPushButton::clicked, &dialog, [&] {
        bool ok = false;
        const auto raw = id_edit->text().trimmed();
        const auto id = raw.toUInt(&ok, raw.startsWith(QStringLiteral("0x"), Qt::CaseInsensitive) ? 16 : 10);
        const auto pre = prefix->text().toUtf8();
        const auto post = suffix->text().toUtf8();
        QByteArray chars;
        if (letters->isChecked()) chars += "abcdefghijklmnopqrstuvwxyz";
        if (digits->isChecked()) chars += "0123456789";
        if (underscore->isChecked()) chars += "_";
        const bool brute = generate->isChecked();
        const bool filter = heuristic->isChecked();
        const int min_length = minimum->value();
        const int max_length = maximum->value();
        if (!ok || (!brute && !bases->isChecked()) ||
            (brute && (chars.isEmpty() || min_length > max_length))) {
            QMessageBox::warning(&dialog, tx(Text::FnvTitle), tx(Text::FnvInvalid));
            return;
        }
        QStringList files;
        if (bases->isChecked()) {
            for (const auto& entry : list_name_bases()) {
                if (base_enabled(entry.key)) files.append(qs(wwiser::path_to_utf8(entry.file)));
            }
        }
        job = std::make_shared<Search>();
        results->clear();
        if (bases->isChecked() && !session.busy()) {
            if (const auto* names = session.workspace().names()) {
                if (const auto* row = names->row(id)) {
                    if (row->hashname) check(*job, QByteArray::fromStdString(*row->hashname), id);
                    for (const auto& candidate : row->hashnames) check(*job, QByteArray::fromStdString(candidate), id);
                }
            }
        }
        running(true);
        elapsed.start();
        timer.start();
        watcher.setFuture(QtConcurrent::run([job = job, files, pre, post, chars, min_length, max_length, brute, filter, id] {
            try {
                for (const auto& file : files) {
                    if (job->stop) break;
                    scan(*job, file, id);
                }
                if (brute && !job->stop) {
                    recover_fnv(*job, pre.toStdString(), post.toStdString(), chars.toStdString(),
                                min_length, max_length, filter, id, [&](const std::string& name) {
                                    check(*job, QByteArray::fromStdString(name), id);
                                });
                }
            } catch (...) {
                job->error = true;
            }
        }));
    });
    QObject::connect(results, &QTreeWidget::itemDoubleClicked, &dialog, [](QTreeWidgetItem* item) {
        QApplication::clipboard()->setText(item->text(0));
    });
    QObject::connect(save, &QPushButton::clicked, &dialog, [&] {
        const auto* item = results->currentItem();
        if (!item || session.busy()) return;
        const auto bytes = item->text(0).toUtf8();
        const auto lower = bytes.toLower();
        if (!wwiser::fnv::is_hashable_extended(std::string_view(lower.constData(), lower.size()))) {
            QMessageBox::warning(&dialog, tx(Text::FnvTitle), tx(Text::FnvInvalid));
            return;
        }
        if (QMessageBox::question(&dialog, tx(Text::FnvSave), item->text(0) + QStringLiteral("\n") + tx(Text::FnvWarning)) != QMessageBox::Yes) return;
        QDir folder(user_bases_folder());
        QFile file(folder.filePath(QStringLiteral("fnv-found.wqn")));
        if (!folder.mkpath(QStringLiteral(".")) || !file.open(QIODevice::WriteOnly | QIODevice::Append) ||
            file.write(QByteArray("\n") + bytes + "\n") != bytes.size() + 2 || !file.flush()) {
            QMessageBox::warning(&dialog, tx(Text::FnvTitle), tx(Text::FnvFileError));
            return;
        }
        file.close();
        set_base_enabled(QStringLiteral("user/fnv-found.wqn"), true);
        session.reload_names();
    });
    dialog.exec();
    if (job) job->stop = true;
    watcher.waitForFinished();
}
}

