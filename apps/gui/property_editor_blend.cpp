#include "property_editor.h"

#include "blocks.h"
#include "curve_graph.h"
#include "gui_text.h"
#include "object_kinds.h"
#include "session.h"
#include "value_table.h"

#include "core/bank_view.h"
#include "core/blend.h"

#include <QMenu>
#include <QMessageBox>
#include <QMetaObject>

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

// The crossfades of a blend container: per track the game parameter that
// drives it, then each sound with the points of its volume curve, drawn
// together on the graph.

namespace wq::gui {
namespace {

// The volume of a sound of a track: 0 silent, 1 full.
const wq::ValueSpec kCrossfadeVolume{wq::Editor::Number, wq::ValueRange{0, 1}};

constexpr int kTrackRole = Qt::UserRole + 40;  // the track of a row and the rows under it, plus 1
constexpr int kChildRole = Qt::UserRole + 41;  // the child of the track a row shows, as qlonglong

QString child_name(const wq::Workspace& workspace, std::int64_t id) {
    const auto* object = workspace.hierarchy().object(id);
    return object ? object_title(*object) : named_id(workspace.names(), id);
}

}  // namespace

QWidget* PropertyEditor::blend_page(const wwiser::Object& container) {
    auto* table =
        new ValueTable(session_, {tx(Text::PropsColumnName), tx(Text::PropsCurveShape), tx(Text::PropsCrossfadeVolume)},
                       QStringLiteral("blend-table"), this);
    const auto& workspace = session_.workspace();
    std::vector<CurveEntry> curves;
    const auto tracks = wq::read_blend_tracks(wq::initial_values(container));
    for (std::size_t t = 0; t < tracks.size(); ++t) {
        const wq::BlendTrack& track = tracks[t];
        const QString control = named_id(workspace.names(), track.control_id);
        const QString title = tx(Text::PropsBlendTrack).arg(t + 1);
        auto* track_row =
            table->add_group(track.control_id == 0 ? title : QStringLiteral("%1 · %2").arg(title, control));
        track_row->setData(0, kTrackRole, static_cast<int>(t) + 1);
        if (track.control_id == 0) {
            auto* row = table->add_row(track_row, tx(Text::PropsBlendNoCrossfade));
            row->setFirstColumnSpanned(true);
        }
        for (const wq::BlendChild& child : track.children) {
            const QString name = child_name(workspace, child.child_id);
            auto* row = table->add_row(track_row, name);
            row->setData(0, kChildRole, QVariant::fromValue(static_cast<qlonglong>(child.child_id)));
            row->setExpanded(true);
            const int index = static_cast<int>(curves.size());
            mark_curve_row(row, index);
            add_curve_points(*table, row, child.crossfade, index, &kCrossfadeVolume);
            curves.push_back({{name, child.crossfade, &kCrossfadeVolume},
                              static_cast<int>(t),
                              control,
                              tx(Text::PropsCrossfadeVolume),
                              track.source == wq::RtpcSource::GameParameter ? track.control_id : 0});
        }
    }
    table->finish();
    table->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(table, &QWidget::customContextMenuRequested, this,
            [this, table, &container](const QPoint& at) { blend_menu(*table, container, at); });
    if (curves.empty()) {
        return list_block(table, this);
    }
    return curves_block(session_, table, std::move(curves), blend_choice_, object_id(container).value_or(0), this);
}

// The edit runs after the menu is gone: it parses the bank again and
// rebuilds this editor.
void PropertyEditor::blend_menu(ValueTable& table, const wwiser::Object& container, const QPoint& at) {
    QTreeWidgetItem* row = table.itemAt(at);
    std::optional<std::int64_t> child;
    while (row && !row->data(0, kTrackRole).isValid()) {
        if (const QVariant id = row->data(0, kChildRole); id.isValid()) {
            child = id.toLongLong();
        }
        row = row->parent();
    }
    if (!row) {
        return;
    }
    const auto track = static_cast<std::size_t>(row->data(0, kTrackRole).toInt() - 1);
    const auto tracks = wq::read_blend_tracks(wq::initial_values(container));
    if (track >= tracks.size()) {
        return;
    }
    const auto* object = &container;
    const auto later = [this](auto edit) {
        QMetaObject::invokeMethod(
            this,
            [this, edit] {
                if (const auto error = edit()) {
                    QMessageBox::warning(this, tx(Text::PropsTabBlendTracks), *error);
                }
            },
            Qt::QueuedConnection);
    };
    QMenu menu(&table);
    QMenu* add = menu.addMenu(tx(Text::PropsBlendAddChild));
    const auto& played = tracks[track].children;
    for (const auto id : wq::initial_values(container).object("Children").integers("ulChildID")) {
        if (std::ranges::any_of(played, [id](const wq::BlendChild& item) { return item.child_id == id; })) {
            continue;
        }
        add->addAction(child_name(session_.workspace(), id),
                       [=, this] { later([=, this] { return session_.add_track_child(*object, track, id); }); });
    }
    add->setEnabled(!add->isEmpty());
    if (child) {
        menu.addAction(tx(Text::PropsBlendRemoveChild), [=, this, id = *child] {
            later([=, this] { return session_.remove_track_child(*object, track, id); });
        });
    }
    menu.exec(table.viewport()->mapToGlobal(at));
}

}  // namespace wq::gui
