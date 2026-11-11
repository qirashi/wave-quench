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
#include "qt_text.h"
#include "session.h"
#include "structure_actions.h"
#include "style.h"

#include "core/bank_view.h"
#include "core/media.h"
#include "core/node_text.h"
#include "core/variants.h"

#include <wwiser/finder.h>
#include <wwiser/hierarchy.h>

#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPushButton>
#include <QStackedWidget>
#include <QTabBar>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <exception>
#include <map>
#include <optional>
#include <stdexcept>
#include <unordered_set>

namespace wq::gui {
namespace {

constexpr int kTargetRole = Qt::UserRole + 1;  // the object of a row, as quintptr

// "0x00 [Random]" -> "Random"; the text itself when it has no brackets.
QString meaning(const wwiser::Field& field) {
    const QString text = qs(wq::field_text(field));
    const auto open = text.indexOf(QLatin1Char('['));
    const auto close = text.lastIndexOf(QLatin1Char(']'));
    return open >= 0 && close > open ? text.mid(open + 1, close - open - 1) : QString();
}

// Readable names of the properties of AkPropBundle.
QString property_name(const QString& name) {
    static const std::map<QString, QString> names{
        {QStringLiteral("Volume"), tx(Text::PropsVolumeDB)},
        {QStringLiteral("Pitch"), tx(Text::PropsPitchCents)},
        {QStringLiteral("LPF"), tx(Text::PropsLowPass)},
        {QStringLiteral("HPF"), tx(Text::PropsHighPass)},
        {QStringLiteral("BusVolume"), tx(Text::PropsBusVolumeDB)},
        {QStringLiteral("MakeUpGain"), tx(Text::PropsMakeUpGainDB)},
        {QStringLiteral("Priority"), tx(Text::PropsPriority)},
        {QStringLiteral("PriorityDistanceOffset"), tx(Text::PropsPriorityOffset)},
        {QStringLiteral("DelayTime"), tx(Text::PropsDelayMs)},
        {QStringLiteral("TransitionTime"), tx(Text::PropsTransitionMs)},
        {QStringLiteral("Loop"), tx(Text::PropsLoops)},
        {QStringLiteral("InitialDelay"), tx(Text::PropsInitialDelayS)},
        {QStringLiteral("CenterPCT"), tx(Text::PropsCenter)},
        {QStringLiteral("AttenuationID"), tx(Text::CommonAttenuation)},
        {QStringLiteral("Probability"), tx(Text::PropsProbability)},
    };
    const auto found = names.find(name);
    return found != names.end() ? found->second : name;
}

// The property items (AkPropBundle) of an object, depth first.
void collect_props(const wwiser::Node& node, std::vector<const wwiser::Object*>& out) {
    for (const auto& child : node.children()) {
        if (child->kind() != wwiser::NodeKind::Object && child->kind() != wwiser::NodeKind::List) {
            continue;
        }
        if (child->kind() == wwiser::NodeKind::Object && child->name() == "AkPropBundle") {
            out.push_back(static_cast<const wwiser::Object*>(child.get()));
        } else {
            collect_props(*child, out);
        }
    }
}

// Objects up from this one: the parent, its parent...
std::vector<const wwiser::Object*> ancestors(const wwiser::Hierarchy& hierarchy, const wwiser::Object& object) {
    std::vector<const wwiser::Object*> chain;
    for (const auto* up = hierarchy.parent(object); up && chain.size() < 64; up = hierarchy.parent(*up)) {
        if (std::ranges::find(chain, up) != chain.end()) {
            break;
        }
        chain.push_back(up);
    }
    return chain;
}

QTreeWidgetItem* object_row(QTreeWidgetItem* parent, const wwiser::Object& object, const QString& note = {}) {
    auto* item = new QTreeWidgetItem(parent);
    item->setIcon(0, object_icon(object));
    item->setText(0, object_title(object));
    item->setText(1, note.isEmpty() ? object_kind_text(object) : note);
    item->setText(2, qs(object.root().filename()));
    item->setForeground(1, colors::muted());
    item->setForeground(2, colors::muted());
    item->setData(0, kTargetRole, QVariant::fromValue(reinterpret_cast<quintptr>(&object)));
    return item;
}

// A link in a row of the inspector: a flat button with the text on the left.
QPushButton* flat_link(const QIcon& icon, const QString& text) {
    auto* button = new QPushButton(icon, text);
    button->setFlat(true);
    button->setStyleSheet(QStringLiteral("text-align: left; padding: 2px 4px;"));
    return button;
}

// A weight typed as Wwise shows it, in the user's or the C locale.
void apply_weight(Session& session, const wwiser::Object& container, const wq::PlaylistWeight& item,
                  const QString& text) {
    bool ok = false;
    double weight = QLocale().toDouble(text.trimmed(), &ok);
    if (!ok) {
        weight = text.trimmed().toDouble(&ok);
    }
    if (ok && weight == item.weight) {
        return;
    }
    try {
        if (!ok) {
            throw std::invalid_argument("not a number");
        }
        (void)wq::weight_value(*item.field, weight);
    } catch (const std::exception&) {
        const QString minimum = item.field->name() == "weight" ? QLocale().toString(0.001) : QStringLiteral("1");
        session.log(wwiser::LogLevel::Warning, tx(Text::PropsWeightOutOfRange).arg(minimum));
        return;
    }
    if (const auto error = session.set_weight(container, item.sound, weight)) {
        session.log(wwiser::LogLevel::Warning, QStringLiteral("%1: %2").arg(qs(item.field->name()), *error));
    }
}

QTreeWidget* object_list(const QStringList& headers) {
    auto* list = new QTreeWidget;
    list->setHeaderLabels(headers);
    list->setUniformRowHeights(true);
    list->setRootIsDecorated(true);
    list->header()->setStretchLastSection(true);
    list->setColumnWidth(0, 300);
    list->setColumnWidth(1, 200);
    remember_columns(list->header(), QStringLiteral("object-list"));
    return list;
}

}  // namespace

PropertyEditor::PropertyEditor(Session& session, QWidget* parent) : QWidget(parent), session_(session) {
    tabs_ = new QTabBar(this);
    tabs_->setDrawBase(false);
    tabs_->setExpanding(false);
    pages_ = new QStackedWidget(this);
    fields_ = new FieldsView(session_, this);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    layout->addWidget(make_header());
    layout->addWidget(tabs_);
    layout->addWidget(pages_, 1);

    connect(tabs_, &QTabBar::currentChanged, this, [this](int index) {
        if (index >= 0) {
            pages_->setCurrentIndex(index);
        }
    });
    connect(tabs_, &QTabBar::tabBarClicked, this, [this](int index) {
        if (index >= 0) {
            chosen_tab_ = tabs_->tabText(index);
        }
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
    while (tabs_->count() > 0) {
        tabs_->removeTab(0);
    }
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
    auto* page = new Inspector(this);
    page->setMinimumWidth(0);
    page->clear();
    page->set_columns(width() >= 960 ? 3 : width() >= 620 ? 2 : 1);
    add_page(tx(Text::PropsGeneral), page);
    return page;
}

void PropertyEditor::add_page(const QString& title, QWidget* page) {
    pages_->addWidget(page);
    const QSignalBlocker block(tabs_);
    tabs_->addTab(title);
}

void PropertyEditor::add_fields_page(const wwiser::Node& root) {
    fields_->set_root(&root);
    add_page(tx(Text::PropsBankFields), fields_);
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
        if (tabs_->tabText(i) == chosen_tab_) {
            current = i;
        }
    }
    tabs_->setVisible(tabs_->count() > 1);
    tabs_->setCurrentIndex(current);
    pages_->setCurrentIndex(current);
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
    const int tab = tabs_->currentIndex();
    show_target(target_);
    if (tab >= 0 && tab < tabs_->count()) {
        tabs_->setCurrentIndex(tab);
    }
}

void PropertyEditor::show_empty(const QString& text) {
    if (target_.kind == Target::Kind::None) {
        set_header(QIcon(), tx(Text::CommonNothingSelected), QString());
    }
    auto* page = add_general_page();
    page->set_columns(1);
    page->add_text(text, QStringLiteral("hint"));
}

// ---------------------------------------------------------------- objects

void PropertyEditor::show_object(const wwiser::Object& object) {
    const auto id = object_id(object);
    set_header(object_icon(object), object_title(object),
               QStringLiteral("%1 · ID %2 · %3")
                   .arg(object_kind_text(object), id ? id_text(*id) : QStringLiteral("—"), qs(object.root().filename())));

    const auto media = media_ids(session_.workspace().hierarchy(), object);
    if (!media.empty()) {
        connect(add_button(QStringLiteral("play"), tx(Text::PropsListen)), &QPushButton::clicked, this,
                [this, &object] { emit play_requested(Target::of_object(object)); });
    }
    if (media.size() == 1 && !wwiser::Hierarchy::sources(object).empty()) {
        add_replace_buttons(media.front());
    }
    if (!media.empty()) {
        const QString name = object_title(object);
        connect(add_button(QStringLiteral("extract"), tx(Text::CommonExtractSounds).arg(media.size())),
                &QPushButton::clicked, this,
                [this, media, name] { media_actions::extract_all(this, session_, media, name); });
    }
    add_structure_buttons(object);

    auto* page = add_general_page();
    add_object_rows(*page, object);
    add_props(*page, object);
    add_kind_rows(*page, object);
    if (!media.empty()) {
        add_media_rows(*page, media);
    }
    if (wwiser::Hierarchy::is_event(object)) {
        add_page(tx(Text::CommonActions), actions_page(object));
    }
    add_fields_page(object);
    add_page(tx(Text::CommonUsedIn), used_in_page({&object}));
}

// A sound with its own .wem: replaced from here as from the .wem page.
void PropertyEditor::add_replace_buttons(std::int64_t media) {
    auto* replace = add_button(QStringLiteral("replace"), tx(Text::CommonReplaceWem));
    replace->setToolTip(tx(Text::PropsWemAllItsCopiesInThe).arg(media));
    connect(replace, &QPushButton::clicked, this, [this, media] { media_actions::replace(this, session_, media); });
    if (session_.workspace().media_changed(media)) {
        connect(add_button(QStringLiteral("undo"), tx(Text::CommonRestoreOriginal)), &QPushButton::clicked, this,
                [this, media] { media_actions::revert(session_, media); });
    }
}

// Queued: the edit parses the bank again and rebuilds this editor.
void PropertyEditor::add_structure_buttons(const wwiser::Object& object) {
    if (wq::takes_sounds(object)) {
        connect(
            add_button(QStringLiteral("add"), structure_actions::add_text(object)), &QPushButton::clicked, this,
            [this, &object] { structure_actions::add_sounds(this, session_, object); }, Qt::QueuedConnection);
        if (!structure_actions::container_media(object).empty()) {
            auto* in_order = add_button(QStringLiteral("replace"), tx(Text::PropsReplaceInOrder));
            in_order->setToolTip(tx(Text::PropsSeveralFilesInPlaceOfThe));
            connect(in_order, &QPushButton::clicked, this,
                    [this, &object] { structure_actions::replace_in_order(this, session_, object); });
        }
    }
    if (structure_actions::sound_container(session_, object)) {
        connect(
            add_button(QStringLiteral("delete"), tx(Text::CommonRemoveFromContainer)), &QPushButton::clicked, this,
            [this, &object] { structure_actions::remove_sound(this, session_, object); }, Qt::QueuedConnection);
    }
}

// "Звук", "Звук · новый", "Звук · .wem заменён".
QString PropertyEditor::child_label(const wwiser::Object& child) const {
    const auto& workspace = session_.workspace();
    const auto id = object_id(child).value_or(0);
    const bool added = std::ranges::any_of(workspace.changes(), [id](const wq::Change& change) {
        return change.kind == wq::ChangeKind::Structure &&
               change.structure == wq::StructureEdit::VariantAdded && change.object == id;
    });
    const auto media = media_ids(workspace.hierarchy(), child);
    const bool replaced = std::ranges::any_of(media, [&](std::int64_t wem) { return workspace.media_changed(wem); });
    QString label = object_kind_text(child);
    if (added) {
        label += tx(Text::PropsNew);
    } else if (replaced) {
        label += tx(Text::PropsWemReplaced);
    }
    return label;
}

// The children of a Switch container under the switches that play them.
void PropertyEditor::add_switch_rows(Inspector& page, const wwiser::Object& container) {
    const auto children = wq::bank_children(container);
    const auto child_of = [&children](std::int64_t id) -> const wwiser::Object* {
        const auto it = std::ranges::find_if(children, [id](const auto* child) { return object_id(*child) == id; });
        return it != children.end() ? *it : nullptr;
    };
    std::vector<std::int64_t> assigned;
    page.add_section(tx(Text::PropsSwitches));
    for (const auto& group : wq::switch_groups(container)) {
        if (group.nodes.empty()) {
            page.add_row(switch_name(group), tx(Text::PropsSilence));
        }
        for (const auto node : group.nodes) {
            const auto* child = child_of(node);
            page.add_row(switch_name(group), child ? link(*child) : new QLabel(id_text(node)));
            assigned.push_back(node);
        }
    }
    for (const auto* child : children) {
        if (std::ranges::find(assigned, object_id(*child).value_or(0)) == assigned.end()) {
            page.add_row(tx(Text::PropsNone), link(*child));
        }
    }
    page.add_text(tx(Text::PropsTheSoundsOfOneSwitchPlay),
                  QStringLiteral("hint"));
}

// The variants of a Random/Sequence container; in Random mode with their weights.
void PropertyEditor::add_variant_rows(Inspector& page, const wwiser::Object& container) {
    const bool random = wq::initial_values(container).integer_or("eMode", 0) == 0;
    const auto weights = random ? wq::playlist_weights(container) : std::vector<wq::PlaylistWeight>{};
    double total = 0;
    for (const auto& weight : weights) {
        total += weight.weight;
    }
    page.add_section(tx(Text::PropsVariants));
    for (const auto* variant : wq::bank_children(container)) {
        const auto id = object_id(*variant).value_or(0);
        const auto weight = std::ranges::find(weights, id, &wq::PlaylistWeight::sound);
        page.add_row(child_label(*variant),
                     weight != weights.end() ? weight_editor(container, *variant, *weight, total) : link(*variant));
    }
    if (!weights.empty()) {
        page.add_text(tx(Text::PropsWeightsHint), QStringLiteral("hint"));
    }
    page.add_text(tx(Text::PropsAddYourOwnSoundsWithAdd), QStringLiteral("hint"));
}

// The variant's link, its weight to edit and its share of the plays.
QWidget* PropertyEditor::weight_editor(const wwiser::Object& container, const wwiser::Object& variant,
                                       const wq::PlaylistWeight& weight, double total) {
    auto* box = new QWidget;
    auto* layout = new QHBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);
    layout->addWidget(link(variant), 1);
    auto* input = new QLineEdit(QLocale().toString(weight.weight, 'g', 6), box);
    input->setFont(monoFont());
    input->setMaximumWidth(80);
    input->setToolTip(tx(Text::PropsEnterWrite).arg(qs(weight.field->name()), qs(weight.field->type_name())));
    if (session_.workspace().field_change(*weight.field)) {
        input->setStyleSheet(QStringLiteral("color: %1;").arg(colors::modified().name()));
    }
    layout->addWidget(input);
    const double share = total > 0 ? weight.weight * 100 / total : 0;
    auto* note = new QLabel(tx(Text::PropsWeightShare).arg(QLocale().toString(share, 'f', share < 10 ? 1 : 0)), box);
    note->setObjectName(QStringLiteral("muted"));
    layout->addWidget(note);

    connect(input, &QLineEdit::returnPressed, this,
            [this, &container, weight, input] { apply_weight(session_, container, weight, input->text()); });
    return box;
}

void PropertyEditor::add_object_rows(Inspector& page, const wwiser::Object& object) {
    const auto& hierarchy = session_.workspace().hierarchy();
    page.add_section(tx(Text::PropsObject));
    page.add_row(tx(Text::CommonType), object_kind_text(object));
    if (const auto id = object_id(object)) {
        page.add_row(tx(Text::CommonID), id_text(*id), true);
    }
    page.add_row(tx(Text::CommonBank), qs(object.root().filename()));
    const auto* parent = hierarchy.parent(object);
    if (parent) {
        page.add_row(tx(Text::PropsParent), link(*parent));
    }
    // a bus's OverrideBusId is its parent, already shown when it's loaded
    const bool bus_parent_shown = parent && wwiser::Hierarchy::is_bus(object);
    if (auto* bus = gui::find_field(object, "OverrideBusId");
        bus && !bus_parent_shown && wwiser::as_int(bus->value()).value_or(0) != 0) {
        const auto* target = hierarchy.object(*wwiser::as_int(bus->value()));
        page.add_row(tx(Text::CommonBus), target ? link(*target) : field_editor(*bus));
    }
    const auto children = hierarchy.children(object);
    if (!children.empty()) {
        page.add_row(tx(Text::PropsChildren), QString::number(children.size()));
    }
}

void PropertyEditor::add_props(Inspector& page, const wwiser::Object& object) {
    if (wwiser::Hierarchy::is_event(object)) {
        return;
    }
    std::vector<const wwiser::Object*> props;
    collect_props(object, props);
    page.add_section(tx(Text::PropsProperties));
    if (props.empty()) {
        page.add_text(tx(Text::PropsAllAtDefaultsSuchPropertiesArent));
        return;
    }
    for (const auto* prop : props) {
        const auto* id = wwiser::direct_field(*prop, "pID");
        const QString name = id ? property_name(meaning(*id)) : tx(Text::PropsProperty);
        if (auto* value = as_field(wwiser::direct_field(*prop, "pValue"))) {
            page.add_row(name, field_editor(*value));
            continue;
        }
        // Ranged modifiers: the random range around the value.
        const auto* min = wwiser::direct_field(*prop, "min");
        const auto* max = wwiser::direct_field(*prop, "max");
        if (min && max) {
            page.add_row(tx(Text::PropsRandomizer).arg(name),
                         QStringLiteral("%1 … %2").arg(qs(wq::field_text(*min)), qs(wq::field_text(*max))));
        }
    }
}

void PropertyEditor::add_kind_rows(Inspector& page, const wwiser::Object& object) {
    const std::string_view kind = object.name();
    if (kind == "CAkRanSeqCntr") {
        page.add_section(tx(Text::PropsPlayback));
        add_field_row(page, tx(Text::CommonType), object, "eMode");
        add_field_row(page, tx(Text::PropsRandom), object, "eRandomMode");
        add_field_row(page, tx(Text::PropsAvoidRepeatingTheLast), object, "wAvoidRepeatCount");
        add_field_row(page, tx(Text::PropsContinuous), object, "bIsContinuous");
        add_field_row(page, tx(Text::PropsLoops0Infinite), object, "sLoopCount");
        add_field_row(page, tx(Text::PropsTransition), object, "eTransitionMode");
        add_field_row(page, tx(Text::PropsTransitionDurationMs), object, "fTransitionTime");
        add_variant_rows(page, object);
    } else if (kind == "CAkSwitchCntr") {
        page.add_section(tx(Text::PropsSwitch));
        add_field_row(page, tx(Text::PropsGroupType), object, "eGroupType");
        add_field_row(page, tx(Text::PropsGroup), object, "ulGroupID");
        add_field_row(page, tx(Text::PropsDefault), object, "ulDefaultSwitch");
        add_field_row(page, tx(Text::PropsContinuous), object, "bIsContinuousValidation");
        add_switch_rows(page, object);
    } else if (kind == "CAkLayerCntr") {
        page.add_section(tx(Text::PropsSounds));
        for (const auto* child : wq::bank_children(object)) {
            page.add_row(child_label(*child), link(*child));
        }
        add_field_row(page, tx(Text::PropsCrossfadeLayers), object, "ulNumLayers");
        page.add_text(tx(Text::PropsAllSoundsOfABlendContainer),
                      QStringLiteral("hint"));
    } else if (kind == "CAkSound") {
        page.add_section(tx(Text::PropsSource));
        add_field_row(page, tx(Text::CommonCodec), object, "ulPluginID");
        add_field_row(page, tx(Text::PropsStorage), object, "StreamType");
        if (const auto* source = gui::find_field(object, "sourceID")) {
            page.add_row(tx(Text::CommonWemColumn), media_link(wwiser::as_int(source->value()).value_or(0)));
        }
        add_field_row(page, tx(Text::PropsInMemoryBytes), object, "uInMemoryMediaSize");
    } else if (wwiser::Hierarchy::is_action(object)) {
        page.add_section(tx(Text::CommonAction));
        add_field_row(page, tx(Text::CommonType), object, "ulActionType");
        if (const auto* target = session_.workspace().hierarchy().target(object)) {
            page.add_row(tx(Text::PropsTarget), link(*target));
        } else {
            add_field_row(page, tx(Text::PropsTarget), object, "idExt");
        }
    }
    if (gui::find_field(object, "u16MaxNumInstance")) {
        page.add_section(tx(Text::PropsLimits));
        add_field_row(page, tx(Text::PropsMaxInstances0NoLimit), object, "u16MaxNumInstance");
        add_field_row(page, tx(Text::PropsBelowVolumeThreshold), object, "eBelowThresholdBehavior");
        add_field_row(page, tx(Text::PropsVirtualVoiceQueue), object, "eVirtualQueueBehavior");
    }
}

void PropertyEditor::add_media_rows(Inspector& page, const std::vector<std::int64_t>& media) {
    const auto& workspace = session_.workspace();
    const auto changed = std::ranges::count_if(media, [&](std::int64_t id) { return workspace.media_changed(id); });
    const auto loaded =
        std::ranges::count_if(media, [&](std::int64_t id) { return workspace.preferred_copy(id).has_value(); });
    page.add_section(tx(Text::CommonWemColumn));
    page.add_row(tx(Text::PropsTotal), QString::number(media.size()));
    page.add_row(tx(Text::PropsLoaded), QString::number(loaded));
    page.add_row(tx(Text::PropsReplaced), QString::number(changed));
    if (media.size() == 1) {
        page.add_row(tx(Text::CommonFile), media_link(media.front()));
    }
}

void PropertyEditor::add_field_row(Inspector& page, const QString& label, const wwiser::Object& object,
                                   std::string_view name) {
    if (auto* field = gui::find_field(object, name)) {
        page.add_row(label, field_editor(*field));
    }
}

// An editor for a field stored in the bank, or its text; the meaning of the
// value (an enum, a name) next to it.
QWidget* PropertyEditor::field_editor(wwiser::Field& field) {
    auto* box = new QWidget;
    auto* layout = new QHBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);
    QString note = meaning(field);
    if (const auto name = wq::id_name(field); !name.empty()) {
        note = qs(name);
    }
    if (editable(field)) {
        auto* input = new QLineEdit(edit_text(field.value()), box);
        input->setFont(monoFont());
        input->setMaximumWidth(130);
        input->setToolTip(tx(Text::PropsEnterWrite).arg(qs(field.name()), qs(field.type_name())));
        layout->addWidget(input);
        wwiser::Field* target = &field;
        connect(input, &QLineEdit::returnPressed, this,
                [this, target, input] { apply_text(session_, *target, input->text()); });
        if (session_.workspace().field_change(field)) {
            input->setStyleSheet(QStringLiteral("color: %1;").arg(colors::modified().name()));
        }
    } else {
        auto* value = new QLabel(qs(wwiser::python_str(field.value())), box);
        value->setFont(monoFont());
        value->setToolTip(tx(Text::PropsComputedFromAnotherField).arg(qs(field.name())));
        layout->addWidget(value);
    }
    if (!note.isEmpty()) {
        auto* label = new QLabel(note, box);
        label->setObjectName(QStringLiteral("muted"));
        layout->addWidget(label);
    }
    layout->addStretch();
    return box;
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

QWidget* PropertyEditor::actions_page(const wwiser::Object& event) {
    const auto& hierarchy = session_.workspace().hierarchy();
    auto* list = object_list({tx(Text::CommonAction), tx(Text::PropsTarget), tx(Text::PropsTargetType)});
    list->setRootIsDecorated(false);
    for (const auto* action : hierarchy.actions(event)) {
        auto* item = new QTreeWidgetItem(list);
        item->setIcon(0, object_icon(*action));
        item->setText(0, object_title(*action));
        const auto* target = hierarchy.target(*action);
        if (target) {
            item->setIcon(1, object_icon(*target));
            item->setText(1, object_title(*target));
            item->setText(2, object_kind_text(*target));
        } else {
            item->setText(1, QStringLiteral("—"));
        }
        item->setForeground(2, colors::muted());
        item->setData(0, kTargetRole, QVariant::fromValue(reinterpret_cast<quintptr>(target ? target : action)));
    }
    return object_list_page(list);
}

QWidget* PropertyEditor::object_list_page(QTreeWidget* list) {
    connect(list, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) {
        if (const auto value = item->data(0, kTargetRole).value<quintptr>()) {
            emit navigate(Target::of_object(*reinterpret_cast<const wwiser::Object*>(value)));
        }
    });
    return list_block(list, this);
}

QWidget* PropertyEditor::used_in_page(const std::vector<const wwiser::Object*>& objects) {
    const auto& hierarchy = session_.workspace().hierarchy();
    auto* list = object_list({tx(Text::PropsObject), tx(Text::CommonType), tx(Text::CommonBank)});

    // What leads to these objects: they themselves and their parents.
    std::unordered_set<const wwiser::Object*> reached(objects.begin(), objects.end());
    auto* parents = new QTreeWidgetItem(list, {tx(Text::PropsParents)});
    for (const auto* object : objects) {
        for (const auto* up : ancestors(hierarchy, *object)) {
            object_row(parents, *up);
            reached.insert(up);
        }
    }
    auto* events = new QTreeWidgetItem(list, {tx(Text::CommonEvents)});
    for (const auto* event : hierarchy.events()) {
        for (const auto* action : hierarchy.actions(*event)) {
            if (const auto* target = hierarchy.target(*action); target && reached.contains(target)) {
                object_row(events, *event, object_kind_text(*action) + QStringLiteral(" → ") + object_title(*target));
                break;
            }
        }
    }
    for (auto* group : {parents, events}) {
        group->setText(0, QStringLiteral("%1  %2").arg(group->text(0)).arg(group->childCount()));
        group->setForeground(0, colors::muted());
        group->setFlags(Qt::ItemIsEnabled);
        group->setExpanded(true);
    }
    return object_list_page(list);
}

// ---------------------------------------------------------------- .wem

void PropertyEditor::show_media(std::int64_t id) {
    const auto& workspace = session_.workspace();
    const auto owners = workspace.media_owners(id);
    set_header(icons::get(QStringLiteral("wem")), QStringLiteral("%1.wem").arg(id),
               owners.empty() ? tx(Text::PropsSound)
                              : QStringLiteral("%1 %2").arg(object_kind_text(*owners.front()), object_title(*owners.front())));

    const auto copies = workspace.locate_media(id);
    const auto change = std::ranges::find_if(workspace.changes(), [id](const wq::Change& item) {
        return item.kind == wq::ChangeKind::Media && item.location.id == id;
    });
    const bool changed = change != workspace.changes().end();

    if (!copies.empty()) {
        connect(add_button(QStringLiteral("play"), tx(Text::PropsListen)), &QPushButton::clicked, this,
                [this, id] { emit play_requested(Target::of_media(id)); });
        auto* replace = add_button(QStringLiteral("replace"), tx(Text::PropsReplace));
        replace->setDefault(true);
        connect(replace, &QPushButton::clicked, this, [this, id] { media_actions::replace(this, session_, id); });
        connect(add_button(QStringLiteral("extract"), tx(Text::PropsExtract)), &QPushButton::clicked, this,
                [this, id] { media_actions::extract(this, session_, id); });
    }
    if (changed) {
        connect(add_button(QStringLiteral("undo"), tx(Text::CommonRestoreOriginal)), &QPushButton::clicked, this,
                [this, id] { media_actions::revert(session_, id); });
    }

    auto* page = add_general_page();
    if (const auto copy = workspace.preferred_copy(id)) {
        try {
            const auto bytes = changed ? change->replacement : workspace.media_bytes(*copy);
            page->add_section(changed ? tx(Text::CommonReplacement) : tx(Text::CommonFile));
            if (changed) {
                page->add_row(tx(Text::CommonFile), qs(change->source.filename()));
            }
            page->add_wem_rows(bytes, !changed && copy->prefetch);
            if (changed) {
                page->add_section(tx(Text::CommonOriginal));
                page->add_wem_rows(change->original, change->location.prefetch);
            }
        } catch (const std::exception& e) {
            page->add_text(qs(e.what()), QStringLiteral("warning"));
        }
    }
    page->add_section(tx(Text::PropsLocation));
    if (copies.empty()) {
        page->add_text(tx(Text::PropsNotFoundInTheOpenFiles),
                       QStringLiteral("warning"));
    }
    for (const auto& copy : copies) {
        page->add_row(qs(workspace.location_name(copy)),
                      copy.prefetch ? tx(Text::PropsStartOnly).arg(qs(wq::size_text(copy.size)))
                                    : qs(wq::size_text(copy.size)));
    }
    if (!owners.empty()) {
        page->add_section(tx(Text::PropsPlayedBy));
        for (const auto* owner : owners) {
            page->add_row(qs(owner->root().filename()), link(*owner));
        }
    }
    page->add_text(tx(Text::PropsToReplaceItJustDropA), QStringLiteral("hint"));
    add_page(tx(Text::CommonUsedIn), used_in_page(owners));
}

void PropertyEditor::show_media_list(const Target& target) {
    const auto& workspace = session_.workspace();
    std::vector<std::int64_t> ids;
    std::uint64_t size = 0;
    if (target.kind == Target::Kind::BankMedia) {
        const auto index = workspace.bank_index(*target.bank);
        for (const auto& location : workspace.file_media({wq::FileKind::Bank, index.value_or(0)})) {
            ids.push_back(location.id);
            size += location.size;
        }
        set_header(icons::get(QStringLiteral("wem")), tx(Text::CommonMediaWem), qs(target.bank->filename()));
    } else if (target.kind == Target::Kind::BankStreamed) {
        // The size of the copies that are open, the first of each .wem.
        for (const auto id : wq::streamed_media(*target.bank)) {
            ids.push_back(id);
            if (const auto copy = workspace.preferred_copy(id); copy && !copy->prefetch) {
                size += copy->size;
            }
        }
        set_header(icons::get(QStringLiteral("package")), tx(Text::CommonStreamedWem), qs(target.bank->filename()));
    } else {
        for (const auto& file : workspace.media_files()) {
            ids.push_back(file.id);
            size += file.size;
        }
        set_header(icons::get(QStringLiteral("wem")), tx(Text::CommonLooseWem), tx(Text::PropsFilesNextToTheBanks));
    }
    const QString name = title_->text();
    connect(add_button(QStringLiteral("extract"), tx(Text::PropsExtractAll)), &QPushButton::clicked, this,
            [this, ids, name] { media_actions::extract_all(this, session_, ids, name); });
    auto* page = add_general_page();
    page->add_section(tx(Text::CommonWemColumn));
    page->add_row(tx(Text::PropsFiles), QString::number(ids.size()));
    page->add_row(tx(Text::CommonSize), qs(wq::size_text(size)));
    page->add_row(tx(Text::PropsReplaced), QString::number(std::ranges::count_if(
                                      ids, [&](std::int64_t id) { return workspace.media_changed(id); })));
}

// ---------------------------------------------------------------- files

void PropertyEditor::show_bank(const wwiser::Root& bank) {
    const auto& workspace = session_.workspace();
    const auto index = workspace.bank_index(bank).value_or(0);
    const auto& file = workspace.banks()[index];
    set_header(bank_icon(), qs(bank.filename()), tx(Text::PropsBankVersion).arg(bank.version()));

    const std::vector<const wwiser::Root*> banks{&bank};
    connect(add_button(QStringLiteral("extract"), tx(Text::PropsExtractTheBanksSounds)), &QPushButton::clicked, this,
            [this, banks] { media_actions::extract_banks(this, session_, banks); });
    connect(add_button(QStringLiteral("dump"), tx(Text::PropsXMLDump)), &QPushButton::clicked, this,
            [this, banks] { media_actions::dump_xml(this, session_, banks); });

    auto* page = add_general_page();
    page->add_section(tx(Text::CommonBank));
    const auto home = workspace.home_package(index);
    if (home) {
        page->add_row(tx(Text::PropsPackage), package_link(*home));
    } else {
        page->add_row(tx(Text::CommonFile), qs(file.input.file));
    }
    page->add_row(tx(Text::PropsVersion), QString::number(bank.version()));
    page->add_row(tx(Text::CommonID), id_text(bank.id().value_or(0)), true);
    page->add_row(tx(Text::PropsParseErrors), QString::number(bank.error_count()));
    page->add_row(tx(Text::PropsNotParsed), QString::number(bank.skip_count()));
    if (workspace.file_changed({wq::FileKind::Bank, index})) {
        page->add_text(tx(Text::PropsThereAreUnsavedChanges), QStringLiteral("warning"));
    }
    if (home) {
        page->add_text(tx(Text::PropsBankOnlyInPackage), QStringLiteral("hint"));
    } else if (const auto packages = workspace.bank_packages(index); !packages.empty()) {
        page->add_section(tx(Text::PropsCopyInAPackage));
        for (const auto package : packages) {
            page->add_row(tx(Text::PropsPackage), package_link(package.index));
        }
        page->add_text(tx(Text::PropsTheGameMayLoadTheBank),
                       QStringLiteral("hint"));
    }

    std::map<Category, std::size_t> counts;
    for (const auto* object : wwiser::hirc_items(bank)) {
        ++counts[object_category(*object)];
    }
    page->add_section(tx(Text::PropsContents));
    for (const auto category : {Category::Events, Category::Actions, Category::Sounds, Category::Music,
                                Category::Buses, Category::Other}) {
        if (counts[category] > 0) {
            page->add_row(category_title(category), QString::number(counts[category]));
        }
    }
    page->add_row(tx(Text::CommonMediaWem),
                  QString::number(workspace.file_media({wq::FileKind::Bank, index}).size()));
    add_fields_page(bank);
}

void PropertyEditor::show_category(const Target& target) {
    const auto& hierarchy = session_.workspace().hierarchy();
    std::size_t total = 0;
    for (const auto* object : wwiser::hirc_items(*target.bank)) {
        total += object_category(*object) == target.category ? 1 : 0;
    }
    set_header(category_icon(target.category), category_title(target.category), qs(target.bank->filename()));
    auto* page = add_general_page();
    page->add_section(tx(Text::PropsCategory));
    page->add_row(tx(Text::PropsObjects), QString::number(total));
    page->add_row(tx(Text::PropsTopLevel),
                  QString::number(top_objects(hierarchy, *target.bank, target.category).size()));
    page->add_text(tx(Text::PropsTheObjectsAreInContentsBelow), QStringLiteral("hint"));
}

void PropertyEditor::show_package(std::size_t package) {
    const auto& workspace = session_.workspace();
    const auto& file = workspace.packages()[package];
    const auto& pck = *file.package;
    set_header(package_icon(), qs(file.input.file.filename()), tx(Text::PropsPackageVersion).arg(pck.version()));
    connect(add_button(QStringLiteral("extract"), tx(Text::PropsExtractAllPackage)), &QPushButton::clicked, this,
            [this, package] { media_actions::extract_package(this, session_, package); });

    auto* page = add_general_page();
    page->add_section(tx(Text::PropsPackage));
    page->add_row(tx(Text::CommonFile), qs(file.input.file));
    page->add_row(tx(Text::PropsVersion), QString::number(pck.version()));
    page->add_row(tx(Text::PropsSoundCount), QString::number(pck.entries(wwiser::PackageTable::Sounds).size()));
    page->add_row(tx(Text::PropsBanks), QString::number(pck.entries(wwiser::PackageTable::Banks).size()));
    page->add_row(tx(Text::PropsExternal), QString::number(pck.entries(wwiser::PackageTable::Externals).size()));
    QStringList languages;
    for (const auto& [id, name] : pck.languages()) {
        languages << qs(name);
    }
    page->add_section(tx(Text::PropsLanguages));
    page->add_text(languages.isEmpty() ? QStringLiteral("—") : languages.join(QStringLiteral(", ")), QStringLiteral(""));
}

void PropertyEditor::show_entry(const Target& target) {
    const auto& workspace = session_.workspace();
    const auto& pck = *workspace.packages()[target.package].package;
    const auto& entry = *target.entry;
    const bool sound = target.table == wwiser::PackageTable::Sounds;
    const QString language = qs(workspace.language_name({wq::FileKind::Package, target.package},
                                                        entry.language_id));
    set_header(sound ? icons::get(QStringLiteral("wem")) : bank_icon(),
               sound ? QStringLiteral("%1.wem").arg(entry.id) : id_text(static_cast<std::int64_t>(entry.id)),
               QStringLiteral("%1 · %2").arg(qs(workspace.packages()[target.package].input.file.filename()), language));

    if (sound) {
        const auto id = static_cast<std::int64_t>(entry.id);
        const auto language_id = entry.language_id;
        connect(add_button(QStringLiteral("play"), tx(Text::PropsListen)), &QPushButton::clicked, this,
                [this, target] { emit play_requested(target); });
        auto* replace = add_button(QStringLiteral("replace"), tx(Text::PropsReplace));
        replace->setDefault(true);
        connect(replace, &QPushButton::clicked, this,
                [this, id, language_id] { media_actions::replace(this, session_, id, language_id); });
    }
    const auto package = target.package;
    const std::vector<wwiser::PackageEntry> entries{entry};
    if (!sound && !workspace.packed_bank(package, entry)) {
        auto* open = add_button(QStringLiteral("open"), tx(Text::PackageOpenBank));
        open->setDefault(true);
        connect(open, &QPushButton::clicked, this,
                [this, package, entries] { session_.open_packed_banks(package, entries); });
    }
    connect(add_button(QStringLiteral("extract"), tx(Text::PropsExtract)), &QPushButton::clicked, this,
            [this, package, entries] { media_actions::extract_entries(this, session_, package, entries); });

    auto* page = add_general_page();
    page->add_section(tx(Text::PropsEntry));
    page->add_row(tx(Text::CommonID), id_text(static_cast<std::int64_t>(entry.id)), true);
    page->add_row(tx(Text::CommonLanguage), language);
    page->add_row(tx(Text::PropsBlock), QString::number(entry.block_size));
    page->add_row(tx(Text::CommonSize), qs(wq::size_text(entry.size)));
    if (!sound) {
        if (const auto bank = workspace.packed_bank(target.package, entry)) {
            const auto& file = workspace.banks()[*bank];
            page->add_section(file.in_package ? tx(Text::PropsBankInPackage) : tx(Text::PropsBankCopy));
            page->add_row(tx(Text::CommonBank), bank_link(*file.root));
            if (file.in_package) {
                page->add_text(tx(Text::PropsBankOnlyInPackage), QStringLiteral("hint"));
            } else {
                page->add_text(workspace.packed_copy_changed(target.package, entry)
                                   ? tx(Text::PropsTheBankIsChangedTheCopy)
                                   : tx(Text::PropsSameAsTheOpenBankThe),
                               QStringLiteral("hint"));
            }
        } else {
            page->add_section(tx(Text::PropsBankInPackage));
            page->add_text(tx(Text::PropsBankNotOpen), QStringLiteral("hint"));
        }
    }
    if (sound) {
        try {
            page->add_section(tx(Text::CommonFile));
            page->add_wem_rows(pck.bytes(entry));
        } catch (const std::exception& e) {
            page->add_text(qs(e.what()), QStringLiteral("warning"));
        }
        const auto owners = workspace.media_owners(static_cast<std::int64_t>(entry.id));
        if (!owners.empty()) {
            page->add_section(tx(Text::PropsPlayedBy));
            for (const auto* owner : owners) {
                page->add_row(qs(owner->root().filename()), link(*owner));
            }
        }
        add_page(tx(Text::CommonUsedIn), used_in_page(owners));
    }
}

}  // namespace wq::gui
