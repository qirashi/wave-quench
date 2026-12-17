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

#include <QtGui/qpa/qplatformwindow_p.h>
#include <QAbstractNativeEventFilter>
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
#include <QWindow>

#include <windows.h>
#include <windowsx.h>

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

// Segoe Fluent Icons / Segoe MDL2 Assets glyphs.
constexpr char16_t kMinimizeGlyph = 0xE921;
constexpr char16_t kMaximizeGlyph = 0xE922;
constexpr char16_t kRestoreGlyph = 0xE923;
constexpr char16_t kCloseGlyph = 0xE8BB;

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

class TitleBar : public QObject, public QAbstractNativeEventFilter {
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
        bar_->setStyleSheet(kStyleSheet);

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
        if (main_window != nullptr) {
            QToolButton* minimize = create_button(kMinimizeGlyph, "titleBarButton");
            maximize_ = create_button(kMaximizeGlyph, "titleBarButton");
            buttons_layout->addWidget(minimize);
            buttons_layout->addWidget(maximize_);
            connect(minimize, &QToolButton::clicked, window, &QWidget::showMinimized);
            connect(maximize_, &QToolButton::clicked, window,
                    [this] { window_->isMaximized() ? window_->showNormal() : window_->showMaximized(); });
        }
        QToolButton* close = create_button(kCloseGlyph, "titleBarCloseButton");
        buttons_layout->addWidget(close);
        layout->addWidget(buttons_);

        connect(close, &QToolButton::clicked, window, &QWidget::close);

        // Not in the layout: it's centered over the whole bar (see place_caption).
        caption_ = new QLabel(bar_);
        caption_->setObjectName(QStringLiteral("titleBarCaption"));
        caption_->setTextFormat(Qt::RichText);
        update_caption();

        if (main_window != nullptr) {
            main_window->setMenuWidget(bar_);
        }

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

        bar_->installEventFilter(this);
        if (menu_bar_) {
            menu_bar_->installEventFilter(this);
        }
        buttons_->installEventFilter(this);
        window->installEventFilter(this);
        qApp->installNativeEventFilter(this);
    }

    ~TitleBar() override { qApp->removeNativeEventFilter(this); }

    QWidget* bar() const { return bar_; }

protected:
    bool eventFilter(QObject* object, QEvent* event) override {
        const QEvent::Type type = event->type();
        if (object == window_) {
            switch (type) {
                case QEvent::WinIdChange:
                    if (window_->internalWinId() != 0) {
                        bind_native_window();
                    } else {
                        hwnd_ = nullptr;
                    }
                    break;
                case QEvent::WindowIconChange:
                case QEvent::ApplicationWindowIconChange: update_icon(); break;
                case QEvent::WindowTitleChange: update_caption(); break;
                case QEvent::WindowStateChange:
                    if (maximize_ != nullptr) {
                        maximize_->setText(QChar(window_->isMaximized() ? kRestoreGlyph : kMaximizeGlyph));
                    }
                    update_hidden_top();
                    break;
                case QEvent::Resize:
                case QEvent::Show: update_hidden_top(); break;
                default: break;
            }
        } else if ((object == bar_ || object == menu_bar_ || object == buttons_) &&
                   (type == QEvent::Resize || type == QEvent::Move || type == QEvent::Show)) {
            place_caption();
        }
        return QObject::eventFilter(object, event);
    }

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

private:
    QToolButton* create_button(char16_t glyph, const char* object_name) {
        auto* button = new QToolButton(buttons_);
        button->setObjectName(QString::fromLatin1(object_name));
        QFont font = button->font();
        font.setFamilies({QStringLiteral("Segoe Fluent Icons"), QStringLiteral("Segoe MDL2 Assets")});
        button->setFont(font);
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
        auto* native = window_->windowHandle()->nativeInterface<QNativeInterface::Private::QWindowsWindow>();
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

    QWidget* window_;
    QMenuBar* menu_bar_;
    bool is_dialog_;
    QWidget* bar_ = nullptr;
    QLabel* icon_ = nullptr;
    QLabel* caption_ = nullptr;
    QWidget* buttons_ = nullptr;
    QToolButton* maximize_ = nullptr;

    HWND hwnd_ = nullptr;
    DWORD normal_style_ = 0;
    DWORD normal_ex_style_ = 0;
    QMetaObject::Connection screen_changed_;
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
    if (!dialog || !dialog->isWindow() || dialog->windowFlags().testFlag(Qt::FramelessWindowHint) ||
        qobject_cast<QFileDialog*>(dialog)) {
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
    auto* bar = dialog->findChild<QWidget*>(kTitleBarName, Qt::FindDirectChildrenOnly);
    if (!bar) {
        layout->setMenuBar(install_title_bar(dialog));
    } else if (layout->menuBar() != bar && layout->indexOf(bar) < 0) {
        // QMessageBox may rebuild its grid when the buttons or text change.
        layout->setMenuBar(bar);
    }
    return false;
}

}  // namespace

void install_title_bar(QMainWindow* window, QMenuBar* menu_bar) {
    new TitleBar(window, menu_bar);
}

void install_dialog_title_bars(QApplication& app) {
    app.installEventFilter(new DialogTitleBars(&app));
}

QWidget* install_title_bar(QDialog* dialog) {
    return (new TitleBar(dialog, nullptr))->bar();
}
}  // namespace wq::gui
