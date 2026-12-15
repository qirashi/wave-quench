#include "fnv_dialog.h"

#include "blocks.h"
#include "core/fnv_search.h"
#include "core/name_bases.h"
#include "gui_text.h"
#include "icons/icons.h"
#include "name_base_store.h"
#include "qt_text.h"
#include "session.h"

#include <wwiser/fnv.h>

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QLockFile>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QSaveFile>
#include <QSet>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <algorithm>
#include <atomic>
#include <initializer_list>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

namespace wq::gui {
namespace {
constexpr int kMaxNameLength = 252;
constexpr int kMaxMatches = 1000;
constexpr int kMaxParts = 32;
const auto kFoundBase = QStringLiteral("fnv-found.wqn");

struct Search : FnvSearch {
    std::mutex mutex;
    QStringList matches;
    bool error = false;
};

std::string_view view(const QByteArray& bytes) {
    return {bytes.constData(), static_cast<std::size_t>(bytes.size())};
}

bool valid_name(const QByteArray& name, bool extended = false) {
    if (name.size() > kMaxNameLength)
        return false;
    const auto lower = name.toLower();
    return extended ? wwiser::fnv::is_hashable_extended(view(lower)) : wwiser::fnv::is_hashable(view(lower));
}

bool valid_recovered_name(const QByteArray& name, bool extended) {
    // WQN trims outer whitespace when loading names.
    return !name.endsWith(' ') && valid_name(name, extended);
}

std::optional<quint32> parse_id(const QString& raw) {
    bool ok = false;
    const auto id = raw.toUInt(&ok, raw.startsWith(QStringLiteral("0x"), Qt::CaseInsensitive) ? 16 : 10);
    return ok ? std::optional{id} : std::nullopt;
}

void add_name_modes(QComboBox& mode) {
    add_localized_item(mode, Text::FnvStrictMode);
    add_localized_item(mode, Text::FnvBusMode);
}

void save_names(QWidget& parent, Session& session, const QList<QByteArray>& names) {
    if (session.busy() || names.isEmpty())
        return;

    const QDir folder(user_bases_folder());
    const auto path = folder.filePath(kFoundBase);
    const auto write = [&] {
        if (!folder.mkpath(QStringLiteral(".")))
            return false;
        QLockFile lock(path + QStringLiteral(".lock"));
        if (!lock.tryLock(0))
            return false;
        QByteArray existing;
        QSet<QByteArray> seen;
        QFile previous(path);
        if (previous.exists()) {
            if (!previous.open(QIODevice::ReadOnly))
                return false;
            existing = previous.readAll();
            if (previous.error() != QFileDevice::NoError)
                return false;
            previous.close();
            try {
                for (const auto& name : read_name_base(to_path(path)).names)
                    seen.insert(QByteArray::fromStdString(name).toLower());
            } catch (const std::exception&) {
                return false;
            }
        }
        QByteArray data;
        for (const auto& name : names) {
            const auto lower = name.toLower();
            if (seen.contains(lower))
                continue;
            seen.insert(lower);
            data += '\n' + name + '\n';
        }
        if (data.isEmpty())
            return true;
        QSaveFile file(path);
        return file.open(QIODevice::WriteOnly) && file.write(existing) == existing.size() &&
               file.write(data) == data.size() && file.commit();
    };
    if (!write()) {
        QMessageBox::warning(&parent, tx(Text::FnvTitle), tx(Text::FnvFileError));
        return;
    }
    set_base_enabled(QStringLiteral("user/") + kFoundBase, true);
    session.reload_names();
}

void check(Search& job, const QByteArray& name, quint32 id) {
    ++job.checked;
    if (!valid_name(name) || wwiser::fnv::hash(view(name)) != id) {
        return;
    }
    const auto text = QString::fromUtf8(name);
    std::lock_guard lock(job.mutex);
    if (job.matches.size() < kMaxMatches && !job.matches.contains(text, Qt::CaseInsensitive)) {
        job.matches.append(text);
        if (job.matches.size() >= kMaxMatches) {
            job.stop = true;
        }
    }
}

void scan(Search& job, const std::filesystem::path& path, quint32 id) {
    try {
        for (const auto& name : read_name_base(path).names) {
            if (job.stop)
                break;
            check(job, QByteArray::fromStdString(name), id);
        }
    } catch (const std::exception&) {
        job.error = true;
    }
}

using Dictionary = QList<QByteArray>;

struct BatchCandidates {
    QList<Dictionary> parts;
    QByteArray separator;
    bool extended;
    // Number of combinations in the remaining parts, including optional empty values.
    QList<quint64> remaining;
    bool overflow = false;

    BatchCandidates(QList<Dictionary> dictionaries, QByteArray join, bool extended_mode)
        : parts(std::move(dictionaries)),
          separator(std::move(join)),
          extended(extended_mode),
          remaining(parts.size() + 1, 1) {
        if (parts.isEmpty() || std::ranges::any_of(parts, &Dictionary::isEmpty)) {
            remaining.front() = 0;
            return;
        }
        for (qsizetype i = parts.size(); i > 0; --i) {
            const auto variants = static_cast<quint64>(parts.at(i - 1).size());
            if (remaining.at(i) > std::numeric_limits<quint64>::max() / variants) {
                overflow = true;
                return;
            }
            remaining[i - 1] = remaining.at(i) * variants;
        }
    }

    quint64 count() const { return remaining.front(); }

    template <class Stop, class Visit>
    void enumerate(Stop stop, Visit visit) const {
        QByteArray candidate;
        const auto walk = [&](auto&& self, qsizetype depth) -> void {
            if (depth == parts.size()) {
                const bool valid = !candidate.isEmpty() && !candidate.endsWith(' ');
                visit(valid ? &candidate : nullptr, 1);
                return;
            }
            const auto length = candidate.size();
            for (const auto& value : parts.at(depth)) {
                if (stop())
                    break;
                if (length && !value.isEmpty())
                    candidate += separator;
                candidate += value;
                const char first = candidate.isEmpty() ? '_' : candidate.front();
                const bool starts_with_letter = (first >= 'A' && first <= 'Z') || (first >= 'a' && first <= 'z');
                const bool starts_with_digit = first >= '0' && first <= '9';
                if (candidate.size() <= kMaxNameLength &&
                    (starts_with_letter || first == '_' || (extended && starts_with_digit))) {
                    self(self, depth + 1);
                } else {
                    visit(nullptr, remaining.at(depth + 1));
                }
                candidate.truncate(length);
            }
        };
        walk(walk, 0);
    }
};

QWidget* create_hash_page(QWidget* parent) {
    auto* hash_page = new QWidget(parent);
    auto* hash_layout = new QHBoxLayout(hash_page);
    auto* input_panel = new QWidget(hash_page);
    auto* input_layout = new QVBoxLayout(input_panel);
    auto* name = new QLineEdit(input_panel);
    auto* mode = new QComboBox(input_panel);
    add_name_modes(*mode);
    input_layout->addWidget(localized(new QLabel(input_panel), Text::FnvNameMode));
    input_layout->addWidget(mode);
    auto* validator = new QRegularExpressionValidator(name);
    name->setValidator(validator);
    name->setMaxLength(kMaxNameLength);
    input_layout->addWidget(localized(new QLabel(input_panel), Text::FnvName));
    input_layout->addWidget(name);
    input_layout->addStretch();
    auto* guide = new QLabel(input_panel);
    guide->setOpenExternalLinks(true);
    guide->setTextInteractionFlags(Qt::TextBrowserInteraction);
    bind_ui_text(guide, [guide] {
        guide->setText(
            QStringLiteral("<a href=\"https://github.com/qirashi/wave-quench/blob/main/docs/fnv-names.md\">%1</a>")
                .arg(tx(Text::FnvNamingGuide).toHtmlEscaped()));
    });
    input_layout->addWidget(guide);
    auto* output_panel = new QWidget(hash_page);
    auto* output_layout = new QVBoxLayout(output_panel);
    output_layout->addWidget(localized(new QLabel(output_panel), Text::FnvResults));
    auto* dec = new QLineEdit(output_panel);
    auto* hex = new QLineEdit(output_panel);
    dec->setReadOnly(true);
    hex->setReadOnly(true);
    auto* copy = new QToolButton(output_panel);
    auto* copy_hex = new QToolButton(output_panel);
    for (auto* button : {copy, copy_hex}) {
        button->setIcon(icons::get(QStringLiteral("copy")));
        button->setAutoRaise(true);
        localized(button, Text::ContentsCopyId, &QWidget::setToolTip);
    }
    const auto add_output = [&](const QString& label, QLineEdit* value, QToolButton* button) {
        output_layout->addWidget(new QLabel(label, output_panel));
        auto* row = new QHBoxLayout;
        row->addWidget(value, 1);
        row->addWidget(button);
        output_layout->addLayout(row);
    };
    add_output(QStringLiteral("DEC"), dec, copy);
    add_output(QStringLiteral("HEX"), hex, copy_hex);
    output_layout->addWidget(new QLabel(QStringLiteral("Wwise · FNV-1 · 32 bit · ASCII lowercase"), output_panel));
    output_layout->addStretch();
    hash_layout->addWidget(input_panel, 1);
    hash_layout->addWidget(output_panel, 1);
    const auto update_hash = [=] {
        const auto bytes = name->text().toUtf8();
        const bool valid = valid_name(bytes, mode->currentIndex() == 1);
        copy->setEnabled(valid);
        copy_hex->setEnabled(valid);
        if (!valid) {
            dec->clear();
            hex->clear();
            return;
        }
        const auto id = wwiser::fnv::hash(view(bytes));
        dec->setText(QString::number(id));
        hex->setText(QStringLiteral("0x") + QString::number(id, 16).rightJustified(8, QLatin1Char('0')).toUpper());
    };
    QObject::connect(name, &QLineEdit::textChanged, hash_page, update_hash);
    QObject::connect(copy, &QToolButton::clicked, hash_page, [=] { QApplication::clipboard()->setText(dec->text()); });
    QObject::connect(copy_hex, &QToolButton::clicked, hash_page,
                     [=] { QApplication::clipboard()->setText(hex->text()); });
    const auto update_mode = [=] {
        validator->setRegularExpression(
            QRegularExpression(mode->currentIndex() == 0 ? QStringLiteral("[A-Za-z_][A-Za-z0-9_]{0,251}")
                                                         : QStringLiteral("[A-Za-z0-9_][A-Za-z0-9_(), -]{0,251}")));
        update_hash();
    };
    QObject::connect(mode, &QComboBox::currentIndexChanged, hash_page, update_mode);
    update_mode();
    return hash_page;
}

}  // namespace

void show_fnv_dialog(QWidget* parent, Session& session, const QString& initial) {
    QDialog dialog(parent);
    localized(&dialog, Text::FnvTitle, &QWidget::setWindowTitle);
    dialog.resize(860, 460);
    auto* layout = new QVBoxLayout(&dialog);
    auto* tabs = new QTabBar(&dialog);
    tabs->setDrawBase(false);
    tabs->setExpanding(false);
    auto* pages = new QStackedWidget(&dialog);
    layout->setSpacing(6);
    layout->addWidget(tabs);
    layout->addWidget(pages, 1);
    QObject::connect(tabs, &QTabBar::currentChanged, pages, &QStackedWidget::setCurrentIndex);
    pages->addWidget(create_hash_page(pages));
    tabs->addTab(tx(Text::FnvHash));

    auto* page = new QWidget(pages);
    auto* page_layout = new QVBoxLayout(page);
    auto* splitter = new QSplitter(Qt::Horizontal, page);
    splitter->setChildrenCollapsible(false);
    auto* parameters = new QWidget(splitter);
    auto* form = new QFormLayout(parameters);
    form->setContentsMargins(0, 0, 8, 0);
    auto* result_panel = new QWidget(splitter);
    auto* result_layout = new QVBoxLayout(result_panel);
    result_layout->setContentsMargins(8, 0, 0, 0);
    form->addRow(localized(new QLabel(parameters), Text::FnvParameters));
    result_layout->addWidget(localized(new QLabel(result_panel), Text::FnvResults));
    auto* filter_edit = localized(new QLineEdit(result_panel), Text::FnvFilter, &QLineEdit::setPlaceholderText);
    filter_edit->setClearButtonEnabled(true);
    result_layout->addWidget(filter_edit);
    auto* id_edit = new QLineEdit(initial, page);
    auto* prefix = new QLineEdit(page);
    auto* suffix = new QLineEdit(page);
    prefix->setValidator(
        new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[A-Za-z_][A-Za-z0-9_]{0,251}")), prefix));
    suffix->setValidator(
        new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[A-Za-z0-9_]{0,252}")), suffix));
    prefix->setMaxLength(kMaxNameLength);
    suffix->setMaxLength(kMaxNameLength);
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
    results->setUniformRowHeights(true);
    results->setSortingEnabled(true);
    results->sortItems(0, Qt::AscendingOrder);
    results->header()->setSortIndicatorShown(true);
    results->setMinimumWidth(280);
    bind_ui_text(results, [results] { results->setHeaderLabels({tx(Text::FnvName), tx(Text::FnvLength)}); });
    results->header()->setStretchLastSection(false);
    results->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    results->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    auto* save = new QPushButton(page);
    bind_ui_text(save, [save] { save->setText(tx(Text::FnvSave) + QStringLiteral(" — ") + kFoundBase); });
    save->setToolTip(QDir(user_bases_folder()).filePath(kFoundBase));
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
    result_layout->addWidget(list_block(results, result_panel), 1);
    result_layout->addWidget(save);
    splitter->addWidget(parameters);
    splitter->addWidget(result_panel);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({350, 480});
    page_layout->addWidget(splitter, 1);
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
    bool searching = false;
    const auto update_save = [&] {
        const auto* item = results->currentItem();
        save->setEnabled(!searching && !session.busy() && item && !item->isHidden() && item->isSelected());
    };
    const auto apply_filter = [&] {
        for (int i = 0; i < results->topLevelItemCount(); ++i) {
            auto* item = results->topLevelItem(i);
            item->setHidden(!item->text(0).contains(filter_edit->text(), Qt::CaseInsensitive));
        }
        update_save();
    };
    QObject::connect(filter_edit, &QLineEdit::textChanged, &dialog, apply_filter);
    QObject::connect(results, &QTreeWidget::itemSelectionChanged, &dialog, update_save);
    QObject::connect(&session, &Session::busy_changed, &dialog, update_save);
    const auto refresh = [&] {
        if (!job)
            return;
        std::lock_guard lock(job->mutex);
        while (results->topLevelItemCount() < job->matches.size()) {
            const auto& match = job->matches.at(results->topLevelItemCount());
            auto* item = new QTreeWidgetItem;
            item->setText(0, match);
            item->setData(1, Qt::DisplayRole, static_cast<int>(match.size()));
            results->addTopLevelItem(item);
            item->setHidden(!match.contains(filter_edit->text(), Qt::CaseInsensitive));
        }
        const auto checked = job->checked.load();
        const auto speed = checked * 1000.0 / std::max<qint64>(1, elapsed.elapsed());
        const QLocale locale;
        auto detail = tx(Text::FnvDone).arg(locale.toString(checked)).arg(results->topLevelItemCount()) +
                      QStringLiteral(" · ") + tx(Text::FnvSpeed).arg(locale.toString(speed, 'f', 0));
        if (results->topLevelItemCount() >= kMaxMatches)
            detail += QLatin1Char('\n') + tx(Text::FnvLimit);
        status->setText(detail);
    };
    const auto running = [&](bool active) {
        searching = active;
        for (QWidget* widget : std::initializer_list<QWidget*>{id_edit, prefix, suffix, lengths, alphabet, heuristic,
                                                               bases, generate, start}) {
            widget->setEnabled(!active);
        }
        stop->setEnabled(active);
        progress->setVisible(active);
        update_save();
    };
    running(false);
    QObject::connect(&timer, &QTimer::timeout, &dialog, refresh);
    QObject::connect(&watcher, &QFutureWatcher<void>::finished, &dialog, [&] {
        timer.stop();
        refresh();
        running(false);
        if (job->error)
            QMessageBox::warning(&dialog, tx(Text::FnvTitle), tx(Text::FnvFileError));
    });
    QObject::connect(stop, &QPushButton::clicked, &dialog, [&] {
        if (job)
            job->stop = true;
    });
    QObject::connect(start, &QPushButton::clicked, &dialog, [&] {
        const auto id = parse_id(id_edit->text().trimmed());
        const auto pre = prefix->text().toUtf8();
        const auto post = suffix->text().toUtf8();
        QByteArray chars;
        if (letters->isChecked())
            chars += "abcdefghijklmnopqrstuvwxyz";
        if (digits->isChecked())
            chars += "0123456789";
        if (underscore->isChecked())
            chars += "_";
        const bool brute = generate->isChecked();
        const bool filter = heuristic->isChecked();
        const int min_length = minimum->value();
        const int max_length = maximum->value();
        const bool invalid_generation =
            brute &&
            ((!prefix->hasAcceptableInput() && !pre.isEmpty()) || !suffix->hasAcceptableInput() ||
             pre.size() + post.size() + max_length > kMaxNameLength || chars.isEmpty() || min_length > max_length);
        if (!id || invalid_generation || (!brute && !bases->isChecked())) {
            QMessageBox::warning(&dialog, tx(Text::FnvTitle), tx(Text::FnvInvalid));
            return;
        }
        const auto files = bases->isChecked() ? enabled_base_files() : std::vector<std::filesystem::path>{};
        job = std::make_shared<Search>();
        results->clear();
        if (bases->isChecked() && !session.busy()) {
            if (const auto* names = session.workspace().names()) {
                if (const auto* row = names->row(*id)) {
                    if (row->hashname)
                        check(*job, QByteArray::fromStdString(*row->hashname), *id);
                    for (const auto& candidate : row->hashnames)
                        check(*job, QByteArray::fromStdString(candidate), *id);
                }
            }
        }
        running(true);
        elapsed.start();
        timer.start();
        watcher.setFuture(
            QtConcurrent::run([job = job, files, pre, post, chars, min_length, max_length, brute, filter, id = *id] {
                try {
                    for (const auto& file : files) {
                        if (job->stop)
                            break;
                        scan(*job, file, id);
                    }
                    if (brute && !job->stop) {
                        recover_fnv(*job, pre.toStdString(), post.toStdString(), chars.toStdString(), min_length,
                                    max_length, filter, id,
                                    [&](const std::string& name) { check(*job, QByteArray::fromStdString(name), id); });
                    }
                } catch (...) {
                    job->error = true;
                }
            }));
    });
    QObject::connect(results, &QTreeWidget::itemDoubleClicked, &dialog,
                     [](QTreeWidgetItem* item) { QApplication::clipboard()->setText(item->text(0)); });
    QObject::connect(save, &QPushButton::clicked, &dialog, [&] {
        const auto* item = results->currentItem();
        if (!item || item->isHidden() || !item->isSelected() || searching || session.busy())
            return;
        const auto bytes = item->text(0).toUtf8();
        if (QMessageBox::question(&dialog, tx(Text::FnvSave),
                                  item->text(0) + QStringLiteral("\n") + tx(Text::FnvWarning)) == QMessageBox::Yes)
            save_names(dialog, session, {bytes});
    });
    auto* batch = new QWidget(pages);
    auto* batch_layout = new QHBoxLayout(batch);
    auto* batch_split = new QSplitter(Qt::Horizontal, batch);
    batch_split->setChildrenCollapsible(false);
    batch_layout->addWidget(batch_split);
    auto* config = new QWidget(batch_split);
    auto* config_layout = new QVBoxLayout(config);
    auto* targets = new QPlainTextEdit(config);
    targets->setPlaceholderText(QStringLiteral("1767352414\n0x12345678"));
    auto* batch_mode = new QComboBox(config);
    add_name_modes(*batch_mode);
    auto* separator = new QComboBox(config);
    add_localized_item(*separator, Text::FnvJoinNone, QString());
    separator->addItem(QStringLiteral("_"), QStringLiteral("_"));
    auto* join_layout = new QHBoxLayout;
    batch_mode->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    separator->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    join_layout->addWidget(batch_mode, 1);
    localized(separator, Text::FnvJoinLabel, &QComboBox::setToolTip);
    join_layout->addWidget(separator, 1);
    config_layout->addLayout(join_layout);
    targets->setMaximumHeight(90);
    config_layout->addWidget(localized(new QLabel(config), Text::FnvBatchIds));
    config_layout->addWidget(targets);
    config_layout->addWidget(localized(new QLabel(config), Text::FnvBatchParts));
    auto* parts = new QTreeWidget(config);
    parts->setRootIsDecorated(false);
    parts->setSelectionMode(QAbstractItemView::SingleSelection);
    parts->setColumnCount(3);
    bind_ui_text(parts, [parts] {
        parts->setHeaderLabels({QStringLiteral("#"), tx(Text::FnvName), tx(Text::FnvBatchVariants)});
    });
    parts->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    parts->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    parts->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    parts->setDragDropMode(QAbstractItemView::InternalMove);
    parts->setDefaultDropAction(Qt::MoveAction);
    auto* constructor = new QSplitter(Qt::Vertical, config);
    constructor->setChildrenCollapsible(false);
    config_layout->addWidget(constructor, 1);
    auto* part_panel = new QWidget(constructor);
    auto* part_layout = new QVBoxLayout(part_panel);
    part_layout->setContentsMargins(0, 0, 0, 0);
    part_layout->addWidget(list_block(parts, part_panel), 1);
    auto* editor = new QWidget(constructor);
    auto* editor_layout = new QVBoxLayout(editor);
    editor_layout->setContentsMargins(0, 0, 0, 0);
    auto* words = new QPlainTextEdit(config);
    words->setMinimumHeight(100);
    localized(words, Text::FnvBatchWords, &QPlainTextEdit::setPlaceholderText);
    editor_layout->addWidget(localized(new QLabel(editor), Text::FnvBatchWords));
    editor_layout->addWidget(words, 1);
    auto* optional = localized(new QCheckBox(config), Text::FnvBatchOptional);
    editor_layout->addWidget(optional);
    auto* controls = new QHBoxLayout;
    auto* add = localized(new QPushButton(config), Text::FnvBatchAdd);
    auto* remove = new QToolButton(config);
    remove->setIcon(icons::get(QStringLiteral("delete")));
    localized(remove, Text::FnvPartRemove, &QToolButton::setToolTip);
    auto* up = new QToolButton(config);
    up->setIcon(icons::get(QStringLiteral("up")));
    localized(up, Text::FnvPartUp, &QToolButton::setToolTip);
    auto* down = new QToolButton(config);
    down->setIcon(icons::get(QStringLiteral("down")));
    localized(down, Text::FnvPartDown, &QToolButton::setToolTip);
    auto* load = localized(new QPushButton(config), Text::FnvBatchLoad);
    controls->addWidget(add);
    controls->addWidget(remove);
    controls->addWidget(up);
    controls->addWidget(down);
    part_layout->addLayout(controls);
    editor_layout->addWidget(load);
    constructor->addWidget(part_panel);
    constructor->addWidget(editor);
    constructor->setSizes({180, 200});
    auto* schemes = new QHBoxLayout;
    auto* scheme_load = localized(new QPushButton(config), Text::FnvSchemeLoad);
    auto* scheme_save = localized(new QPushButton(config), Text::FnvSchemeSave);
    schemes->addWidget(scheme_load);
    schemes->addWidget(scheme_save);
    config_layout->addLayout(schemes);
    auto* generate_scheme = localized(new QPushButton(config), Text::FnvSchemeGenerate);
    config_layout->addWidget(generate_scheme);
    localized(targets, Text::FnvIdsHint, &QPlainTextEdit::setToolTip);
    localized(optional, Text::FnvOptionalHint, &QCheckBox::setToolTip);
    auto* summary = new QLabel(batch);
    summary->setWordWrap(true);

    auto* batch_start = localized(new QPushButton(config), Text::FnvStart);
    auto* batch_stop = localized(new QPushButton(batch), Text::FnvStop);

    auto* output = new QWidget(batch_split);
    auto* batch_results_layout = new QVBoxLayout(output);
    auto* batch_filter = localized(new QLineEdit(output), Text::FnvFilter, &QLineEdit::setPlaceholderText);
    batch_results_layout->addWidget(localized(new QLabel(output), Text::FnvResults));
    batch_filter->setClearButtonEnabled(true);
    batch_results_layout->addWidget(batch_filter);
    auto* matches = new QTreeWidget(output);
    matches->setRootIsDecorated(false);
    matches->setSelectionMode(QAbstractItemView::ExtendedSelection);
    bind_ui_text(matches, [matches] {
        matches->setHeaderLabels({QStringLiteral("ID"), tx(Text::FnvName), tx(Text::FnvLength)});
    });
    matches->setSortingEnabled(true);
    matches->sortItems(1, Qt::AscendingOrder);
    matches->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    batch_results_layout->addWidget(list_block(matches, output), 1);
    auto* batch_status = new QLabel(output);
    batch_results_layout->addWidget(batch_status);
    batch_results_layout->addWidget(localized(new QLabel(output), Text::FnvBatchPreview));
    batch_results_layout->addWidget(summary);
    auto* batch_progress = new QProgressBar(output);
    batch_progress->setRange(0, 1000);
    batch_results_layout->addWidget(batch_progress);
    auto* batch_actions = new QHBoxLayout;
    batch_actions->addWidget(batch_stop);
    batch_actions->addWidget(batch_start);
    batch_results_layout->addLayout(batch_actions);
    auto* batch_save = localized(new QPushButton(output), Text::FnvSave);
    batch_results_layout->addWidget(batch_save);
    batch_split->setStretchFactor(1, 1);
    batch_split->setSizes({430, 480});
    pages->addWidget(batch);
    tabs->addTab(tx(Text::FnvBatch));
    bind_ui_text(tabs, [tabs] {
        tabs->setTabText(0, tx(Text::FnvHash));
        tabs->setTabText(1, tx(Text::FnvFind));
        tabs->setTabText(2, tx(Text::FnvBatch));
    });
    const auto candidates = [=] {
        QList<Dictionary> dictionaries;
        const bool extended = batch_mode->currentIndex() == 1;
        const QRegularExpression fragment(QRegularExpression::anchoredPattern(
            extended ? QStringLiteral("[A-Za-z0-9_(), -]+") : QStringLiteral("[A-Za-z0-9_]+")));
        for (int i = 0; i < parts->topLevelItemCount(); ++i) {
            const auto* item = parts->topLevelItem(i);
            Dictionary values;
            QSet<QByteArray> seen;
            for (const auto& line : item->data(0, Qt::UserRole).toString().split(QLatin1Char('\n'))) {
                const auto text = extended ? line : line.trimmed();
                if (text.size() > kMaxNameLength || !fragment.match(text).hasMatch())
                    continue;
                auto value = text.toLatin1();
                auto lower = value.toLower();
                if (!seen.contains(lower)) {
                    seen.insert(std::move(lower));
                    values.append(std::move(value));
                }
            }
            if (item->data(0, Qt::UserRole + 1).toBool())
                values.append(QByteArray());
            dictionaries.append(std::move(values));
        }
        return BatchCandidates(std::move(dictionaries), separator->currentData().toString().toLatin1(), extended);
    };
    const auto update_summary = [=] {
        const auto input = candidates();
        QStringList examples;
        if (!input.overflow && input.count()) {
            int visited = 0;
            input.enumerate([&] { return examples.size() >= 3 || visited >= 1000; },
                            [&](const QByteArray* example, quint64) {
                                ++visited;
                                if (example)
                                    examples.append(QString::fromLatin1(*example));
                            });
        }
        for (int i = 0; i < parts->topLevelItemCount(); ++i) {
            auto* item = parts->topLevelItem(i);
            item->setText(0, QString::number(i + 1));
            item->setText(1, item->data(0, Qt::UserRole).toString().simplified().left(80));
            item->setText(2, QString::number(input.parts.at(i).size()));
        }
        const int row = parts->indexOfTopLevelItem(parts->currentItem());
        up->setEnabled(row > 0);
        down->setEnabled(row >= 0 && row + 1 < parts->topLevelItemCount());
        add->setEnabled(parts->topLevelItemCount() < kMaxParts);
        auto detail = input.overflow ? tx(Text::FnvBatchOverflow)
                                     : tx(Text::FnvBatchCount).arg(QLocale().toString(input.count()));
        if (!examples.isEmpty())
            detail += QLatin1Char('\n') + examples.join(QLatin1Char('\n'));
        summary->setText(detail);
        batch_start->setEnabled(config->isEnabled() && !input.overflow && input.count() &&
                                !targets->toPlainText().trimmed().isEmpty());
    };
    const auto update_part = [=] {
        auto* item = parts->currentItem();
        if (!item)
            return;
        item->setData(0, Qt::UserRole, words->toPlainText());
        item->setData(0, Qt::UserRole + 1, optional->isChecked());

        update_summary();
    };
    QObject::connect(parts, &QTreeWidget::currentItemChanged, batch, [=](QTreeWidgetItem* item) {
        const QSignalBlocker b1(words), b2(optional);
        words->setPlainText(item ? item->data(0, Qt::UserRole).toString() : QString());
        optional->setChecked(item && item->data(0, Qt::UserRole + 1).toBool());
        editor->setEnabled(item != nullptr);
        remove->setEnabled(item != nullptr);
        const int row = parts->indexOfTopLevelItem(item);
        up->setEnabled(row > 0);
        down->setEnabled(row >= 0 && row + 1 < parts->topLevelItemCount());
    });
    QObject::connect(words, &QPlainTextEdit::textChanged, batch, update_part);
    QObject::connect(optional, &QCheckBox::toggled, batch, update_part);
    QObject::connect(add, &QPushButton::clicked, batch, [=] {
        if (parts->topLevelItemCount() >= kMaxParts)
            return;
        auto* item = new QTreeWidgetItem(parts);
        item->setFlags(item->flags() & ~Qt::ItemIsDropEnabled);
        parts->setCurrentItem(item);
        words->setFocus();
        update_summary();
    });
    QObject::connect(remove, &QToolButton::clicked, batch, [=] {
        delete parts->currentItem();
        update_summary();
    });
    const auto move = [=](int delta) {
        auto* item = parts->currentItem();
        int i = parts->indexOfTopLevelItem(item);
        if (i < 0 || i + delta < 0 || i + delta >= parts->topLevelItemCount())
            return;
        parts->insertTopLevelItem(i + delta, parts->takeTopLevelItem(i));
        parts->setCurrentItem(item);
        update_summary();
    };
    QObject::connect(up, &QToolButton::clicked, batch, [=] { move(-1); });
    QObject::connect(down, &QToolButton::clicked, batch, [=] { move(1); });
    QObject::connect(load, &QPushButton::clicked, batch, [=] {
        if (!parts->currentItem())
            return;
        const auto path = QFileDialog::getOpenFileName(batch, tx(Text::FnvBatchLoad));
        if (path.isEmpty())
            return;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            QMessageBox::warning(batch, tx(Text::FnvTitle), tx(Text::FnvFileError));
            return;
        }
        auto data = file.readAll();
        if (file.error() != QFileDevice::NoError) {
            QMessageBox::warning(batch, tx(Text::FnvTitle), tx(Text::FnvFileError));
            return;
        }
        if (data.startsWith("\xef\xbb\xbf"))
            data.remove(0, 3);
        words->setPlainText(QString::fromUtf8(data));
    });
    auto* parts_changed = new QTimer(batch);
    parts_changed->setSingleShot(true);
    parts_changed->setInterval(0);
    QObject::connect(parts_changed, &QTimer::timeout, batch, update_summary);
    const auto schedule_summary = [parts_changed] { parts_changed->start(); };
    const auto* model = parts->model();
    QObject::connect(model, &QAbstractItemModel::rowsMoved, batch, schedule_summary);
    // Qt can implement an internal drop as insertion followed by removal.
    QObject::connect(model, &QAbstractItemModel::rowsInserted, batch, schedule_summary);
    QObject::connect(model, &QAbstractItemModel::rowsRemoved, batch, schedule_summary);
    QObject::connect(targets, &QPlainTextEdit::textChanged, batch, update_summary);
    QObject::connect(batch_mode, &QComboBox::currentIndexChanged, batch, update_summary);
    QObject::connect(separator, &QComboBox::currentIndexChanged, batch, update_summary);
    QObject::connect(scheme_save, &QPushButton::clicked, batch, [=] {
        const auto path =
            QFileDialog::getSaveFileName(batch, tx(Text::FnvSchemeSave), {}, QStringLiteral("JSON (*.json)"));
        if (path.isEmpty())
            return;
        QJsonArray rows;
        for (int i = 0; i < parts->topLevelItemCount(); ++i) {
            auto* item = parts->topLevelItem(i);
            rows.append(QJsonObject{{QStringLiteral("words"), item->data(0, Qt::UserRole).toString()},
                                    {QStringLiteral("optional"), item->data(0, Qt::UserRole + 1).toBool()}});
        }
        QSaveFile file(path);
        const auto data = QJsonDocument(QJsonObject{{QStringLiteral("parts"), rows},
                                                    {QStringLiteral("mode"), batch_mode->currentIndex()},
                                                    {QStringLiteral("separator"), separator->currentData().toString()}})
                              .toJson();
        if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
            QMessageBox::warning(batch, tx(Text::FnvTitle), tx(Text::FnvFileError));
    });
    QObject::connect(scheme_load, &QPushButton::clicked, batch, [=] {
        const auto path =
            QFileDialog::getOpenFileName(batch, tx(Text::FnvSchemeLoad), {}, QStringLiteral("JSON (*.json)"));
        if (path.isEmpty())
            return;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            QMessageBox::warning(batch, tx(Text::FnvTitle), tx(Text::FnvFileError));
            return;
        }
        const auto doc = QJsonDocument::fromJson(file.readAll());
        if (file.error() != QFileDevice::NoError) {
            QMessageBox::warning(batch, tx(Text::FnvTitle), tx(Text::FnvFileError));
            return;
        }
        const auto object = doc.object();
        const auto rows = object.value(QStringLiteral("parts")).toArray();
        const auto mode = object.value(QStringLiteral("mode")).toInt(-1);
        const auto join = object.value(QStringLiteral("separator"));
        const bool valid_rows = std::ranges::all_of(rows, [](const auto& row) {
            const auto part = row.toObject();
            return part.value(QStringLiteral("words")).isString() && part.value(QStringLiteral("optional")).isBool();
        });
        if (rows.size() > kMaxParts || !valid_rows || !object.value(QStringLiteral("parts")).isArray() ||
            (mode != 0 && mode != 1) || !join.isString() ||
            (!join.toString().isEmpty() && join.toString() != QStringLiteral("_"))) {
            QMessageBox::warning(batch, tx(Text::FnvTitle), tx(Text::FnvInvalid));
            return;
        }
        parts->clear();
        const QSignalBlocker block_separator(separator), block_mode(batch_mode);
        separator->setCurrentIndex(join.toString().isEmpty() ? 0 : 1);
        batch_mode->setCurrentIndex(mode);
        for (const auto& row : rows) {
            auto* item = new QTreeWidgetItem(parts);
            item->setFlags(item->flags() & ~Qt::ItemIsDropEnabled);
            item->setData(0, Qt::UserRole, row.toObject().value(QStringLiteral("words")).toString());
            item->setData(0, Qt::UserRole + 1, row.toObject().value(QStringLiteral("optional")).toBool());
        }
        parts->setCurrentItem(parts->topLevelItem(0));
        update_summary();
    });
    QObject::connect(generate_scheme, &QPushButton::clicked, batch, [&, parts, batch_mode, separator, update_summary] {
        if (session.busy())
            return;
        QSet<QString> source;
        const auto accept = [&](QString name) {
            const auto bytes = name.toUtf8();
            if (valid_recovered_name(bytes, batch_mode->currentIndex() == 1))
                source.insert(QString::fromLatin1(bytes.toLower()));
        };
        if (const auto* names = session.workspace().names()) {
            for (const auto& [id, row] : names->rows()) {
                if (row.hashname)
                    accept(qs(*row.hashname));
                for (const auto& name : row.hashnames)
                    accept(qs(name));
            }
        }
        bool read_error = false;
        for (const auto& file : enabled_base_files()) {
            try {
                for (const auto& name : read_name_base(file).names)
                    accept(qs(name));
            } catch (const std::exception&) {
                read_error = true;
            }
        }
        if (read_error)
            QMessageBox::warning(batch, tx(Text::FnvTitle), tx(Text::FnvFileError));
        // Learn positional tokens from underscore-separated names; cap each dictionary
        // by frequency to keep the initial scheme practical and editable.
        QList<QHash<QString, int>> frequencies(3);
        for (const auto& name : source) {
            const auto tokens = name.split(QLatin1Char('_'), Qt::SkipEmptyParts);
            if (tokens.isEmpty())
                continue;
            ++frequencies[0][tokens.first()];
            for (qsizetype i = 1; i < tokens.size(); ++i)
                ++frequencies[i == tokens.size() - 1 ? 2 : 1][tokens.at(i)];
        }
        if (frequencies[0].isEmpty()) {
            QMessageBox::warning(batch, tx(Text::FnvTitle), tx(Text::FnvInvalid));
            return;
        }
        if (parts->topLevelItemCount() &&
            QMessageBox::question(batch, tx(Text::FnvSchemeGenerate), tx(Text::FnvSchemeReplace)) != QMessageBox::Yes)
            return;
        parts->clear();
        separator->setCurrentIndex(1);
        for (int i = 0; i < frequencies.size(); ++i) {
            auto values = frequencies[i].keys();
            std::sort(values.begin(), values.end(), [&](const QString& a, const QString& b) {
                const auto x = frequencies[i].value(a), y = frequencies[i].value(b);
                return x == y ? a < b : x > y;
            });
            if (values.size() > 200)
                values = values.mid(0, 200);
            if (values.isEmpty())
                continue;
            auto* item = new QTreeWidgetItem(parts);
            item->setFlags(item->flags() & ~Qt::ItemIsDropEnabled);
            item->setData(0, Qt::UserRole, values.join(QLatin1Char('\n')));
            item->setData(0, Qt::UserRole + 1, i != 0);
        }
        parts->setCurrentItem(parts->topLevelItem(0));
        update_summary();
    });
    editor->setEnabled(false);
    remove->setEnabled(false);
    struct BatchJob {
        std::atomic_bool stop{false};
        std::atomic<quint64> checked{0};
        std::mutex mutex;
        quint64 total = 0;
        bool error = false;
        QList<QPair<quint32, QString>> found;
        QSet<QString> seen;
    };
    std::shared_ptr<BatchJob> batch_job;
    QFutureWatcher<void> batch_watcher;
    QTimer batch_timer;
    batch_timer.setInterval(200);
    bool batch_running = false;
    const auto update_batch_save = [&] {
        const auto selected = matches->selectedItems();
        batch_save->setEnabled(!batch_running && !session.busy() &&
                               std::ranges::any_of(selected, [](const auto* item) { return !item->isHidden(); }));
    };
    const auto filter_batch = [&] {
        for (int i = 0; i < matches->topLevelItemCount(); ++i) {
            auto* item = matches->topLevelItem(i);
            item->setHidden(!item->text(0).contains(batch_filter->text()) &&
                            !item->text(1).contains(batch_filter->text(), Qt::CaseInsensitive));
        }
        update_batch_save();
    };
    QElapsedTimer batch_elapsed;
    const auto refresh_batch = [&] {
        if (!batch_job)
            return;
        QList<QPair<quint32, QString>> new_matches;
        {
            std::lock_guard lock(batch_job->mutex);
            new_matches = batch_job->found.sliced(matches->topLevelItemCount());
        }
        for (const auto& [id, value] : new_matches) {
            auto* item = new QTreeWidgetItem;
            item->setData(0, Qt::DisplayRole, id);
            item->setText(1, value);
            item->setData(2, Qt::DisplayRole, int(value.size()));
            matches->addTopLevelItem(item);
        }
        filter_batch();
        const auto checked = batch_job->checked.load(std::memory_order_relaxed);
        const auto speed = checked * 1000.0 / std::max<qint64>(1, batch_elapsed.elapsed());
        auto status = tx(Text::FnvDone).arg(QLocale().toString(checked)).arg(matches->topLevelItemCount()) +
                      QStringLiteral(" · ") + tx(Text::FnvSpeed).arg(QLocale().toString(speed, 'f', 0));
        if (matches->topLevelItemCount() >= kMaxMatches)
            status += QLatin1Char('\n') + tx(Text::FnvLimit);
        batch_status->setText(status);
        const auto progress =
            checked == batch_job->total ? 1000 : std::min(999, int(1000.0 * checked / batch_job->total));
        batch_progress->setValue(progress);
    };
    batch_stop->setEnabled(false);
    update_batch_save();
    QObject::connect(matches, &QTreeWidget::itemSelectionChanged, batch, update_batch_save);
    QObject::connect(matches, &QTreeWidget::itemDoubleClicked, batch,
                     [](QTreeWidgetItem* item) { QApplication::clipboard()->setText(item->text(1)); });
    QObject::connect(&session, &Session::busy_changed, batch, update_batch_save);
    QObject::connect(batch_filter, &QLineEdit::textChanged, batch, filter_batch);
    QObject::connect(&batch_timer, &QTimer::timeout, batch, refresh_batch);
    QObject::connect(&batch_watcher, &QFutureWatcher<void>::finished, batch, [&] {
        batch_timer.stop();
        refresh_batch();
        batch_running = false;
        config->setEnabled(true);
        update_summary();
        update_batch_save();
        batch_stop->setEnabled(false);
        if (batch_job->error)
            QMessageBox::warning(batch, tx(Text::FnvTitle), tx(Text::FnvSearchError));
    });
    QObject::connect(batch_stop, &QPushButton::clicked, batch, [&] {
        if (batch_job)
            batch_job->stop = true;
    });
    QObject::connect(batch_start, &QPushButton::clicked, batch, [&] {
        QSet<quint32> ids;
        for (const auto& raw :
             targets->toPlainText().split(QRegularExpression(QStringLiteral("[,;\\s]+")), Qt::SkipEmptyParts)) {
            const auto id = parse_id(raw);
            if (!id) {
                QMessageBox::warning(batch, tx(Text::FnvTitle), tx(Text::FnvInvalid));
                return;
            }
            ids.insert(*id);
        }
        auto input = candidates();
        if (ids.isEmpty() || !input.count() || input.overflow) {
            QMessageBox::warning(batch, tx(Text::FnvTitle), tx(Text::FnvInvalid));
            return;
        }
        batch_job = std::make_shared<BatchJob>();
        batch_job->total = input.count();
        batch_running = true;
        batch_elapsed.start();
        batch_progress->setValue(0);
        matches->clear();
        update_batch_save();
        batch_start->setEnabled(false);
        config->setEnabled(false);
        batch_stop->setEnabled(true);
        batch_timer.start();
        batch_watcher.setFuture(QtConcurrent::run([job = batch_job, input = std::move(input), ids = std::move(ids)] {
            quint64 pending = 0;
            const auto publish_progress = [&] {
                job->checked.fetch_add(pending, std::memory_order_relaxed);
                pending = 0;
            };
            try {
                input.enumerate([&] { return job->stop.load(std::memory_order_relaxed); },
                                [&](const QByteArray* candidate, quint64 count) {
                                    pending += count;
                                    if (pending >= 4096)
                                        publish_progress();
                                    if (!candidate)
                                        return;
                                    const auto id = wwiser::fnv::hash(view(*candidate));
                                    if (!ids.contains(id))
                                        return;
                                    auto name = QString::fromLatin1(*candidate);
                                    auto lower = name.toLower();
                                    if (job->seen.contains(lower))
                                        return;
                                    job->seen.insert(std::move(lower));
                                    std::lock_guard lock(job->mutex);
                                    job->found.append({id, std::move(name)});
                                    if (job->found.size() >= kMaxMatches)
                                        job->stop = true;
                                });
            } catch (const std::exception&) {
                job->error = true;
            }
            publish_progress();
        }));
    });
    QObject::connect(batch_save, &QPushButton::clicked, batch, [&] {
        if (batch_running || session.busy())
            return;
        QList<QByteArray> names;
        for (const auto* item : matches->selectedItems()) {
            if (!item->isHidden())
                names.append(item->text(1).toLatin1());
        }
        if (!names.isEmpty() &&
            QMessageBox::question(batch, tx(Text::FnvSave), tx(Text::FnvWarning)) == QMessageBox::Yes)
            save_names(*batch, session, names);
    });
    bind_ui_text(batch, update_summary);
    dialog.exec();
    if (job)
        job->stop = true;
    if (batch_job)
        batch_job->stop = true;
    watcher.waitForFinished();
    batch_watcher.waitForFinished();
}
}  // namespace wq::gui
