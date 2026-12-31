#include "player_window.h"

#include "application.h"
#include "blocks.h"
#include "buttons.h"
#include "file_associations.h"
#include "format_icons.h"
#include "gui_text.h"
#include "qt_text.h"
#include "style.h"
#include "title_bar.h"
#include "transport_parts.h"

#include "audio/replacement.h"
#include "audio/sound_format.h"
#include "i18n/language.h"
#include "icons/icons.h"

#include <QAction>
#include <QActionGroup>
#include <QCloseEvent>
#include <QCollator>
#include <QDirIterator>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMimeData>
#include <QSettings>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSlider>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace wq::player {
namespace {

using wq::gui::Text;
using wq::gui::tx;

constexpr int kMeterMs = 40;
constexpr int kDefaultWidth = 500;
constexpr int kDefaultHeight = 235;
constexpr int kMinWidth = 460;
constexpr int kMinHeight = 210;
constexpr int kPlaylistExtraHeight = 150;
constexpr int kRoundSize = 34;
constexpr int kPlaySize = 46;

const QString kGeometryKey = QStringLiteral("player/geometry");
const QString kFolderKey = QStringLiteral("player");

bool is_bank_or_package(const QString& path) {
    const QString ext = QFileInfo(path).suffix().toLower();
    return ext == QLatin1StringView("bnk") || ext == QLatin1StringView("pck");
}

QString audio_file_filter() {
    const auto wem = wq::audio::extension(wq::audio::SoundFormat::Wem);
    QStringList patterns{QStringLiteral("*.") + wq::gui::qs(wem)};
    QStringList filters{tx(Text::MediaWemSound)};
    for (const auto ext : wq::audio::sound_extensions()) {
        const QString suffix = wq::gui::qs(ext);
        patterns << QStringLiteral("*.") + suffix;
        filters << QStringLiteral("%1 (*.%2)").arg(suffix.toUpper(), suffix);
    }
    filters.prepend(tx(Text::MediaSoundFiles).arg(patterns.join(QLatin1Char(' '))));
    filters.append(tx(Text::ExplorerAllFiles) + QStringLiteral(" (*)"));
    return filters.join(QStringLiteral(";;"));
}

QStringList collect_folder_audio(const QString& folder) {
    QStringList files;
    QDirIterator it(folder, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString file = it.next();
        if (wq::audio::is_replacement_file(wq::gui::to_path(file))) {
            files << QDir::cleanPath(file);
        }
    }
    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    std::sort(files.begin(), files.end(), collator);
    return files;
}

QString format_info_text(const wq::audio::StreamFormat& format) {
    QStringList parts;
    if (!format.codec.empty()) {
        parts << wq::gui::qs(format.codec);
    }
    if (format.sample_rate > 0) {
        parts << QStringLiteral("%1 %2").arg(format.sample_rate).arg(tx(Text::CommonHz));
    }
    if (format.channels > 0) {
        parts << tx(Text::PlayerChannels).arg(format.channels);
    }
    return parts.join(QStringLiteral(" · "));
}

}  // namespace

PlayerWindow::PlayerWindow(QWidget* parent) : QMainWindow(parent) {
    setAcceptDrops(true);
    setMinimumSize(kMinWidth, kMinHeight);

    QMenuBar* menu_bar = create_menus();
    setCentralWidget(create_central());
    create_shortcuts();

    wq::gui::install_title_bar(this, menu_bar);

    const QByteArray geometry = wq::gui::settings().value(kGeometryKey).toByteArray();
    if (!geometry.isEmpty()) {
        restoreGeometry(geometry);
    } else {
        resize(kDefaultWidth, kDefaultHeight);
    }
    compact_height_ = std::max(kMinHeight, height());
    expanded_height_ = compact_height_ + kPlaylistExtraHeight;

    meter_timer_ = new QTimer(this);
    meter_timer_->setInterval(kMeterMs);
    meter_timer_->start();

    connect(meter_timer_, &QTimer::timeout, this, &PlayerWindow::update_levels);
    connect(&playback_, &AudioPlayback::track_loaded, this, [this](const QString&, const wq::audio::StreamFormat&) {
        error_active_ = false;
        error_text_.clear();
        update_subtitle();
        update_window_caption();
        update_state();
    });
    connect(&playback_, &AudioPlayback::wave_ready, this,
            [this](const wq::gui::WaveData& wave_data) { wave_->set_data(wave_data); });
    connect(&playback_, &AudioPlayback::failed, this, [this](const QString&, const QString& error) {
        show_error_subtitle(error);
        update_state();
    });
    connect(&playback_, &AudioPlayback::state_changed, this, &PlayerWindow::update_state);
    connect(&playback_, &AudioPlayback::position_changed, this, &PlayerWindow::update_position);
    connect(&playback_, &AudioPlayback::volume_changed, this, &PlayerWindow::update_volume_ui);
    connect(&playback_, &AudioPlayback::track_finished, this, [this] {
        if (current_index_ >= 0 && current_index_ + 1 < tracks_.size()) {
            play_index(current_index_ + 1);
        }
    });

    wq::gui::bind_ui_text(this, [this] {
        update_subtitle();
        update_volume_ui(playback_.volume());
        update_state();
    });

    update_volume_ui(playback_.volume());
    update_subtitle();
    update_playlist_controls();
    update_window_caption();
    update_state();
}

QMenuBar* PlayerWindow::create_menus() {
    auto* menu_bar = new QMenuBar(this);

    QMenu* file_menu = wq::gui::localized(menu_bar->addMenu(QString()), Text::MainFile, &QMenu::setTitle);
    auto* open_files = wq::gui::localized(
        file_menu->addAction(wq::icons::get(QStringLiteral("open")), QString(), this, &PlayerWindow::open_files_dialog),
        Text::PlayerOpenFiles);
    open_files->setShortcut(QKeySequence::Open);
    addAction(open_files);

    auto* open_folder = wq::gui::localized(file_menu->addAction(wq::icons::get(QStringLiteral("open-folder")),
                                                                QString(), this, &PlayerWindow::open_folder_dialog),
                                           Text::PlayerOpenFolder);
    open_folder->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O));
    addAction(open_folder);

    clear_action_ = wq::gui::localized(file_menu->addAction(wq::icons::get(QStringLiteral("close-all")), QString(),
                                                            this, &PlayerWindow::clear_playlist),
                                       Text::PlayerClearList);
    file_menu->addSeparator();
    auto* exit_action = wq::gui::localized(
        file_menu->addAction(wq::icons::get(QStringLiteral("exit")), QString(), this, &QWidget::close), Text::MainExit);
    exit_action->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Q));
    addAction(exit_action);

    QMenu* settings_menu = wq::gui::localized(menu_bar->addMenu(QString()), Text::MainSettings, &QMenu::setTitle);

    QMenu* visual_menu =
        wq::gui::localized(settings_menu->addMenu(QString()), Text::PreferencesVisualMode, &QMenu::setTitle);
    visual_group_ = new QActionGroup(visual_menu);
    visual_group_->setExclusive(true);
    const auto add_visual = [this, visual_menu](Text label, wq::gui::VisualMode mode) {
        auto* action = wq::gui::localized(visual_menu->addAction(QString()), label);
        action->setCheckable(true);
        action->setData(static_cast<int>(mode));
        visual_group_->addAction(action);
        connect(action, &QAction::triggered, this, [this, mode] { set_visual_mode(mode); });
    };
    add_visual(Text::TransportVisualWave, wq::gui::VisualMode::Wave);
    add_visual(Text::TransportVisualSpectrum, wq::gui::VisualMode::Spectrum);
    add_visual(Text::TransportVisualEnvelope, wq::gui::VisualMode::Envelope);
    sync_visual_menu(wq::gui::visual_mode());

    QMenu* theme_menu = wq::gui::localized(settings_menu->addMenu(QString()), Text::MainTheme, &QMenu::setTitle);
    auto* theme_group = new QActionGroup(theme_menu);
    theme_group->setExclusive(true);
    const auto add_theme = [theme_menu, theme_group](Text label, const QString& value) {
        auto* action = wq::gui::localized(theme_menu->addAction(QString()), label);
        action->setCheckable(true);
        action->setChecked(wq::gui::theme() == value);
        theme_group->addAction(action);
        connect(action, &QAction::triggered, theme_menu, [value] { wq::gui::set_theme(value); });
    };
    add_theme(Text::MainSystem, QString());
    add_theme(Text::MainDark, QStringLiteral("dark"));
    add_theme(Text::MainLight, QStringLiteral("light"));

    QMenu* accent_menu =
        wq::gui::localized(settings_menu->addMenu(QString()), Text::PreferencesAccent, &QMenu::setTitle);
    auto* accent_group = new QActionGroup(accent_menu);
    accent_group->setExclusive(true);
    const auto add_accent = [accent_menu, accent_group](Text label, const QString& value) {
        auto* action = wq::gui::localized(accent_menu->addAction(QString()), label);
        action->setCheckable(true);
        action->setChecked(wq::gui::accent() == value);
        accent_group->addAction(action);
        connect(action, &QAction::triggered, accent_menu, [value] { wq::gui::set_accent(value); });
    };
    add_accent(Text::MainSystem, QString());
    add_accent(Text::PreferencesAccentIris, QStringLiteral("iris"));
    add_accent(Text::PreferencesAccentMint, QStringLiteral("mint"));
    add_accent(Text::PreferencesAccentCoral, QStringLiteral("coral"));
    add_accent(Text::PreferencesAccentBlue, QStringLiteral("blue"));

    QMenu* language_menu = wq::gui::localized(settings_menu->addMenu(QString()), Text::MainLanguage, &QMenu::setTitle);
    auto* language_group = new QActionGroup(language_menu);
    language_group->setExclusive(true);
    const auto add_language = [language_menu, language_group](const QString& label, const QString& code,
                                                              bool localize_system) {
        QAction* action = localize_system ? wq::gui::localized(language_menu->addAction(QString()), Text::MainSystem)
                                          : language_menu->addAction(label);
        action->setCheckable(true);
        action->setChecked(wq::gui::language() == code);
        language_group->addAction(action);
        connect(action, &QAction::triggered, language_menu, [code] { wq::gui::set_language(code); });
    };
    add_language(QString(), QString(), true);
    for (const auto lang : wq::i18n::kLanguages) {
        add_language(wq::gui::qs(wq::i18n::native_name(lang)), wq::gui::qs(wq::i18n::code(lang)), false);
    }

    settings_menu->addSeparator();
#ifdef _WIN32
    auto* assoc_action =
        wq::gui::localized(settings_menu->addAction(QIcon(QStringLiteral(":/player/WaveQuenchPlayer.ico")), QString(),
                                                    this, [this] { show_file_associations_dialog(this); }),
                           Text::PlayerFileAssociations);
    Q_UNUSED(assoc_action);
#endif
    playlist_action_ = wq::gui::localized(settings_menu->addAction(QString()), Text::PlayerPlaylist);
    playlist_action_->setCheckable(true);
    playlist_action_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_L));
    connect(playlist_action_, &QAction::toggled, this, [this](bool checked) {
        if (!restoring_playlist_) {
            set_playlist_visible(checked, true);
        }
    });
    addAction(playlist_action_);

    return menu_bar;
}

QWidget* PlayerWindow::create_central() {
    auto* central = new QWidget(this);
    auto* root = new QVBoxLayout(central);
    root->setContentsMargins(12, 8, 10, 10);
    root->setSpacing(8);

    title_ = new wq::gui::ElidedLabel(central);
    title_->setFont(wq::gui::scaled_font(font(), 1.0, true));
    title_->set_full_text(tx(Text::PlayerNoFile));

    time_ = new QLabel(central);
    time_->setObjectName(QStringLiteral("muted"));
    time_->setFont(wq::gui::mono_font());
    time_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

    subtitle_ = new wq::gui::ElidedLabel(central);
    subtitle_->setObjectName(QStringLiteral("muted"));
    subtitle_->setFont(wq::gui::scaled_font(font(), 0.9));

    wave_ = new wq::gui::Waveform(central);
    wave_->setMinimumHeight(64);
    wave_->set_mode(wq::gui::visual_mode());
    connect(wave_, &wq::gui::Waveform::mode_changed, this, [this](wq::gui::VisualMode mode) {
        wq::gui::set_visual_mode(mode);
        sync_visual_menu(mode);
    });
    connect(wave_, &wq::gui::Waveform::seek, this, [this](double fraction) {
        const double total = playback_.duration();
        if (total > 0.0) {
            playback_.seek(fraction * total);
        }
    });

    const auto make_tool = [this, central](const QString& icon, Text tip, int icon_size, int button_size) {
        auto* button = new QToolButton(central);
        button->setIcon(wq::icons::get(icon));
        button->setIconSize(QSize(icon_size, icon_size));
        button->setFocusPolicy(Qt::NoFocus);
        wq::gui::make_round(button, QStringLiteral("roundButton"), button_size);
        wq::gui::localized(button, tip, &QWidget::setToolTip);
        return button;
    };

    open_ = make_tool(QStringLiteral("open"), Text::PlayerOpenFiles, 16, kRoundSize);
    prev_ = make_tool(QStringLiteral("chevron-left"), Text::PlayerPrevious, 16, kRoundSize);
    stop_ = make_tool(QStringLiteral("stop"), Text::TransportStop, 16, kRoundSize);
    next_ = make_tool(QStringLiteral("chevron-right"), Text::PlayerNext, 16, kRoundSize);
    repeat_ = make_tool(QStringLiteral("redo"), Text::PlayerRepeat, 15, kRoundSize);
    repeat_->setCheckable(true);
    repeat_->setChecked(playback_.repeat());
    mute_ = make_tool(QStringLiteral("volume"), Text::TransportMute, 16, kRoundSize);
    mute_->setCheckable(true);
    playlist_button_ = make_tool(QStringLiteral("sequence"), Text::PlayerPlaylist, 16, kRoundSize);
    playlist_button_->setCheckable(true);

    play_ = new QToolButton(central);
    play_->setIcon(wq::icons::get(QStringLiteral("play"), play_icon_color()));
    play_->setIconSize(QSize(20, 20));
    play_->setFocusPolicy(Qt::NoFocus);
    wq::gui::make_round(play_, QStringLiteral("playButton"), kPlaySize);

    connect(open_, &QToolButton::clicked, this, &PlayerWindow::open_files_dialog);
    connect(prev_, &QToolButton::clicked, this, &PlayerWindow::play_previous);
    connect(stop_, &QToolButton::clicked, &playback_, &AudioPlayback::stop);
    connect(play_, &QToolButton::clicked, &playback_, &AudioPlayback::toggle_play_pause);
    connect(next_, &QToolButton::clicked, this, &PlayerWindow::play_next);
    connect(repeat_, &QToolButton::toggled, &playback_, &AudioPlayback::set_repeat);
    connect(mute_, &QToolButton::clicked, &playback_, &AudioPlayback::toggle_mute);
    connect(playlist_button_, &QToolButton::toggled, this, [this](bool checked) {
        if (!restoring_playlist_) {
            set_playlist_visible(checked, true);
        }
    });

    auto* heading = new QHBoxLayout;
    heading->setSpacing(8);
    heading->addWidget(title_, 1);
    heading->addWidget(time_);

    auto* controls_row = new QHBoxLayout;
    controls_row->setSpacing(6);
    controls_row->addWidget(open_);
    controls_row->addStretch(1);
    controls_row->addWidget(prev_);
    controls_row->addWidget(stop_);
    controls_row->addWidget(play_);
    controls_row->addWidget(next_);
    controls_row->addStretch(1);
    controls_row->addWidget(repeat_);
    controls_row->addWidget(mute_);
    controls_row->addWidget(playlist_button_);

    auto* left = new QVBoxLayout;
    left->setSpacing(5);
    left->addLayout(heading);
    left->addWidget(subtitle_);
    left->addWidget(wave_, 1);
    left->addSpacing(2);
    left->addLayout(controls_row);

    auto* player_row = new QHBoxLayout;
    player_row->setSpacing(10);
    player_row->addLayout(left, 1);
    player_row->addWidget(create_volume_panel());

    playlist_ = new QListWidget(central);
    playlist_->setFont(wq::gui::scaled_font(font(), 0.9));
    playlist_->setMinimumHeight(90);
    playlist_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    playlist_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    playlist_->setTextElideMode(Qt::ElideMiddle);
    playlist_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(playlist_, &QListWidget::itemActivated, this, [this](QListWidgetItem* item) {
        if (item) {
            play_index(playlist_->row(item));
        }
    });
    connect(playlist_, &QListWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        if (!playlist_->itemAt(pos)) {
            return;
        }
        QMenu menu(playlist_);
        auto* remove_action = wq::gui::localized(menu.addAction(wq::icons::get(QStringLiteral("delete")), QString()),
                                                 Text::PlayerRemoveFromList);
        connect(remove_action, &QAction::triggered, this, &PlayerWindow::remove_selected_track);
        menu.exec(playlist_->viewport()->mapToGlobal(pos));
    });

    auto* remove_shortcut =
        new QShortcut(QKeySequence(Qt::Key_Delete), playlist_, nullptr, nullptr, Qt::WidgetWithChildrenShortcut);
    connect(remove_shortcut, &QShortcut::activated, this, &PlayerWindow::remove_selected_track);

    playlist_block_ = wq::gui::list_block(playlist_, central);
    playlist_block_->setVisible(false);

    root->addLayout(player_row, 0);
    root->addWidget(playlist_block_, 1);
    return central;
}

QWidget* PlayerWindow::create_volume_panel() {
    auto* column = new QWidget(this);
    meter_ = new wq::gui::LevelMeter(column);
    volume_ = new QSlider(Qt::Vertical, column);
    volume_->setRange(0, 100);
    volume_->setPageStep(10);
    volume_->setFocusPolicy(Qt::NoFocus);

    auto* slider_box = new QVBoxLayout;
    slider_box->setContentsMargins(0, wq::gui::LevelMeter::kInset, 0, wq::gui::LevelMeter::kInset);
    slider_box->addWidget(volume_);

    auto* layout = new QHBoxLayout(column);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);
    layout->addWidget(meter_);
    layout->addLayout(slider_box);

    connect(volume_, &QSlider::valueChanged, &playback_, &AudioPlayback::set_volume);
    return column;
}

void PlayerWindow::create_shortcuts() {
    const auto shortcut = [this](const QKeySequence& seq, auto handler) {
        auto* sc = new QShortcut(seq, this, nullptr, nullptr, Qt::WindowShortcut);
        connect(sc, &QShortcut::activated, this, handler);
    };

    shortcut(QKeySequence(Qt::Key_Space), [this] { playback_.toggle_play_pause(); });
    shortcut(QKeySequence(Qt::Key_S), [this] { playback_.stop(); });
    shortcut(QKeySequence(Qt::Key_Left), [this] {
        const double total = playback_.duration();
        const double step = total >= 15.0 ? 5.0 : std::max(1.0, total * 0.1);
        seek_relative(-step);
    });
    shortcut(QKeySequence(Qt::Key_Right), [this] {
        const double total = playback_.duration();
        const double step = total >= 15.0 ? 5.0 : std::max(1.0, total * 0.1);
        seek_relative(step);
    });
    shortcut(QKeySequence(Qt::SHIFT | Qt::Key_Left), [this] { seek_relative(-1.0); });
    shortcut(QKeySequence(Qt::SHIFT | Qt::Key_Right), [this] { seek_relative(1.0); });
    shortcut(QKeySequence(Qt::CTRL | Qt::Key_Up), [this] { adjust_volume(5); });
    shortcut(QKeySequence(Qt::Key_Plus), [this] { adjust_volume(5); });
    shortcut(QKeySequence(Qt::Key_Equal), [this] { adjust_volume(5); });
    shortcut(QKeySequence(Qt::CTRL | Qt::Key_Down), [this] { adjust_volume(-5); });
    shortcut(QKeySequence(Qt::Key_Minus), [this] { adjust_volume(-5); });
    shortcut(QKeySequence(Qt::Key_M), [this] { playback_.toggle_mute(); });
    shortcut(QKeySequence(Qt::Key_R), [this] { repeat_->toggle(); });
    shortcut(QKeySequence(Qt::Key_PageUp), [this] { play_previous(); });
    shortcut(QKeySequence(Qt::ALT | Qt::Key_Left), [this] { play_previous(); });
    shortcut(QKeySequence(Qt::Key_BracketLeft), [this] { play_previous(); });
    shortcut(QKeySequence(Qt::Key_PageDown), [this] { play_next(); });
    shortcut(QKeySequence(Qt::ALT | Qt::Key_Right), [this] { play_next(); });
    shortcut(QKeySequence(Qt::Key_BracketRight), [this] { play_next(); });
    shortcut(QKeySequence(Qt::Key_V), [this] { cycle_visual_mode(); });
}

void PlayerWindow::open_files_dialog() {
    const QStringList files = QFileDialog::getOpenFileNames(this, tx(Text::PlayerOpenFiles),
                                                            wq::gui::last_folder(kFolderKey), audio_file_filter());
    if (!files.isEmpty()) {
        wq::gui::remember_folder(kFolderKey, files.front());
        open_paths(files);
    }
}

void PlayerWindow::open_folder_dialog() {
    const QString folder =
        QFileDialog::getExistingDirectory(this, tx(Text::PlayerOpenFolder), wq::gui::last_folder(kFolderKey));
    if (!folder.isEmpty()) {
        wq::gui::remember_folder(kFolderKey, folder);
        open_paths({folder});
    }
}

void PlayerWindow::open_paths(const QStringList& paths, bool append) {
    if (paths.isEmpty()) {
        return;
    }

    QStringList accepted;
    bool rejected_bank = false;
    for (const QString& raw : paths) {
        const QFileInfo info(raw);
        if (!info.exists()) {
            continue;
        }
        if (info.isDir()) {
            accepted << collect_folder_audio(info.absoluteFilePath());
        } else if (is_bank_or_package(info.fileName())) {
            rejected_bank = true;
        } else {
            accepted << QDir::cleanPath(info.absoluteFilePath());
        }
    }

    if (accepted.isEmpty()) {
        if (rejected_bank) {
            show_error_subtitle(tx(Text::PlayerUnsupportedBank));
        } else {
            show_error_subtitle(tx(Text::PlayerNoSupportedFiles));
        }
        return;
    }

    if (!append) {
        external_burst_timer_.restart();
    }
    add_tracks(accepted, !append);
}

void PlayerWindow::activate_from_external(const QStringList& paths) {
    bring_to_front();
    if (!paths.isEmpty()) {
        const bool append = external_burst_timer_.isValid() && external_burst_timer_.elapsed() < 350;
        external_burst_timer_.restart();
        open_paths(paths, append);
    }
}

void PlayerWindow::bring_to_front() {
    if (isMinimized()) {
        showNormal();
    }
    show();
    raise();
    activateWindow();
}

void PlayerWindow::add_tracks(const QStringList& files, bool replace_existing) {
    if (replace_existing) {
        tracks_.clear();
        playlist_->clear();
        current_index_ = -1;
    }
    const int start_index = static_cast<int>(tracks_.size());
    for (const QString& path : files) {
        tracks_ << path;
        const QFileInfo info(path);
        auto* item = new QListWidgetItem(format_icon_for_path(path), info.fileName(), playlist_);
        item->setToolTip(QDir::toNativeSeparators(path));
    }

    if (tracks_.size() > 1 && !playlist_block_->isVisible()) {
        set_playlist_visible(true, true);
    } else if (tracks_.size() <= 1 && playlist_block_->isVisible()) {
        set_playlist_visible(false, true);
    }

    update_playlist_controls();
    if (replace_existing || (!playback_.active() && !playback_.has_track())) {
        play_index(start_index);
    }
}

void PlayerWindow::play_index(int index) {
    if (index < 0 || index >= tracks_.size()) {
        return;
    }
    current_index_ = index;
    error_active_ = false;
    error_text_.clear();
    playlist_->setCurrentRow(index);

    const QString& path = tracks_[index];
    title_->set_full_text(QFileInfo(path).fileName());
    title_->setToolTip(QDir::toNativeSeparators(path));
    wave_->set_data({});
    update_playlist_controls();
    update_window_caption();
    playback_.load_file(path, true);
    update_subtitle();
    update_state();
}

void PlayerWindow::play_previous() {
    if (current_index_ > 0) {
        play_index(current_index_ - 1);
    }
}

void PlayerWindow::play_next() {
    if (current_index_ >= 0 && current_index_ + 1 < tracks_.size()) {
        play_index(current_index_ + 1);
    }
}

void PlayerWindow::remove_selected_track() {
    const int row = playlist_->currentRow();
    if (row < 0 || row >= tracks_.size()) {
        return;
    }
    const bool was_current = row == current_index_;
    delete playlist_->takeItem(row);
    tracks_.removeAt(row);

    if (tracks_.isEmpty()) {
        current_index_ = -1;
        playback_.unload();
        wave_->set_data({});
        title_->set_full_text(tx(Text::PlayerNoFile));
        error_active_ = false;
        error_text_.clear();
        set_playlist_visible(false, true);
        update_subtitle();
        update_window_caption();
    } else if (was_current) {
        const int next_row = std::min(row, static_cast<int>(tracks_.size()) - 1);
        play_index(next_row);
    } else if (row < current_index_) {
        --current_index_;
    }

    update_playlist_controls();
    update_state();
}

void PlayerWindow::clear_playlist() {
    tracks_.clear();
    playlist_->clear();
    current_index_ = -1;
    error_active_ = false;
    error_text_.clear();
    playback_.unload();
    wave_->set_data({});
    title_->set_full_text(tx(Text::PlayerNoFile));
    set_playlist_visible(false, true);
    update_subtitle();
    update_playlist_controls();
    update_window_caption();
    update_state();
}

void PlayerWindow::set_playlist_visible(bool visible, bool adjust_height) {
    if (playlist_block_->isVisible() == visible) {
        restoring_playlist_ = true;
        playlist_button_->setChecked(visible);
        playlist_action_->setChecked(visible);
        restoring_playlist_ = false;
        return;
    }
    if (adjust_height && !isMaximized()) {
        if (visible) {
            compact_height_ = std::max(kMinHeight, height());
        } else {
            expanded_height_ = std::max(compact_height_ + kPlaylistExtraHeight, height());
        }
    }
    playlist_block_->setVisible(visible);
    restoring_playlist_ = true;
    playlist_button_->setChecked(visible);
    playlist_action_->setChecked(visible);
    restoring_playlist_ = false;

    if (adjust_height && !isMaximized()) {
        setMinimumHeight(visible ? kMinHeight + 110 : kMinHeight);
        resize(width(), visible ? expanded_height_ : compact_height_);
    } else {
        setMinimumHeight(visible ? kMinHeight + 110 : kMinHeight);
    }
}

void PlayerWindow::seek_relative(double seconds) {
    if (!playback_.has_track()) {
        return;
    }
    playback_.seek(playback_.position() + seconds);
}

void PlayerWindow::adjust_volume(int delta) {
    playback_.set_volume(playback_.volume() + delta);
}

void PlayerWindow::cycle_visual_mode() {
    const auto current = wave_->mode();
    const auto next = current == wq::gui::VisualMode::Wave       ? wq::gui::VisualMode::Spectrum
                      : current == wq::gui::VisualMode::Spectrum ? wq::gui::VisualMode::Envelope
                                                                 : wq::gui::VisualMode::Wave;
    set_visual_mode(next);
}

void PlayerWindow::set_visual_mode(wq::gui::VisualMode mode) {
    wq::gui::set_visual_mode(mode);
    wave_->set_mode(mode);
    sync_visual_menu(mode);
}

void PlayerWindow::sync_visual_menu(wq::gui::VisualMode mode) {
    if (!visual_group_) {
        return;
    }
    for (auto* action : visual_group_->actions()) {
        if (action->data().toInt() == static_cast<int>(mode)) {
            action->setChecked(true);
            break;
        }
    }
}

void PlayerWindow::update_state() {
    const bool has = playback_.has_track();
    const bool playing = playback_.playing();
    play_->setEnabled(has && !playback_.loading());
    play_->setIcon(wq::icons::get(playing ? QStringLiteral("pause") : QStringLiteral("play"), play_icon_color()));
    play_->setIconSize(playing ? QSize(16, 16) : QSize(20, 20));
    play_->setToolTip(tx(playing ? Text::TransportPause : Text::PlayerPlayPause));
    stop_->setEnabled(playback_.active());
    wave_->set_playable(has);
    if (!has && !playback_.loading()) {
        title_->set_full_text(tx(Text::PlayerNoFile));
    }
    update_position(playback_.position());
}

void PlayerWindow::update_position(double seconds) {
    const bool has = playback_.has_track();
    const double total = has ? playback_.duration() : 0.0;
    wave_->set_progress(total > 0.0 ? seconds / total : 0.0);
    time_->setText(has ? QStringLiteral("%1 / %2").arg(wq::gui::time_text(seconds), wq::gui::time_text(total))
                       : QString());
}

void PlayerWindow::update_levels() {
    const auto peaks = playback_.take_peaks();
    meter_->push(peaks.left, peaks.right);
    if (wave_->mode() == wq::gui::VisualMode::Spectrum) {
        if (playback_.playing()) {
            if (const auto spectrum = playback_.take_spectrum()) {
                wave_->push_live_spectrum(*spectrum);
            }
        } else {
            wave_->decay_live_spectrum();
        }
    }
}

void PlayerWindow::update_volume_ui(int percent) {
    const QSignalBlocker block(volume_);
    volume_->setValue(percent);
    const QString tip = QStringLiteral("%1: %2%").arg(tx(Text::TransportVolume)).arg(percent);
    volume_->setToolTip(tip);
    mute_->setChecked(percent == 0);
    mute_->setIcon(wq::icons::get(percent == 0 ? QStringLiteral("volume-off") : QStringLiteral("volume")));
}

void PlayerWindow::update_subtitle() {
    if (error_active_) {
        subtitle_->setStyleSheet(QStringLiteral("color: %1;").arg(wq::gui::colors::error().name()));
        subtitle_->set_full_text(error_text_);
        return;
    }
    subtitle_->setStyleSheet(QString());
    if (playback_.loading()) {
        subtitle_->set_full_text(tx(Text::PlayerLoading));
    } else if (playback_.has_track()) {
        subtitle_->set_full_text(format_info_text(playback_.format()));
    } else {
        subtitle_->set_full_text(tx(Text::PlayerDropHint));
    }
}

void PlayerWindow::show_error_subtitle(const QString& text) {
    error_active_ = true;
    error_text_ = text;
    update_subtitle();
}

void PlayerWindow::update_playlist_controls() {
    const bool has_items = !tracks_.isEmpty();
    clear_action_->setEnabled(has_items);
    prev_->setEnabled(current_index_ > 0);
    next_->setEnabled(current_index_ >= 0 && current_index_ + 1 < tracks_.size());
}

void PlayerWindow::update_window_caption() {
    if (current_index_ >= 0 && current_index_ < tracks_.size()) {
        setWindowTitle(QFileInfo(tracks_[current_index_]).fileName());
    } else {
        setWindowTitle(QString());
    }
}

QColor PlayerWindow::play_icon_color() const {
    return palette().color(QPalette::Accent).lightnessF() > 0.6 ? QColor(0x25, 0x25, 0x25) : QColor(Qt::white);
}

void PlayerWindow::save_geometry() {
    if (isMaximized() || !isVisible()) {
        return;
    }
    wq::gui::settings().setValue(kGeometryKey, saveGeometry());
    wq::gui::settings().sync();
}

void PlayerWindow::changeEvent(QEvent* event) {
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange) {
        update_state();
        if (error_active_) {
            update_subtitle();
        }
    }
}

void PlayerWindow::closeEvent(QCloseEvent* event) {
    save_geometry();
    QMainWindow::closeEvent(event);
}

void PlayerWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
    }
}

void PlayerWindow::dropEvent(QDropEvent* event) {
    QStringList paths;
    for (const QUrl& url : event->mimeData()->urls()) {
        if (url.isLocalFile()) {
            paths << url.toLocalFile();
        }
    }
    if (!paths.isEmpty()) {
        open_paths(paths);
        event->acceptProposedAction();
    }
}

}  // namespace wq::player
