#include "property_editor.h"

#include "blocks.h"
#include "gui_text.h"
#include "object_kinds.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"
#include "value_table.h"

#include "core/bank_view.h"
#include "core/event_reports.h"
#include "core/variants.h"

#include <wwiser/hierarchy.h>

#include <QHeaderView>
#include <QTreeWidget>

#include <array>
#include <functional>
#include <string_view>

// Switch tabs: the settings of each child of a Switch container
// (AkSwitchNodeParams), and what each Switch value of an event plays by the
// Wwise report (SwitchContainers).

namespace wq::gui {
namespace {

constexpr int kMediaRole = Qt::UserRole + 2;  // the .wem id of a row

const wq::ValueSpec& flag_spec() {
    static const wq::ValueSpec spec{wq::Editor::Flag};
    return spec;
}

// eOnSwitchMode (AkOnSwitchMode).
const wq::ValueSpec& switch_mode_spec() {
    static const std::array<wq::Choice, 2> choices{{
        {0, "PlayToEnd", i18n::Text::ChoiceSwitchPlayToEnd},
        {1, "Stop", i18n::Text::ChoiceSwitchStop},
    }};
    static const wq::ValueSpec spec{wq::Editor::Choice, std::nullopt, choices};
    return spec;
}

// A setting of a child: its own field up to v89, then a bit of one of the
// two byBitVector.
wwiser::FieldRef node_param(const wq::NodeView& item, std::string_view name) {
    if (const auto field = item.value(name)) {
        return field;
    }
    for (int index = 0; index < 2; ++index) {
        if (const auto bit = wq::NodeView(item.field("byBitVector", index)).value(name)) {
            return bit;
        }
    }
    return {};
}

void add_param(ValueTable& table, QTreeWidgetItem* parent, const QString& label, const wq::NodeView& item,
               std::string_view name, const wq::ValueSpec* spec = nullptr) {
    if (const auto field = node_param(item, name)) {
        auto* row = table.add_row(parent, label, qs(name));
        table.set_field(row, 1, field, spec);
    }
}

}  // namespace

// For each child the Switch container has settings for: whether it plays
// only on the first value, keeps playing across a change, plays to its end
// or stops, and its fades.
QWidget* PropertyEditor::switch_children_page(const wwiser::Object& container) {
    auto* table = new ValueTable(session_, {tx(Text::PropsColumnParameter), tx(Text::PropsColumnValue)},
                                 QStringLiteral("switch-children-table"), this);
    const auto& hierarchy = session_.workspace().hierarchy();
    auto* hint = table->add_row(table->add_group(tx(Text::PropsTabSwitchChildren)), tx(Text::PropsSwitchChildrenHint));
    hint->setFirstColumnSpanned(true);
    for (const wq::NodeView& item : wq::initial_values(container).list("rParams").items()) {
        const auto node = item.integer_or("ulNodeID", 0);
        const auto* child = hierarchy.object(node, container);
        auto* title = table->add_group(child ? object_title(*child) : id_text(node));
        if (child) {
            title->setIcon(0, object_icon(*child));
        }
        add_param(*table, title, tx(Text::PropsSwitchFirstOnly), item, "bIsFirstOnly", &flag_spec());
        add_param(*table, title, tx(Text::PropsSwitchContinue), item, "bContinuePlayback", &flag_spec());
        add_param(*table, title, tx(Text::PropsSwitchContinue), item, "bContinueAcrossSwitch", &flag_spec());
        add_param(*table, title, tx(Text::PropsSwitchOnChange), item, "eOnSwitchMode", &switch_mode_spec());
        add_param(*table, title, tx(Text::PropsMusicFadeOutMs), item, "FadeOutTime");
        add_param(*table, title, tx(Text::PropsMusicFadeInMs), item, "FadeInTime");
    }
    table->finish();
    return list_block(table, this);
}

// The values of the event's SwitchContainers as a tree, the .wem of each
// under it; a double click opens a .wem.
QWidget* PropertyEditor::report_switches_page(const wwiser::Object& event) {
    const auto& workspace = session_.workspace();
    auto* list = new QTreeWidget;
    bind_ui_text(list, [list] { list->setHeaderLabels({tx(Text::PropsColumnValue), tx(Text::CommonFile)}); });
    list->setUniformRowHeights(true);
    list->header()->setStretchLastSection(true);
    list->setColumnWidth(0, 300);
    const auto* names = workspace.names();
    const auto add_media = [&](QTreeWidgetItem* parent, std::uint32_t id) {
        auto* item = new QTreeWidgetItem(parent);
        item->setIcon(0, media_icon());
        item->setText(0, QStringLiteral("%1.wem").arg(id));
        if (const auto* row = names ? names->row(id) : nullptr; row && row->path) {
            item->setText(1, qs(*row->path));
        }
        if (!workspace.preferred_copy(id)) {
            item->setForeground(0, colors::muted());
            item->setToolTip(0, tx(Text::PropsReportWemNotLoaded));
        }
        item->setForeground(1, colors::muted());
        item->setData(0, kMediaRole, QVariant::fromValue(static_cast<qlonglong>(id)));
    };
    const std::function<void(QTreeWidgetItem*, const wwiser::InfoSwitchNode&)> add_node =
        [&](QTreeWidgetItem* parent, const wwiser::InfoSwitchNode& node) {
            auto* item = new QTreeWidgetItem(parent);
            QString label = qs(wq::switch_node_label(node));
            if (node.is_default) {
                label += tx(Text::PropsReportDefault);
            }
            item->setText(0, label);
            item->setText(1, tx(Text::PropsReportWemCount).arg(wq::switch_node_media(node).size()));
            item->setForeground(1, colors::muted());
            for (const auto& child : node.children) {
                add_node(item, child);
            }
            for (const auto id : node.media) {
                add_media(item, id);
            }
        };
    const auto id = wwiser::Hierarchy::id(event).value_or(0);
    for (const auto& node : session_.report_switches(static_cast<std::uint32_t>(id))) {
        add_node(list->invisibleRootItem(), node);
    }
    connect(list, &QTreeWidget::itemDoubleClicked, this, [this, bank = &event.root()](QTreeWidgetItem* item) {
        if (const QVariant media = item->data(0, kMediaRole); media.isValid()) {
            emit navigate(Target::of_media(media.toLongLong(), bank));
        }
    });
    return list_block(list, this);
}

}  // namespace wq::gui
