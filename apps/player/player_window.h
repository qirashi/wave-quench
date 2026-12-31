#pragma once

#include "audio_playback.h"

#include <QElapsedTimer>
#include <QMainWindow>
#include <QStringList>

class QAction;
class QActionGroup;
class QCloseEvent;
class QDragEnterEvent;
class QDropEvent;
class QEvent;
class QFrame;
class QLabel;
class QListWidget;
class QMenu;
class QMenuBar;
class QSlider;
class QTimer;
class QToolButton;

namespace wq::gui {
class ElidedLabel;
class LevelMeter;
class Waveform;
enum class VisualMode : int;
}  // namespace wq::gui

namespace wq::player {

class PlayerWindow final : public QMainWindow {
    Q_OBJECT

public:
    explicit PlayerWindow(QWidget* parent = nullptr);

    void open_paths(const QStringList& paths, bool append = false);
    void activate_from_external(const QStringList& paths);

protected:
    void changeEvent(QEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    QMenuBar* create_menus();
    QWidget* create_central();
    QWidget* create_volume_panel();
    void create_shortcuts();

    void open_files_dialog();
    void open_folder_dialog();
    void add_tracks(const QStringList& files, bool replace_existing);
    void play_index(int index);
    void play_previous();
    void play_next();
    void remove_selected_track();
    void clear_playlist();
    void set_playlist_visible(bool visible, bool adjust_height);
    void bring_to_front();
    void seek_relative(double seconds);
    void adjust_volume(int delta);
    void cycle_visual_mode();
    void set_visual_mode(wq::gui::VisualMode mode);
    void sync_visual_menu(wq::gui::VisualMode mode);

    void update_state();
    void update_position(double seconds);
    void update_levels();
    void update_volume_ui(int percent);
    void update_subtitle();
    void update_playlist_controls();
    void update_window_caption();
    QColor play_icon_color() const;
    void show_error_subtitle(const QString& text);
    void save_geometry();

    AudioPlayback playback_;

    QStringList tracks_;
    int current_index_ = -1;
    QString error_text_;
    bool error_active_ = false;
    bool restoring_playlist_ = false;
    int compact_height_ = 235;
    int expanded_height_ = 385;
    QElapsedTimer external_burst_timer_;

    wq::gui::ElidedLabel* title_ = nullptr;
    wq::gui::ElidedLabel* subtitle_ = nullptr;
    QLabel* time_ = nullptr;
    wq::gui::Waveform* wave_ = nullptr;
    wq::gui::LevelMeter* meter_ = nullptr;
    QSlider* volume_ = nullptr;
    QToolButton* open_ = nullptr;
    QToolButton* prev_ = nullptr;
    QToolButton* stop_ = nullptr;
    QToolButton* play_ = nullptr;
    QToolButton* next_ = nullptr;
    QToolButton* repeat_ = nullptr;
    QToolButton* mute_ = nullptr;
    QToolButton* playlist_button_ = nullptr;
    QListWidget* playlist_ = nullptr;
    QFrame* playlist_block_ = nullptr;

    QAction* clear_action_ = nullptr;
    QAction* playlist_action_ = nullptr;
    QActionGroup* visual_group_ = nullptr;
    QTimer* meter_timer_ = nullptr;
};

}  // namespace wq::player
