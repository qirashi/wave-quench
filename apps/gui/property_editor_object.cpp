#include "property_editor.h"

#include "add_sounds_dialog.h"
#include "blocks.h"
#include "field_edit.h"
#include "fields_view.h"
#include "gui_text.h"
#include "inspector.h"
#include "layout_memory.h"
#include "media_actions.h"
#include "page_stack.h"
#include "param_names.h"
#include "qt_text.h"
#include "session.h"
#include "structure_actions.h"
#include "style.h"
#include "switch_assign_list.h"
#include "value_table.h"

#include "core/bank_view.h"
#include "core/effects.h"
#include "core/node_text.h"
#include "core/object_params.h"
#include "core/variants.h"
#include "icons/icons.h"

#include <wwiser/finder.h>
#include <wwiser/hierarchy.h>

#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QPushButton>
#include <QToolButton>
#include <QTreeWidget>

#include <algorithm>
#include <exception>
#include <memory>
#include <stdexcept>
#include <unordered_set>
#include <utility>

namespace wq::gui {
namespace {

constexpr int kTargetRole = Qt::UserRole + 1;  // the object of a row, as quintptr
constexpr std::int64_t kMatrixReverb = 0x00730003;
constexpr std::int64_t kRoomVerb = 0x00760003;

QToolButton* play_button(Text text, QWidget* parent) {
    auto* button = new QToolButton(parent);
    button->setObjectName(QStringLiteral("propertyIcon"));
    button->setIcon(icons::get(QStringLiteral("play")));
    button->setAutoRaise(true);
    button->setFixedSize(20, 20);
    button->setAccessibleName(tx(text));
    button->setToolTip(tx(text));
    return button;
}

// The property items (AkPropBundle) of an object, depth first.
void collect_props(const wwiser::Node& node, std::vector<const wwiser::Object*>& out) {
    for (const auto& child : node.children()) {
        if (child->kind() != wwiser::NodeKind::Object && child->kind() != wwiser::NodeKind::List) {
            continue;
        }
        if (child->kind() == wwiser::NodeKind::Object && child->name() == "AkPropBundle") {
            out.push_back(static_cast<const wwiser::Object*>(child));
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

void PropertyEditor::show_object(const wwiser::Object& object) {
    const auto id = object_id(object);
    set_header(object_icon(object), object_title(object),
               QStringLiteral("%1 · ID %2 · %3%4")
                   .arg(object_kind_text(object), id ? id_text(*id) : QStringLiteral("—"), qs(object.root().filename()),
                        language_suffix(object.root())));

    const auto media = media_ids(session_.workspace().hierarchy(), object);
    add_object_actions(object, media);

    if (wq::plugin_fields(object).plugin) {
        pages_->add(tx(Text::PropsTabPlugin), [this, &object] { return plugin_page(object); });
    }
    if (wq::has_object_params(object)) {
        add_param_pages(object);
    } else {
        auto* page = add_general_page();
        add_object_rows(*page, object);
        add_props(*page, object);
        add_kind_rows(*page, object);
        if (!media.empty()) {
            add_media_rows(*page, media, object);
        }
    }
    if (object.name() == "CAkMusicSwitchCntr" || object.name() == "CAkMusicRanSeqCntr") {
        pages_->add(tx(Text::PropsTabMusic), [this, &object] { return music_page(object); });
    }
    if (object.name() == "CAkLayerCntr" && !wq::initial_values(object).list("pLayers").items().empty()) {
        pages_->add(tx(Text::PropsTabBlendTracks), [this, &object] { return blend_page(object); });
    }
    if (object.name() == "CAkSwitchCntr" && !wq::initial_values(object).list("rParams").items().empty()) {
        pages_->add(tx(Text::PropsTabSwitchChildren), [this, &object] { return switch_children_page(object); });
    }
    if (wwiser::Hierarchy::is_event(object)) {
        pages_->add(tx(Text::CommonActions), actions_page(object));
        if (!session_.report_switches(static_cast<std::uint32_t>(id.value_or(0))).empty()) {
            pages_->add(tx(Text::PropsTabReportSwitches), [this, &object] { return report_switches_page(object); });
        }
    }
    pages_->add(tx(Text::CommonUsedIn), [this, &object] { return used_in_page({&object}); });
    add_fields_page(object);
}

void PropertyEditor::add_object_actions(const wwiser::Object& object, const std::vector<std::int64_t>& media) {
    auto menu = std::make_unique<QMenu>();
    menu->setToolTipsVisible(true);
    if (media.size() == 1 && !wwiser::Hierarchy::sources(object).empty()) {
        add_replace_actions(*menu, media.front(), object.root());
    }
    if (!media.empty()) {
        const QString icon = QStringLiteral("extract");
        const QString text = tx(Text::CommonExtractSounds).arg(media.size());
        auto* extract = menu->addAction(icons::get(icon), text, this, [this, media, name = object_title(object)] {
            media_actions::extract_all(this, session_, media, name);
        });
        auto* button = add_button(icon, {});
        button->setFixedWidth(button->sizeHint().height());
        button->setToolTip(text);
        button->setAccessibleName(text);
        connect(button, &QPushButton::clicked, extract, &QAction::trigger);
    }
    add_structure_actions(*menu, object);
    if (!menu->isEmpty()) {
        auto* button = add_button({}, tx(Text::CommonActions));
        menu->setParent(button, menu->windowFlags());
        button->setMenu(menu.release());
    }
}

// A sound with its own .wem: replaced from here as from the .wem page.
void PropertyEditor::add_replace_actions(QMenu& menu, std::int64_t media, const wwiser::Root& bank) {
    auto* replace = menu.addAction(icons::get(QStringLiteral("replace")), tx(Text::CommonReplaceWem));
    replace->setToolTip(tx(Text::PropsWemAllItsCopiesInThe).arg(media));
    connect(replace, &QAction::triggered, this, [this, media, scope = media_actions::shown_in(session_, &bank)] {
        media_actions::replace(this, session_, media, scope);
    });
    if (session_.workspace().media_changed(media)) {
        menu.addAction(icons::get(QStringLiteral("undo")), tx(Text::CommonRestoreOriginal), this,
                       [this, media] { media_actions::revert(session_, media); });
    }
}

// Queued: the edit parses the bank again and rebuilds this editor.
void PropertyEditor::add_structure_actions(QMenu& menu, const wwiser::Object& object) {
    if (wq::takes_sounds(object)) {
        auto* add = menu.addAction(icons::get(QStringLiteral("add")), structure_actions::add_text(object));
        connect(
            add, &QAction::triggered, this, [this, &object] { structure_actions::add_sounds(this, session_, object); },
            Qt::QueuedConnection);
        if (!structure_actions::container_media(object).empty()) {
            auto* in_order = menu.addAction(icons::get(QStringLiteral("replace")), tx(Text::PropsReplaceInOrder));
            localized(in_order, Text::PropsSeveralFilesInPlaceOfThe, &QAction::setToolTip);
            connect(in_order, &QAction::triggered, this,
                    [this, &object] { structure_actions::replace_in_order(this, session_, object); });
        }
    }
    if (structure_actions::sound_container(session_, object)) {
        if (!menu.isEmpty()) {
            menu.addSeparator();
        }
        auto* remove = menu.addAction(icons::get(QStringLiteral("delete")), tx(Text::CommonRemoveFromContainer));
        connect(
            remove, &QAction::triggered, this,
            [this, &object] { structure_actions::remove_sound(this, session_, object); }, Qt::QueuedConnection);
    }
}

// "Звук", "Звук · новый", "Звук · .wem заменён".
QString PropertyEditor::child_label(const wwiser::Object& child) const {
    const auto& workspace = session_.workspace();
    const auto id = object_id(child).value_or(0);
    const bool added = std::ranges::any_of(workspace.changes(), [id](const wq::Change& change) {
        return change.kind == wq::ChangeKind::Structure && change.structure == wq::StructureEdit::VariantAdded &&
               change.object == id;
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

// The children of a Switch container under the switches that play them;
// dragged from one switch to another (queued: the edit parses the bank
// again and rebuilds this editor).
void PropertyEditor::add_switch_rows(Inspector& page, const wwiser::Object& container) {
    const auto children = wq::bank_children(container);
    const auto child_of = [children](std::int64_t id) -> const wwiser::Object* {
        const auto it = std::ranges::find_if(children, [id](const auto* child) { return object_id(*child) == id; });
        return it != children.end() ? *it : nullptr;
    };
    auto* list = new SwitchAssignList;
    const auto add = [&](QTreeWidgetItem* value, std::int64_t node) {
        if (const auto* child = child_of(node)) {
            list->add_child(value, node, object_icon(*child), object_title(*child), child_label(*child));
        } else {
            list->add_child(value, node, QIcon(), id_text(node), QString());
        }
    };
    std::vector<std::int64_t> assigned;
    for (const auto& group : wq::switch_groups(container)) {
        auto* value = list->add_value(group.id, switch_name(group));
        if (group.nodes.empty()) {
            value->setText(1, tx(Text::PropsSilence));
            value->setForeground(1, colors::muted());
        }
        for (const auto node : group.nodes) {
            add(value, node);
            assigned.push_back(node);
        }
    }
    QTreeWidgetItem* none = nullptr;
    for (const auto* child : children) {
        const auto id = object_id(*child).value_or(0);
        if (std::ranges::find(assigned, id) == assigned.end()) {
            if (!none) {
                none = list->add_value(0, tx(Text::PropsNone));
            }
            add(none, id);
        }
    }
    list->fit_height();
    connect(list, &SwitchAssignList::opened, this, [this, child_of](std::int64_t id) {
        if (const auto* child = child_of(id)) {
            emit navigate(Target::of_object(*child));
        }
    });
    connect(
        list, &SwitchAssignList::moved, this,
        [this, &container, child_of](std::int64_t id, std::int64_t from, std::int64_t to) {
            if (const auto* child = child_of(id)) {
                session_.move_switch_child(container, *child, from, to);
            }
        },
        Qt::QueuedConnection);
    page.add_section(tx(Text::PropsSwitches));
    page.add_widget(list, true);
    page.add_hint(tx(Text::PropsTheSoundsOfOneSwitchPlay));
    page.add_hint(tx(Text::PropsSwitchDragHint));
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
        auto* weighted = weight != weights.end() ? weight_editor(container, *variant, *weight, total) : nullptr;
        page.add_row(child_label(*variant), playable_link(*variant, weighted));
    }
    if (!weights.empty()) {
        page.add_hint(tx(Text::PropsWeightsHint));
    }
    page.add_hint(tx(Text::PropsAddYourOwnSoundsWithAdd));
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
    input->setFont(mono_font());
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
    if (const auto bus = gui::find_value(object, "OverrideBusId");
        bus && !bus_parent_shown && wwiser::as_int(bus.value()).value_or(0) != 0) {
        const auto* target = hierarchy.object(*wwiser::as_int(bus.value()));
        page.add_row(tx(Text::CommonBus), target ? link(*target) : field_editor(bus));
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
        const QString name = id ? param_label(field_meaning(*id).toStdString()) : tx(Text::PropsProperty);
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
        page.add_hint(tx(Text::PropsAllSoundsOfABlendContainer));
    } else if (kind == "CAkSound") {
        // the codec and storage are in the General table
        page.add_section(tx(Text::PropsSource));
        if (const auto source = gui::find_value(object, "sourceID")) {
            page.add_row(tx(Text::CommonWemColumn),
                         media_link(wwiser::as_int(source.value()).value_or(0), &object.root()));
        }
    } else if (wwiser::Hierarchy::is_action(object)) {
        page.add_section(tx(Text::CommonAction));
        add_field_row(page, tx(Text::CommonType), object, "ulActionType");
        if (const auto* target = session_.workspace().hierarchy().target(object)) {
            page.add_row(tx(Text::PropsTarget), link(*target));
        } else {
            add_field_row(page, tx(Text::PropsTarget), object, "idExt");
        }
    }
}

// Interactive music: the grid of a segment or container, a track's type.
void PropertyEditor::add_music_rows(Inspector& page, const wwiser::Object& object) {
    if (!object.name().starts_with("CAkMusic")) {
        return;
    }
    page.add_section(tx(Text::PropsMusic));
    add_field_row(page, tx(Text::PropsTrackType), object, "eTrackType");
    add_field_row(page, tx(Text::PropsDurationMs), object, "fDuration");
    add_field_row(page, tx(Text::PropsTempoBpm), object, "fTempo");
    const auto beats = gui::find_value(object, "uTimeSigNumBeatsBar");
    const auto beat = gui::find_value(object, "uTimeSigBeatValue");
    if (beats && beat) {
        page.add_row(tx(Text::PropsTimeSignature),
                     QStringLiteral("%1/%2").arg(beats.int_value()).arg(beat.int_value()));
    }
    add_field_row(page, tx(Text::PropsGridPeriodMs), object, "fGridPeriod");
    add_field_row(page, tx(Text::PropsGridOffsetMs), object, "fGridOffset");
    add_field_row(page, tx(Text::PropsMarkers), object, "ulNumMarkers");
    add_field_row(page, tx(Text::PropsTransitionRules), object, "numRules");
}

void PropertyEditor::add_media_rows(Inspector& page, const std::vector<std::int64_t>& media,
                                    const wwiser::Object& object) {
    const auto& workspace = session_.workspace();
    const auto changed = std::ranges::count_if(media, [&](std::int64_t id) { return workspace.media_changed(id); });
    const auto loaded =
        std::ranges::count_if(media, [&](std::int64_t id) { return workspace.preferred_copy(id).has_value(); });
    page.add_section(tx(Text::CommonWemColumn));
    page.add_row(tx(Text::PropsTotal), QString::number(media.size()));
    // Only what tells something: not all loaded, some replaced.
    if (std::cmp_not_equal(loaded, media.size())) {
        page.add_row(tx(Text::PropsLoaded), QString::number(loaded))->setObjectName(QStringLiteral("warning"));
    }
    if (changed > 0) {
        page.add_row(tx(Text::PropsReplaced), QString::number(changed));
    }
    if (media.size() == 1) {
        page.add_row(tx(Text::CommonFile), playable_link(object, media_link(media.front(), &object.root())));
    }
}

QWidget* PropertyEditor::playable_link(const wwiser::Object& object, QWidget* contents) {
    auto* row = new QWidget;
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(contents ? contents : link(object), 1);
    auto* play = play_button(Text::PropsPlayMedia, row);
    const auto& workspace = session_.workspace();
    const auto sources = workspace.hierarchy().media(object);
    play->setEnabled(std::ranges::any_of(sources, [&workspace](const wwiser::MediaRef& source) {
        return workspace.preferred_copy(source.source_id).has_value();
    }));
    if (!play->isEnabled()) {
        localized(play, Text::PropsNotFoundInTheOpenFiles, &QWidget::setToolTip);
    }
    connect(play, &QToolButton::clicked, this, [this, &object] { emit play_requested(Target::of_object(object)); });
    layout->addWidget(play);
    return row;
}

QWidget* PropertyEditor::effect_link(const wwiser::Object& object) {
    const auto effect = wq::read_effect(object);
    const bool convolution = effect.fx_id == wq::kConvolutionReverb;
    if (!convolution && effect.fx_id != kRoomVerb && effect.fx_id != kMatrixReverb) {
        return link(object);
    }

    QString unavailable;
    std::int64_t media = 0;
    if (!convolution) {
        unavailable = tx(Text::PropsReverbNeedsPlugin);
    } else if (effect.media.size() != 1 || effect.media.front() == 0) {
        unavailable = tx(Text::PropsReverbNeedsImpulse);
    } else {
        media = effect.media.front();
        const auto copy = session_.workspace().preferred_copy(media);
        if (!copy || copy->prefetch) {
            unavailable = tx(Text::TransportImpulseMissing).arg(media);
        }
    }

    auto* row = new QWidget;
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(link(object), 1);
    if (!unavailable.isEmpty()) {
        auto* status = localized(new QLabel(row), Text::PropsReverbPreviewUnavailable);
        status->setObjectName(QStringLiteral("muted"));
        status->setToolTip(unavailable);
        status->setAccessibleDescription(unavailable);
        layout->addWidget(status);
        return row;
    }
    auto* play = play_button(Text::PropsPlayImpulse, row);
    connect(play, &QToolButton::clicked, this,
            [this, &object, media] { emit impulse_requested(object, media); });
    layout->addWidget(play);
    return row;
}

void PropertyEditor::add_field_row(Inspector& page, const QString& label, const wwiser::Object& object,
                                   std::string_view name) {
    if (const auto field = gui::find_value(object, name)) {
        page.add_row(label, field_editor(field));
    }
}

// An editor for a field stored in the bank, or its text; the meaning of the
// value (an enum, a name) next to it.
QWidget* PropertyEditor::field_editor(const wwiser::FieldRef& field) {
    auto* box = new QWidget;
    auto* layout = new QHBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);
    const QString note = field_meaning(field);
    if (editable(field)) {
        auto* input = new QLineEdit(edit_text(field.value()), box);
        input->setFont(mono_font());
        input->setMaximumWidth(130);
        input->setToolTip(tx(Text::PropsEnterWrite).arg(qs(field.name()), qs(field.type_name())));
        layout->addWidget(input);
        connect(input, &QLineEdit::returnPressed, this,
                [this, field, input] { apply_text(session_, field, input->text()); });
        if (session_.workspace().field_change(field)) {
            input->setStyleSheet(QStringLiteral("color: %1;").arg(colors::modified().name()));
        }
    } else {
        auto* value = new QLabel(qs(wwiser::python_str(field.value())), box);
        value->setFont(mono_font());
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

}  // namespace wq::gui
