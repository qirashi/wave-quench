/* Copyright (c) 2026 Qirashi
 *
 * This software is provided 'as-is', without any express or implied
 * warranty. In no event will the authors be held liable for any damages
 * arising from the use of this software.
 *
 * Permission is granted to anyone to use this software for any purpose,
 * including commercial applications, and to alter it and redistribute it
 * freely, subject to the following restrictions:
 *
 * 1. The origin of this software must not be misrepresented; you must not
 *    claim that you wrote the original software. If you use this software
 *    in a product, an acknowledgment in the product documentation would
 *    be appreciated but is not required.
 *
 * 2. Altered source versions must be plainly marked as such, and must not
 *    be misrepresented as being the original software.
 *
 * 3. This notice may not be removed or altered from any source
 *    distribution.
 */

#include "title_bar.h"

#if defined(_WIN32) || defined(__linux__)
#ifdef _WIN32
#include <QtGui/qpa/qplatformwindow_p.h>
#include <windows.h>
#include <windowsx.h>
#include <QAbstractNativeEventFilter>
#else
#include "gui_text.h"

#include <QElapsedTimer>
#include <QMouseEvent>

#include <array>
#include <optional>
#endif

#include <QApplication>
#include <QDialog>
#include <QEvent>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayout>
#include <QMainWindow>
#include <QMenuBar>
#include <QMessageBox>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWindow>

#include <algorithm>

namespace wq::gui {
namespace {
constexpr int kBarHeight = 30;
const auto kTitleBarName = QStringLiteral("titleBar");
constexpr int kButtonWidth = 46;
constexpr int kIconSize = 24;
constexpr int kCaptionHeight = 22;
constexpr int kCaptionGap = 16;
constexpr int kDialogCaptionGap = 8;
constexpr int kMaxCaptionMinimumWidth = 280;
const char* const kTitleLeadProperty = "titleLead";

#ifdef _WIN32
// Segoe Fluent Icons / Segoe MDL2 Assets glyphs.
constexpr char16_t kMinimizeGlyph = 0xE921;
constexpr char16_t kMaximizeGlyph = 0xE922;
constexpr char16_t kRestoreGlyph = 0xE923;
constexpr char16_t kCloseGlyph = 0xE8BB;
#else
constexpr char16_t kMinimizeGlyph = u'\u2212';
constexpr char16_t kMaximizeGlyph = u'\u25a1';
constexpr char16_t kRestoreGlyph = u'\u2750';
constexpr char16_t kCloseGlyph = u'\u00d7';
constexpr int kResizeBorder = 5;
constexpr int kResizeCorner = 12;

bool supports_client_title_bar() {
    const auto platform = QGuiApplication::platformName();
    return platform == QLatin1StringView("xcb") || platform.startsWith(QLatin1StringView("wayland"));
}

bool is_fixed_size(const QWidget* window) {
    if (window->windowFlags().testFlag(Qt::MSWindowsFixedSizeDialogHint)) {
        return true;
    }
    if (const auto* layout = window->layout(); layout && layout->sizeConstraint() == QLayout::SetFixedSize) {
        return true;
    }
    return window->minimumWidth() >= window->maximumWidth() && window->minimumHeight() >= window->maximumHeight();
}

class ResizeHandle final : public QWidget {
public:
    ResizeHandle(QWidget* window, Qt::Edges edges, Qt::CursorShape cursor) : QWidget(window), edges_(edges) {
        setCursor(cursor);
    }

protected:
    void mousePressEvent(QMouseEvent* event) override {
        auto* handle = window()->windowHandle();
        if (event->button() == Qt::LeftButton && handle && handle->startSystemResize(edges_)) {
            event->accept();
            return;
        }
        QWidget::mousePressEvent(event);
    }

private:
    Qt::Edges edges_;
};
#endif

// Half-transparent gray reads on both themes. The colors of the caption come
// from the application style sheet (Style.cpp): the one of a widget would win
// over it whatever the selector.
const auto kStyleSheet = QStringLiteral(
    "#titleBarCaption { border-radius: 4px; padding: 0px 7px; }\n"
    "#titleBarButton, #titleBarCloseButton { font-size: 10px; border: none; border-radius: 0px;"
    " background: transparent; }\n"
    "#titleBarButton:hover { background: rgba(128, 128, 128, 50); }\n"
    "#titleBarButton:pressed { background: rgba(128, 128, 128, 80); }\n"
    "#titleBarCloseButton:hover { background: #c42b1c; color: white; }\n"
    "#titleBarCloseButton:pressed { background: #b22a1b; color: white; }\n"
    "#titleBarMenu { background: transparent; spacing: 0px; }\n"
    "#titleBarMenu::item { padding: 4px 9px; border-radius: 4px; background: transparent; }\n"
    "#titleBarMenu::item:selected { background: rgba(128, 128, 128, 50); }\n"
    "#titleBarMenu::item:pressed { background: rgba(128, 128, 128, 80); }\n");

#ifdef _WIN32
class TitleBar : public QObject, public QAbstractNativeEventFilter {
#else
class TitleBar : public QObject {
#endif
public:
    TitleBar(QWidget* window, QMenuBar* menu_bar)
        : QObject(window), window_(window), menu_bar_(menu_bar), is_dialog_(qobject_cast<QDialog*>(window) != nullptr) {
        // A main window has its bar in place of the menu bar, a dialog in its layout.
        auto* main_window = qobject_cast<QMainWindow*>(window);

        bar_ = new QWidget(window);
        bar_->setObjectName(kTitleBarName);
        bar_->setFixedHeight(kBarHeight);
        bar_->setAutoFillBackground(true);
        bar_->setBackgroundRole(QPalette::Window);
#ifdef _WIN32
        bar_->setStyleSheet(kStyleSheet);
#else
        bar_->setStyleSheet(kStyleSheet + QStringLiteral("#titleBarButton, #titleBarCloseButton {"
                                                         " font-size: 14px; color: palette(window-text); }"));
#endif

        auto* layout = new QHBoxLayout(bar_);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);

        icon_ = new QLabel(bar_);
        icon_->setContentsMargins(8, 0, 6, 0);
        update_icon();
        layout->addWidget(icon_);
        // Only as wide as its menus, so the rest of the bar still drags the window.
        if (menu_bar_ != nullptr) {
            menu_bar_->setParent(bar_);
            menu_bar_->setObjectName(QStringLiteral("titleBarMenu"));
            menu_bar_->setNativeMenuBar(false);
            menu_bar_->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
            layout->addWidget(menu_bar_, 0, Qt::AlignVCenter);
        }
        layout->addStretch();

        buttons_ = new QWidget(bar_);
        auto* buttons_layout = new QHBoxLayout(buttons_);
        buttons_layout->setContentsMargins(0, 0, 0, 0);
        buttons_layout->setSpacing(0);
#ifdef __linux__
        // Keep the controls Qt's Linux decorations show on both windows and dialogs.
        const bool show_min_max = true;
#else
        const bool show_min_max = main_window != nullptr;
#endif
        if (show_min_max) {
            minimize_ = create_button(kMinimizeGlyph, "titleBarButton");
            maximize_ = create_button(kMaximizeGlyph, "titleBarButton");
            buttons_layout->addWidget(minimize_);
            buttons_layout->addWidget(maximize_);
            connect(minimize_, &QToolButton::clicked, window, &QWidget::showMinimized);
            connect(maximize_, &QToolButton::clicked, window, [this] { toggle_maximized(); });
#ifdef __linux__
            localized(minimize_, Text::WindowMinimize, &QWidget::setAccessibleName);
            bind_ui_text(this, [this] { update_maximize_button(); });
#endif
        }
        QToolButton* close = create_button(kCloseGlyph, "titleBarCloseButton");
        buttons_layout->addWidget(close);
        layout->addWidget(buttons_);

        connect(close, &QToolButton::clicked, window, &QWidget::close);
#ifdef __linux__
        localized(close, Text::CommonClose, &QWidget::setAccessibleName);
#endif

        // Not in the layout: it's centered over the whole bar (see place_caption).
        caption_ = new QLabel(bar_);
        caption_->setObjectName(QStringLiteral("titleBarCaption"));
        caption_->setTextFormat(Qt::RichText);
        update_caption();

        if (main_window != nullptr) {
            main_window->setMenuWidget(bar_);
        }

#ifdef _WIN32
        // The native window of a main window is created right away, so that it has
        // lost its caption before the saved geometry is restored. A dialog's comes as
        // it's shown (WinIdChange): asked for beforehand with winId(), it would make Qt
        // turn every child of the dialog's parent native, the title bar of the main
        // window among them, which then took the presses that drag the main window.
        if (main_window != nullptr) {
            main_window->winId();
        }
        if (window_->internalWinId() != 0) {
            bind_native_window();
        }
        qApp->installNativeEventFilter(this);
#else
        caption_->setAttribute(Qt::WA_TransparentForMouseEvents);
        icon_->setAttribute(Qt::WA_TransparentForMouseEvents);
        resize_handles_ = {
            new ResizeHandle(window_, Qt::TopEdge, Qt::SizeVerCursor),
            new ResizeHandle(window_, Qt::BottomEdge, Qt::SizeVerCursor),
            new ResizeHandle(window_, Qt::LeftEdge, Qt::SizeHorCursor),
            new ResizeHandle(window_, Qt::RightEdge, Qt::SizeHorCursor),
            new ResizeHandle(window_, Qt::TopEdge | Qt::LeftEdge, Qt::SizeFDiagCursor),
            new ResizeHandle(window_, Qt::TopEdge | Qt::RightEdge, Qt::SizeBDiagCursor),
            new ResizeHandle(window_, Qt::BottomEdge | Qt::LeftEdge, Qt::SizeBDiagCursor),
            new ResizeHandle(window_, Qt::BottomEdge | Qt::RightEdge, Qt::SizeFDiagCursor),
        };
        update_resize_border();
#endif

        bar_->installEventFilter(this);
        if (menu_bar_) {
            menu_bar_->installEventFilter(this);
        }
        buttons_->installEventFilter(this);
        window->installEventFilter(this);
    }

#ifdef _WIN32
    ~TitleBar() override {
        if (qApp) {
            qApp->removeNativeEventFilter(this);
        }
    }
#endif

    QWidget* bar() const { return bar_; }

protected:
    bool eventFilter(QObject* object, QEvent* event) override {
        const QEvent::Type type = event->type();
        if (object == window_) {
            switch (type) {
#ifdef _WIN32
                case QEvent::WinIdChange:
                    if (window_->internalWinId() != 0) {
                        bind_native_window();
                    } else {
                        hwnd_ = nullptr;
                    }
                    break;
#endif
                case QEvent::WindowIconChange:
                case QEvent::ApplicationWindowIconChange: update_icon(); break;
                case QEvent::WindowTitleChange: update_caption(); break;
                case QEvent::WindowStateChange:
                    if (maximize_ != nullptr) {
                        update_maximize_button();
                    }
                    [[fallthrough]];
                case QEvent::Resize:
                case QEvent::Show:
#ifdef _WIN32
                    update_hidden_top();
#else
                    update_resize_border();
#endif
                    break;
                default: break;
            }
        } else if ((object == bar_ || object == menu_bar_ || object == buttons_) &&
                   (type == QEvent::Resize || type == QEvent::Move || type == QEvent::Show)) {
            place_caption();
        }
#ifdef __linux__
        if (object == bar_ && handle_title_mouse(event)) {
            return true;
        }
#endif
        return QObject::eventFilter(object, event);
    }

#ifdef _WIN32
public:
    bool nativeEventFilter(const QByteArray& event_type, void* message, qintptr* result) override {
        if (event_type != "windows_generic_MSG") {
            return false;
        }
        const MSG* msg = static_cast<const MSG*>(message);
        if (msg->message != WM_NCHITTEST || msg->hwnd != hwnd_) {
            return false;
        }

        // The side and bottom frames are still there, invisible, and resize
        // the window as usual.
        const LRESULT hit = ::DefWindowProcW(msg->hwnd, msg->message, msg->wParam, msg->lParam);
        if (hit != HTCLIENT) {
            *result = hit;
            return true;
        }

        POINT point = {GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam)};
        ::ScreenToClient(hwnd_, &point);

        // The top frame went away with the caption, so its strip is cut out
        // of the client area.
        if ((normal_style_ & WS_THICKFRAME) && !::IsZoomed(hwnd_) && !window_->isFullScreen()) {
            const int border = ::GetSystemMetricsForDpi(SM_CYSIZEFRAME, ::GetDpiForWindow(hwnd_));
            if (point.y < border) {
                RECT client = {};
                ::GetClientRect(hwnd_, &client);
                const int corner = 2 * border;
                *result = point.x < corner ? HTTOPLEFT : (point.x >= client.right - corner ? HTTOPRIGHT : HTTOP);
                return true;
            }
        }

        const qreal ratio = window_->devicePixelRatioF();
        const QPoint position = bar_->mapFrom(window_, QPoint(qRound(point.x / ratio), qRound(point.y / ratio)));
        if (!bar_->isVisible() || !bar_->rect().contains(position)) {
            return false;
        }
        QWidget* child = bar_->childAt(position);
        if (child == icon_) {
            *result = HTSYSMENU;
            return true;
        }
        if (child == nullptr || child == caption_) {
            *result = HTCAPTION;
            return true;
        }
        return false;  // the window buttons
    }
#endif

private:
    void toggle_maximized() {
#ifndef _WIN32
        if (is_dialog_ && is_fixed_size(window_)) {
            return;
        }
#endif
        window_->isMaximized() ? window_->showNormal() : window_->showMaximized();
    }

    void update_maximize_button() {
        const bool maximized = window_->isMaximized();
        maximize_->setText(QChar(maximized ? kRestoreGlyph : kMaximizeGlyph));
#ifdef __linux__
        maximize_->setAccessibleName(tx(maximized ? Text::WindowRestore : Text::WindowMaximize));
#endif
    }

    QToolButton* create_button(char16_t glyph, const char* object_name) {
        auto* button = new QToolButton(buttons_);
        button->setObjectName(QString::fromLatin1(object_name));
#ifdef _WIN32
        QFont font = button->font();
        font.setFamilies({QStringLiteral("Segoe Fluent Icons"), QStringLiteral("Segoe MDL2 Assets")});
        button->setFont(font);
#endif
        button->setText(QChar(glyph));
        button->setFixedSize(kButtonWidth, kBarHeight);
        button->setFocusPolicy(Qt::NoFocus);
        return button;
    }

    void update_icon() { icon_->setPixmap(window_->windowIcon().pixmap(kIconSize, kIconSize)); }

    QString caption_title(bool* modified = nullptr) const {
        QString title = window_->windowTitle();
        const auto app_name = QGuiApplication::applicationDisplayName();

        const auto unsaved_marker = QStringLiteral("  •");
        const bool unsaved = title.endsWith(unsaved_marker);
        if (modified) {
            *modified = unsaved;
        }
        if (unsaved) {
            title.chop(unsaved_marker.size());
        }
        if (title == app_name) {
            title.clear();
        } else if (!app_name.isEmpty()) {
            for (const auto& separator : {QStringLiteral(" — "), QStringLiteral(" - ")}) {
                const auto suffix = separator + app_name;
                if (title.endsWith(suffix)) {
                    title.chop(suffix.size());
                    break;
                }
            }
        }
        if (unsaved && !modified) {
            title += title.isEmpty() ? unsaved_marker.trimmed() : unsaved_marker;
        }
        return title;
    }

    void update_caption() {
        if (is_dialog_) {
            const QString title = caption_title();
            caption_->setText(title.toHtmlEscaped());
            const int caption_width = title.isEmpty() ? 0 : caption_->sizeHint().width();
            const int bar_width = icon_->sizeHint().width() + buttons_->sizeHint().width() + 2 * kDialogCaptionGap;
            const int wanted = std::min({kMaxCaptionMinimumWidth, bar_width + caption_width, window_->maximumWidth()});
            if (wanted > window_->minimumWidth()) {
                window_->setMinimumWidth(wanted);
            }
        }
        place_caption();
    }

    // Center the caption between the controls when the full bar has no room.
    // Elide long dialog titles in the middle to keep file extensions visible.
    void place_caption() {
        const int left_edge = menu_bar_ != nullptr ? menu_bar_->geometry().right() : icon_->geometry().right();
        if (!is_dialog_) {
            place_main_caption(left_edge + kCaptionGap, buttons_->geometry().left() - kCaptionGap);
            return;
        }
        constexpr int gap = kDialogCaptionGap;
        const QString title = caption_title();
        QString lead = window_->property(kTitleLeadProperty).toString();
        QString name = title;
        if (!lead.isEmpty() && title.startsWith(lead + QLatin1Char(' '))) {
            name = title.mid(lead.size() + 1);
        } else {
            lead.clear();
        }
        const auto caption_text = [&](const QString& text) {
            if (lead.isEmpty()) {
                return text.toHtmlEscaped();
            }
            return QStringLiteral("<span style=\"color: #8c8c8c\">%1</span>&nbsp;%2")
                .arg(lead.toHtmlEscaped(), text.toHtmlEscaped());
        };
        caption_->setText(caption_text(name));
        const int available = buttons_->geometry().left() - left_edge - 2 * gap;
        const int excess = caption_->sizeHint().width() - available;
        caption_->setToolTip(excess > 0 ? title.toHtmlEscaped() : QString());
        if (excess > 0) {
            const QFontMetrics metrics = caption_->fontMetrics();
            const int length = std::max(0, metrics.horizontalAdvance(name) - excess);
            caption_->setText(caption_text(metrics.elidedText(name, Qt::ElideMiddle, length)));
        }
        const QSize size(caption_->sizeHint().width(), kCaptionHeight);
        const int right_edge = buttons_->geometry().left() - gap;
        const int left =
            std::max(std::min((bar_->width() - size.width()) / 2, right_edge - size.width()), left_edge + gap);
        caption_->setGeometry(QRect(QPoint(left, (bar_->height() - size.height()) / 2), size));
        caption_->setVisible(!name.isEmpty() && left + size.width() <= right_edge);
    }

    void place_main_caption(int left_edge, int right_edge) {
        const QString app = QGuiApplication::applicationDisplayName();
        bool unsaved = false;
        QString project = caption_title(&unsaved);
        if (project.endsWith(QStringLiteral(".wqmod"), Qt::CaseInsensitive)) {
            project.truncate(project.size() - QStringLiteral(".wqmod").size());
        }

        const QString base = app.toHtmlEscaped() + (unsaved ? QStringLiteral("&nbsp;&nbsp;•") : QString());
        caption_->setText(base);
        const int base_width = caption_->sizeHint().width();
        const int minimum_width = icon_->sizeHint().width() + buttons_->sizeHint().width() + base_width +
                                  2 * kCaptionGap + (menu_bar_ ? menu_bar_->sizeHint().width() : 0);
        if (bar_->minimumWidth() != minimum_width) {
            bar_->setMinimumWidth(minimum_width);
        }
        const int left = std::max(left_edge, std::min((bar_->width() - base_width) / 2, right_edge - base_width));
        if (!project.isEmpty()) {
            caption_->setText(
                base +
                QStringLiteral("&nbsp;&nbsp;<span style=\"color: #8c8c8c\">%1</span>").arg(project.toHtmlEscaped()));
            if (left + caption_->sizeHint().width() > right_edge) {
                caption_->setText(base);
            }
        }
        caption_->setToolTip(project.isEmpty() ? QString() : project.toHtmlEscaped());
        const int width = caption_->sizeHint().width();
        caption_->setGeometry(left, (bar_->height() - kCaptionHeight) / 2, width, kCaptionHeight);
        caption_->setVisible(!app.isEmpty() && left + width <= right_edge);
    }

#ifdef _WIN32
    void bind_native_window() {
        if (!window_->windowHandle() ||
            !window_->windowHandle()->nativeInterface<QNativeInterface::Private::QWindowsWindow>()) {
            return;
        }
        hwnd_ = reinterpret_cast<HWND>(window_->internalWinId());
        normal_style_ = static_cast<DWORD>(::GetWindowLongPtrW(hwnd_, GWL_STYLE));
        normal_ex_style_ = static_cast<DWORD>(::GetWindowLongPtrW(hwnd_, GWL_EXSTYLE));
        disconnect(screen_changed_);
        screen_changed_ = connect(window_->windowHandle(), &QWindow::screenChanged, this, [this] { update_frame(); });
        update_frame();
    }

    // Custom margins of the Qt window take the caption and the top frame out
    // of the non-client area. They're given to Qt rather than applied in
    // WM_NCCALCSIZE, since Qt adds them to the frame margins it maps the window
    // geometry with.
    void update_frame() {
        auto* handle = window_->windowHandle();
        if (!handle || hwnd_ == nullptr) {
            return;
        }
        auto* native = handle->nativeInterface<QNativeInterface::Private::QWindowsWindow>();
        if (native == nullptr) {
            return;
        }
        RECT frame = {};
        ::AdjustWindowRectExForDpi(&frame, normal_style_, FALSE, normal_ex_style_, ::GetDpiForWindow(hwnd_));
        native->setCustomMargins(QMargins(0, frame.top, 0, 0));
        update_hidden_top();
    }

    // A maximized window hangs over the edges of the screen by its frame, so
    // the top of the client area may be out of sight.
    void update_hidden_top() {
        if (hwnd_ == nullptr) {
            return;
        }
        POINT origin = {0, 0};
        ::ClientToScreen(hwnd_, &origin);
        LONG visible_top = 0;
        if (::IsZoomed(hwnd_)) {
            MONITORINFO monitor = {};
            monitor.cbSize = sizeof(monitor);
            ::GetMonitorInfoW(::MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &monitor);
            visible_top = monitor.rcWork.top;
        } else {
            RECT rect = {};
            ::GetWindowRect(hwnd_, &rect);
            visible_top = rect.top;
        }
        const int hidden = std::max(0, static_cast<int>(visible_top - origin.y));
        window_->setContentsMargins(0, qRound(hidden / window_->devicePixelRatioF()), 0, 0);
    }
#else
    bool handle_title_mouse(QEvent* event) {
        const bool wayland = QGuiApplication::platformName().startsWith(QLatin1StringView("wayland"));
        switch (event->type()) {
            case QEvent::MouseButtonPress:
            case QEvent::MouseButtonDblClick: {
                const auto* mouse = static_cast<QMouseEvent*>(event);
                if (mouse->button() != Qt::LeftButton || bar_->childAt(mouse->position().toPoint()) != nullptr) {
                    return false;
                }
                if (event->type() == QEvent::MouseButtonDblClick) {
                    drag_origin_.reset();
                    last_press_.invalidate();
                    toggle_maximized();
                } else if (wayland) {
                    if (last_press_.isValid() && last_press_.elapsed() <= QApplication::doubleClickInterval() &&
                        (mouse->globalPosition() - last_press_pos_).manhattanLength() <
                            QApplication::startDragDistance()) {
                        last_press_.invalidate();
                        toggle_maximized();
                        return true;
                    }
                    last_press_.start();
                    last_press_pos_ = mouse->globalPosition();
                    // Keep the Wayland button-press serial fresh for strict compositors.
                    if (auto* handle = window_->windowHandle()) {
                        return handle->startSystemMove();
                    }
                } else {
                    // A system move grabs the pointer. Wait for a drag so a click can still become a double-click.
                    drag_origin_ = mouse->globalPosition();
                }
                return true;
            }
            case QEvent::MouseMove: {
                const auto* mouse = static_cast<QMouseEvent*>(event);
                if (drag_origin_ && mouse->buttons().testFlag(Qt::LeftButton) &&
                    (mouse->globalPosition() - *drag_origin_).manhattanLength() >= QApplication::startDragDistance()) {
                    drag_origin_.reset();
                    if (auto* handle = window_->windowHandle()) {
                        return handle->startSystemMove();
                    }
                }
                break;
            }
            case QEvent::MouseButtonRelease:
            case QEvent::UngrabMouse: drag_origin_.reset(); break;
            default: break;
        }
        return false;
    }

    void update_resize_border() {
        const bool fixed = is_fixed_size(window_);
        if (is_dialog_) {
            if (minimize_) {
                minimize_->setVisible(!fixed);
            }
            if (maximize_) {
                maximize_->setVisible(!fixed);
            }
        }
        const bool resizable = !fixed && !window_->isMaximized() && !window_->isFullScreen();
        const int border = resizable ? kResizeBorder : 0;
        const QMargins margins(border, border, border, border);
        if (window_->contentsMargins() != margins) {
            window_->setContentsMargins(margins);
        }
        const int width = window_->width();
        const int height = window_->height();
        constexpr int corner = kResizeCorner;
        const int edge_w = std::max(0, width - 2 * corner);
        const int edge_h = std::max(0, height - 2 * corner);
        const std::array<QRect, 8> rects = {
            QRect(corner, 0, edge_w, border),
            QRect(corner, height - border, edge_w, border),
            QRect(0, corner, border, edge_h),
            QRect(width - border, corner, border, edge_h),
            QRect(0, 0, corner, corner),
            QRect(width - corner, 0, corner, corner),
            QRect(0, height - corner, corner, corner),
            QRect(width - corner, height - corner, corner, corner),
        };
        for (size_t i = 0; i < resize_handles_.size(); ++i) {
            resize_handles_[i]->setGeometry(rects[i]);
            resize_handles_[i]->setVisible(resizable);
            resize_handles_[i]->raise();
        }
    }
#endif

    QWidget* window_;
    QMenuBar* menu_bar_;
    bool is_dialog_;
    QWidget* bar_ = nullptr;
    QLabel* icon_ = nullptr;
    QLabel* caption_ = nullptr;
    QWidget* buttons_ = nullptr;
    QToolButton* minimize_ = nullptr;
    QToolButton* maximize_ = nullptr;

#ifdef _WIN32
    HWND hwnd_ = nullptr;
    DWORD normal_style_ = 0;
    DWORD normal_ex_style_ = 0;
    QMetaObject::Connection screen_changed_;
#else
    std::array<ResizeHandle*, 8> resize_handles_{};
    std::optional<QPointF> drag_origin_;
    QElapsedTimer last_press_;
    QPointF last_press_pos_;
#endif
};

// The layout menu bar sits above its contents and their margins, including on
// Qt-owned layouts such as QMessageBox.
class DialogTitleBars : public QObject {
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject*, QEvent*) override;
};

bool DialogTitleBars::eventFilter(QObject* object, QEvent* event) {
    if (event->type() != QEvent::Polish && event->type() != QEvent::Show) {
        return false;
    }
    auto* dialog = qobject_cast<QDialog*>(object);
    if (!dialog || !dialog->isWindow() || qobject_cast<QFileDialog*>(dialog)) {
        return false;
    }
    auto* bar = dialog->findChild<QWidget*>(kTitleBarName, Qt::FindDirectChildrenOnly);
    if (!bar && dialog->windowFlags().testFlag(Qt::FramelessWindowHint)) {
        return false;
    }
    if (event->type() == QEvent::Polish) {
        if (auto* message = qobject_cast<QMessageBox*>(dialog)) {
            message->setOption(QMessageBox::Option::DontUseNativeDialog);
        }
    }
    auto* layout = dialog->layout();
    if (!layout) {
        return false;
    }
    if (!bar) {
#ifdef __linux__
        // Qt creates its platform decoration before Show. Set the flag while polishing.
        if (event->type() != QEvent::Polish) {
            return false;
        }
        dialog->setWindowFlag(Qt::FramelessWindowHint);
#endif
        layout->setMenuBar((new TitleBar(dialog, nullptr))->bar());
    } else if (layout->menuBar() != bar && layout->indexOf(bar) < 0) {
        // QMessageBox may rebuild its grid when the buttons or text change.
        layout->setMenuBar(bar);
    }
    return false;
}

}  // namespace

void install_title_bar(QMainWindow* window, QMenuBar* menu_bar) {
#ifdef __linux__
    if (!supports_client_title_bar()) {
        window->setMenuBar(menu_bar);
        return;
    }
    window->setWindowFlag(Qt::FramelessWindowHint);
#endif
    new TitleBar(window, menu_bar);
}

void install_dialog_title_bars(QApplication& app) {
#ifdef __linux__
    if (!supports_client_title_bar()) {
        return;
    }
#endif
    app.installEventFilter(new DialogTitleBars(&app));
}

void install_title_bar(QDialog* dialog, QVBoxLayout& layout) {
#ifdef __linux__
    if (!supports_client_title_bar()) {
        return;
    }
    dialog->setWindowFlag(Qt::FramelessWindowHint);
#endif
    layout.addWidget((new TitleBar(dialog, nullptr))->bar());
}
}  // namespace wq::gui

#else
#include <QMainWindow>
#include <QMenuBar>

namespace wq::gui {
void install_title_bar(QMainWindow* window, QMenuBar* menu_bar) {
    window->setMenuBar(menu_bar);
}

void install_dialog_title_bars(QApplication&) {}

void install_title_bar(QDialog*, QVBoxLayout&) {}
}  // namespace wq::gui
#endif
