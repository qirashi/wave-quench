#include "property_editor.h"

#include "add_sounds_dialog.h"
#include "blocks.h"
#include "field_edit.h"
#include "fields_view.h"
#include "gui_text.h"
#include "icons.h"
#include "inspector.h"
#include "layout_memory.h"
#include "media_actions.h"
#include "page_tabs.h"
#include "qt_text.h"
#include "session.h"
#include "structure_actions.h"
#include "style.h"

#include "core/bank_view.h"

#include <wwiser/hierarchy.h>

#include <QAbstractScrollArea>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollBar>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>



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

PropertyEditor::PropertyEditor(Session& session, QWidget* parent) : QWidget(parent), session_(session) {
    tabs_ = new PageTabs(this);
    pages_ = new QStackedWidget(this);
    fields_ = new FieldsView(session_, this);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    layout->addWidget(make_header());
    layout->addWidget(tabs_);
    layout->addWidget(pages_, 1);

    connect(tabs_, &PageTabs::chosen, this, [this](int index) {
        pages_->setCurrentIndex(index);
        chosen_tab_ = tabs_->text(index);
    });
    connect(fields_, &FieldsView::navigate, this, [this](const wwiser::Object* object) {
        if (object) {
            emit navigate(Target::of_object(*object));
        }
    });
    show_target(Target{});
}

QWidget* PropertyEditor::make_header() {
    auto* bar = new QWidget(this);
    icon_ = new QLabel(bar);
    icon_->setFixedSize(32, 32);
    title_ = new QLabel(bar);
    title_->setObjectName(QStringLiteral("title"));
    title_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    subtitle_ = new QLabel(bar);
    subtitle_->setObjectName(QStringLiteral("muted"));
    subtitle_->setTextInteractionFlags(Qt::TextSelectableByMouse);

    auto* names = new QVBoxLayout;
    names->setSpacing(0);
    names->addWidget(title_);
    names->addWidget(subtitle_);

    buttons_ = new QHBoxLayout;
    buttons_->setSpacing(6);

    auto* layout = new QHBoxLayout(bar);
    layout->setContentsMargins(4, 2, 0, 0);
    layout->setSpacing(10);
    layout->addWidget(icon_);
    layout->addLayout(names, 1);
    layout->addLayout(buttons_);
    return bar;
}

// ---------------------------------------------------------------- frame

void PropertyEditor::reset() {
    tabs_->clear();
    while (pages_->count() > 0) {
        QWidget* page = pages_->widget(0);
        pages_->removeWidget(page);
        if (page != fields_) {
            page->deleteLater();
        }
    }
    fields_->hide();
    while (QLayoutItem* item = buttons_->takeAt(0)) {
        if (QWidget* widget = item->widget()) {
            widget->deleteLater();
        }
        delete item;
    }
}

void PropertyEditor::set_header(const QIcon& icon, const QString& title, const QString& subtitle) {
    icon_->setPixmap(icon.isNull() ? QPixmap() : icon.pixmap(28, 28));
    title_->setText(title);
    subtitle_->setText(subtitle);
    subtitle_->setVisible(!subtitle.isEmpty());
}

QPushButton* PropertyEditor::add_button(const QString& icon, const QString& text) {
    auto* button = new QPushButton(icons::get(icon), text, this);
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
    add_page(title, page);
    return page;
}

void PropertyEditor::add_page(const QString& title, QWidget* page, bool aside) {
    pages_->addWidget(page);
    tabs_->add(title, aside);
}

void PropertyEditor::show_tab(int index) {
    tabs_->set_current(index);
    pages_->setCurrentIndex(index);
}

void PropertyEditor::add_fields_page(const wwiser::Node& root) {
    fields_->set_root(&root);
    add_page(tx(Text::PropsBankFields), fields_, true);
}

void PropertyEditor::show_target(const Target& target) {
    target_ = target;
    reset();
    switch (target.kind) {
        case Target::Kind::None:
            show_empty(session_.workspace().empty()
                           ? tx(Text::PropsOpenBanksBnkPackagesPckOr)
                           : tx(Text::PropsSelectABankEventOrObject));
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
        case Target::Kind::Media: show_media(target.media); break;
        case Target::Kind::Package:
        case Target::Kind::PackageTable: show_package(target.package); break;
        case Target::Kind::PackageEntry: show_entry(target); break;
    }
    buttons_->addStretch(0);
    // The tab the user chose stays chosen when the next thing has it too.
    int current = 0;
    for (int i = 0; i < tabs_->count(); ++i) {
        if (tabs_->text(i) == chosen_tab_) {
            current = i;
        }
    }
    tabs_->setVisible(tabs_->count() > 1);
    show_tab(current);
    for (int i = 0; i < pages_->count(); ++i) {
        if (auto* page = qobject_cast<Inspector*>(pages_->widget(i))) {
            page->finish();
        }
    }
}

void PropertyEditor::rebuild() {
    fields_->set_root(nullptr);
    show_target(Target{});
}

void PropertyEditor::refresh() {
    if (target_.kind == Target::Kind::Object || target_.kind == Target::Kind::Bank) {
        fields_->refresh();
    }
    const int tab = tabs_->current();
    const int scroll = current_scroll() ? current_scroll()->verticalScrollBar()->value() : 0;
    show_target(target_);
    if (tab >= 0 && tab < tabs_->count()) {
        show_tab(tab);
    }
    // The page is made again after an edit: it stays where it was scrolled,
    // once its rows are laid out.
    if (auto* area = current_scroll()) {
        QTimer::singleShot(0, area, [area, scroll] { area->verticalScrollBar()->setValue(scroll); });
    }
}

// The bank fields keep their own place.
QAbstractScrollArea* PropertyEditor::current_scroll() const {
    QWidget* page = pages_->currentWidget();
    if (page == fields_) {
        return nullptr;
    }
    if (auto* area = qobject_cast<QAbstractScrollArea*>(page)) {
        return area;
    }
    return page ? page->findChild<QAbstractScrollArea*>() : nullptr;
}

void PropertyEditor::show_empty(const QString& text) {
    if (target_.kind == Target::Kind::None) {
        set_header(QIcon(), tx(Text::CommonNothingSelected), QString());
    }
    auto* page = add_general_page();
    page->set_columns(1);
    page->add_text(text, QStringLiteral("hint"));
}

QWidget* PropertyEditor::link(const wwiser::Object& object) {
    auto* button = flat_link(object_icon(object), object_title(object));
    button->setToolTip(tx(Text::CommonOpenNamed).arg(object_kind_text(object)));
    connect(button, &QPushButton::clicked, this, [this, &object] { emit navigate(Target::of_object(object)); });
    return button;
}

QWidget* PropertyEditor::media_link(std::int64_t id) {
    auto* button = flat_link(media_icon(), QStringLiteral("%1.wem").arg(id));
    connect(button, &QPushButton::clicked, this, [this, id] { emit navigate(Target::of_media(id)); });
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
