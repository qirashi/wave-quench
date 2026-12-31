#include "application.h"
#include "changes_view.h"
#include "contents_view.h"
#include "events_list.h"
#include "explorer_model.h"
#include "explorer_view.h"
#include "fields_model.h"
#include "gui_text.h"
#include "main_window.h"
#include "name_base_store.h"
#include "name_base_updater.h"
#include "name_bases_dialog.h"
#include "object_kinds.h"
#include "page_stack.h"
#include "param_names.h"
#include "playback.h"
#include "property_editor.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"
#include "transport.h"
#include "transport_parts.h"
#include "value_table.h"
#include "welcome_page.h"
#include "xorpad_bases_dialog.h"
#include "xorpad_store.h"
#include "xorpad_updater.h"

#include "audio/spectrum.h"
#include "core/effects.h"
#include "core/field_path.h"
#include "core/media_names.h"
#include "core/object_params.h"
#include "core/zip_archive.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDir>
#include <QDockWidget>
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
#include <QSslSocket>
#include <QTabBar>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include <QTreeWidgetItemIterator>

#include <wwiser/fnv.h>

#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <functional>
#include <iostream>
#include <numbers>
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

    // Verify Session Overview status rows for Init.bnk, SoundbanksInfo, and PluginInfo.
    const QString status_dir = work.filePath(QStringLiteral("status_overview"));
    {
        auto init_bank = make_voice_bank(0, 999, 0);
        // Patch bank_id to fnv::hash("init") so it is recognized as Init.bnk.
        const std::uint32_t init_id = wwiser::fnv::hash("init");
        for (int i = 0; i < 4; ++i) {
            init_bank[12 + i] = static_cast<std::uint8_t>(init_id >> (8 * i));
        }
        write_file(status_dir + QStringLiteral("/Init.bnk"), init_bank);
        const std::string sbi = R"({"SoundBanksInfo":{}})";
        write_file(status_dir + QStringLiteral("/SoundbanksInfo.json"),
                   std::vector<std::uint8_t>(sbi.begin(), sbi.end()));
        const std::string pi = "<PluginInfo/>";
        write_file(status_dir + QStringLiteral("/PluginInfo.xml"),
                   std::vector<std::uint8_t>(pi.begin(), pi.end()));
    }
    session.close_all();
    session.open_project(status_dir);
    wait_for([&] { return !session.busy(); }, "status overview load timed out");
    auto* editor = window.findChild<PropertyEditor*>();
    require(editor != nullptr, "PropertyEditor missing");
    emit editor->navigate(Target{});
    QApplication::processEvents();
    bool saw_init = false, saw_sbi = false, saw_plugin = false;
    bool saw_name_cov = false, saw_event_cov = false;
    bool saw_loaded = false, saw_loaded_json = false, saw_loaded_xml = false;
    for (auto* label : editor->findChildren<QLabel*>()) {
        const QString t = label->text();
        saw_init |= t == tx(Text::WelcomeInitBank);
        saw_sbi |= t == tx(Text::WelcomeSoundbanksInfo);
        saw_plugin |= t == tx(Text::WelcomePluginInfo);
        saw_name_cov |= t == tx(Text::WelcomeNameCoverage);
        saw_event_cov |= t == tx(Text::WelcomeEventNameCoverage);
        saw_loaded |= t == tx(Text::WelcomeXorpadLoaded);
        saw_loaded_json |= t == QStringLiteral("%1 \u00B7 JSON").arg(tx(Text::WelcomeXorpadLoaded));
        saw_loaded_xml |= t == QStringLiteral("%1 \u00B7 XML").arg(tx(Text::WelcomeXorpadLoaded));
    }
    require(saw_init && saw_sbi && saw_plugin && saw_name_cov && saw_event_cov,
            "session overview status labels missing");
    require(saw_loaded && saw_loaded_json && saw_loaded_xml, "session overview status values mismatch");

    // Verify media_title and media_source_path with XML ShortName.
    {
        const QString xml_path = work.filePath(QStringLiteral("media_names_test.xml"));
        const std::string xml = R"xml(<?xml version="1.0" encoding="utf-8"?>
<SoundBanksInfo>
  <SoundBanks>
    <SoundBank Id="10" Language="SFX">
      <ShortName>alpha</ShortName>
      <Media>
        <File Id="5001" Language="SFX">
          <ShortName>dog_tags\hangar\dt_tab_01.wav</ShortName>
        </File>
      </Media>
    </SoundBank>
  </SoundBanks>
</SoundBanksInfo>
)xml";
        write_file(xml_path, std::vector<std::uint8_t>(xml.begin(), xml.end()));
        wwiser::Names names;
        require(names.load_soundbanks_xml(to_path(xml_path)), "failed to load media_names_test.xml");
        require(media_source_path(&names, 5001, "SFX") == QStringLiteral("dog_tags\\hangar\\dt_tab_01.wav"),
                "media_source_path mismatch");
        require(media_title(&names, 5001, "SFX") == QStringLiteral("dt_tab_01 [5001.wem]"), "media_title mismatch");
        require(media_source_path(&names, 9999, "SFX").isEmpty(), "unknown media_source_path should be empty");
        require(media_title(&names, 9999, "SFX") == QStringLiteral("9999.wem"), "unknown media_title mismatch");
    }

    std::cout << "GUI language switching regression passed\n";
}

QTreeWidgetItem* find_row(ValueTable& table, const QString& tooltip) {
    for (QTreeWidgetItemIterator it(&table); *it; ++it) {
        if ((*it)->toolTip(0) == tooltip) {
            return *it;
        }
    }
    return nullptr;
}

void show_plugin_tab(PropertyEditor& editor) {
    auto* pages = editor.findChild<PageStack*>();
    require(pages, "property pages missing");
    for (int i = 0; i < pages->count(); ++i) {
        if (pages->title(i) == tx(Text::PropsTabPlugin)) {
            emit pages->chosen(i);
            pages->show_page(i);
            QApplication::processEvents();
            return;
        }
    }
    throw std::runtime_error("plugin tab missing");
}

ValueTable& current_plugin_table(PropertyEditor& editor) {
    auto* pages = editor.findChild<PageStack*>();
    require(pages && pages->current_page(), "plugin page missing");
    auto* table = pages->current_page()->findChild<ValueTable*>();
    require(table, "plugin value table missing");
    return *table;
}

void edit_table_text(ValueTable& table, QTreeWidgetItem& row, int column, const QString& text) {
    table.scrollToItem(&row, QAbstractItemView::PositionAtCenter);
    table.setCurrentItem(&row, column);
    table.editItem(&row, column);
    auto* line = qobject_cast<QLineEdit*>(QApplication::focusWidget());
    if (!line || !table.viewport()->isAncestorOf(line)) {
        const auto lines = table.viewport()->findChildren<QLineEdit*>();
        line = lines.isEmpty() ? nullptr : lines.last();
    }
    require(line, "delegate QLineEdit missing");
    line->setText(text);
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QApplication::sendEvent(line, &enter);
    QApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

void edit_table_choice(ValueTable& table, QTreeWidgetItem& row, int column, qlonglong value) {
    table.scrollToItem(&row, QAbstractItemView::PositionAtCenter);
    table.setCurrentItem(&row, column);
    table.editItem(&row, column);
    auto* combo = qobject_cast<QComboBox*>(QApplication::focusWidget());
    if (!combo || !table.viewport()->isAncestorOf(combo)) {
        const auto combos = table.viewport()->findChildren<QComboBox*>();
        combo = combos.isEmpty() ? nullptr : combos.last();
    }
    require(combo, "delegate QComboBox missing");
    const int idx = combo->findData(value);
    require(idx >= 0, "delegate choice value missing");
    combo->setCurrentIndex(idx);
    emit combo->activated(idx);
    QApplication::processEvents();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

void check_plugins(MainWindow& window, Session& session, PropertyEditor& editor, const QTemporaryDir& work) {
    constexpr std::int64_t kMatrixId = 20001;
    constexpr std::int64_t kTremoloId = 20002;
    constexpr std::uint32_t kMatrixFxId = 0x00730003;
    constexpr std::uint32_t kTremoloFxId = 0x00830003;

    auto write_u32 = [](std::vector<std::uint8_t>& out, std::uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
        }
    };
    auto write_u16 = [](std::vector<std::uint8_t>& out, std::uint16_t v) {
        out.push_back(static_cast<std::uint8_t>(v));
        out.push_back(static_cast<std::uint8_t>(v >> 8));
    };
    auto write_f32 = [&](std::vector<std::uint8_t>& out, float v) { write_u32(out, std::bit_cast<std::uint32_t>(v)); };
    auto write_chunk = [&](std::vector<std::uint8_t>& bank, const char tag[4], const std::vector<std::uint8_t>& body) {
        bank.insert(bank.end(), tag, tag + 4);
        write_u32(bank, static_cast<std::uint32_t>(body.size()));
        bank.insert(bank.end(), body.begin(), body.end());
    };
    auto make_fx_body = [&](std::uint32_t id, std::uint32_t fx_id, const std::vector<std::uint8_t>& params) {
        std::vector<std::uint8_t> body;
        write_u32(body, id);
        write_u32(body, fx_id);
        write_u32(body, static_cast<std::uint32_t>(params.size()));
        body.insert(body.end(), params.begin(), params.end());
        body.push_back(0);  // uNumBankData
        write_u16(body, 0); // ulNumRTPC
        body.push_back(0);  // ulNumStateProps
        body.push_back(0);  // ulNumStateGroups
        write_u16(body, 0); // numValues
        return body;
    };

    std::vector<std::uint8_t> matrix_params;
    write_f32(matrix_params, 4.0f);    // ReverbTime
    write_f32(matrix_params, 2.0f);    // HFRatio
    write_u32(matrix_params, 8u);      // NumberOfDelays
    write_f32(matrix_params, -96.3f);  // DryLevel
    write_f32(matrix_params, -35.0f);  // WetLevel
    write_f32(matrix_params, 0.0f);    // PreDelay
    matrix_params.push_back(1);        // ProcessLFE
    write_u32(matrix_params, 0u);      // DelayLengthsMode = Default
    require(matrix_params.size() == 29, "unexpected Matrix Reverb param size");

    std::vector<std::uint8_t> tremolo_params;
    write_f32(tremolo_params, 100.0f);  // ModDepth
    write_f32(tremolo_params, 1.0f);    // ModFrequency
    write_u32(tremolo_params, 0u);      // ModWaveform = Sine
    write_f32(tremolo_params, 0.0f);    // ModSmoothing
    write_f32(tremolo_params, 50.0f);   // ModPWM
    write_f32(tremolo_params, 0.0f);    // ModPhaseOffset
    write_u32(tremolo_params, 0u);      // ModPhaseMode
    write_f32(tremolo_params, 0.0f);    // ModPhaseSpread
    write_f32(tremolo_params, 0.0f);    // OutputGain
    tremolo_params.push_back(1);        // ProcessCenter
    tremolo_params.push_back(1);        // ProcessLFE
    require(tremolo_params.size() == 38, "unexpected Tremolo param size");

    std::vector<std::uint8_t> bkhd;
    write_u32(bkhd, 135);
    write_u32(bkhd, 9000);
    write_u32(bkhd, 0);
    write_u32(bkhd, 0);
    write_u32(bkhd, 0);

    std::vector<std::uint8_t> hirc;
    write_u32(hirc, 2u);
    const auto matrix_body = make_fx_body(static_cast<std::uint32_t>(kMatrixId), kMatrixFxId, matrix_params);
    hirc.push_back(0x10);  // CAkFxShareSet (v135)
    write_u32(hirc, static_cast<std::uint32_t>(matrix_body.size()));
    hirc.insert(hirc.end(), matrix_body.begin(), matrix_body.end());
    const auto tremolo_body = make_fx_body(static_cast<std::uint32_t>(kTremoloId), kTremoloFxId, tremolo_params);
    hirc.push_back(0x10);  // CAkFxShareSet (v135)
    write_u32(hirc, static_cast<std::uint32_t>(tremolo_body.size()));
    hirc.insert(hirc.end(), tremolo_body.begin(), tremolo_body.end());

    std::vector<std::uint8_t> bank_bytes;
    write_chunk(bank_bytes, "BKHD", bkhd);
    write_chunk(bank_bytes, "HIRC", hirc);

    const QString bank_path = work.filePath(QStringLiteral("plugins.bnk"));
    {
        QFile file(bank_path);
        require(file.open(QIODevice::WriteOnly | QIODevice::Truncate), "could not write plugin fixture");
        require(file.write(reinterpret_cast<const char*>(bank_bytes.data()),
                           static_cast<qint64>(bank_bytes.size())) == static_cast<qint64>(bank_bytes.size()),
                "short write on plugin fixture");
    }

    const auto open = [&](const QString& path) {
        window.open({path});
        wait_for([&] { return !session.busy(); }, "plugin bank load timed out");
    };
    const auto fx_obj = [&](std::int64_t id) -> const wwiser::Object& {
        const auto* obj = session.workspace().hierarchy().object(id);
        require(obj != nullptr, "plugin fixture object missing");
        return *obj;
    };
    const auto fx_params = [&](std::int64_t id) { return wq::read_effect(fx_obj(id)).params; };
    const auto read_f32 = [](const std::vector<std::uint8_t>& data, std::size_t offset) {
        std::uint32_t bits = 0;
        std::memcpy(&bits, data.data() + offset, 4);
        return std::bit_cast<float>(bits);
    };
    const auto read_u32 = [](const std::vector<std::uint8_t>& data, std::size_t offset) {
        std::uint32_t value = 0;
        std::memcpy(&value, data.data() + offset, 4);
        return value;
    };

    // --- Matrix Reverb editor ---
    open(bank_path);
    require(fx_params(kMatrixId).size() == 29, "initial Matrix Reverb block size mismatch");
    focus_sound(editor, fx_obj(kMatrixId));
    show_plugin_tab(editor);

    auto* table = &current_plugin_table(editor);
    require(find_row(*table, QStringLiteral("DelayTime1")) == nullptr, "default Matrix Reverb should hide DelayTime1");
    auto* mode_combo = table->findChild<QComboBox*>(QStringLiteral("DelayLengthsMode"));
    auto* count_combo = table->findChild<QComboBox*>(QStringLiteral("NumberOfDelays"));
    require(mode_combo && count_combo, "Matrix Reverb combo boxes missing");
    require(mode_combo->currentData().toLongLong() == 0, "initial DelayLengthsMode should be Default");
    require(count_combo->currentData().toLongLong() == 8, "initial NumberOfDelays should be 8");

    const int custom_idx = mode_combo->findData(qlonglong{1});
    require(custom_idx >= 0, "Custom delay mode choice missing");
    mode_combo->setCurrentIndex(custom_idx);
    emit mode_combo->activated(custom_idx);
    wait_for([&] { return fx_params(kMatrixId).size() == 29 + 8 * 4; }, "Matrix Reverb switch to Custom failed");

    table = &current_plugin_table(editor);
    mode_combo = table->findChild<QComboBox*>(QStringLiteral("DelayLengthsMode"));
    require(mode_combo && mode_combo->property("modifiedValue").toBool(),
            "DelayLengthsMode combo was not marked modified");
    for (int i = 1; i <= 8; ++i) {
        require(find_row(*table, QStringLiteral("DelayTime%1").arg(i)) != nullptr,
                "missing custom DelayTime row after switching to Custom");
    }

    auto* changes = window.findChild<ChangesView*>();
    require(changes != nullptr, "Changes view missing");
    const QString matrix_change =
        tx(Text::ChangesMatrixReverb).arg(named_id(session.workspace().names(), kMatrixId));
    bool found_matrix_change = false;
    for (auto* list : changes->findChildren<QTreeWidget*>()) {
        for (QTreeWidgetItemIterator it(list); *it; ++it) {
            found_matrix_change |= (*it)->text(0) == matrix_change;
        }
    }
    require(found_matrix_change, "Changes view missing Matrix Reverb structural edit");

    // Edit DelayTime1 inline.
    auto* delay1_row = find_row(*table, QStringLiteral("DelayTime1"));
    require(delay1_row != nullptr, "DelayTime1 row missing");
    edit_table_text(*table, *delay1_row, 1, QStringLiteral("25.5"));
    require(std::fabs(read_f32(fx_params(kMatrixId), 29) - 25.5f) < 1e-4f, "DelayTime1 inline edit did not persist");

    // Switch NumberOfDelays to 12.
    table = &current_plugin_table(editor);
    count_combo = table->findChild<QComboBox*>(QStringLiteral("NumberOfDelays"));
    require(count_combo != nullptr, "NumberOfDelays combo missing after DelayTime1 edit");
    const int idx12 = count_combo->findData(qlonglong{12});
    require(idx12 >= 0, "NumberOfDelays choice 12 missing");
    count_combo->setCurrentIndex(idx12);
    emit count_combo->activated(idx12);
    wait_for([&] { return fx_params(kMatrixId).size() == 29 + 12 * 4; }, "Matrix Reverb resize to 12 delays failed");

    table = &current_plugin_table(editor);
    require(find_row(*table, QStringLiteral("DelayTime12")) != nullptr, "DelayTime12 row missing after resize");

    session.undo();
    require(fx_params(kMatrixId).size() == 61, "Matrix Reverb undo did not restore 61 bytes");
    session.redo();
    require(fx_params(kMatrixId).size() == 77, "Matrix Reverb redo did not restore 77 bytes");

    table = &current_plugin_table(editor);
    mode_combo = table->findChild<QComboBox*>(QStringLiteral("DelayLengthsMode"));
    require(mode_combo != nullptr, "DelayLengthsMode combo missing after redo");
    const int default_idx = mode_combo->findData(qlonglong{0});
    require(default_idx >= 0, "Default delay mode choice missing");
    mode_combo->setCurrentIndex(default_idx);
    emit mode_combo->activated(default_idx);
    wait_for([&] { return fx_params(kMatrixId).size() == 29; }, "Matrix Reverb switch back to Default failed");
    table = &current_plugin_table(editor);
    require(find_row(*table, QStringLiteral("DelayTime1")) == nullptr, "DelayTime1 should hide in Default mode");

    session.undo();
    wait_for([&] { return fx_params(kMatrixId).size() == 77; }, "Matrix Reverb undo back to 77 bytes failed");

    // --- BlockValue editor (Wwise Tremolo) ---
    focus_sound(editor, fx_obj(kTremoloId));
    show_plugin_tab(editor);
    const auto tremolo_fields = wq::plugin_fields(fx_obj(kTremoloId));
    require(!tremolo_fields.fields.empty(), "Tremolo plugin fields missing");
    for (const auto& field : tremolo_fields.fields) {
        require(field.block.has_value(), "expected Tremolo fields to be backed by BlockValue");
    }

    // Number (F32): OutputGain at offset 32.
    table = &current_plugin_table(editor);
    auto* gain_row = find_row(*table, QStringLiteral("OutputGain"));
    require(gain_row != nullptr, "OutputGain row missing");
    edit_table_text(*table, *gain_row, 1, QStringLiteral("999"));
    require(read_f32(fx_params(kTremoloId), 32) == 0.0f, "out-of-range BlockValue edit should be rejected");

    table = &current_plugin_table(editor);
    gain_row = find_row(*table, QStringLiteral("OutputGain"));
    require(gain_row != nullptr, "OutputGain row missing after rejected edit");
    edit_table_text(*table, *gain_row, 1, QStringLiteral("-6.5"));
    require(std::fabs(read_f32(fx_params(kTremoloId), 32) - (-6.5f)) < 1e-4f, "OutputGain BlockValue edit failed");
    table = &current_plugin_table(editor);
    gain_row = find_row(*table, QStringLiteral("OutputGain"));
    require(gain_row && gain_row->foreground(1).color() == colors::modified() &&
                gain_row->background(1).color() == colors::modified_background(),
            "modified BlockValue number row not highlighted");

    // Choice (U32): ModWaveform at offset 8.
    auto* wave_row = find_row(*table, QStringLiteral("ModWaveform"));
    require(wave_row != nullptr, "ModWaveform row missing");
    edit_table_choice(*table, *wave_row, 1, 2);
    require(read_u32(fx_params(kTremoloId), 8) == 2u, "ModWaveform BlockValue choice edit failed");
    table = &current_plugin_table(editor);
    wave_row = find_row(*table, QStringLiteral("ModWaveform"));
    require(wave_row && wave_row->foreground(1).color() == colors::modified() &&
                wave_row->background(1).color() == colors::modified_background(),
            "modified BlockValue choice row not highlighted");

    // Flag (U8): ProcessLFE at offset 37.
    auto* lfe_row = find_row(*table, QStringLiteral("ProcessLFE"));
    require(lfe_row && lfe_row->checkState(1) == Qt::Checked, "ProcessLFE should start checked");
    lfe_row->setCheckState(1, Qt::Unchecked);
    QApplication::processEvents();
    require(fx_params(kTremoloId)[37] == 0u, "ProcessLFE BlockValue flag edit failed");
    table = &current_plugin_table(editor);
    lfe_row = find_row(*table, QStringLiteral("ProcessLFE"));
    require(lfe_row && lfe_row->foreground(1).color() == colors::modified() &&
                lfe_row->background(1).color() == colors::modified_background(),
            "modified BlockValue flag row not highlighted");

    // Undo / redo all three BlockValue edits.
    session.undo();
    require(fx_params(kTremoloId)[37] == 1u, "undo did not restore ProcessLFE");
    session.undo();
    require(read_u32(fx_params(kTremoloId), 8) == 0u, "undo did not restore ModWaveform");
    session.undo();
    require(read_f32(fx_params(kTremoloId), 32) == 0.0f, "undo did not restore OutputGain");
    session.redo();
    require(std::fabs(read_f32(fx_params(kTremoloId), 32) - (-6.5f)) < 1e-4f, "redo did not restore OutputGain");
    session.redo();
    require(read_u32(fx_params(kTremoloId), 8) == 2u, "redo did not restore ModWaveform");
    session.redo();
    require(fx_params(kTremoloId)[37] == 0u, "redo did not restore ProcessLFE");

    // Save project and export bank, then reopen both and verify persistence.
    const auto project = work.filePath(QStringLiteral("plugins.wqmod"));
    require(!session.save_mod_project(project, {}), "could not save the plugins project");
    wq::SaveOptions options;
    options.folder = to_path(work.filePath(QStringLiteral("plugins_out")));
    const auto saved = session.save(options);
    require(saved.errors.empty() && saved.written.size() == 1, "could not export the edited plugins bank");

    const auto check_persisted = [&](const char* context) {
        const auto mp = fx_params(kMatrixId);
        const auto tp = fx_params(kTremoloId);
        require(mp.size() == 77, context);
        require(std::fabs(read_f32(mp, 29) - 25.5f) < 1e-4f, context);
        require(tp.size() == 38, context);
        require(std::fabs(read_f32(tp, 32) - (-6.5f)) < 1e-4f, context);
        require(read_u32(tp, 8) == 2u, context);
        require(tp[37] == 0u, context);
    };

    session.close_all();
    open(qs(saved.written.front()));
    check_persisted("reopened exported bank lost plugin edits");

    session.close_all();
    open(project);
    check_persisted("reopened mod project lost plugin edits");

    std::cout << "GUI Matrix Reverb and BlockValue widget tests passed\n";
}

void write_bytes_file(const std::filesystem::path& path, const QByteArray& bytes) {
    QDir().mkpath(qs(path.parent_path()));
    QFile file(qs(path));
    require(file.open(QIODevice::WriteOnly | QIODevice::Truncate), "could not write test fixture file");
    require(file.write(bytes) == bytes.size(), "short write to test fixture file");
}

void check_name_bases(Session& session, const QTemporaryDir& work) {
    require(QSslSocket::supportsSsl(), "Qt TLS support is unavailable");

    const QString hello_sha = QStringLiteral("ce013625030ba8dba906f756967f9e9ca394464a");
    require(git_blob_sha1(QByteArrayLiteral("hello\n")) == hello_sha, "git_blob_sha1 mismatch");

    const std::filesystem::path root = to_path(work.filePath(QStringLiteral("nb_test")));
    const auto lf_file = root / "lf.wqn";
    const auto crlf_file = root / "crlf.wqn";
    write_bytes_file(lf_file, QByteArrayLiteral("hello\n"));
    write_bytes_file(crlf_file, QByteArrayLiteral("hello\r\n"));
    require(file_matches_git_sha(lf_file, hello_sha), "LF file did not match git SHA");
    require(file_matches_git_sha(crlf_file, hello_sha), "CRLF file did not match LF git SHA");

    const auto bundled_dir = root / "bundled";
    const auto updated_dir = root / "updated";
    const auto user_dir = root / "user";

    const QByteArray bundled_v1 = QByteArrayLiteral("@version 1\nPlay_Old\n");
    const QByteArray updated_v1 = QByteArrayLiteral("@version 1\nPlay_New\n");
    const QByteArray bundled_v2 = QByteArrayLiteral("@version 1\nPlay_AppUpgrade\n");
    const QByteArray extra_base = QByteArrayLiteral("@version 1\nPlay_Extra\n");

    write_bytes_file(bundled_dir / "common.wqn", bundled_v1);
    write_bytes_file(user_dir / "common.wqn", QByteArrayLiteral("@version 1\nPlay_User\n"));

    auto listed = list_name_bases(bundled_dir, updated_dir, user_dir);
    require(listed.size() == 2, "expected bundled and user common.wqn");
    require(listed[0].key == QStringLiteral("app/common.wqn") && listed[0].bundled && !listed[0].updated,
            "bundled common.wqn entry mismatch");
    require(listed[1].key == QStringLiteral("user/common.wqn") && !listed[1].bundled && !listed[1].updated,
            "user common.wqn entry mismatch");

    // Valid overlay overrides bundled common.wqn without duplicates.
    write_bytes_file(updated_dir / "common.wqn", updated_v1);
    write_bytes_file(updated_dir / "extra.wqn", extra_base);
    NameBaseUpdateState state;
    state.files.insert(QStringLiteral("common.wqn"),
                       {git_blob_sha1(updated_v1), git_blob_sha1(bundled_v1)});
    state.files.insert(QStringLiteral("extra.wqn"), {git_blob_sha1(extra_base), {}});
    require(write_update_state(updated_dir, state), "failed to write update state.json");

    listed = list_name_bases(bundled_dir, updated_dir, user_dir);
    require(listed.size() == 3, "expected overlaid common.wqn, extra.wqn, and user common.wqn");
    require(listed[0].key == QStringLiteral("app/common.wqn") && listed[0].updated &&
                listed[0].file == updated_dir / "common.wqn",
            "updated overlay did not replace bundled common.wqn");
    require(listed[1].key == QStringLiteral("app/extra.wqn") && listed[1].bundled && listed[1].updated,
            "extra remote base missing from official section");
    require(listed[2].key == QStringLiteral("user/common.wqn") && !listed[2].bundled,
            "user common.wqn was lost");

    // Simulating an app upgrade: bundled file changes so stale cache is superseded.
    write_bytes_file(bundled_dir / "common.wqn", bundled_v2);
    listed = list_name_bases(bundled_dir, updated_dir, user_dir);
    require(listed[0].key == QStringLiteral("app/common.wqn") && !listed[0].updated &&
                listed[0].file == bundled_dir / "common.wqn",
            "upgraded bundled common.wqn did not supersede stale cache");

    // GitHub contents JSON validation.
    const QString valid_sha = git_blob_sha1(updated_v1);
    const QByteArray json =
        QByteArrayLiteral("[") +
        QByteArrayLiteral("{\"type\":\"file\",\"name\":\"ok.wqn\",\"sha\":\"") + valid_sha.toLatin1() +
        QByteArrayLiteral("\",\"size\":20,\"download_url\":\"https://raw.githubusercontent.com/qirashi/wave-quench/main/data/names/ok.wqn\"},") +
        QByteArrayLiteral("{\"type\":\"dir\",\"name\":\"sub.wqn\",\"sha\":\"") + valid_sha.toLatin1() +
        QByteArrayLiteral("\",\"size\":0,\"download_url\":\"https://raw.githubusercontent.com/qirashi/wave-quench/main/data/names/sub.wqn\"},") +
        QByteArrayLiteral("{\"type\":\"file\",\"name\":\"notes.txt\",\"sha\":\"") + valid_sha.toLatin1() +
        QByteArrayLiteral("\",\"size\":20,\"download_url\":\"https://raw.githubusercontent.com/qirashi/wave-quench/main/data/names/notes.txt\"},") +
        QByteArrayLiteral("{\"type\":\"file\",\"name\":\"../evil.wqn\",\"sha\":\"") + valid_sha.toLatin1() +
        QByteArrayLiteral("\",\"size\":20,\"download_url\":\"https://raw.githubusercontent.com/qirashi/wave-quench/main/data/names/evil.wqn\"},") +
        QByteArrayLiteral("{\"type\":\"file\",\"name\":\"http.wqn\",\"sha\":\"") + valid_sha.toLatin1() +
        QByteArrayLiteral("\",\"size\":20,\"download_url\":\"http://raw.githubusercontent.com/qirashi/wave-quench/main/data/names/http.wqn\"},") +
        QByteArrayLiteral("{\"type\":\"file\",\"name\":\"host.wqn\",\"sha\":\"") + valid_sha.toLatin1() +
        QByteArrayLiteral("\",\"size\":20,\"download_url\":\"https://evil.example/host.wqn\"}") +
        QByteArrayLiteral("]");
    QString parse_error;
    const auto parsed = parse_github_contents_json(json, parse_error);
    require(parsed.has_value() && parsed->size() == 1 && parsed->front().name == QStringLiteral("ok.wqn"),
            "GitHub contents JSON filter failed");

    // Downloaded content validation.
    require(validate_downloaded_base(updated_v1, QStringLiteral("ok.wqn"), valid_sha) == DownloadedBaseStatus::Valid,
            "valid base rejected");
    require(validate_downloaded_base(updated_v1, QStringLiteral("ok.wqn"), hello_sha) ==
                DownloadedBaseStatus::ShaMismatch,
            "SHA mismatch not detected");
    const QByteArray media = QByteArrayLiteral("@version 2\n[Media]\n42 folder/hello.wav\n");
    require(validate_downloaded_base(media, QStringLiteral("media.wqn"), git_blob_sha1(media)) ==
                DownloadedBaseStatus::Valid,
            "media-only v2 base rejected");
    const QByteArray future_v3 = QByteArrayLiteral("@version 3\nPlay_Future\n");
    int found_ver = 0;
    require(validate_downloaded_base(future_v3, QStringLiteral("v3.wqn"), git_blob_sha1(future_v3), &found_ver) ==
                    DownloadedBaseStatus::NewerVersion &&
                found_ver == 3,
            "@version 3 base not rejected as NewerVersion");
    const QByteArray html = QByteArrayLiteral("<!doctype html><html><body>Error</body></html>\n");
    require(validate_downloaded_base(html, QStringLiteral("err.wqn"), git_blob_sha1(html)) ==
                DownloadedBaseStatus::InvalidContent,
            "HTML payload not rejected as InvalidContent");

    const auto user_base = to_path(user_bases_folder()) / "test_media.wqn";
    write_bytes_file(user_base, media);
    const auto wem = root / "42.wem";
    write_bytes_file(wem, QByteArrayLiteral("RIFF"));
    session.open({qs(wem)});
    wait_for([&] { return !session.busy(); }, "loose media load timed out");
    NameBasesDialog dialog(session, nullptr);
    const auto has_count = [&](const QString& count) {
        for (const auto* label : dialog.findChildren<QLabel*>()) {
            if (label->text() == count) {
                return true;
            }
        }
        return false;
    };
    wait_for([&] { return has_count(QStringLiteral("1 / 1")); }, "missing media match in name bases");
    set_base_enabled(QStringLiteral("user/test_media.wqn"), true);
    write_bytes_file(user_base, media + QByteArrayLiteral("43 other.wav\n"));
    session.reload_names();
    wait_for([&] { return !session.busy() && has_count(QStringLiteral("1 / 2")); }, "stale name base counts");
    require(wq::source_file_name(session.workspace().names(), 42) == "hello", "media-only reload failed");

    // Verify RecentPage name-bases column and two-way enabled state sync.
    const auto header_base = to_path(user_bases_folder()) / "quick_toggle.wqn";
    write_bytes_file(header_base, QByteArrayLiteral("@version 1\n@name Quick Toggle\nPlay_Quick\n"));
    set_base_enabled(QStringLiteral("user/quick_toggle.wqn"), false);
    RecentPage recent(nullptr);
    int changed_signals = 0;
    QObject::connect(&recent, &RecentPage::bases_changed, [&changed_signals] { ++changed_signals; });
    const auto find_base_check = [&](const QString& label) -> QCheckBox* {
        for (auto* box : recent.findChildren<QCheckBox*>()) {
            if (box->accessibleName() == label) {
                return box;
            }
        }
        return nullptr;
    };
    QCheckBox* quick_box = find_base_check(QStringLiteral("Quick Toggle"));
    require(quick_box != nullptr, "RecentPage did not show quick_toggle.wqn checkbox");
    require(!quick_box->isChecked(), "quick_toggle.wqn should start unchecked");
    quick_box->setChecked(true);
    require(base_enabled(QStringLiteral("user/quick_toggle.wqn")), "toggling RecentPage checkbox did not save state");
    require(changed_signals == 1, "RecentPage did not emit bases_changed");
    set_base_enabled(QStringLiteral("user/quick_toggle.wqn"), false);
    recent.refresh();
    QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    quick_box = find_base_check(QStringLiteral("Quick Toggle"));
    require(quick_box != nullptr && !quick_box->isChecked(), "RecentPage refresh did not pick up external change");

    std::cout << "GUI name base overlay and GitHub updater tests passed\n";
}

void check_xorpads(Session& session, const QTemporaryDir& work) {
    // Safe folder name validation.
    require(is_safe_xorpad_name(QStringLiteral("Helldivers 2")), "valid xorpad name rejected");
    require(is_safe_xorpad_name(QStringLiteral("World of Tanks (WG and Lesta)")), "valid xorpad name rejected");
    for (const QString& bad : {
             QString(),
             QStringLiteral("."),
             QStringLiteral(".."),
             QStringLiteral("a/b"),
             QStringLiteral("a\\b"),
             QStringLiteral("a:b"),
             QStringLiteral("CON"),
             QStringLiteral("nul.txt"),
             QStringLiteral("foo."),
             QStringLiteral(" foo"),
             QStringLiteral(".hidden"),
         }) {
        require(!is_safe_xorpad_name(bad), "unsafe xorpad name accepted");
    }

    const std::filesystem::path root = to_path(work.filePath(QStringLiteral("xp_test")));
    const auto bundled_dir = root / "bundled";
    const auto updated_dir = root / "updated";
    const auto user_dir = root / "user";

    const QByteArray key_v1(24, '\x11');
    const QByteArray key_v2(24, '\x22');
    const QByteArray key_app_upgrade(24, '\x33');
    const QByteArray key_extra(24, '\x44');
    const QByteArray key_user(24, '\x55');

    write_bytes_file(bundled_dir / "Game A" / "xorpad.bin", key_v1);
    write_bytes_file(user_dir / "Game A" / "xorpad.bin", key_user);

    auto listed = list_xorpads(bundled_dir, updated_dir, user_dir);
    require(listed.size() == 2, "expected bundled and user Game A");
    require(listed[0].key == QStringLiteral("app/Game A") && listed[0].bundled && !listed[0].updated,
            "bundled Game A mismatch");
    require(listed[1].key == QStringLiteral("user/Game A") && !listed[1].bundled && !listed[1].updated,
            "user Game A mismatch");

    // Valid overlay overrides bundled Game A without duplicates, extra key appears in bundled section.
    write_bytes_file(updated_dir / "Game A" / "xorpad.bin", key_v2);
    write_bytes_file(updated_dir / "Game B" / "xorpad.bin", key_extra);
    XorpadUpdateState state;
    state.files.insert(QStringLiteral("Game A"), {git_blob_sha1(key_v2), git_blob_sha1(key_v1)});
    state.files.insert(QStringLiteral("Game B"), {git_blob_sha1(key_extra), {}});
    require(write_xorpad_update_state(updated_dir, state), "failed to write xorpad state.json");

    listed = list_xorpads(bundled_dir, updated_dir, user_dir);
    require(listed.size() == 3, "expected overlaid Game A, extra Game B, and user Game A");
    require(listed[0].key == QStringLiteral("app/Game A") && listed[0].updated &&
                listed[0].file == updated_dir / "Game A" / "xorpad.bin",
            "updated overlay did not replace bundled Game A");
    require(listed[1].key == QStringLiteral("app/Game B") && listed[1].bundled && listed[1].updated,
            "extra remote xorpad missing from bundled section");
    require(listed[2].key == QStringLiteral("user/Game A") && !listed[2].bundled, "user Game A was lost");

    // Simulating an app upgrade: bundled file changes so stale cache is superseded.
    write_bytes_file(bundled_dir / "Game A" / "xorpad.bin", key_app_upgrade);
    listed = list_xorpads(bundled_dir, updated_dir, user_dir);
    require(listed[0].key == QStringLiteral("app/Game A") && !listed[0].updated &&
                listed[0].file == bundled_dir / "Game A" / "xorpad.bin",
            "upgraded bundled Game A did not supersede stale cache");

    // GitHub tree JSON parsing & filtering.
    const QString valid_sha = git_blob_sha1(key_v2);
    const QByteArray json =
        QByteArrayLiteral("{\"truncated\":false,\"tree\":[") +
        QByteArrayLiteral("{\"path\":\"World of Tanks (WG and Lesta)/xorpad.bin\",\"type\":\"blob\",\"sha\":\"") +
        valid_sha.toLatin1() + QByteArrayLiteral("\",\"size\":24},") +
        QByteArrayLiteral("{\"path\":\"World of Tanks (WG and Lesta)/notes.txt\",\"type\":\"blob\",\"sha\":\"") +
        valid_sha.toLatin1() + QByteArrayLiteral("\",\"size\":24},") +
        QByteArrayLiteral("{\"path\":\"a/b/xorpad.bin\",\"type\":\"blob\",\"sha\":\"") + valid_sha.toLatin1() +
        QByteArrayLiteral("\",\"size\":24},") +
        QByteArrayLiteral("{\"path\":\"CON/xorpad.bin\",\"type\":\"blob\",\"sha\":\"") + valid_sha.toLatin1() +
        QByteArrayLiteral("\",\"size\":24},") +
        QByteArrayLiteral("{\"path\":\"Zero/xorpad.bin\",\"type\":\"blob\",\"sha\":\"") + valid_sha.toLatin1() +
        QByteArrayLiteral("\",\"size\":0},") +
        QByteArrayLiteral("{\"path\":\"Huge/xorpad.bin\",\"type\":\"blob\",\"sha\":\"") + valid_sha.toLatin1() +
        QByteArrayLiteral("\",\"size\":65537}") +
        QByteArrayLiteral("]}");
    QString parse_error;
    const auto parsed = parse_github_xorpads_tree_json(json, parse_error);
    require(parsed.has_value() && parsed->size() == 1, "GitHub xorpads tree filter failed");
    require(parsed->front().name == QStringLiteral("World of Tanks (WG and Lesta)"), "parsed xorpad name mismatch");
    const QString expected_url = QStringLiteral(
        "https://raw.githubusercontent.com/qirashi/wave-quench/main/data/xorpads/"
        "World%20of%20Tanks%20%28WG%20and%20Lesta%29/xorpad.bin");
    require(parsed->front().download_url.toString(QUrl::FullyEncoded) == expected_url,
            "percent-encoded xorpad URL mismatch");

    const QByteArray truncated_json = QByteArrayLiteral("{\"truncated\":true,\"tree\":[]}");
    require(!parse_github_xorpads_tree_json(truncated_json, parse_error).has_value(),
            "truncated tree response was not rejected");

    // Binary content validation (exact SHA, no CRLF normalization).
    require(validate_downloaded_xorpad(key_v2, valid_sha) == DownloadedXorpadStatus::Valid, "valid xorpad rejected");
    require(validate_downloaded_xorpad(key_v2, git_blob_sha1(key_v1)) == DownloadedXorpadStatus::ShaMismatch,
            "xorpad SHA mismatch not detected");
    require(validate_downloaded_xorpad({}, valid_sha) == DownloadedXorpadStatus::InvalidContent,
            "empty xorpad not rejected");
    require(validate_downloaded_xorpad(QByteArray(65537, '\x01'), valid_sha) == DownloadedXorpadStatus::InvalidContent,
            "oversized xorpad not rejected");
    const QByteArray binary_crlf = QByteArrayLiteral("abc\r\ndef0123456789abcdef");
    const QByteArray binary_lf = QByteArrayLiteral("abc\ndef0123456789abcdef");
    require(validate_downloaded_xorpad(binary_crlf, git_blob_sha1(binary_lf)) == DownloadedXorpadStatus::ShaMismatch,
            "binary xorpad should not normalize CRLF");

    // Smoke-test dialog instantiation in offscreen mode.
    auto* dialog = new XorpadBasesDialog(session, nullptr);
    dialog->show();
    QApplication::processEvents();
    dialog->close();
    QApplication::processEvents();

    std::cout << "GUI xorpad base overlay and GitHub updater tests passed\n";
}

void drag_separator(QMainWindow& window, const QRect& left_rect, const QRect& right_rect, int dx) {
    const int x = (left_rect.right() + right_rect.left()) / 2;
    const int y = left_rect.center().y();
    const QPointF start(x, y);
    const QPointF end(x + dx, y);
    QMouseEvent press(QEvent::MouseButtonPress, start, window.mapToGlobal(start), Qt::LeftButton, Qt::LeftButton,
                      Qt::NoModifier);
    QMouseEvent move(QEvent::MouseMove, end, window.mapToGlobal(end), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, end, window.mapToGlobal(end), Qt::LeftButton, Qt::NoButton,
                        Qt::NoModifier);
    QApplication::sendEvent(&window, &press);
    QApplication::sendEvent(&window, &move);
    // QMainWindow applies separator moves on a 0 ms timer before release clears movingSeparator.
    QApplication::processEvents();
    QApplication::sendEvent(&window, &release);
    QApplication::processEvents();
}

void check_layout() {
    MainWindow layout_window;
    layout_window.resize(1440, 900);
    layout_window.show();
    QApplication::processEvents();
    QApplication::processEvents();

    auto* center = qobject_cast<QMainWindow*>(layout_window.centralWidget());
    auto* explorer = layout_window.findChild<QDockWidget*>(QStringLiteral("explorer"));
    auto* events = layout_window.findChild<QDockWidget*>(QStringLiteral("events"));
    auto* notes = layout_window.findChild<QDockWidget*>(QStringLiteral("notes"));
    auto* player = layout_window.findChild<QDockWidget*>(QStringLiteral("transport"));
    auto* search = layout_window.findChild<QDockWidget*>(QStringLiteral("search"));
    require(center && explorer && events && search && notes && player, "outer layout docks missing");
    auto* properties = center->findChild<QDockWidget*>(QStringLiteral("properties"));
    auto* contents = center->findChild<QDockWidget*>(QStringLiteral("contents"));
    require(properties && contents, "center layout docks missing");

    require(layout_window.dockWidgetArea(explorer) == Qt::LeftDockWidgetArea, "explorer not in LeftDockWidgetArea");
    require(layout_window.dockWidgetArea(notes) == Qt::RightDockWidgetArea, "notes not in RightDockWidgetArea");
    require(center->dockWidgetArea(properties) == Qt::LeftDockWidgetArea, "properties not in center workspace");
    require(center->dockWidgetArea(contents) == Qt::LeftDockWidgetArea, "contents not in center workspace");
    const int left_floor =
        std::max({explorer->minimumSizeHint().width(), events->minimumSizeHint().width(),
                  search->minimumSizeHint().width()});
    require(std::abs(explorer->width() - std::max(1440 * 19 / 100, left_floor)) <= 20,
            "default explorer width mismatch");
    require(center->width() > explorer->width(), "center column not wider than explorer");
    require(explorer->geometry().right() < center->geometry().left() &&
                center->geometry().right() < notes->geometry().left(),
            "columns out of order");

    // 1. Center|Right separator must not resize Left column.
    {
        const int left_before = explorer->width();
        const int center_before = center->width();
        const int right_before = notes->width();
        drag_separator(layout_window, center->geometry(), notes->geometry(), -60);
        require(explorer->width() == left_before, "dragging Center|Right separator resized Left column");
        require(notes->width() > right_before + 40, "dragging Center|Right separator did not widen Right column");
        require(center->width() < center_before - 40, "dragging Center|Right separator did not shrink Center column");
    }

    // 2. Left|Center separator must not resize Right column.
    {
        const int left_before = explorer->width();
        const int center_before = center->width();
        const int right_before = notes->width();
        drag_separator(layout_window, explorer->geometry(), center->geometry(), 50);
        require(notes->width() == right_before, "dragging Left|Center separator resized Right column");
        require(explorer->width() > left_before + 30, "dragging Left|Center separator did not widen Left column");
        require(center->width() < center_before - 30, "dragging Left|Center separator did not shrink Center column");
    }

    // 3. Window grow (1440 -> 1920): Left and Right stay anchored; Center absorbs +480.
    const int w_left = explorer->width();
    const int w_center = center->width();
    const int w_right = notes->width();
    layout_window.resize(1920, 900);
    QApplication::processEvents();
    require(explorer->width() == w_left, "Left column drifted on window grow");
    require(notes->width() == w_right, "Right column drifted on window grow");
    require(std::abs(center->width() - (w_center + 480)) <= 2, "Center column did not absorb window grow");
    require(properties->width() == center->width(), "properties width did not track center");

    // 4. Window shrink (1920 -> 1440): restores exact column widths.
    layout_window.resize(1440, 900);
    QApplication::processEvents();
    require(explorer->width() == w_left, "Left column drifted on window shrink");
    require(notes->width() == w_right, "Right column drifted on window shrink");
    require(std::abs(center->width() - w_center) <= 2, "Center column did not absorb window shrink");

    // 5. Hidden dock in side column (hide explorer, leaving events).
    explorer->hide();
    QApplication::processEvents();
    layout_window.resize(1740, 900);
    QApplication::processEvents();
    require(events->width() == w_left, "Left column drifted with explorer hidden");
    require(notes->width() == w_right, "Right column drifted with explorer hidden");
    require(std::abs(center->width() - (w_center + 300)) <= 2,
            "Center column did not absorb grow with explorer hidden");
    explorer->show();
    layout_window.resize(1440, 900);
    QApplication::processEvents();

    // 6. Center docks remain full QDockWidgets (hiding properties expands contents).
    const int contents_height_before = contents->height();
    properties->hide();
    QApplication::processEvents();
    require(contents->height() > contents_height_before + 100, "contents did not expand when properties hidden");
    properties->show();
    QApplication::processEvents();

    // 7. Save & restore layout preserves anchored widths and center expansion.
    layout_window.close();
    QApplication::processEvents();
    MainWindow restored;
    // The offscreen virtual screen is 800x800, so explicitly size to 1440x900 after restoreGeometry.
    restored.resize(1440, 900);
    restored.show();
    QApplication::processEvents();
    QApplication::processEvents();
    auto* r_center = qobject_cast<QMainWindow*>(restored.centralWidget());
    auto* r_explorer = restored.findChild<QDockWidget*>(QStringLiteral("explorer"));
    auto* r_notes = restored.findChild<QDockWidget*>(QStringLiteral("notes"));
    require(r_center && r_explorer && r_notes, "restored layout widgets missing");
    require(r_explorer->width() == w_left, "restored Left column width mismatch");
    require(r_notes->width() == w_right, "restored Right column width mismatch");
    const int rw_center = r_center->width();
    restored.resize(1840, 900);
    QApplication::processEvents();
    require(r_explorer->width() == w_left, "restored Left column drifted on grow");
    require(r_notes->width() == w_right, "restored Right column drifted on grow");
    require(std::abs(r_center->width() - (rw_center + 400)) <= 2, "restored Center column did not absorb grow");

    std::cout << "GUI 3-zone CenterWorkspace dock layout tests passed\n";

    // Accent preset checks (dark & light themes) and system accent restore.
    const struct AccentCase {
        const char* name;
        QColor dark;
        QColor light;
    } cases[] = {
        {"iris", QColor(0x9D, 0x94, 0xFF), QColor(0x61, 0x49, 0xCD)},
        {"mint", QColor(0x58, 0xD9, 0xC1), QColor(0x00, 0x79, 0x64)},
        {"coral", QColor(0xFF, 0x99, 0x7C), QColor(0xB9, 0x3C, 0x1B)},
        {"blue", QColor(0x65, 0xA6, 0xFF), QColor(0x21, 0x65, 0xCB)},
    };
    set_theme(QStringLiteral("dark"));
    for (const auto& item : cases) {
        set_accent(QString::fromLatin1(item.name));
        require(QApplication::palette().color(QPalette::Accent) == item.dark, "dark preset accent mismatch");
    }
    set_theme(QStringLiteral("light"));
    for (const auto& item : cases) {
        set_accent(QString::fromLatin1(item.name));
        require(QApplication::palette().color(QPalette::Accent) == item.light, "light preset accent mismatch");
    }
    set_accent(QString());
    require(accent().isEmpty(), "system accent setting not cleared");
    require(QApplication::palette().color(QPalette::Accent) == accent_color({}, false),
            "system accent restore mismatch");
    set_theme(QStringLiteral("dark"));
    apply_color_scheme(true, false);
    QApplication::processEvents();

    // Spectrum DSP checks.
    std::array<float, wq::audio::kSpectrumFftSize> silence{};
    const auto silent_bands = wq::audio::compute_spectrum(silence, 48000);
    for (const float band : silent_bands) {
        require(band == 0.0f, "silence spectrum must be zero");
    }
    std::array<float, wq::audio::kSpectrumFftSize> sine{};
    for (std::size_t i = 0; i < sine.size(); ++i) {
        sine[i] = std::sin(2.0f * std::numbers::pi_v<float> * 1000.0f * static_cast<float>(i) / 48000.0f);
    }
    const auto sine_bands = wq::audio::compute_spectrum(sine, 48000);
    float peak_band = 0.0f;
    std::size_t peak_index = 0;
    for (std::size_t i = 0; i < sine_bands.size(); ++i) {
        require(sine_bands[i] >= 0.0f && sine_bands[i] <= 1.0f, "spectrum band out of range");
        if (sine_bands[i] > peak_band) {
            peak_band = sine_bands[i];
            peak_index = i;
        }
    }
    require(peak_band > 0.5f && peak_index > 15 && peak_index < 50, "1 kHz sine spectrum peak misplaced");

    // Transport visualization mode checks: no tabs, settings API, context menu, and paint in all 3 modes.
    auto* transport = restored.findChild<Transport*>();
    auto* waveform = restored.findChild<Waveform*>();
    require(transport && waveform, "transport or waveform missing");
    for (auto* bar : transport->findChildren<QTabBar*>()) {
        require(!(bar->count() == 3 && bar->tabText(0) == tx(Text::TransportVisualWave)),
                "visualizer tab bar must not exist in Transport");
    }

    transport->set_visual_mode(VisualMode::Spectrum);
    require(waveform->mode() == VisualMode::Spectrum && visual_mode() == VisualMode::Spectrum,
            "switching to Spectrum mode failed");
    transport->set_visual_mode(VisualMode::Envelope);
    require(waveform->mode() == VisualMode::Envelope && visual_mode() == VisualMode::Envelope,
            "switching to Envelope mode failed");
    transport->set_visual_mode(VisualMode::Wave);
    require(waveform->mode() == VisualMode::Wave && visual_mode() == VisualMode::Wave,
            "switching back to Wave mode failed");

    // Right-click context menu switches visualization mode and updates persisted setting.
    choose(*waveform, waveform->rect().center(), Text::TransportVisualSpectrum);
    require(waveform->mode() == VisualMode::Spectrum && visual_mode() == VisualMode::Spectrum,
            "context menu did not switch to Spectrum mode");
    choose(*waveform, waveform->rect().center(), Text::TransportVisualEnvelope);
    require(waveform->mode() == VisualMode::Envelope && visual_mode() == VisualMode::Envelope,
            "context menu did not switch to Envelope mode");
    choose(*waveform, waveform->rect().center(), Text::TransportVisualWave);
    require(waveform->mode() == VisualMode::Wave && visual_mode() == VisualMode::Wave,
            "context menu did not switch back to Wave mode");

    // Verify rendering with stereo WaveData in all 3 modes.
    WaveData sample;
    sample.stereo = true;
    sample.peaks_left.assign(64, 0.6f);
    sample.peaks_right.assign(64, 0.3f);
    sample.envelope.assign(64, 0.5f);
    sample.spectrum.assign(wq::audio::kSpectrumBands, 0.4f);
    waveform->set_data(std::move(sample));
    waveform->set_playable(true);
    waveform->set_progress(0.5);
    for (const VisualMode mode : {VisualMode::Wave, VisualMode::Spectrum, VisualMode::Envelope}) {
        transport->set_visual_mode(mode);
        QApplication::processEvents();
        require(!waveform->grab().isNull(), "waveform grab failed");
    }
    transport->set_visual_mode(VisualMode::Wave);

    // Dock header height and vertical alignment checks.
    auto* r_properties = r_center->findChild<QDockWidget*>(QStringLiteral("properties"));
    auto* r_contents = r_center->findChild<QDockWidget*>(QStringLiteral("contents"));
    auto* r_events = restored.findChild<QDockWidget*>(QStringLiteral("events"));
    auto* r_search = restored.findChild<QDockWidget*>(QStringLiteral("search"));
    auto* r_transport = restored.findChild<QDockWidget*>(QStringLiteral("transport"));
    require(r_properties && r_contents && r_events && r_search && r_transport, "header test docks missing");
    const QList<QDockWidget*> all_docks = {r_explorer, r_events, r_search,   r_properties,
                                           r_contents, r_notes,  r_transport};
    const int expected_head_height = r_explorer->titleBarWidget()->height();
    for (auto* dock : all_docks) {
        auto* head = dock->titleBarWidget();
        auto* title = head ? head->findChild<QLabel*>(QStringLiteral("cardTitle")) : nullptr;
        require(head && title, "dock header or title missing");
        require(head->height() == expected_head_height, "dock header heights are not uniform");
        if (title->fontMetrics().height() <= 18) {
            require(head->height() < 26, "dock header height was not reduced");
        }
        QToolButton* close = nullptr;
        for (auto* button : head->findChildren<QToolButton*>()) {
            if (button->toolTip() == tx(Text::MainCloseBringItBackFromThe)) {
                close = button;
                break;
            }
        }
        require(close != nullptr, "dock header close button missing");
        require(close->size() == QSize(18, 18), "dock header close button size mismatch");
        const int head_center = head->rect().center().y();
        const int title_center = title->geometry().center().y();
        const int close_center = close->geometry().center().y();
        require(std::abs(close_center - head_center) <= 1, "dock close button not centered in header");
        require(std::abs(close_center - title_center) <= 1, "dock close button not aligned with title");
    }

    std::cout << "GUI accent preset, visualizer mode and dock header tests passed\n";
}

}  // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    const auto args = app.arguments();
    const QTemporaryDir work;
    const bool reflect = args.size() == 3 && args.at(1) == QStringLiteral("--reflect");
    const bool language = args.size() == 3 && args.at(1) == QStringLiteral("--language");
    const bool plugins = args.size() == 2 && args.at(1) == QStringLiteral("--plugins");
    const bool name_bases = args.size() == 2 && args.at(1) == QStringLiteral("--name-bases");
    const bool xorpads = args.size() == 2 && args.at(1) == QStringLiteral("--xorpads");
    const bool layout = args.size() == 2 && args.at(1) == QStringLiteral("--layout");
    if ((!reflect && !language && !plugins && !name_bases && !xorpads && !layout && args.size() != 2) ||
        !work.isValid()) {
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
            if (layout) {
                QApplication::setQuitOnLastWindowClosed(false);
                check_layout();
                app.exit(0);
                return;
            }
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
            if (plugins) {
                check_plugins(window, session, editor, work);
                app.exit(0);
                return;
            }
            if (name_bases) {
                check_name_bases(session, work);
                app.exit(0);
                return;
            }
            if (xorpads) {
                check_xorpads(session, work);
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

            // Regression #8: closing the last open file clears mod_project_file_ and unsaved state.
            const auto close_project = work.filePath(QStringLiteral("close_last.wqmod"));
            require(!session.save_mod_project(close_project, {}).has_value(), "could not save close_last.wqmod");
            require(!session.mod_project_file().empty(), "mod_project_file should be set after save");
            require(!session.has_unsaved_edits(), "project should be clean right after save");
            session.close_all();
            window.open({qs(saved.written.front())});
            wait_for([&] { return !session.busy(); }, "reload for close test timed out");
            require(!session.save_mod_project(close_project, {}).has_value(), "could not re-save close_last.wqmod");
            require(!session.mod_project_file().empty(), "mod_project_file should be set");
            require(!session.has_unsaved_edits(), "project should be clean");
            const wq::FileRef last_file[] = {{wq::FileKind::Bank, 0}};
            require(!session.close(last_file).has_value(), "closing last bank failed");
            require(session.workspace().empty(), "workspace should be empty after closing last bank");
            require(session.mod_project_file().empty(), "mod_project_file should clear after closing last bank");
            require(!session.has_unsaved_edits(), "closing last bank should not mark project dirty");
            const auto other_bank = work.filePath(QStringLiteral("OtherAfterClose.bnk"));
            QFile::copy(qs(saved.written.front()), other_bank);
            window.open({other_bank});
            wait_for([&] { return !session.busy(); }, "opening unrelated bank timed out");
            require(session.mod_project_file().empty(),
                    "opening an unrelated bank after closing the last file must not inherit the old project path");

            // Regression #14: Playback returns the active voice language copy, not another language's replacement.
            {
                const auto make_wem = [](std::uint32_t ms, std::uint8_t fill) {
                    const std::uint32_t data_size = (48000u * ms / 1000u) * 2u;
                    std::vector<std::uint8_t> out;
                    auto put_tag = [&](const char* tag) {
                        out.insert(out.end(), tag, tag + 4);
                    };
                    auto put_u16 = [&](std::uint16_t v) {
                        out.push_back(static_cast<std::uint8_t>(v & 0xFF));
                        out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFF));
                    };
                    auto put_u32 = [&](std::uint32_t v) {
                        for (int b = 0; b < 4; ++b) {
                            out.push_back(static_cast<std::uint8_t>((v >> (8 * b)) & 0xFF));
                        }
                    };
                    put_tag("RIFF");
                    put_u32(4 + 8 + 16 + 8 + data_size);
                    put_tag("WAVE");
                    put_tag("fmt ");
                    put_u32(16);
                    put_u16(1);
                    put_u16(1);
                    put_u32(48000);
                    put_u32(96000);
                    put_u16(2);
                    put_u16(16);
                    put_tag("data");
                    put_u32(data_size);
                    out.insert(out.end(), data_size, fill);
                    return out;
                };
                const auto make_lang_bank = [&](std::uint32_t bank_id, std::uint32_t lang_hash,
                                                const std::vector<std::uint8_t>& wem) {
                    std::vector<std::uint8_t> out;
                    auto put_chunk = [&](const char* tag, const std::vector<std::uint8_t>& body) {
                        out.insert(out.end(), tag, tag + 4);
                        const auto sz = static_cast<std::uint32_t>(body.size());
                        for (int b = 0; b < 4; ++b) {
                            out.push_back(static_cast<std::uint8_t>((sz >> (8 * b)) & 0xFF));
                        }
                        out.insert(out.end(), body.begin(), body.end());
                    };
                    auto push_u32 = [](std::vector<std::uint8_t>& v, std::uint32_t x) {
                        for (int b = 0; b < 4; ++b) {
                            v.push_back(static_cast<std::uint8_t>((x >> (8 * b)) & 0xFF));
                        }
                    };
                    std::vector<std::uint8_t> bkhd;
                    push_u32(bkhd, 135);
                    push_u32(bkhd, bank_id);
                    push_u32(bkhd, lang_hash);
                    push_u32(bkhd, 0);
                    push_u32(bkhd, 0);
                    std::vector<std::uint8_t> didx;
                    push_u32(didx, 30001);
                    push_u32(didx, 0);
                    push_u32(didx, static_cast<std::uint32_t>(wem.size()));
                    std::vector<std::uint8_t> hirc;
                    push_u32(hirc, 0);
                    put_chunk("BKHD", bkhd);
                    put_chunk("DIDX", didx);
                    put_chunk("DATA", wem);
                    put_chunk("HIRC", hirc);
                    return out;
                };
                const auto write_bin = [](const QString& path, const std::vector<std::uint8_t>& bytes) {
                    QDir().mkpath(QFileInfo(path).path());
                    QFile f(path);
                    require(f.open(QIODevice::WriteOnly), "could not write temp bank");
                    f.write(reinterpret_cast<const char*>(bytes.data()), static_cast<qint64>(bytes.size()));
                };
                const auto ru_wem = make_wem(50, 0x11);
                const auto en_wem = make_wem(80, 0x22);
                const auto ru_rep = make_wem(100, 0x33);
                const auto lang_dir = work.filePath(QStringLiteral("langs"));
                const auto ru_path = lang_dir + QStringLiteral("/ru/Voice.bnk");
                const auto en_path = lang_dir + QStringLiteral("/en/Voice.bnk");
                write_bin(ru_path, make_lang_bank(7001, wwiser::fnv::hash("ru"), ru_wem));
                write_bin(en_path, make_lang_bank(7001, wwiser::fnv::hash("en"), en_wem));

                session.close_all();
                window.open({ru_path, en_path});
                wait_for([&] { return !session.busy(); }, "localized banks load timed out");

                session.set_voice_language(QStringLiteral("ru"));
                require(!session.replace_media({wq::MediaReplacement{.id = 30001, .data = ru_rep}}).has_value(),
                        "replacing ru voice failed");
                Playback playback(session);
                require(playback.media(30001).bytes() == ru_rep, "ru playback should return replacement");
                require(playback.original_media(30001).has_value(), "ru original should exist");
                require(playback.original_media(30001)->bytes() == ru_wem, "ru original bytes mismatch");

                session.set_voice_language(QStringLiteral("en"));
                require(playback.media(30001).bytes() == en_wem, "en playback must not return ru replacement");
                require(!playback.original_media(30001).has_value(), "en must not show ru original");
            }

            // Regression #4: saving a partially applied project via Session preserves skipped records.
            {
                const auto part_dir = work.filePath(QStringLiteral("partial"));
                QDir().mkpath(part_dir);
                const auto bank_a = part_dir + QStringLiteral("/A.bnk");
                const auto bank_b = part_dir + QStringLiteral("/B.bnk");
                const auto part_proj = part_dir + QStringLiteral("/partial.wqmod");
                QFile::copy(qs(saved.written.front()), bank_a);
                QFile::copy(qs(saved.written.front()), bank_b);

                session.close_all();
                window.open({bank_a, bank_b});
                wait_for([&] { return !session.busy(); }, "partial banks load timed out");
                const auto* obj_a = session.workspace().hierarchy().object(kSound);
                require(obj_a != nullptr, "obj_a missing");
                require(!session.set_field(wq::object_params(*obj_a, "Loop").front().value, std::int64_t{4}),
                        "edit A failed");
                const auto* bank_b_root = session.workspace().banks()[1].root.get();
                const auto* obj_b = wq::hirc_object(*bank_b_root, kSound);
                require(obj_b != nullptr, "obj_b missing");
                require(!session.set_field(wq::object_params(*obj_b, "Loop").front().value, std::int64_t{6}),
                        "edit B failed");
                require(!session.save_mod_project(part_proj, {}).has_value(), "save partial failed");

                QFile::remove(bank_b);
                session.close_all();
                window.open({part_proj});
                wait_for([&] { return !session.busy(); }, "reopen partial project timed out");
                const auto* reopened_a = session.workspace().hierarchy().object(kSound);
                require(reopened_a != nullptr, "reopened A missing");
                require(!session.set_field(wq::object_params(*reopened_a, "Loop").front().value, std::int64_t{5}),
                        "second edit on A failed");
                require(!session.save_mod_project(part_proj, {}).has_value(), "resave partial project failed");

                const wq::ZipReader reader(to_path(part_proj));
                const auto reparsed = wq::read_mod_project(reader, to_path(part_proj));
                require(reparsed.changes.size() == 2, "resaved partial project must retain skipped edit");
                require(reparsed.changes[1].file.path == "B.bnk", "skipped edit for B.bnk missing");
            }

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
