#include "property_editor.h"

#include "bank_reparse.h"

#include "add_sounds_dialog.h"
#include "blocks.h"
#include "card.h"
#include "field_edit.h"
#include "fields_view.h"
#include "focus.h"
#include "gui_text.h"
#include "inspector.h"
#include "layout_memory.h"
#include "media_actions.h"
#include "page_stack.h"
#include "qt_text.h"
#include "session.h"
#include "structure_actions.h"
#include "style.h"
#include "welcome_page.h"

#include "core/bank_view.h"
#include "core/mod_project.h"
#include "core/strings.h"
#include "icons/icons.h"

#include <wwiser/bank_edit.h>
#include <wwiser/fnv.h>
#include <wwiser/hierarchy.h>
#include <wwiser/names.h>
#include <wwiser/parser.h>

#include <QAbstractScrollArea>
#include <QDir>
#include <QEvent>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollBar>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <set>
#include <utility>

namespace wq::gui {
namespace {

// A link in a row of the inspector: a flat button with the text on the left.
QPushButton* flat_link(const QIcon& icon, const QString& text) {
    auto* button = new QPushButton(icon, text);
    button->setFlat(true);
    button->setStyleSheet(QStringLiteral("text-align: left; padding: 2px 4px;"));
    return button;
}

}  // namespace

PropertyEditor::PropertyEditor(Session& session, const QList<QAction*>& welcome_actions, QWidget* parent)
    : QWidget(parent), session_(session) {
    pages_ = new PageStack(this);
    welcome_ = make_welcome_page(welcome_actions, pages_);
    welcome_->hide();
    fields_ = new FieldsView(session_, this);
    fields_->hide();

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    breadcrumbs_ = new QLabel(this);
    breadcrumbs_->setTextFormat(Qt::RichText);
    breadcrumbs_->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    breadcrumbs_->setWordWrap(false);
    breadcrumbs_->setContentsMargins(0, 0, 0, 0);
    breadcrumbs_->installEventFilter(this);
    breadcrumbs_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    breadcrumbs_->setMinimumWidth(1);
    connect(breadcrumbs_, &QLabel::linkActivated, this, [this](const QString& href) {
        bool ok = false;
        const int distance = href.toInt(&ok);
        if (ok && breadcrumbs_enabled_ && distance > 0 && distance <= breadcrumb_titles_.size()) {
            emit history_requested(-distance);
        }
    });
    header_ = make_header();
    layout->addWidget(header_);
    layout->addWidget(pages_, 1);

    connect(pages_, &PageStack::chosen, this, [this](int index) { chosen_tab_ = pages_->key(index); });
    connect(fields_, &FieldsView::navigate, this, [this](const wwiser::Object* object) {
        if (object) {
            emit navigate(Target::of_object(*object));
        }
    });
    show_target(Target{});
}

bool PropertyEditor::switching() const {
    return pages_->switching();
}

QWidget* PropertyEditor::make_header() {
    auto* bar = new QWidget(this);
    icon_ = new QLabel(bar);
    icon_->setFixedSize(32, 32);
    title_ = new QLabel(bar);
    title_->setObjectName(QStringLiteral("title"));
    title_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    title_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    subtitle_ = new QLabel(bar);
    subtitle_->setObjectName(QStringLiteral("muted"));
    subtitle_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    subtitle_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);

    buttons_ = new QHBoxLayout;
    buttons_->setSpacing(6);

    auto* heading = new QHBoxLayout;
    heading->setSpacing(8);
    heading->addWidget(title_, 1);
    heading->addLayout(buttons_);

    auto* names = new QVBoxLayout;
    names->setSpacing(0);
    names->addLayout(heading);
    names->addWidget(subtitle_);

    auto* layout = new QHBoxLayout(bar);
    layout->setContentsMargins(4, 2, 0, 0);
    layout->setSpacing(10);
    layout->addWidget(icon_);
    layout->addLayout(names, 1);
    return bar;
}

// ---------------------------------------------------------------- frame

void PropertyEditor::reset() {
    hold_focus(*this);  // the header buttons go too
    pages_->clear();
    while (QLayoutItem* item = buttons_->takeAt(0)) {
        if (QWidget* widget = item->widget()) {
            widget->hide();
            widget->deleteLater();
        }
        delete item;
    }
    if (!pinned_roots_.empty()) {
        // Keep previous roots alive until deleteLater() widgets finish destroying.
        QTimer::singleShot(0, this, [roots = std::move(pinned_roots_)] {});
    }
}

void PropertyEditor::set_header(const QIcon& icon, const QString& title, const QString& subtitle) {
    icon_->setPixmap(icon.isNull() ? QPixmap() : icon.pixmap(32, 32));
    title_->setText(title);
    title_->setToolTip(title);
    subtitle_->setText(subtitle);
    subtitle_->setToolTip(subtitle);
    subtitle_->setVisible(!subtitle.isEmpty());
}

QString PropertyEditor::language_suffix(const wwiser::Root& bank) const {
    const auto& workspace = session_.workspace();
    const auto language = workspace.voice_language_name(workspace.bank_language(bank));
    return language.empty() ? QString() : tx(Text::PropsBankLanguage).arg(qs(language));
}

QPushButton* PropertyEditor::add_button(const QString& icon, const QString& text) {
    auto* button = new QPushButton(text, this);
    if (!icon.isEmpty()) {
        button->setIcon(icons::get(icon));
    }
    buttons_->addWidget(button);
    return button;
}

Inspector* PropertyEditor::add_general_page() {
    return add_inspector_page(tx(Text::PropsGeneral));
}

Inspector* PropertyEditor::add_inspector_page(const QString& title) {
    auto* page = new Inspector(this);
    page->setMinimumWidth(0);
    page->clear();
    page->set_columns(width() >= 960 ? 3 : width() >= 620 ? 2 : 1);
    pages_->add(title, page);
    return page;
}

void PropertyEditor::add_fields_page(const wwiser::Node& root) {
    fields_->set_root(&root);
    pages_->add_kept(tx(Text::PropsBankFields), fields_);
}

void PropertyEditor::show_target(const Target& target) {
    target_ = target;
    if (pages_->switching()) {
        // Set off by the switch (an edit written as its editor closed): the
        // pages are filled once it is over.
        if (!show_pending_) {
            show_pending_ = true;
            QTimer::singleShot(0, this, [this] {
                show_pending_ = false;
                show_target(target_);
            });
        }
        return;
    }
    reset();
    header_->setVisible(target.kind != Target::Kind::None || !session_.workspace().empty());
    switch (target.kind) {
        case Target::Kind::None:
            if (session_.workspace().empty()) {
                pages_->add_kept(QString(), welcome_);
            } else {
                show_session_overview();
            }
            break;
        case Target::Kind::Folder:
            set_header(icons::get(QStringLiteral("folder")), target.title, tx(Text::PropsFolder));
            show_empty(tx(Text::PropsTheBanksOfThisFolderAre));
            break;
        case Target::Kind::Bank: show_bank(*target.bank); break;
        case Target::Kind::Category: show_category(target); break;
        case Target::Kind::Object: show_object(*target.object); break;
        case Target::Kind::BankMedia:
        case Target::Kind::BankStreamed:
        case Target::Kind::LooseMedia: show_media_list(target); break;
        case Target::Kind::Media: show_media(target); break;
        case Target::Kind::Package:
        case Target::Kind::PackageTable: show_package(target.package); break;
        case Target::Kind::PackageEntry: show_entry(target); break;
    }
    // The tab the user chose stays chosen when the next thing has it too.
    int current = 0;
    for (int i = 0; i < pages_->count(); ++i) {
        if (pages_->key(i) == chosen_tab_) {
            current = i;
        }
    }
    pages_->show_page(current);
    for (int i = 0; i < pages_->count(); ++i) {
        if (auto* page = qobject_cast<Inspector*>(pages_->page(i))) {
            page->finish();
        }
    }
}

QList<QWidget*> PropertyEditor::title_widgets(QAction* back, QAction* forward) {
    auto* navigation = new QWidget(this);
    auto* row = new QHBoxLayout(navigation);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);
    for (auto* action : {back, forward}) {
        auto* button = new QToolButton(navigation);
        button->setDefaultAction(action);
        button->setAutoRaise(true);
        button->setIconSize(QSize(12, 12));
        button->setFixedSize(18, 18);
        button->setFocusPolicy(Qt::NoFocus);
        row->addWidget(button);
    }
    return {localized(card_title(QString(), this), Text::MainPropertyEditor), navigation, breadcrumbs_, nullptr};
}

bool PropertyEditor::eventFilter(QObject* watched, QEvent* event) {
    if (watched == breadcrumbs_ && (event->type() == QEvent::Resize || event->type() == QEvent::FontChange)) {
        render_breadcrumbs();
    }
    return QWidget::eventFilter(watched, event);
}

void PropertyEditor::set_breadcrumbs_visible(bool visible) {
    breadcrumbs_->setVisible(visible);
}

QString PropertyEditor::navigation_title() const {
    return title_->text();
}

void PropertyEditor::set_breadcrumbs(QStringList titles, bool enabled) {
    if (breadcrumb_titles_ == titles && breadcrumbs_enabled_ == enabled) {
        return;
    }
    breadcrumb_titles_ = std::move(titles);
    breadcrumbs_enabled_ = enabled;
    render_breadcrumbs();
}

void PropertyEditor::render_breadcrumbs() {
    QStringList parts;
    const QFontMetrics metrics(breadcrumbs_->font());
    const int count = static_cast<int>(breadcrumb_titles_.size());
    const int available = qMax(0, breadcrumbs_->width() - 4);
    constexpr int separator = 22;
    int first = count;
    int used = 0;
    while (first > 0) {
        const int width = qMin(metrics.horizontalAdvance(breadcrumb_titles_[first - 1]), 160);
        const int cost = width + (first == count ? 0 : separator);
        if (first != count && used + cost > available)
            break;
        used += cost;
        --first;
    }
    const int visible = count - first;
    const int budget = qMax(0, (available - separator * qMax(0, visible - 1)) / qMax(1, visible));
    for (int i = first; i < count; ++i) {
        const auto name = metrics.elidedText(breadcrumb_titles_[i], Qt::ElideMiddle, budget).toHtmlEscaped();
        const auto step = count - i;
        parts.push_back(breadcrumbs_enabled_
                            ? QStringLiteral("<a style=\"text-decoration:none\" href=\"%1\">%2</a>").arg(step).arg(name)
                            : name);
    }
    breadcrumbs_->setText(parts.join(QStringLiteral("&nbsp; &#92; &nbsp;")));
}

void PropertyEditor::rebuild() {
    fields_->set_root(nullptr);
    show_target(Target{});
}

void PropertyEditor::rebind(const BankReparse& banks) {
    const auto& previous = banks.previous_roots();
    pinned_roots_.insert(pinned_roots_.end(), previous.begin(), previous.end());
    banks.rebind(target_);
    fields_->set_root(nullptr);
}

void PropertyEditor::refresh() {
    if (pages_->switching()) {
        if (!refresh_pending_) {
            refresh_pending_ = true;
            QTimer::singleShot(0, this, [this] {
                refresh_pending_ = false;
                refresh();
            });
        }
        return;
    }
    if (target_.kind == Target::Kind::Object || target_.kind == Target::Kind::Bank) {
        fields_->refresh();
    }
    const int tab = pages_->current();
    const int scroll = current_scroll() ? current_scroll()->verticalScrollBar()->value() : 0;
    show_target(target_);
    pages_->show_page(tab);
    // The page is made again after an edit: it stays where it was scrolled,
    // once its rows are laid out.
    if (auto* area = current_scroll()) {
        QTimer::singleShot(0, area, [area, scroll] { area->verticalScrollBar()->setValue(scroll); });
    }
}

// The bank fields keep their own place.
QAbstractScrollArea* PropertyEditor::current_scroll() const {
    QWidget* page = pages_->current_page();
    if (page == fields_) {
        return nullptr;
    }
    if (auto* area = qobject_cast<QAbstractScrollArea*>(page)) {
        return area;
    }
    return page ? page->findChild<QAbstractScrollArea*>() : nullptr;
}

void PropertyEditor::show_session_overview() {
    set_header(icons::get(QStringLiteral("info")), tx(Text::WelcomeSession), QString());
    const auto& workspace = session_.workspace();
    auto* page = add_general_page();
    page->set_columns(width() >= 620 ? 2 : 1);
    std::size_t media = 0;
    std::size_t encrypted_banks = 0;
    std::size_t parse_errors = 0;
    std::size_t not_parsed = 0;
    std::size_t banks_with_errors = 0;
    std::set<unsigned> versions;
    for (const auto& bank : workspace.banks()) {
        versions.insert(bank.root->version());
        media += wwiser::bank_media(*bank.root).size();
        if (!bank.root->reader().xorpad().empty() || (bank.written_key && !bank.written_key->empty())) {
            ++encrypted_banks;
        }
        const auto errs = bank.root->error_count();
        const auto skips = bank.root->skip_count();
        parse_errors += errs;
        not_parsed += skips;
        if (errs > 0 || skips > 0) {
            ++banks_with_errors;
        }
    }
    if (!session_.mod_project_file().empty()) {
        page->add_row(tx(Text::WelcomeProject), QDir::fromNativeSeparators(qs(session_.mod_project_file())));
    }
    const auto folder = !session_.project_folder().empty() ? session_.project_folder() : wq::common_folder(workspace);
    if (!folder.empty()) {
        page->add_row(tx(Text::PropsFolder), QDir::fromNativeSeparators(qs(folder)));
    }
    page->add_row(tx(Text::WelcomeBankCount), QString::number(workspace.banks().size()));
    page->add_row(tx(Text::WelcomePackageCount), QString::number(workspace.packages().size()));
    page->add_row(tx(Text::CommonEvents), QString::number(workspace.hierarchy().events().size()));
    page->add_row(tx(Text::WelcomeBankMediaCount), QString::number(media));
    page->add_row(tx(Text::CommonLooseWem), QString::number(workspace.media_files().size()));
    page->add_section(tx(Text::CommonStatus));
    QStringList version_names;
    for (const auto version : versions) {
        version_names << QString::number(version);
    }
    page->add_row(tx(Text::WelcomeBankVersions),
                  version_names.empty() ? QStringLiteral("\u2014") : version_names.join(QStringLiteral(", ")));
    {
        QStringList init_paths;
        const std::uint32_t init_hash = wwiser::fnv::hash("init");
        for (const auto& bank : workspace.banks()) {
            const bool is_init = wq::lowercase(bank.root->bank_name()) == "init" ||
                                 (bank.root->id() && static_cast<std::uint32_t>(*bank.root->id()) == init_hash);
            if (is_init) {
                init_paths << QDir::toNativeSeparators(qs(bank.input.file));
            }
        }
        const QString init_text =
            init_paths.isEmpty()
                ? tx(Text::WelcomeXorpadMissing)
                : (init_paths.size() == 1
                       ? tx(Text::WelcomeXorpadLoaded)
                       : QStringLiteral("%1 \u00B7 %2").arg(tx(Text::WelcomeXorpadLoaded)).arg(init_paths.size()));
        auto* init_row = page->add_row(tx(Text::WelcomeInitBank), init_text);
        if (!init_paths.isEmpty()) {
            init_row->setToolTip(init_paths.join(QLatin1Char('\n')));
        }
    }
    {
        QStringList sbi_paths;
        QStringList sbi_formats;
        QStringList bank_report_paths;
        QStringList plugin_paths;
        QStringList plugin_formats;
        const auto add_format = [](QStringList& formats, const std::filesystem::path& file) {
            const auto ext = wq::lowercase(wwiser::path_to_utf8(file.extension()));
            if (ext.size() <= 1) {
                return;
            }
            const QString label = qs(ext.substr(1)).toUpper();
            if (!formats.contains(label)) {
                formats << label;
            }
        };
        if (const auto* loaded = workspace.names()) {
            for (const auto& report : loaded->loaded_reports()) {
                const QString path = QDir::toNativeSeparators(qs(report.file));
                switch (report.kind) {
                    case wwiser::ReportKind::SoundbanksInfo:
                        sbi_paths << path;
                        add_format(sbi_formats, report.file);
                        break;
                    case wwiser::ReportKind::BankReport: bank_report_paths << path; break;
                    case wwiser::ReportKind::PluginInfo:
                        plugin_paths << path;
                        add_format(plugin_formats, report.file);
                        break;
                }
            }
        }
        const auto capped_tooltip = [](const QStringList& paths) {
            constexpr int kMaxLines = 15;
            if (paths.size() <= kMaxLines) {
                return paths.join(QLatin1Char('\n'));
            }
            QStringList shown = paths.first(kMaxLines);
            shown << QStringLiteral("\u2026 (%1)").arg(paths.size());
            return shown.join(QLatin1Char('\n'));
        };
        QString sbi_text = tx(Text::WelcomeXorpadMissing);
        QStringList sbi_tip;
        if (!sbi_paths.isEmpty()) {
            sbi_text = sbi_formats.isEmpty()
                           ? tx(Text::WelcomeXorpadLoaded)
                           : QStringLiteral("%1 \u00B7 %2")
                                 .arg(tx(Text::WelcomeXorpadLoaded), sbi_formats.join(QStringLiteral(", ")));
            sbi_tip = sbi_paths;
            if (!bank_report_paths.isEmpty()) {
                sbi_tip << tx(Text::WelcomeReportPerBank).arg(bank_report_paths.size());
            }
        } else if (!bank_report_paths.isEmpty()) {
            sbi_text = tx(Text::WelcomeReportPerBank).arg(bank_report_paths.size());
            sbi_tip = bank_report_paths;
        }
        auto* sbi_row = page->add_row(tx(Text::WelcomeSoundbanksInfo), sbi_text);
        if (!sbi_tip.isEmpty()) {
            sbi_row->setToolTip(capped_tooltip(sbi_tip));
        }
        const QString plugin_text =
            plugin_paths.isEmpty()
                ? tx(Text::WelcomeXorpadMissing)
                : (plugin_formats.isEmpty()
                       ? tx(Text::WelcomeXorpadLoaded)
                       : QStringLiteral("%1 \u00B7 %2")
                             .arg(tx(Text::WelcomeXorpadLoaded), plugin_formats.join(QStringLiteral(", "))));
        auto* plugin_row = page->add_row(tx(Text::WelcomePluginInfo), plugin_text);
        if (!plugin_paths.isEmpty()) {
            plugin_row->setToolTip(capped_tooltip(plugin_paths));
        }
    }
    const auto languages = workspace.voice_languages();
    if (languages.empty()) {
        page->add_row(tx(Text::WelcomeVoiceLanguage), QStringLiteral("\u2014"));
    } else {
        const QString active = session_.voice_language().isEmpty() ? QStringLiteral("\u2014") : session_.voice_language();
        const QString text =
            languages.size() == 1 ? active : tx(Text::WelcomeVoiceLanguageOf).arg(active).arg(languages.size());
        auto* voice_row = page->add_row(tx(Text::WelcomeVoiceLanguage), text);
        if (languages.size() > 1) {
            QStringList names;
            for (const auto& language : languages) {
                names << qs(language.name);
            }
            voice_row->setToolTip(names.join(QStringLiteral(", ")));
        }
    }
    const auto coverage = workspace.coverage();
    const auto format_coverage = [](std::size_t named, std::size_t total) {
        return total == 0 ? QStringLiteral("\u2014")
                          : QStringLiteral("%1 / %2 (%3%)")
                                .arg(named)
                                .arg(total)
                                .arg(100.0 * static_cast<double>(named) / static_cast<double>(total), 0, 'f', 1);
    };
    page->add_row(tx(Text::WelcomeNameCoverage), format_coverage(coverage.named, coverage.total));
    page->add_row(tx(Text::WelcomeEventNameCoverage), format_coverage(coverage.events_named, coverage.events_total));
    if (workspace.has_xorpad()) {
        const auto& key = *workspace.bank_options().xorpad;
        const QString text = QStringLiteral("%1 \u00B7 %2")
                                 .arg(tx(workspace.xorpad_recovered() ? Text::WelcomeXorpadRecovered
                                                                      : Text::WelcomeXorpadLoaded),
                                      tx(Text::XorpadBasesBytes).arg(key.size()));
        auto* xorpad_row = page->add_row(tx(Text::WelcomeXorpad), text);
        if (workspace.xorpad_recovered()) {
            xorpad_row->setObjectName(QStringLiteral("warning"));
            xorpad_row->setToolTip(tx(Text::ChangesBankHeaderRecoveredWarning));
        } else if (!session_.xorpad_source().empty()) {
            xorpad_row->setToolTip(QDir::toNativeSeparators(qs(session_.xorpad_source())));
        }
    } else {
        page->add_row(tx(Text::WelcomeXorpad), tx(Text::WelcomeXorpadMissing));
    }
    if (workspace.has_xorpad() || encrypted_banks > 0) {
        page->add_row(tx(Text::WelcomeEncryptedBanks),
                      QStringLiteral("%1 / %2").arg(encrypted_banks).arg(workspace.banks().size()));
    }
    page->add_hint(tx(Text::PropsSelectABankEventOrObject));
    const auto load_errors = session_.load_problems().size();
    if (load_errors > 0 || parse_errors > 0 || not_parsed > 0) {
        page->add_section(tx(Text::WelcomeErrorsAndWarnings));
        if (load_errors > 0) {
            page->add_row(tx(Text::WelcomeLoadErrors), QString::number(load_errors))
                ->setObjectName(QStringLiteral("warning"));
        }
        if (parse_errors > 0) {
            page->add_row(tx(Text::PropsParseErrors), QString::number(parse_errors))
                ->setObjectName(QStringLiteral("warning"));
        }
        if (not_parsed > 0) {
            page->add_row(tx(Text::PropsNotParsed), QString::number(not_parsed))
                ->setObjectName(QStringLiteral("warning"));
        }
        if (banks_with_errors > 0) {
            page->add_row(tx(Text::WelcomeBanksWithErrors), QString::number(banks_with_errors))
                ->setObjectName(QStringLiteral("warning"));
        }
        if (load_errors > 0) {
            auto* open_problems = flat_link(icons::get(QStringLiteral("log")), tx(Text::MainOpenProblems));
            connect(open_problems, &QPushButton::clicked, this, &PropertyEditor::problems_requested);
            page->add_widget(open_problems, true);
        }
    }
}

void PropertyEditor::show_empty(const QString& text) {
    if (target_.kind == Target::Kind::None) {
        set_header(QIcon(), tx(Text::CommonNothingSelected), QString());
    }
    auto* page = add_general_page();
    page->set_columns(1);
    page->add_hint(text);
}

QWidget* PropertyEditor::link(const wwiser::Object& object) {
    auto* button = flat_link(object_icon(object), object_title(object));
    button->setToolTip(tx(Text::CommonOpenNamed).arg(object_kind_text(object)));
    connect(button, &QPushButton::clicked, this, [this, &object] { emit navigate(Target::of_object(object)); });
    return button;
}

QWidget* PropertyEditor::media_link(std::int64_t id, const wwiser::Root* bank) {
    auto* button = flat_link(media_icon(), QStringLiteral("%1.wem").arg(id));
    connect(button, &QPushButton::clicked, this, [this, id, bank] { emit navigate(Target::of_media(id, bank)); });
    return button;
}

QWidget* PropertyEditor::bank_link(const wwiser::Root& bank) {
    auto* button = flat_link(bank_icon(), qs(bank.filename()));
    Target target;
    target.kind = Target::Kind::Bank;
    target.bank = &bank;
    connect(button, &QPushButton::clicked, this, [this, target] { emit navigate(target); });
    return button;
}

QWidget* PropertyEditor::package_link(std::size_t package) {
    const auto& file = session_.workspace().packages().at(package);
    auto* button = flat_link(package_icon(), qs(file.input.file.filename()));
    Target target;
    target.kind = Target::Kind::Package;
    target.package = package;
    connect(button, &QPushButton::clicked, this, [this, target] { emit navigate(target); });
    return button;
}

}  // namespace wq::gui
