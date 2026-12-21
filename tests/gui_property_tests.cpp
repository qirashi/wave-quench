#include "application.h"
#include "changes_view.h"
#include "contents_view.h"
#include "events_list.h"
#include "explorer_model.h"
#include "explorer_view.h"
#include "fields_model.h"
#include "gui_text.h"
#include "main_window.h"
#include "object_kinds.h"
#include "page_stack.h"
#include "param_names.h"
#include "property_editor.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"
#include "value_table.h"

#include "core/effects.h"
#include "core/object_params.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QScrollBar>
#include <QSettings>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QTreeView>
#include <QTreeWidgetItemIterator>

#include <wwiser/fnv.h>

#include <cstring>
#include <functional>
#include <iostream>
#include <stdexcept>

using namespace wq::gui;

namespace {

constexpr std::int64_t kSound = 10002;

void require(bool ok, const char* message) {
    if (!ok) {
        throw std::runtime_error(message);
    }
}

void wait_for(const std::function<bool()>& ready, const char* message) {
    QElapsedTimer clock;
    clock.start();
    while (!ready() && clock.elapsed() < 10000) {
        QApplication::processEvents();
        QThread::msleep(5);
    }
    require(ready(), message);
    QApplication::processEvents();
}

void choose(QWidget& receiver, const QPoint& at, Text action) {
    bool found = false;
    QTimer::singleShot(0, [&] {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if (!menu) {
            return;
        }
        for (auto* item : menu->actions()) {
            if (item->text() == tx(action)) {
                found = true;
                item->trigger();
                break;
            }
        }
        menu->close();
    });
    QContextMenuEvent event(QContextMenuEvent::Mouse, at, receiver.mapToGlobal(at));
    QApplication::sendEvent(&receiver, &event);
    QApplication::processEvents();
    require(found, "property context menu action missing");
}

const wwiser::Object& sound(const Session& session) {
    const auto* object = session.workspace().hierarchy().object(kSound);
    require(object != nullptr, "fixture object missing");
    return *object;
}

void loop_value(const Session& session, int value, bool stored) {
    const auto params = wq::object_params(sound(session), "Loop");
    require(params.size() == 1 && static_cast<bool>(params[0].value) == stored, "wrong Loop storage");
    require((stored ? params[0].value.int_value() : params[0].fallback.value_or(-1)) == value, "wrong Loop value");
}

QLineEdit& loop_input(PropertyEditor& editor) {
    for (auto* line : editor.findChildren<QLineEdit*>()) {
        if (line->isVisible() && line->accessibleName() == param_label("Loop")) {
            return *line;
        }
    }
    throw std::runtime_error("visible Loop editor missing");
}

QTreeWidgetItem& loop_row(ValueTable& table) {
    for (QTreeWidgetItemIterator it(&table); *it; ++it) {
        if ((*it)->toolTip(0) == QStringLiteral("Loop")) {
            return **it;
        }
    }
    throw std::runtime_error("Loop table row missing");
}

void focus_sound(PropertyEditor& editor, const wwiser::Object& object) {
    emit editor.navigate(Target::of_object(object));
    QApplication::processEvents();
}

void check_loop_highlight(PropertyEditor& editor, bool changed) {
    auto& input = loop_input(editor);
    require((input.palette().color(QPalette::Text) == colors::modified()) == changed,
            "wrong text color for the Loop editor");
    require((input.palette().color(QPalette::Base) == colors::modified_background()) == changed,
            "wrong background for the Loop editor");
}

void type_loop(PropertyEditor& editor, int value) {
    auto& input = loop_input(editor);
    input.setFocus();
    input.selectAll();
    QKeyEvent digit(QEvent::KeyPress, Qt::Key_0 + value, Qt::NoModifier, QString::number(value));
    QApplication::sendEvent(&input, &digit);
    require(input.text() == QString::number(value), "typing did not change the editor");
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(&input, &enter);
    QApplication::processEvents();
}

void show_table(PropertyEditor& editor) {
    auto* pages = editor.findChild<PageStack*>();
    require(pages, "property pages missing");
    for (int i = 0; i < pages->count(); ++i) {
        if (pages->key(i) == tx(Text::PropsTabTable)) {
            emit pages->chosen(i);
            pages->show_page(i);
            return;
        }
    }
    throw std::runtime_error("table tab missing");
}

void check_reflect(MainWindow& window, Session& session, PropertyEditor& editor, const QString& bank,
                   const QTemporaryDir& work) {
    constexpr std::int64_t effect_id = 2545004126;
    const auto effect = [&]() -> const wwiser::Object& {
        const auto* object = session.workspace().hierarchy().object(effect_id);
        require(object, "Reflect fixture effect missing");
        return *object;
    };
    const auto params = [&] { return wq::read_effect(effect()).params; };
    const auto open = [&](const QString& file) {
        window.open({file});
        wait_for([&] { return !session.busy(); }, "Reflect load timed out");
    };
    open(bank);
    const auto original = params();
    const auto curves = wq::reflect_curves(original);
    require(curves && curves->size() == 8, "Reflect fixture curves missing");
    focus_sound(editor, effect());
    auto* pages = editor.findChild<PageStack*>();
    require(pages, "Reflect properties missing");
    for (int i = 0; i < pages->count(); ++i) {
        if (pages->title(i) == tx(Text::PropsTabPlugin)) {
            emit pages->chosen(i);
            pages->show_page(i);
            break;
        }
    }
    QApplication::processEvents();
    auto* page = pages->current_page();
    auto* table = page ? page->findChild<ValueTable*>() : nullptr;
    auto* graph = page ? page->findChild<CurveGraph*>() : nullptr;
    require(table && graph, "Reflect curve editor missing");
    auto* group = table->topLevelItem(table->topLevelItemCount() - 1);
    require(group && group->text(0) == tx(Text::PropsReflectCurves) && group->childCount() == 8,
            "Reflect editor does not show all eight curves");
    table->setCurrentItem(group->child(0));
    const auto center = graph->rect().center();
    QMouseEvent add(QEvent::MouseButtonDblClick, center, graph->mapToGlobal(center), Qt::LeftButton, Qt::LeftButton,
                    Qt::NoModifier);
    QApplication::sendEvent(graph, &add);
    QApplication::processEvents();

    const auto edited = params();
    const auto result = wq::reflect_curves(edited);
    require(result && edited.size() == original.size() + 12, "Reflect point was not inserted");
    for (std::size_t i = 0; i < curves->size(); ++i) {
        const auto& before = (*curves)[i];
        const auto& after = (*result)[i];
        require(before.id == after.id, "Reflect curve order changed");
        if (before.spec->label == Text::PropsReflectDiffractionAttenuation) {
            auto points = after.points;
            points.erase(points.begin() + 2);
            require(points == before.points, "Reflect insertion changed existing points");
        } else {
            require(before.points == after.points, "Reflect insertion changed another curve");
        }
    }
    session.undo();
    require(params() == original, "Reflect undo did not restore the original block");
    session.redo();
    require(params() == edited, "Reflect redo did not restore the edited block");

    page = pages->current_page();
    table = page->findChild<ValueTable*>();
    graph = page->findChild<CurveGraph*>();
    require(table && graph, "Reflect editor missing after redo");
    group = table->topLevelItem(table->topLevelItemCount() - 1);
    auto* inserted = group->child(0)->child(2);
    require(inserted, "inserted Reflect point missing from editor");
    table->setCurrentItem(inserted);
    QKeyEvent remove(QEvent::KeyPress, Qt::Key_Delete, Qt::NoModifier);
    QApplication::sendEvent(graph, &remove);
    require(params() == original, "deleting the inserted point did not restore the original block");
    session.undo();
    require(params() == edited, "undo did not restore the deleted Reflect point");

    const auto project = work.filePath(QStringLiteral("reflect.wqmod"));
    require(!session.save_mod_project(project, {}), "could not save the Reflect project");
    wq::SaveOptions options;
    options.folder = to_path(work.filePath(QStringLiteral("reflect")));
    const auto saved = session.save(options);
    require(saved.errors.empty() && saved.written.size() == 1, "could not save the edited Reflect bank");
    session.close_all();
    open(qs(saved.written.front()));
    require(params() == edited, "reopened bank lost the Reflect edit");
    session.close_all();
    open(project);
    require(params() == edited, "reopened mod project lost the Reflect edit");
}

void check_language(MainWindow& window, Session& session, const QTemporaryDir& work) {
    auto write_u32 = [](std::vector<std::uint8_t>& out, std::uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
        }
    };
    auto write_chunk = [&](std::vector<std::uint8_t>& bank, const char tag[4], const std::vector<std::uint8_t>& body) {
        bank.insert(bank.end(), tag, tag + 4);
        write_u32(bank, static_cast<std::uint32_t>(body.size()));
        bank.insert(bank.end(), body.begin(), body.end());
    };
    auto make_voice_bank = [&](std::uint32_t language_hash, std::uint32_t event_id, std::uint32_t sound_id) {
        std::vector<std::uint8_t> bkhd;
        write_u32(bkhd, 135);
        write_u32(bkhd, 8000);
        write_u32(bkhd, language_hash);
        write_u32(bkhd, 0);
        write_u32(bkhd, 0);

        std::vector<std::uint8_t> event_body;
        write_u32(event_body, event_id);
        event_body.push_back(0);  // 0 actions

        std::vector<std::uint8_t> sound_body;
        write_u32(sound_body, sound_id);
        write_u32(sound_body, 0x00040001);
        sound_body.push_back(0);
        write_u32(sound_body, 5555);
        write_u32(sound_body, 16);
        sound_body.push_back(0);
        sound_body.push_back(0);
        sound_body.push_back(0);
        sound_body.push_back(0);
        write_u32(sound_body, 0);
        write_u32(sound_body, 9001);
        sound_body.push_back(0);
        sound_body.push_back(0);
        sound_body.push_back(0);
        sound_body.push_back(0);
        sound_body.push_back(0);
        write_u32(sound_body, 0);
        sound_body.insert(sound_body.end(), {0, 0, 0, 0, 0, 0, 0, 0, 0, 0});

        std::vector<std::uint8_t> hirc;
        write_u32(hirc, sound_id != 0 ? 2u : 1u);
        hirc.push_back(0x04);  // CAkEvent
        write_u32(hirc, static_cast<std::uint32_t>(event_body.size()));
        hirc.insert(hirc.end(), event_body.begin(), event_body.end());
        if (sound_id != 0) {
            hirc.push_back(0x02);  // CAkSound
            write_u32(hirc, static_cast<std::uint32_t>(sound_body.size()));
            hirc.insert(hirc.end(), sound_body.begin(), sound_body.end());
        }

        std::vector<std::uint8_t> bank;
        write_chunk(bank, "BKHD", bkhd);
        write_chunk(bank, "HIRC", hirc);
        return bank;
    };
    auto write_file = [](const QString& path, const std::vector<std::uint8_t>& bytes) {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile file(path);
        require(file.open(QIODevice::WriteOnly | QIODevice::Truncate), "could not write voice fixture");
        require(file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<qint64>(bytes.size())) ==
                    static_cast<qint64>(bytes.size()),
                "short write on voice fixture");
    };

    const QString root_dir = work.filePath(QStringLiteral("langs"));
    write_file(root_dir + QStringLiteral("/en/voice.bnk"), make_voice_bank(wwiser::fnv::hash("en"), 123456, 7001));
    write_file(root_dir + QStringLiteral("/ru/voice.bnk"), make_voice_bank(wwiser::fnv::hash("ru"), 123456, 0));

    // Switch EventsList grouping to Bank before opening.
    settings().setValue(QStringLiteral("events/grouping"), static_cast<int>(EventsList::Grouping::Bank));

    session.open_project(root_dir);
    wait_for([&] { return !session.busy(); }, "language fixture load timed out");

    auto* events = window.findChild<EventsList*>();
    require(events != nullptr, "EventsList missing");
    // Verify EventsList under Grouping::None switches representative pointer from en -> ru.
    settings().setValue(QStringLiteral("events/grouping"), static_cast<int>(EventsList::Grouping::None));
    events->rebuild();

    session.set_voice_language(QStringLiteral("en"));
    QApplication::processEvents();
    const auto en_events = session.workspace().hierarchy().events();
    require(en_events.size() == 2, "expected 2 loaded events across en and ru");
    const auto* en_event = en_events.front();
    require(static_cast<std::uint32_t>(en_event->root().lang()) == wwiser::fnv::hash("en"),
            "active en bank should come first in hierarchy");

    auto* tree = events->findChild<QTreeView*>();
    require(tree && tree->model(), "EventsList tree missing");
    auto* proxy = tree->model();
    require(proxy->rowCount() == 1, "expected 1 merged event row in Grouping::None");
    const auto* merged_en =
        reinterpret_cast<const wwiser::Object*>(proxy->index(0, 0).data(Qt::UserRole + 1).value<quintptr>());
    require(merged_en == en_event, "EventsList should hold en event pointer when en is active");

    session.set_voice_language(QStringLiteral("ru"));
    QApplication::processEvents();
    const auto ru_events = session.workspace().hierarchy().events();
    require(ru_events.size() == 2, "expected 2 loaded events across ru and en");
    const auto* ru_event = ru_events.front();
    require(static_cast<std::uint32_t>(ru_event->root().lang()) == wwiser::fnv::hash("ru"),
            "active ru bank should come first in hierarchy");
    require(en_event != ru_event, "en and ru events should be distinct objects");
    const auto* merged_ru =
        reinterpret_cast<const wwiser::Object*>(proxy->index(0, 0).data(Qt::UserRole + 1).value<quintptr>());
    require(merged_ru == ru_event, "EventsList should switch pointer to ru event when ru is active");
    require(events->updated_event(en_event) == ru_event, "EventsList::updated_event should return ru event");

    // Verify EventsList under Grouping::Bank keeps both banks and valid pointers across language switches.
    settings().setValue(QStringLiteral("events/grouping"), static_cast<int>(EventsList::Grouping::Bank));
    events->rebuild();
    require(proxy->rowCount() == 2, "expected 2 bank groups in Grouping::Bank");
    const auto bank0 = proxy->index(0, 0);
    const auto bank1 = proxy->index(1, 0);
    require(proxy->rowCount(bank0) == 1 && proxy->rowCount(bank1) == 1, "expected 1 event per bank group");
    const auto ptr_before_0 =
        reinterpret_cast<const wwiser::Object*>(proxy->index(0, 0, bank0).data(Qt::UserRole + 1).value<quintptr>());
    const auto ptr_before_1 =
        reinterpret_cast<const wwiser::Object*>(proxy->index(0, 0, bank1).data(Qt::UserRole + 1).value<quintptr>());
    session.set_voice_language(QStringLiteral("en"));
    QApplication::processEvents();
    const auto ptr_after_0 =
        reinterpret_cast<const wwiser::Object*>(proxy->index(0, 0, bank0).data(Qt::UserRole + 1).value<quintptr>());
    const auto ptr_after_1 =
        reinterpret_cast<const wwiser::Object*>(proxy->index(0, 0, bank1).data(Qt::UserRole + 1).value<quintptr>());
    require(ptr_after_0 == ptr_before_0 && ptr_after_1 == ptr_before_1,
            "EventsList bank groups lost valid pointers across language switch");
    require(events->updated_event(en_event) == en_event, "updated_event should preserve exact bank match");

    // Verify ExplorerModel updates cleanly across language switches.
    auto* explorer = window.findChild<ExplorerView*>();
    require(explorer != nullptr, "ExplorerView missing");
    auto* explorer_tree = explorer->findChild<QTreeView*>();
    require(explorer_tree && explorer_tree->model(), "ExplorerView tree missing");
    explorer->refresh_language();
    QApplication::processEvents();
    std::cout << "GUI language switching regression passed\n";
}

}  // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    const auto args = app.arguments();
    const QTemporaryDir work;
    const bool reflect = args.size() == 3 && args.at(1) == QStringLiteral("--reflect");
    const bool language = args.size() == 3 && args.at(1) == QStringLiteral("--language");
    if ((!reflect && !language && args.size() != 2) || !work.isValid()) {
        std::cerr << "Expected a bank path and a writable temporary directory.\n";
        return 1;
    }
    const auto project = work.filePath(QStringLiteral("removed.wqmod"));
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, work.path());
    initialize_application(app);
    set_ui_language(Language::English);
    apply_color_scheme(true, false);
    QTimer::singleShot(0, &app, [&] {
        try {
            MainWindow window;
            window.resize(1600, 1000);
            window.show();
            auto* session_widget = window.findChild<Session*>();
            auto* property_widget = window.findChild<PropertyEditor*>();
            require(session_widget && property_widget, "main window components missing");
            auto& session = *session_widget;
            auto& editor = *property_widget;
            if (reflect) {
                check_reflect(window, session, editor, args.at(2), work);
                app.exit(0);
                return;
            }
            if (language) {
                check_language(window, session, work);
                app.exit(0);
                return;
            }
            window.open({args.at(1)});
            wait_for([&] { return !session.busy(); }, "bank load timed out");
            focus_sound(editor, sound(session));
            loop_value(session, 1, false);
            auto* explorer = window.findChild<ExplorerView*>();
            auto* contents = window.findChild<ContentsView*>();
            require(explorer && contents, "navigation views missing");
            auto* explorer_tree = explorer->findChild<QTreeView*>();
            auto* contents_tree = contents->findChild<QTreeView*>();
            const auto* parent = session.workspace().hierarchy().parent(sound(session));
            require(explorer_tree && contents_tree && parent, "navigation fixture missing");
            const auto parent_id = wwiser::Hierarchy::id(*parent);
            explorer->reveal(Target::of_object(sound(session)));
            contents->show_target(Target::of_object(*parent));
            contents->reveal(Target::of_object(sound(session)));
            const QPersistentModelIndex explorer_row(explorer_tree->currentIndex());
            const QPersistentModelIndex contents_row(contents_tree->currentIndex());
            const QPersistentModelIndex explorer_branch(explorer_row.parent());
            require(explorer_row.isValid() && contents_row.isValid() && explorer_branch.isValid(),
                    "navigation rows missing");
            explorer_tree->expand(explorer_branch);
            contents_tree->expand(contents_row);
            for (auto* tree : {explorer_tree, contents_tree}) {
                tree->setFixedHeight(24);
                tree->doItemsLayout();
                auto* scroll = tree->verticalScrollBar();
                require(scroll->maximum() > 0, "tree fixture cannot scroll");
                scroll->setValue(scroll->maximum());
            }
            const int explorer_scroll = explorer_tree->verticalScrollBar()->value();
            const int contents_scroll = contents_tree->verticalScrollBar()->value();
            const auto check_navigation = [&] {
                QApplication::processEvents();
                require(contents->target().object && wwiser::Hierarchy::id(*contents->target().object) == parent_id,
                        "editing a property navigated the contents");
                require(editor.target().object == &sound(session), "property editor lost the selected sound");
                require(explorer_row.isValid() && explorer_tree->currentIndex() == explorer_row &&
                            explorer_tree->selectionModel()->isSelected(explorer_row),
                        "explorer lost its selection");
                require(contents_row.isValid() && contents_tree->currentIndex() == contents_row &&
                            contents_tree->selectionModel()->isSelected(contents_row),
                        "contents lost its selection");
                require(explorer_tree->isExpanded(explorer_branch) && contents_tree->isExpanded(contents_row),
                        "editing a property collapsed a branch");
                require(explorer_tree->verticalScrollBar()->value() == explorer_scroll &&
                            contents_tree->verticalScrollBar()->value() == contents_scroll,
                        "editing a property scrolled a tree");
            };
            require(loop_input(editor).text() == QStringLiteral("1"), "compact default value missing");
            type_loop(editor, 3);
            check_navigation();
            loop_value(session, 3, true);
            check_loop_highlight(editor, true);
            session.undo();
            check_navigation();
            loop_value(session, 1, false);
            check_loop_highlight(editor, false);
            session.redo();
            check_navigation();
            loop_value(session, 3, true);
            type_loop(editor, 4);
            check_navigation();
            loop_value(session, 4, true);
            session.undo();
            check_navigation();
            loop_value(session, 3, true);
            session.redo();
            check_navigation();
            loop_value(session, 4, true);
            session.undo();
            auto& input = loop_input(editor);
            require(input.text() == QStringLiteral("3"), "compact stored value missing");
            choose(input, input.rect().center(), Text::PropsResetToDefault);
            check_navigation();
            loop_value(session, 1, true);
            require(loop_input(editor).text() == QStringLiteral("1"), "compact reset value missing");
            session.undo();
            check_navigation();
            loop_value(session, 3, true);

            QLabel* caption = nullptr;
            for (auto* label : editor.findChildren<QLabel*>()) {
                if (label->isVisible() && label->text() == param_label("Loop")) {
                    caption = label;
                    break;
                }
            }
            require(caption, "compact property caption missing");
            choose(*caption, caption->rect().center(), Text::PropsRemoveFromBundle);
            check_navigation();
            loop_value(session, 1, false);
            require(session.workspace().changes().empty(), "adding and removing Loop should cancel out");
            session.undo();
            check_navigation();
            loop_value(session, 3, true);
            session.redo();
            check_navigation();
            loop_value(session, 1, false);
            session.undo();
            check_navigation();
            loop_value(session, 3, true);

            wq::SaveOptions options;
            options.folder = to_path(work.filePath(QStringLiteral("added")));
            const auto saved = session.save(options);
            require(saved.errors.empty() && saved.written.size() == 1, "could not export the bank with Loop stored");
            session.close_all();
            window.open({qs(saved.written.front())});
            wait_for([&] { return !session.busy(); }, "edited bank load timed out");
            loop_value(session, 3, true);
            focus_sound(editor, sound(session));

            type_loop(editor, 5);
            loop_value(session, 5, true);
            check_loop_highlight(editor, true);
            apply_color_scheme(false, false);
            QApplication::processEvents();
            check_loop_highlight(editor, true);
            auto* fields = editor.findChild<FieldsModel*>();
            require(fields, "bank fields model missing");
            const auto param = wq::object_params(sound(session), "Loop").front();
            const auto value = fields->index_of(&param.value.field()).siblingAtColumn(FieldsModel::Value);
            require(value.isValid() &&
                        value.data(Qt::BackgroundRole).value<QBrush>().color() == colors::modified_background(),
                    "modified bank field was not highlighted");
            session.undo();
            loop_value(session, 3, true);
            check_loop_highlight(editor, false);

            show_table(editor);
            auto* table = editor.findChild<ValueTable*>();
            require(table, "property table missing");
            auto& row = loop_row(*table);
            table->scrollToItem(&row, QAbstractItemView::PositionAtCenter);
            choose(*table->viewport(), table->visualItemRect(&row).center(), Text::PropsRemoveFromBundle);
            loop_value(session, 1, false);
            auto* pages = editor.findChild<PageStack*>();
            auto* current_table = pages->current_page()->findChild<ValueTable*>();
            require(current_table, "property table missing after removal");
            const auto& removed_row = loop_row(*current_table);
            require(removed_row.foreground(1).color() == colors::modified() &&
                        removed_row.background(1).color() == colors::modified_background(),
                    "removed property was not highlighted");
            auto* changes = window.findChild<ChangesView*>();
            require(changes, "Changes view missing");
            const auto removal =
                tx(Text::ChangesPropRemoved).arg(named_id(session.workspace().names(), kSound), param_label("Loop"));
            bool listed = false;
            QStringList visible_changes;
            for (auto* list : changes->findChildren<QTreeWidget*>()) {
                for (QTreeWidgetItemIterator it(list); *it; ++it) {
                    const auto text = (*it)->text(0);
                    visible_changes.push_back(text);
                    listed |= text == removal;
                }
            }
            if (!listed) {
                throw std::runtime_error(QStringLiteral("Changes view has [%1], expected [%2]")
                                             .arg(visible_changes.join(QStringLiteral(" | ")), removal)
                                             .toStdString());
            }
            require(!session.save_mod_project(project, {}).has_value(), "GUI could not save the project");
            session.undo();
            loop_value(session, 3, true);
            session.redo();
            loop_value(session, 1, false);

            session.close_all();
            window.open({project});
            wait_for([&] { return !session.busy(); }, "project load timed out");
            loop_value(session, 1, false);
            focus_sound(editor, sound(session));
            show_table(editor);
            auto* reopened_table = editor.findChild<ValueTable*>();
            require(reopened_table && loop_row(*reopened_table).text(1) == QStringLiteral("1"),
                    "table fallback missing");
            const auto& replayed = session.workspace().changes();
            require(replayed.size() == 1 && replayed.front().structure == wq::StructureEdit::PropRemoved,
                    "reopened project missing PropRemoved");

            // Context menu UAF regression: trigger a queued missing-property reparse while menu->exec() runs.
            session.undo();
            QApplication::processEvents();
            loop_value(session, 3, true);
            focus_sound(editor, sound(session));
            if (auto* reopened_pages = editor.findChild<PageStack*>()) {
                emit reopened_pages->chosen(0);
                reopened_pages->show_page(0);
                QApplication::processEvents();
            }
            const char* missing_name = wq::object_params(sound(session), "Volume").front().value ? "Pitch" : "Volume";
            QLineEdit* missing_line = nullptr;
            for (auto* line : editor.findChildren<QLineEdit*>()) {
                if (line->isVisible() && line->accessibleName() == param_label(missing_name)) {
                    missing_line = line;
                    break;
                }
            }
            require(missing_line != nullptr, "visible missing-property editor missing");
            auto& edit_line = loop_input(editor);
            missing_line->setText(QStringLiteral("-2"));
            missing_line->setModified(true);
            QTimer::singleShot(10, [&] {
                if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
                    for (auto* item : menu->actions()) {
                        if (item->text() == tx(Text::PropsRemoveFromBundle)) {
                            item->trigger();
                            break;
                        }
                    }
                    menu->close();
                }
            });
            missing_line->editingFinished();
            {
                QContextMenuEvent event(QContextMenuEvent::Mouse, edit_line.rect().center(),
                                        edit_line.mapToGlobal(edit_line.rect().center()));
                QApplication::sendEvent(&edit_line, &event);
            }
            QApplication::processEvents();
            loop_value(session, 1, false);
            require(static_cast<bool>(wq::object_params(sound(session), missing_name).front().value),
                    "queued missing-property edit did not apply during menu exec");

            // Invalid missing-property input reverts back to fallback text.
            auto& loop_missing = loop_input(editor);
            loop_missing.setText(QStringLiteral("abc"));
            loop_missing.setModified(true);
            loop_missing.editingFinished();
            QApplication::processEvents();
            require(loop_input(editor).text() == QStringLiteral("1"), "invalid missing-property input did not revert");

            // PageStack re-entrancy regression: clear() during switching() is ignored and factory re-entry is safe.
            PageStack stack;
            stack.add(QStringLiteral("First"), new QWidget(&stack));
            stack.add(QStringLiteral("Lazy"), [&stack] {
                stack.clear();  // must be ignored while switching()
                return new QWidget(&stack);
            });
            stack.show_page(1);
            require(stack.count() == 2 && stack.current() == 1, "PageStack re-entrancy broke state");

            // Session::revert() on a blocked change must not emit spurious files_changed/property_structure_changed.
            session.close_all();
            window.open({qs(saved.written.front())});
            wait_for([&] { return !session.busy(); }, "bank reload timed out");
            require(!session.set_field(wq::object_params(sound(session), "Loop").front().value, std::int64_t{9}),
                    "Loop edit failed");
            require(!session.add_property(sound(session), "Volume", -3.0), "add_property failed");
            int spurious = 0;
            const auto c1 = QObject::connect(&session, &Session::files_changed, &session, [&] { ++spurious; });
            const auto c2 =
                QObject::connect(&session, &Session::property_structure_changed, &session, [&] { ++spurious; });
            const auto c3 = QObject::connect(&session, &Session::content_changed, &session, [&] { ++spurious; });
            session.revert(0);  // blocked by later PropAdded
            QObject::disconnect(c1);
            QObject::disconnect(c2);
            QObject::disconnect(c3);
            require(spurious == 0, "blocked Session::revert() emitted spurious signals");

            std::cout << "GUI compact reset, table remove, change display, undo, redo, save, reopen and Tier 1 "
                         "regressions passed\n";
            app.exit(0);
        } catch (const std::exception& e) {
            std::cerr << "GUI check: " << e.what() << '\n';
            app.exit(1);
        }
    });
    return app.exec();
}
