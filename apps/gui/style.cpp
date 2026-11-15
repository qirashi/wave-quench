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

// Altered source version: Style.cpp of Texture Core (nvtt-converter), with
// the rules and colors of the Wave Quench views added (viewStyle, colors).

#include "style.h"

#include <QAbstractItemView>
#include <QAbstractNativeEventFilter>
#include <QAbstractScrollArea>
#include <QApplication>
#include <QComboBox>
#include <QEasingCurve>
#include <QFontDatabase>
#include <QImage>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPixmapCache>
#include <QProxyStyle>
#include <QScrollBar>
#include <QStyleFactory>
#include <QStyleOptionMenuItem>
#include <QStyleOptionSlider>
#include <QStyleOptionViewItem>
#include <QTabBar>
#include <QTimer>
#include <QVariantAnimation>
#include <QWheelEvent>

#include <algorithm>
#include <array>
#include <optional>

#include <windows.h>

namespace wq::gui
{
namespace
{
// Menus: the radius of their corners, and the size of the radio button of an
// item (the one the style picks is meant for regular-height items).
constexpr int kMenuRadius = 6;
constexpr int kMenuIndicatorSize = 14;

// The check box: the size of its images in resources/checkbox, and the radius
// of their corners.
constexpr int kCheckBoxSize = 12;
constexpr int kCheckBoxRadius = 2;

QString colorName(const QColor &color)
{
    return color.name(QColor::HexRgb);
}

// Fields (combo boxes and buttons): the radius of their corners.
constexpr int kFieldRadius = 4;
// A tab is a pill: the space around its name (Fusion's is 24), the height it
// adds to Fusion's and how far the pill keeps from the tab's edges. The
// width of the arrows that scroll the tabs.
constexpr int kTabHorizontalSpace = 26;
constexpr int kTabExtraHeight = 8;
constexpr qreal kTabPillInsetX = 2.0;
constexpr qreal kTabPillInsetY = 3.0;
constexpr int kTabScrollButtonWidth = 20;
// A checked pill (a tab, a chip, a segment): the accent at this alpha.
constexpr int kPillCheckedAlpha = 70;
// The names of the tabs that are neither current nor hovered: their alpha.
constexpr int kTabFadedAlpha = 150;
// An item of the list of a combo box: its selection is inset from the sides and
// rounded after the items of a menu, and it is lower than the one Fusion gives it.
constexpr int kComboItemInset = 2;
constexpr int kComboItemTextIndent = 4;
constexpr int kComboItemVerticalPadding = 2;
constexpr int kComboListVerticalMargin = 3;

// A list in a rounded block: how far its selection keeps from the sides, and its
// text from the item (one more comes on top in the style).
constexpr int kListItemInset = 4;
constexpr int kListItemTextMargin = 9;

// The scheme in use, and the accent color that goes with it.
bool g_dark = false;
bool g_systemAccent = false;
QColor g_accent;
// The list of a combo box, a shade lighter than a menu, and its outline.
QColor g_comboList;
QColor g_comboListBorder;

// `from` with `alpha` of `to` over it, opaque.
QColor mix(const QColor &from, const QColor &to, int alpha)
{
    const auto channel = [alpha](int a, int b) {
        return (a * (255 - alpha) + b * alpha + 127) / 255;
    };
    return QColor(channel(from.red(), to.red()), channel(from.green(), to.green()), channel(from.blue(), to.blue()));
}

// A pill under the cursor: a tab, a chip, a segment.
QColor pillHoverFill(const QColor &window, bool dark)
{
    return dark ? window.lighter(122) : window.darker(107);
}

// The outline of a pill that isn't checked: a tab, a chip, a segmented track.
QColor pillLine(const QColor &window, bool dark)
{
    return dark ? window.lighter(135) : window.darker(118);
}

// Combo boxes and buttons, after the combo boxes of the Dark Modern theme of TArc.
struct FieldColors
{
    QColor fill;
    QColor border;
    QColor hoveredFill;
    QColor hoveredBorder;
    QColor pressedFill;
    QColor disabledFill;
    QColor disabledBorder;
};

FieldColors fieldColors()
{
    const QColor window = QApplication::palette().color(QPalette::Window);
    if (g_dark)
    {
        return {window.lighter(119),
                window.lighter(154),
                window.lighter(135),
                window.lighter(182),
                window.lighter(109),
                window.lighter(107),
                window.lighter(126)};
    }
    return {window.lighter(106),
            window.darker(122),
            window.lighter(106),
            window.darker(140),
            window.darker(104),
            window,
            window.darker(110)};
}

// The outline of the rounded blocks: lists, groups and tool bars.
QColor blockBorderColor(const QColor &window, bool dark)
{
    return dark ? window.darker(139) : window.darker(118);
}

// Windows' accent color in the shades it uses itself, from light to dark:
// Light3, Light2, Light1, the accent, Dark1, Dark2, Dark3.
std::optional<std::array<QColor, 7>> systemAccentShades()
{
    std::array<QColor, 7> shades;
    BYTE palette[32] = {};
    DWORD size = sizeof(palette);
    if (RegGetValueW(HKEY_CURRENT_USER,
                     L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent",
                     L"AccentPalette",
                     RRF_RT_REG_BINARY,
                     nullptr,
                     palette,
                     &size) == ERROR_SUCCESS &&
        size >= 4 * shades.size())
    {
        for (size_t i = 0; i < shades.size(); ++i)
        {
            shades[i] = QColor(palette[4 * i], palette[4 * i + 1], palette[4 * i + 2]);
        }
        return shades;
    }

    // Older systems only have the accent itself, as 0xAABBGGRR.
    DWORD abgr = 0;
    size = sizeof(abgr);
    if (RegGetValueW(HKEY_CURRENT_USER,
                     L"Software\\Microsoft\\Windows\\DWM",
                     L"AccentColor",
                     RRF_RT_REG_DWORD,
                     nullptr,
                     &abgr,
                     &size) != ERROR_SUCCESS)
    {
        return std::nullopt;
    }
    const QColor accent(abgr & 0xFF, (abgr >> 8) & 0xFF, (abgr >> 16) & 0xFF);
    shades = {accent.lighter(190),
              accent.lighter(160),
              accent.lighter(130),
              accent,
              accent.darker(120),
              accent.darker(145),
              accent.darker(175)};
    return shades;
}

// Text over `background`: white over dark colors, black over light ones.
QColor textOver(const QColor &background, const QColor &dark)
{
    return background.lightnessF() > 0.6 ? dark : QColor(Qt::white);
}

const char *const kOverlayProperty = "wqOverlayScrollBar";
const char *const kSmoothProperty = "wqSmoothScroll";

// The bar takes a strip this wide over the contents and is drawn inset from all its edges.
constexpr int kOverlayExtent = 10;
constexpr int kOverlayInset = 3;
constexpr int kOverlayMinLength = 20;
constexpr int kFadeDuration = 150;
constexpr int kHideDelay = 1000;
constexpr int kSmoothDuration = 220;

// The vertical/horizontal bar of a scroll area (which keeps them in containers
// of its own). Scroll bars elsewhere keep their regular look.
QAbstractScrollArea *scrollAreaOf(const QWidget *bar)
{
    if (bar == nullptr || bar->parentWidget() == nullptr)
    {
        return nullptr;
    }
    auto *area = qobject_cast<QAbstractScrollArea *>(bar->parentWidget()->parentWidget());
    if (area == nullptr || (area->verticalScrollBar() != bar && area->horizontalScrollBar() != bar))
    {
        return nullptr;
    }
    return area;
}

bool isOverlayScrollBar(const QWidget *widget)
{
    return scrollAreaOf(widget) != nullptr;
}

void animateTo(QVariantAnimation &animation, qreal target)
{
    if (animation.endValue().isValid() && animation.endValue().toReal() == target)
    {
        return;
    }
    const qreal current = animation.currentValue().toReal();
    animation.stop();
    animation.setStartValue(current);
    animation.setEndValue(target);
    animation.start();
}

// Fade state of an overlay scroll bar: it shows up while its area is scrolled
// or entered by the cursor and fades away a second later, unless the cursor
// stays on it or drags it.
class OverlayScrollBar : public QObject
{
public:
    static void attach(QScrollBar *bar)
    {
        if (isOverlayScrollBar(bar) && !bar->property(kOverlayProperty).isValid())
        {
            new OverlayScrollBar(bar);
        }
    }

    static OverlayScrollBar *of(const QWidget *widget)
    {
        return widget != nullptr
                   ? static_cast<OverlayScrollBar *>(qvariant_cast<QObject *>(widget->property(kOverlayProperty)))
                   : nullptr;
    }

    void flash()
    {
        animateTo(m_opacity, 1.0);
        if (!isHeld())
        {
            m_hideTimer.start();
        }
    }

    void hide()
    {
        if (!isHeld())
        {
            m_hideTimer.stop();
            animateTo(m_opacity, 0.0);
        }
    }

    qreal opacity() const { return m_opacity.currentValue().toReal(); }
    qreal hover() const { return m_hover.currentValue().toReal(); }

protected:
    // A dragged bar has the mouse grabbed, so it's left only once released.
    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (event->type() == QEvent::Enter)
        {
            m_hideTimer.stop();
            animateTo(m_opacity, 1.0);
            animateTo(m_hover, 1.0);
        }
        else if (event->type() == QEvent::Leave)
        {
            animateTo(m_hover, 0.0);
            if (!m_bar->isSliderDown())
            {
                m_hideTimer.start();
            }
        }
        return QObject::eventFilter(object, event);
    }

private:
    explicit OverlayScrollBar(QScrollBar *bar) : QObject(bar), m_bar(bar)
    {
        m_bar->setProperty(kOverlayProperty, QVariant::fromValue<QObject *>(this));
        m_bar->installEventFilter(this);

        m_hideTimer.setSingleShot(true);
        m_hideTimer.setInterval(kHideDelay);
        connect(&m_hideTimer, &QTimer::timeout, this, [this] {
            animateTo(m_opacity, 0.0);
        });
        for (QVariantAnimation *animation : {&m_opacity, &m_hover})
        {
            animation->setDuration(kFadeDuration);
            connect(animation, &QVariantAnimation::valueChanged, m_bar, qOverload<>(&QWidget::update));
        }
        connect(m_bar, &QAbstractSlider::valueChanged, this, &OverlayScrollBar::flash);
        connect(m_bar, &QAbstractSlider::sliderReleased, this, [this] {
            if (!m_bar->underMouse())
            {
                m_hideTimer.start();
            }
        });
    }

    bool isHeld() const { return m_bar->underMouse() || m_bar->isSliderDown(); }

    QScrollBar *m_bar;
    QTimer m_hideTimer;
    QVariantAnimation m_opacity;
    QVariantAnimation m_hover;
};

// Eases a scroll bar towards a target value; wheel notches arriving while it
// runs extend the target instead of restarting from the current position.
class SmoothScroll : public QObject
{
public:
    static SmoothScroll *of(QScrollBar *bar)
    {
        auto *existing = static_cast<SmoothScroll *>(qvariant_cast<QObject *>(bar->property(kSmoothProperty)));
        return existing != nullptr ? existing : new SmoothScroll(bar);
    }

    void scrollBy(int pixels)
    {
        const bool running = m_animation.state() == QAbstractAnimation::Running;
        const int from = running ? m_target : m_bar->value();
        m_target = std::clamp(from + pixels, m_bar->minimum(), m_bar->maximum());
        m_animation.stop();
        if (m_target == m_bar->value())
        {
            return;
        }
        m_animation.setStartValue(static_cast<qreal>(m_bar->value()));
        m_animation.setEndValue(static_cast<qreal>(m_target));
        m_animation.start();
    }

private:
    explicit SmoothScroll(QScrollBar *bar) : QObject(bar), m_bar(bar)
    {
        m_bar->setProperty(kSmoothProperty, QVariant::fromValue<QObject *>(this));
        m_animation.setDuration(kSmoothDuration);
        m_animation.setEasingCurve(QEasingCurve::OutCubic);
        connect(&m_animation, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
            m_animating = true;
            m_bar->setValue(qRound(value.toReal()));
            m_animating = false;
        });
        // Anything else moving the bar (dragging, keys, scrollTo...) wins.
        connect(m_bar, &QAbstractSlider::valueChanged, this, [this] {
            if (!m_animating)
            {
                m_animation.stop();
            }
        });
    }

    QScrollBar *m_bar;
    QVariantAnimation m_animation;
    int m_target = 0;
    bool m_animating = false;
};

class ApplicationStyle : public QProxyStyle
{
public:
    ApplicationStyle() : QProxyStyle(QStyleFactory::create(QStringLiteral("Fusion"))) {}

    void drawPrimitive(PrimitiveElement element,
                       const QStyleOption *option,
                       QPainter *painter,
                       const QWidget *widget) const override
    {
        switch (element)
        {
            case PE_IndicatorMenuCheckMark:
                if (const auto *menuItem = qstyleoption_cast<const QStyleOptionMenuItem *>(option))
                {
                    drawMenuCheckMark(menuItem, painter, widget);
                    return;
                }
                break;
            case PE_IndicatorCheckBox:
                if (!(option->state & State_NoChange))
                {
                    drawCheckBox(option, painter);
                    return;
                }
                break;
            case PE_PanelButtonCommand:
                if (const auto *button = qstyleoption_cast<const QStyleOptionButton *>(option))
                {
                    drawButton(button, painter);
                    return;
                }
                break;
            // The outline of a default button is drawn with the button.
            case PE_FrameDefaultButton: return;
            // The tabs are pills: no line under them.
            case PE_FrameTabBarBase: return;
            // The style sheet draws a tool button with an arrow through
            // QWindowsStyle, which asks for its panel and arrow here.
            case PE_PanelButtonTool:
                if (tabScrollBar(widget) != nullptr)
                {
                    drawTabScrollPanel(option, painter);
                    return;
                }
                break;
            case PE_IndicatorArrowLeft:
            case PE_IndicatorArrowRight:
                if (tabScrollBar(widget) != nullptr)
                {
                    drawTabScrollArrow(option, painter, element == PE_IndicatorArrowLeft);
                    return;
                }
                break;
            // The window of the list of a combo box isn't reached by the style
            // sheet of the application at all (unstylable() in
            // qstylesheetstyle.cpp), so its rounded panel is drawn here, the way
            // the style sheet draws the one of a menu.
            case PE_PanelMenu:
                if (widget != nullptr && qobject_cast<const QComboBox *>(widget->parentWidget()) != nullptr)
                {
                    painter->save();
                    painter->setRenderHint(QPainter::Antialiasing);
                    painter->setPen(g_comboListBorder);
                    painter->setBrush(g_comboList);
                    painter->drawRoundedRect(
                        QRectF(option->rect).adjusted(0.5, 0.5, -0.5, -0.5), kMenuRadius, kMenuRadius);
                    painter->restore();
                    return;
                }
                break;
            case PE_PanelItemViewItem:
                if (const auto *item = qstyleoption_cast<const QStyleOptionViewItem *>(option);
                    item != nullptr && inListBlock(widget))
                {
                    drawListItemPanel(item, painter, widget);
                    return;
                }
                break;
            // A table fills the whole cell with its selection here first.
            case PE_PanelItemViewRow:
                if (const auto *item = qstyleoption_cast<const QStyleOptionViewItem *>(option);
                    item != nullptr && inListBlock(widget))
                {
                    QStyleOptionViewItem plain(*item);
                    plain.state &= ~State_Selected;
                    QProxyStyle::drawPrimitive(element, &plain, painter, widget);
                    return;
                }
                break;
            default: break;
        }
        QProxyStyle::drawPrimitive(element, option, painter, widget);
    }

    void drawControl(ControlElement element,
                     const QStyleOption *option,
                     QPainter *painter,
                     const QWidget *widget) const override
    {
        const auto *tab = qstyleoption_cast<const QStyleOptionTab *>(option);
        if (element == CE_TabBarTabShape && tab != nullptr && isHorizontal(tab->shape))
        {
            drawTab(tab, painter);
            return;
        }
        // The names of the tabs that are neither current nor hovered are faded.
        if (element == CE_TabBarTabLabel && tab != nullptr && !(tab->state & (State_Selected | State_MouseOver)))
        {
            QStyleOptionTab faded(*tab);
            QColor text = faded.palette.color(QPalette::WindowText);
            text.setAlpha(kTabFadedAlpha);
            faded.palette.setColor(QPalette::WindowText, text);
            QProxyStyle::drawControl(element, &faded, painter, widget);
            return;
        }

        const auto *menuItem = qstyleoption_cast<const QStyleOptionMenuItem *>(option);
        if (element == CE_MenuItem && isComboItem(menuItem, widget))
        {
            drawComboItem(menuItem, painter, widget);
            return;
        }
        QProxyStyle::drawControl(element, option, painter, widget);
    }

    void drawComplexControl(ComplexControl control,
                            const QStyleOptionComplex *option,
                            QPainter *painter,
                            const QWidget *widget) const override
    {
        const auto *scrollBar = qstyleoption_cast<const QStyleOptionSlider *>(option);
        if (control == CC_ScrollBar && scrollBar != nullptr && isOverlayScrollBar(widget))
        {
            drawOverlayScrollBar(scrollBar, painter, widget);
            return;
        }
        const auto *comboBox = qstyleoption_cast<const QStyleOptionComboBox *>(option);
        if (control == CC_ComboBox && comboBox != nullptr)
        {
            drawComboBox(comboBox, painter, widget);
            return;
        }
        QProxyStyle::drawComplexControl(control, option, painter, widget);
    }

    QSize sizeFromContents(ContentsType type,
                           const QStyleOption *option,
                           const QSize &contentsSize,
                           const QWidget *widget) const override
    {
        QSize size = QProxyStyle::sizeFromContents(type, option, contentsSize, widget);
        const auto *menuItem = qstyleoption_cast<const QStyleOptionMenuItem *>(option);
        if (type == CT_MenuItem && isComboItem(menuItem, widget))
        {
            const auto *comboBox = static_cast<const QComboBox *>(widget);
            int height = menuItem->fontMetrics.height() + 2 * kComboItemVerticalPadding;
            if (!menuItem->icon.isNull() || hasIcons(comboBox))
            {
                height = std::max(height, comboBox->iconSize().height() + 2);
            }
            size.setHeight(height);
            size.rwidth() += 2 * kComboItemInset + kComboItemTextIndent;
        }
        return size;
    }

    // An overlay scroll bar keeps off the ends of its strip as well as off its sides.
    QRect subControlRect(ComplexControl control,
                         const QStyleOptionComplex *option,
                         SubControl subControl,
                         const QWidget *widget) const override
    {
        const auto *scrollBar = qstyleoption_cast<const QStyleOptionSlider *>(option);
        if (control != CC_ScrollBar || scrollBar == nullptr || !isOverlayScrollBar(widget))
        {
            return QProxyStyle::subControlRect(control, option, subControl, widget);
        }
        const QPoint inset =
            scrollBar->orientation == Qt::Horizontal ? QPoint(kOverlayInset, 0) : QPoint(0, kOverlayInset);
        QStyleOptionSlider inner(*scrollBar);
        inner.rect.setSize(inner.rect.size() - 2 * QSize(inset.x(), inset.y()));
        return QProxyStyle::subControlRect(control, &inner, subControl, widget).translated(inset);
    }

    // The scroll arrows of a row of tabs stand at its two ends, each on the side
    // it scrolls to; QTabBar takes the space between them for the tabs
    // (QTabBarPrivate::normalizedScrollRect). No tears: the arrows mark the cut.
    QRect subElementRect(SubElement element, const QStyleOption *option, const QWidget *widget) const override
    {
        const bool horizontalTabBar =
            qobject_cast<const QTabBar *>(widget) != nullptr && option->rect.width() >= option->rect.height();
        if (horizontalTabBar && element == SE_TabBarScrollLeftButton)
        {
            const int width = proxy()->pixelMetric(PM_TabBarScrollButtonWidth, nullptr, widget);
            return visualRect(widget->layoutDirection(), option->rect,
                              QRect(option->rect.left(), option->rect.top(), width, option->rect.height()));
        }
        if (horizontalTabBar && (element == SE_TabBarTearIndicatorLeft || element == SE_TabBarTearIndicatorRight))
        {
            return {};
        }
        return QProxyStyle::subElementRect(element, option, widget);
    }

    // Qt lays transient scroll bars over the contents of their area
    // (QAbstractScrollAreaPrivate::layoutChildren). A click on the narrow
    // groove moves the bar there and drags it.
    int styleHint(StyleHint hint,
                  const QStyleOption *option,
                  const QWidget *widget,
                  QStyleHintReturn *returnData) const override
    {
        if ((hint == SH_ScrollBar_Transient || hint == SH_ScrollBar_LeftClickAbsolutePosition) &&
            isOverlayScrollBar(widget))
        {
            return 1;
        }
        return QProxyStyle::styleHint(hint, option, widget, returnData);
    }

    // Any overlap lays the scroll bar over the contents; the whole strip is taken.
    int pixelMetric(PixelMetric metric, const QStyleOption *option, const QWidget *widget) const override
    {
        if (metric == PM_IndicatorWidth || metric == PM_IndicatorHeight)
        {
            return kCheckBoxSize;
        }
        if ((metric == PM_ScrollBarExtent || metric == PM_ScrollView_ScrollBarOverlap) && isOverlayScrollBar(widget))
        {
            return kOverlayExtent;
        }
        if (metric == PM_ScrollBarSliderMin && isOverlayScrollBar(widget))
        {
            return kOverlayMinLength;
        }
        // Keeps the items and the scroll arrows of the list of a combo box off its rounded corners.
        if (metric == PM_MenuVMargin && qobject_cast<const QComboBox *>(widget) != nullptr)
        {
            return kComboListVerticalMargin;
        }
        // Fusion lowers the names of the tabs that aren't current; the pill tells them apart instead.
        if (metric == PM_TabBarTabShiftVertical || metric == PM_TabBarTabShiftHorizontal)
        {
            return 0;
        }
        // Room for the pill around the name.
        if (metric == PM_TabBarTabHSpace)
        {
            return kTabHorizontalSpace;
        }
        if (metric == PM_TabBarTabVSpace)
        {
            return QProxyStyle::pixelMetric(metric, option, widget) + kTabExtraHeight;
        }
        if (metric == PM_TabBarScrollButtonWidth)
        {
            return kTabScrollButtonWidth;
        }
        // The text of a list stays inside its rounded selection, under the header's.
        if (metric == PM_FocusFrameHMargin && inListBlock(widget))
        {
            return kListItemTextMargin;
        }
        return QProxyStyle::pixelMetric(metric, option, widget);
    }

private:
    // An image of resources/checkbox. They are white and would be lost in the
    // light scheme, so only their shapes are taken, in the color of the text.
    // Not the palette of the option: the style sheet changes it in a menu item.
    static void drawCheckBox(const QStyleOption *option, QPainter *painter)
    {
        const bool checked = option->state & State_On;
        const bool enabled = option->state & State_Enabled;
        const bool large = painter->device() != nullptr && painter->device()->devicePixelRatioF() > 1.0;
        const QColor color =
            QApplication::palette().color(enabled ? QPalette::Active : QPalette::Disabled, QPalette::WindowText);
        const QString name = QStringLiteral(":/app/checkbox/%1%2.png")
                                 .arg(checked ? QStringLiteral("checked") : QStringLiteral("unchecked"),
                                      large ? QStringLiteral("@2x") : QString());
        const QString key = QStringLiteral("wq-check:%1:%2").arg(name, color.name(QColor::HexArgb));

        QPixmap pixmap;
        if (!QPixmapCache::find(key, &pixmap))
        {
            QImage image = QImage(name).convertToFormat(QImage::Format_ARGB32_Premultiplied);
            QPainter tint(&image);
            tint.setCompositionMode(QPainter::CompositionMode_SourceIn);
            tint.fillRect(image.rect(), color);
            tint.end();
            pixmap = QPixmap::fromImage(image);
            QPixmapCache::insert(key, pixmap);
        }

        QRect box(0, 0, kCheckBoxSize, kCheckBoxSize);
        box.moveCenter(option->rect.center());
        painter->save();
        painter->setRenderHint(QPainter::SmoothPixmapTransform);
        painter->drawPixmap(box, pixmap);
        painter->restore();
    }

    // A menu whose items are styled draws them itself and asks the style for
    // a bare check mark of a checked item only, which loses the check box the
    // style draws everywhere else. This answers with the very same check box
    // (or radio button); the empty box of an unchecked item is drawn by the
    // style sheet (see menuIndicatorStyle).
    void drawMenuCheckMark(const QStyleOptionMenuItem *menuItem, QPainter *painter, const QWidget *widget) const
    {
        QStyleOptionButton indicator;
        indicator.QStyleOption::operator=(*menuItem);
        // The item keeps its check state in a field of its own, and the states
        // of the item itself must not reach the indicator drawn inside it.
        indicator.state.setFlag(State_On, menuItem->checked);
        indicator.state.setFlag(State_Off, !menuItem->checked);
        indicator.state &= ~(State_Selected | State_MouseOver | State_Sunken | State_HasFocus);
        if (menuItem->checkType == QStyleOptionMenuItem::Exclusive)
        {
            QProxyStyle::drawPrimitive(PE_IndicatorRadioButton, &indicator, painter, widget);
            return;
        }
        drawCheckBox(&indicator, painter);
    }

    // A flat rounded block; the default button is outlined with the accent, a
    // checked one is filled with the highlight.
    void drawButton(const QStyleOptionButton *option, QPainter *painter) const
    {
        const FieldColors colors = fieldColors();
        const bool enabled = option->state & State_Enabled;
        const bool hovered = enabled && (option->state & State_MouseOver);
        const bool pressed = enabled && (option->state & State_Sunken);
        const bool checked = enabled && (option->state & State_On);
        if ((option->features & QStyleOptionButton::Flat) && !hovered && !pressed && !checked)
        {
            return;
        }

        QColor fill = !enabled ? colors.disabledFill : pressed ? colors.pressedFill : hovered ? colors.hoveredFill
                                                                                              : colors.fill;
        QColor border = !enabled ? colors.disabledBorder : hovered ? colors.hoveredBorder : colors.border;
        if (checked)
        {
            fill = option->palette.color(QPalette::Highlight);
            border = fill;
        }
        if (enabled && (option->features & QStyleOptionButton::DefaultButton))
        {
            border = g_accent;
        }

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(border);
        painter->setBrush(fill);
        painter->drawRoundedRect(QRectF(option->rect).adjusted(0.5, 0.5, -0.5, -0.5), kFieldRadius, kFieldRadius);
        painter->restore();
    }

    // A field like a button with a chevron; Fusion puts the text over it.
    void drawComboBox(const QStyleOptionComboBox *option, QPainter *painter, const QWidget *widget) const
    {
        const FieldColors colors = fieldColors();
        const bool enabled = option->state & State_Enabled;
        const bool hovered = enabled && (option->state & State_MouseOver);
        const bool open = enabled && (option->state & State_On);

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        if (option->frame)
        {
            const QColor fill = !enabled ? colors.disabledFill
                                : open   ? colors.pressedFill
                                : hovered ? colors.hoveredFill
                                          : colors.fill;
            const QColor border = !enabled ? colors.disabledBorder
                                  : hovered || open ? colors.hoveredBorder
                                                    : colors.border;
            painter->setPen(border);
            painter->setBrush(fill);
            painter->drawRoundedRect(QRectF(option->rect).adjusted(0.5, 0.5, -0.5, -0.5), kFieldRadius, kFieldRadius);
        }

        if (option->subControls & SC_ComboBoxArrow)
        {
            QColor color = option->palette.color(QPalette::ButtonText);
            if (!enabled)
            {
                color.setAlpha(90);
            }
            const QPointF center =
                QRectF(proxy()->subControlRect(CC_ComboBox, option, SC_ComboBoxArrow, widget)).center();
            constexpr qreal half = 3.5;
            painter->setPen(QPen(color, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter->setBrush(Qt::NoBrush);
            painter->drawPolyline(QPolygonF({QPointF(center.x() - half, center.y() - half / 2),
                                             QPointF(center.x(), center.y() + half / 2),
                                             QPointF(center.x() + half, center.y() - half / 2)}));
        }
        painter->restore();
    }

    static bool isComboItem(const QStyleOptionMenuItem *menuItem, const QWidget *widget)
    {
        return menuItem != nullptr && menuItem->menuItemType != QStyleOptionMenuItem::Separator &&
               qobject_cast<const QComboBox *>(widget) != nullptr;
    }

    static bool hasIcons(const QComboBox *comboBox)
    {
        for (int i = 0; i < comboBox->count(); ++i)
        {
            if (!comboBox->itemIcon(i).isNull())
            {
                return true;
            }
        }
        return false;
    }

    // A list in a rounded block of its own (#listBlock in the style sheet).
    static bool inListBlock(const QWidget *widget)
    {
        return qobject_cast<const QAbstractItemView *>(widget) != nullptr && widget->parentWidget() != nullptr &&
               widget->parentWidget()->objectName() == QLatin1StringView("listBlock");
    }

    // The selection as a rounded block inset from the sides of the list, so its
    // corners don't run into the ones of the list block. The cells of a table row
    // make one block: each draws its part, clipped to itself.
    void drawListItemPanel(const QStyleOptionViewItem *item, QPainter *painter, const QWidget *widget) const
    {
        QStyleOptionViewItem plain(*item);
        plain.state &= ~State_Selected;
        QProxyStyle::drawPrimitive(PE_PanelItemViewItem, &plain, painter, widget);
        if (!(item->state & State_Selected))
        {
            return;
        }
        const int columns = item->index.isValid() ? item->index.model()->columnCount(item->index.parent()) : 1;
        const bool first = item->index.column() == 0;
        const bool last = item->index.column() == columns - 1;
        const QRectF block = QRectF(item->rect).adjusted(first ? kListItemInset : -2 * kFieldRadius, 1,
                                                         last ? -kListItemInset : 2 * kFieldRadius, -1);
        const QPalette::ColorGroup group = !(item->state & State_Enabled) ? QPalette::Disabled
                                           : (item->state & State_Active) ? QPalette::Active
                                                                          : QPalette::Inactive;
        painter->save();
        painter->setClipRect(item->rect, Qt::IntersectClip);
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(item->palette.brush(group, QPalette::Highlight));
        painter->drawRoundedRect(block, kFieldRadius, kFieldRadius);
        painter->restore();
    }

    // An item of the list of a combo box, its selection a rounded block like
    // the one of a menu item; the text keeps its color over it, as in a menu.
    void drawComboItem(const QStyleOptionMenuItem *menuItem, QPainter *painter, const QWidget *widget) const
    {
        QStyleOptionMenuItem item(*menuItem);
        if ((item.state & State_Selected) && (item.state & State_Enabled))
        {
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing);
            painter->setPen(Qt::NoPen);
            painter->setBrush(item.palette.highlight());
            painter->drawRoundedRect(QRectF(item.rect).adjusted(kComboItemInset, 0, -kComboItemInset, 0),
                                     kFieldRadius,
                                     kFieldRadius);
            painter->restore();
        }
        item.state &= ~State_Selected;
        item.rect.adjust(kComboItemInset + kComboItemTextIndent, 0, -kComboItemInset, 0);

        // The style puts the text after the icon only when there is one, so an
        // item without an icon among the ones with it gets a blank icon to keep
        // the text in a single column.
        const auto *comboBox = static_cast<const QComboBox *>(widget);
        if (item.icon.isNull() && hasIcons(comboBox))
        {
            QPixmap blank(comboBox->iconSize());
            blank.fill(Qt::transparent);
            item.icon = QIcon(blank);
        }
        QProxyStyle::drawControl(CE_MenuItem, &item, painter, widget);
    }

    static bool isHorizontal(QTabBar::Shape shape)
    {
        return shape == QTabBar::RoundedNorth || shape == QTabBar::TriangularNorth ||
               shape == QTabBar::RoundedSouth || shape == QTabBar::TriangularSouth;
    }

    // Each tab is an outlined pill, like a chip: the current one filled and
    // outlined with the accent, the one under the cursor filled.
    void drawTab(const QStyleOptionTab *tab, QPainter *painter) const
    {
        const bool selected = tab->state & State_Selected;
        const bool hovered = (tab->state & State_MouseOver) && (tab->state & State_Enabled);
        const QColor window = tab->palette.color(QPalette::Window);

        QColor fill = Qt::transparent;
        QColor outline = pillLine(window, g_dark);
        if (selected)
        {
            fill = g_accent;
            fill.setAlpha(kPillCheckedAlpha);
            outline = g_accent;
        }
        else if (hovered)
        {
            fill = pillHoverFill(window, g_dark);
        }
        // Half a pixel in, so the 1px outline is sharp.
        const QRectF pill = QRectF(tab->rect).adjusted(kTabPillInsetX + 0.5, kTabPillInsetY + 0.5,
                                                       -kTabPillInsetX - 0.5, -kTabPillInsetY - 0.5);
        const qreal radius = pill.height() / 2.0;

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(QPen(outline, 1.0));
        painter->setBrush(fill);
        painter->drawRoundedRect(pill, radius, radius);
        painter->restore();
    }

    // The tab bar of a scroll arrow (QTabBarPrivate::init names them).
    static const QTabBar *tabScrollBar(const QWidget *widget)
    {
        if (widget == nullptr || (widget->objectName() != QLatin1StringView("ScrollLeftButton") &&
                                  widget->objectName() != QLatin1StringView("ScrollRightButton")))
        {
            return nullptr;
        }
        return qobject_cast<const QTabBar *>(widget->parentWidget());
    }

    // The window over the tabs scrolled under the arrow and a block under the
    // cursor.
    static void drawTabScrollPanel(const QStyleOption *option, QPainter *painter)
    {
        const bool enabled = option->state & State_Enabled;
        const bool hovered = enabled && (option->state & State_MouseOver);
        const bool pressed = enabled && (option->state & State_Sunken);
        const QColor window = option->palette.color(QPalette::Window);
        const QRect &rect = option->rect;

        painter->save();
        painter->fillRect(rect, window);
        if (hovered || pressed)
        {
            painter->setRenderHint(QPainter::Antialiasing);
            painter->setPen(Qt::NoPen);
            painter->setBrush(mix(window, option->palette.color(QPalette::WindowText),
                                  pressed ? (g_dark ? 30 : 22) : (g_dark ? 18 : 13)));
            painter->drawRoundedRect(QRectF(rect).adjusted(2, 4, -2, -4), kFieldRadius, kFieldRadius);
        }
        painter->restore();
    }

    // A chevron, the way the arrow of a combo box is drawn.
    static void drawTabScrollArrow(const QStyleOption *option, QPainter *painter, bool left)
    {
        QColor text = option->palette.color(QPalette::WindowText);
        text.setAlpha(option->state & State_Enabled ? 220 : 70);
        const QPointF center = QRectF(option->rect).center();
        constexpr qreal half = 3.5;
        const qreal toward = left ? -half / 2 : half / 2;

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(QPen(text, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter->setBrush(Qt::NoBrush);
        painter->drawPolyline(QPolygonF({QPointF(center.x() - toward, center.y() - half),
                                         QPointF(center.x() + toward, center.y()),
                                         QPointF(center.x() - toward, center.y() + half)}));
        painter->restore();
    }

    // A thin line along the side of the tab bar that faces its pages, in the
    // color of the outlines of the tabs.
    // Telegram's alphas, over the text color instead of black: the groove grows
    // stronger while the cursor is on the strip, the bar while it's dragged.
    void drawOverlayScrollBar(const QStyleOptionSlider *option, QPainter *painter, const QWidget *widget) const
    {
        const OverlayScrollBar *overlay = OverlayScrollBar::of(widget);
        const qreal opacity = overlay != nullptr ? overlay->opacity() : 1.0;
        if (opacity <= 0.0)
        {
            return;
        }

        const qreal hover = overlay != nullptr ? overlay->hover() : 0.0;
        const bool sliderActive = (option->activeSubControls & SC_ScrollBarSlider) != 0;
        const QMargins across = option->orientation == Qt::Horizontal ? QMargins(0, kOverlayInset, 0, kOverlayInset)
                                                                      : QMargins(kOverlayInset, 0, kOverlayInset, 0);
        const QRectF groove(
            proxy()->subControlRect(CC_ScrollBar, option, SC_ScrollBarGroove, widget).marginsRemoved(across));
        const QRectF slider(
            proxy()->subControlRect(CC_ScrollBar, option, SC_ScrollBarSlider, widget).marginsRemoved(across));
        const qreal radius = std::min(groove.width(), groove.height()) / 2.0;

        QColor grooveColor = option->palette.color(QPalette::WindowText);
        QColor sliderColor = grooveColor;
        grooveColor.setAlpha(qRound(opacity * (0x1A + (0x2C - 0x1A) * hover)));
        sliderColor.setAlpha(qRound(opacity * (sliderActive ? 0x7A : 0x53)));

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(grooveColor);
        painter->drawRoundedRect(groove, radius, radius);
        painter->setBrush(sliderColor);
        painter->drawRoundedRect(slider, radius, radius);
        painter->restore();
    }
};

class StyleFilter : public QObject
{
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject *object, QEvent *event) override
    {
        switch (event->type())
        {
            case QEvent::Polish:
                if (auto *bar = qobject_cast<QScrollBar *>(object))
                {
                    OverlayScrollBar::attach(bar);
                }
                // A style sheet radius rounds only what's painted inside the
                // rectangular window of a menu, so the window is made
                // transparent around it. On Windows that takes a frameless
                // window (or the corners come out black), and the rectangular
                // system shadow would show in the corners. Both are asked for
                // before the native window exists: a menu is polished while it
                // computes its size, before its first show.
                if (auto *menu = qobject_cast<QMenu *>(object); menu != nullptr && menu->isWindow())
                {
                    makeTranslucent(menu);
                }
                // A tool tip the same way. Its class is private to Qt, and it's
                // polished as it's made.
                if (object->inherits("QTipLabel"))
                {
                    makeTranslucent(static_cast<QWidget *>(object));
                }
                // The list of a combo box is shown without being polished
                // before its native window is created, so it's made
                // translucent with the combo box, which is polished long
                // before; asking for the view creates the list window.
                if (auto *comboBox = qobject_cast<QComboBox *>(object); comboBox != nullptr && !comboBox->isEditable())
                {
                    if (QWidget *list = comboBox->view()->window(); list != comboBox->window())
                    {
                        makeTranslucent(list);
                    }
                }
                break;
            case QEvent::Enter:
            case QEvent::Leave:
                if (auto *area = qobject_cast<QAbstractScrollArea *>(object))
                {
                    for (QScrollBar *bar : {area->horizontalScrollBar(), area->verticalScrollBar()})
                    {
                        if (OverlayScrollBar *overlay = OverlayScrollBar::of(bar))
                        {
                            event->type() == QEvent::Enter ? overlay->flash() : overlay->hide();
                        }
                    }
                }
                break;
            case QEvent::Wheel: return smoothWheel(object, static_cast<QWheelEvent *>(event));
            default: break;
        }
        return QObject::eventFilter(object, event);
    }

private:
    static void makeTranslucent(QWidget *window)
    {
        window->setAttribute(Qt::WA_TranslucentBackground);
        window->overrideWindowFlags(window->windowFlags() | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    }

    // Plain mouse wheel notches over a scroll area's viewport or vertical bar.
    // Touchpads already scroll smoothly (pixel deltas); modified wheels (zoom,
    // horizontal scrolling) keep Qt's handling.
    static bool smoothWheel(QObject *object, QWheelEvent *wheel)
    {
        if (wheel->modifiers() != Qt::NoModifier || !wheel->pixelDelta().isNull() ||
            wheel->phase() != Qt::NoScrollPhase || wheel->angleDelta().x() != 0 || wheel->angleDelta().y() == 0)
        {
            return false;
        }

        auto *widget = qobject_cast<QWidget *>(object);
        if (widget == nullptr)
        {
            return false;
        }
        QAbstractScrollArea *area = qobject_cast<QAbstractScrollArea *>(widget->parentWidget());
        if (area == nullptr || area->viewport() != widget)
        {
            area = scrollAreaOf(widget);
            if (area == nullptr || area->verticalScrollBar() != widget)
            {
                return false;
            }
        }
        // Views scrolling item by item would only animate between whole rows.
        if (auto *view = qobject_cast<QAbstractItemView *>(area);
            view != nullptr && view->verticalScrollMode() != QAbstractItemView::ScrollPerPixel)
        {
            return false;
        }

        QScrollBar *bar = area->verticalScrollBar();
        if (!bar->isEnabled() || bar->minimum() >= bar->maximum())
        {
            return false;
        }
        const int step = QApplication::wheelScrollLines() * bar->singleStep();
        SmoothScroll::of(bar)->scrollBy(-wheel->angleDelta().y() * step / 120);
        wheel->accept();
        return true;
    }
};
// The palettes of the dark ("Dark Modern") and the light theme.
QPalette themePalette(const QColor &window, bool dark, const QColor &highlight)
{
    QPalette palette(window);
    const QColor text = dark ? QColor(0xF2, 0xF2, 0xF2) : QColor(Qt::black);
    const QColor disabledText = dark ? QColor(0x75, 0x75, 0x75) : QColor(0, 0, 0, 0x50);

    palette.setColor(QPalette::Window, window);
    palette.setColor(QPalette::WindowText, dark ? text : QColor(0x25, 0x25, 0x25));
    palette.setColor(QPalette::Disabled, QPalette::WindowText, disabledText);
    palette.setColor(QPalette::Dark, window);
    palette.setColor(QPalette::Midlight, dark ? window.lighter(130) : window.darker(130));
    palette.setColor(QPalette::Mid, dark ? QColor(0x4C, 0x4C, 0x4C) : QColor(0xD3, 0xD3, 0xD3));
    palette.setColor(QPalette::Light, window);
    palette.setColor(QPalette::Disabled, QPalette::Light, window);

    palette.setColor(QPalette::Base, dark ? window.darker(130) : QColor(Qt::white));
    if (!dark)
    {
        palette.setColor(QPalette::Disabled, QPalette::Base, window);
    }
    palette.setColor(QPalette::AlternateBase, window);
    palette.setColor(QPalette::ToolTipBase, window);
    palette.setColor(QPalette::ToolTipText, text);
    palette.setColor(QPalette::PlaceholderText, disabledText);
    palette.setColor(QPalette::Text, text);
    palette.setColor(QPalette::Disabled, QPalette::Text, disabledText);

    palette.setColor(QPalette::Button, window);
    palette.setColor(QPalette::ButtonText, dark ? text : text.lighter(130));
    palette.setColor(QPalette::Disabled, QPalette::ButtonText, disabledText);
    palette.setColor(QPalette::BrightText, Qt::red);
    palette.setColor(QPalette::Link, dark ? QColor(0x2A, 0x82, 0xDA) : QColor(Qt::blue));

    palette.setColor(QPalette::Highlight, highlight);
    palette.setColor(QPalette::Accent, g_accent);
    palette.setColor(QPalette::Inactive, QPalette::Highlight, dark ? disabledText : window.darker(120));
    palette.setColor(QPalette::Disabled, QPalette::Highlight, dark ? disabledText : window.darker(120));
    palette.setColor(QPalette::HighlightedText, textOver(highlight, text));
    palette.setColor(QPalette::Disabled, QPalette::HighlightedText, dark ? QColor(0xC0, 0xC0, 0xC0) : disabledText);
    return palette;
}

// Menus in the manner of Visual Studio: the selection is a rounded block inset
// from the edges of the menu. Styling the box model of an item makes the menu
// draw the items itself (see ApplicationStyle::drawPrimitive).
QString menuStyle(const QColor &background, const QColor &selected, const QColor &separator, const QColor &border)
{
    return QStringLiteral("QMenu { background: %1; border: 1px solid %4; border-radius: %5px; padding: 3px 0px; }\n"
                          "QMenu::item { padding: 4px 24px 4px 12px; margin: 0px 3px; border-radius: 4px;"
                          " background: transparent; }\n"
                          "QMenu::item:selected { background: %2; }\n"
                          "QMenu::icon { left: 6px; }\n"
                          "QMenu::separator { height: 1px; margin: 2px 0px; background: %3; }\n"
                          // The list of a combo box is a menu as well; its window and items
                          // are drawn by ApplicationStyle. Every item is filled with the color
                          // of the list first, so the list is given the color of its panel, and
                          // its margin leaves the outline in sight.
                          "QComboBox QAbstractItemView { background: %6; selection-background-color: %2;"
                          " border: none; outline: 0px; margin: 0px 1px; }\n")
        .arg(colorName(background), colorName(selected), colorName(separator), colorName(border))
        .arg(kMenuRadius)
        .arg(colorName(g_comboList));
}

// Tool tips are little menus: the same panel, with room around the text.
QString toolTipStyle(const QColor &background, const QColor &text, const QColor &border)
{
    return QStringLiteral("QToolTip { color: %1; background: %2; border: 1px solid %3; border-radius: %4px;"
                          " padding: 3px 5px; }\n")
        .arg(colorName(text), colorName(background), colorName(border))
        .arg(kMenuRadius);
}

// The style is asked for the indicator of a checked item only (see
// ApplicationStyle::drawPrimitive), so the empty ones are painted here. The empty
// check box repeats its image, which a style sheet couldn't give the color of the
// text; the radio button repeats what Fusion paints around its dot.
QString menuIndicatorStyle(const QColor &window, bool dark)
{
    const QColor base = dark ? window.darker(130) : QColor(Qt::white);
    const QColor text = dark ? QColor(0xF2, 0xF2, 0xF2) : QColor(0x25, 0x25, 0x25);
    // A size given to a subcontrol excludes its border, hence the 2 px less. The
    // check box is smaller than the radio button, and stands in the middle of its place.
    return QStringLiteral("QMenu::indicator { left: 6px; width: %1px; height: %1px; }\n"
                          "QMenu::indicator:non-exclusive { left: %2px; width: %3px; height: %3px; }\n"
                          "QMenu::indicator:non-exclusive:unchecked { width: %4px; height: %4px;"
                          " border: 1px solid %5; border-radius: %6px; }\n"
                          "QMenu::indicator:exclusive:unchecked { width: %7px; height: %7px;"
                          " border: 1px solid %8; border-radius: %9px; background: %10; }\n")
        .arg(kMenuIndicatorSize)
        .arg(6 + (kMenuIndicatorSize - kCheckBoxSize) / 2)
        .arg(kCheckBoxSize)
        .arg(kCheckBoxSize - 2)
        .arg(colorName(text))
        .arg(kCheckBoxRadius)
        .arg(kMenuIndicatorSize - 2)
        .arg(colorName(window.darker(150)))
        .arg(kMenuIndicatorSize / 2)
        .arg(colorName(base));
}

// Rounded blocks: every tool bar of a window (the way Visual Studio has them),
// the caption in the title bar, the lists, the groups and the text panels.
// Lists are put into a block of their own (#listBlock) and are transparent, so
// the corners of the block stay visible; their headers are the ones of the
// lists of SAM. A group is a block with its title as the header row.
QString blockStyle(const QColor &window, bool dark, const QColor &accent)
{
    const QColor toolBar = dark ? window.darker(102) : window.lighter(103);
    const QColor border = blockBorderColor(window, dark);
    const QColor caption = dark ? window.darker(105) : window.darker(103);
    // The text of the window, faded.
    const auto textAlpha = [dark](int alpha) {
        return dark ? QStringLiteral("rgba(242, 242, 242, %1)").arg(alpha)
                    : QStringLiteral("rgba(37, 37, 37, %1)").arg(alpha);
    };
    return QStringLiteral("QMainWindow > QToolBar, QToolBar#mainToolBar { background: %1; border: 1px solid %2;"
                          " border-radius: 4px; padding: 1px; spacing: 1px; }\n"
                          "QMainWindow > QToolBar { margin: 1px 4px; }\n"
                          "#titleBarCaption { background: %3; border: 1px solid %2; }\n"
                          "#listBlock, #textBlock { background: palette(base); border: 1px solid %2;"
                          " border-radius: 8px; }\n"
                          "#listBlock QAbstractItemView { background: transparent; border: none; }\n"
                          "#listBlock QListWidget { padding: 3px 0px; }\n"
                          "QHeaderView { background: transparent; border: none; }\n"
                          "QHeaderView::section { background: transparent; color: %4; border: none;"
                          " border-bottom: 1px solid %5; padding: 5px 10px; }\n"
                          "QGroupBox { background: palette(base); border: 1px solid %2; border-radius: 8px;"
                          " margin-top: 0px; padding: 30px 4px 4px 4px; }\n"
                          "QGroupBox::title { subcontrol-origin: padding; subcontrol-position: top left;"
                          " color: %4; padding: 8px 10px 5px 10px; }\n"
                          "QProgressBar { background: rgba(128, 128, 128, 50); border: none; border-radius: 4px; }\n"
                          "QProgressBar::chunk { background: %6; border-radius: 4px; }\n")
        .arg(colorName(toolBar), colorName(border), colorName(caption), textAlpha(150), textAlpha(dark ? 26 : 30))
        .arg(colorName(accent));
}

// Windows tells the windows when the accent color changes; the palette is
// rebuilt once all of them (and Qt) have had the message.
class AccentFilter : public QAbstractNativeEventFilter
{
public:
    bool nativeEventFilter(const QByteArray &, void *message, qintptr *) override
    {
        const MSG *msg = static_cast<const MSG *>(message);
        if (msg->message != WM_SETTINGCHANGE || msg->lParam == 0 || !g_systemAccent || m_pending ||
            std::wcscmp(reinterpret_cast<const wchar_t *>(msg->lParam), L"ImmersiveColorSet") != 0)
        {
            return false;
        }
        m_pending = true;
        QTimer::singleShot(0, qApp, [this] {
            m_pending = false;
            applyColorScheme(g_dark, g_systemAccent);
        });
        return false;
    }

private:
    bool m_pending = false;
};
// The labels of the inspector and the panels of Wave Quench.
QString viewStyle(const QColor &window, bool dark)
{
    const QString faded = dark ? QStringLiteral("rgba(242, 242, 242, 150)") : QStringLiteral("rgba(37, 37, 37, 150)");
    return QStringLiteral("QLabel#title { font-size: 12pt; font-weight: 600; }\n"
                          "QLabel#sectionTitle { color: %1; font-weight: 600; padding-top: 6px; }\n"
                          "QLabel#muted { color: %1; }\n"
                          "QLabel#warning { color: %2; }\n"
                          "QLabel#hint { color: %1; border: 1px dashed %3; border-radius: 6px; padding: 8px; }\n"
                          "#textBlock QPlainTextEdit { background: transparent; border: none; }\n"
                          "QSplitter::handle { background: transparent; }\n"
                          "QMainWindow::separator { background: transparent; width: 6px; height: 6px; }\n")
        .arg(faded, colorName(colors::modified()), colorName(blockBorderColor(window, dark).lighter(dark ? 160 : 100)));
}

// The panels of the window are cards on a darker ground (card.h); the lists
// in them lie on the card itself. The transport's play button is round and
// filled, the volume a thick bar.
QString cardStyle(const QColor &window, bool dark, const QColor &accent)
{
    const QColor ground = dark ? window.darker(128) : window.darker(108);
    const QColor head = dark ? window.lighter(112) : window.darker(103);
    const QColor border = blockBorderColor(window, dark);
    const QColor line = dark ? window.lighter(125) : window.darker(110);
    const QString tint = QStringLiteral("rgba(%1, %2, %3, 70)").arg(accent.red()).arg(accent.green()).arg(accent.blue());
    return QStringLiteral("QMainWindow#mainWindow { background: %1; }\n"
                          "#cardHead { background: %2; border: 1px solid %3; border-bottom: 1px solid %4;"
                          " border-top-left-radius: 8px; border-top-right-radius: 8px; }\n"
                          "#cardBody { background: palette(window); border: 1px solid %3; border-top: none;"
                          " border-bottom-left-radius: 8px; border-bottom-right-radius: 8px; }\n"
                          "#cardBody #listBlock, #cardBody #textBlock { background: transparent; border: none;"
                          " border-radius: 0px; }\n"
                          "QLabel#cardTitle { font-weight: 600; }\n"
                          "#primaryButton { background: %5; border: 1px solid %6; border-radius: 6px; padding: 3px 10px; }\n"
                          "#primaryButton:hover { background: %6; }\n"
                          "#primaryButton:pressed { background: %4; }\n"
                          "#primaryButton:disabled { background: transparent; border-color: %4; color: palette(mid); }\n"
                          "QToolBar #primaryButton { padding: 3px; }\n"
                          "QSlider#volume { width: 22px; }\n"
                          "QSlider#volume::groove:vertical { background: palette(base); width: 8px; border-radius: 4px; }\n"
                          "QSlider#volume::sub-page:vertical { background: palette(base); width: 8px; border-radius: 4px; }\n"
                          "QSlider#volume::add-page:vertical { background: %6; width: 8px; border-radius: 4px; }\n"
                          "QSlider#volume::handle:vertical { background: palette(window-text); height: 14px;"
                          " margin: 0px -3px; border-radius: 7px; }\n")
        .arg(colorName(ground), colorName(head), colorName(border), colorName(line), tint,
             colorName(accent));
}

// The buttons of buttons.h: each answers the mouse over it and a press.
QString buttonStyle(const QColor &window, bool dark, const QColor &accent)
{
    const QColor line = pillLine(window, dark);
    const QColor hover = pillHoverFill(window, dark);
    const QColor pressed = dark ? window.lighter(140) : window.darker(115);
    const QColor track = dark ? window.darker(125) : window.darker(106);
    const auto rgba = [](const QColor &color, int alpha) {
        return QStringLiteral("rgba(%1, %2, %3, %4)").arg(color.red()).arg(color.green()).arg(color.blue()).arg(alpha);
    };
    return QStringLiteral(
               "QToolButton#chip { background: transparent; border: 1px solid %1; border-radius: 11px;"
               " padding: 2px 11px; }\n"
               "QToolButton#chip:hover { background: %2; }\n"
               "QToolButton#chip:pressed { background: %3; }\n"
               "QToolButton#chip:checked { background: %5; border-color: %6; }\n"
               "QToolButton#chip:checked:hover { background: %7; }\n"
               "QFrame#segmented { background: %4; border: 1px solid %1; border-radius: 8px; }\n"
               "QToolButton#segment { background: transparent; border: none; border-radius: 6px;"
               " padding: 4px 10px; }\n"
               "QToolButton#segment:hover { background: %2; }\n"
               "QToolButton#segment:pressed { background: %3; }\n"
               "QToolButton#segment:checked { background: %5; font-weight: 600; }\n"
               "QToolButton#segment:checked:hover { background: %7; }\n"
               "QToolButton#segment:disabled, QToolButton#chip:disabled { color: palette(mid); }\n"
               "QToolButton#segment:checked:disabled { background: %2; }\n"
               "QToolButton#playButton { background: %6; border: none; border-radius: 23px; }\n"
               "QToolButton#playButton:hover { background: %8; }\n"
               "QToolButton#playButton:pressed { background: %9; }\n"
               "QToolButton#playButton:disabled { background: %1; }\n"
               "QToolButton#roundButton { background: transparent; border: 1px solid %1; border-radius: 17px; }\n"
               "QToolButton#roundButton:hover { background: %2; border-color: %6; }\n"
               "QToolButton#roundButton:pressed { background: %3; }\n"
               "QToolButton#roundButton:checked { background: %5; border-color: %6; }\n"
               "QToolButton#roundButton:checked:hover { background: %7; }\n")
        .arg(colorName(line), colorName(hover), colorName(pressed), colorName(track), rgba(accent, kPillCheckedAlpha),
             colorName(accent), rgba(accent, 110), colorName(accent.lighter(118)), colorName(accent.darker(115)));
}

// The tabs of page_tabs.h: the pills of drawTab as buttons, the names of the
// tabs that aren't current faded as CE_TabBarTabLabel does.
QString tabButtonStyle(const QColor &window, bool dark, const QColor &accent, const QColor &text)
{
    const auto rgba = [](const QColor &color, int alpha) {
        return QStringLiteral("rgba(%1, %2, %3, %4)").arg(color.red()).arg(color.green()).arg(color.blue()).arg(alpha);
    };
    return QStringLiteral("QToolButton#tab { background: transparent; border: 1px solid %6;"
                          " border-radius: 13px; padding: 4px 10px; color: %1; }\n"
                          "QToolButton#tab:hover { background: %2; color: %3; }\n"
                          "QToolButton#tab:checked { background: %4; border-color: %5; color: %3; }\n")
        .arg(rgba(text, kTabFadedAlpha), colorName(pillHoverFill(window, dark)), colorName(text),
             rgba(accent, kPillCheckedAlpha), colorName(accent), colorName(pillLine(window, dark)));
}
} // namespace

namespace colors
{
QColor text()
{
    return QApplication::palette().color(QPalette::WindowText);
}

QColor muted()
{
    return mix(QApplication::palette().color(QPalette::Window), text(), 150);
}

QColor modified()
{
    return g_dark ? QColor(0xF0, 0xC0, 0x71) : QColor(0xA8, 0x65, 0x00);
}

QColor added()
{
    return g_dark ? QColor(0x8F, 0xDC, 0xA0) : QColor(0x1E, 0x7B, 0x34);
}

QColor error()
{
    return g_dark ? QColor(0xF2, 0x8B, 0x82) : QColor(0xC4, 0x2B, 0x1C);
}

QColor event()
{
    return g_dark ? QColor(0xC5, 0x9B, 0xFF) : QColor(0x7A, 0x3E, 0xC2);
}

QColor action()
{
    return g_dark ? QColor(0x7F, 0xB0, 0xFF) : QColor(0x20, 0x56, 0xB8);
}

QColor container()
{
    return g_dark ? QColor(0x6F, 0xD3, 0xC8) : QColor(0x0E, 0x7C, 0x72);
}

QColor sound()
{
    return added();
}
} // namespace colors

QFont monoFont()
{
    QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    font.setPointSizeF(QApplication::font().pointSizeF());
    return font;
}

void installStyle(QApplication &app)
{
    QApplication::setStyle(new ApplicationStyle);
    app.installEventFilter(new StyleFilter(&app));
    app.installNativeEventFilter(new AccentFilter);
}

void applyColorScheme(bool dark, bool systemAccent)
{
    g_dark = dark;
    g_systemAccent = systemAccent;

    const QColor window = dark ? QColor(0x2B, 0x2B, 0x2B) : QColor(0xF0, 0xF0, 0xF0);
    const QColor menu = dark ? window.darker(115) : window.lighter(104);
    const QColor menuBorder = dark ? window.lighter(140) : window.darker(125);
    const QColor menuSelected = dark ? window.lighter(125) : window.darker(108);
    const QColor menuSeparator = dark ? window.lighter(130) : window.darker(112);

    // Selection and checked buttons, and the color of progress: the Windows
    // accent in either scheme, our blue where Windows gives none.
    QColor highlight = dark ? QColor(0x37, 0x63, 0xAD) : QColor(0x88, 0xBB, 0xFF);
    g_accent = QColor(0x3b, 0x82, 0xf6);
    if (const auto shades = systemAccent ? systemAccentShades() : std::nullopt)
    {
        // The shades Windows itself uses with each scheme.
        highlight = dark ? (*shades)[3] : (*shades)[0];
        g_accent = dark ? (*shades)[2] : (*shades)[3];
    }

    g_comboList = menu.lighter(110);
    g_comboListBorder = menuBorder;

    const QPalette palette = themePalette(window, dark, highlight);
    const QString sheet = menuStyle(menu, menuSelected, menuSeparator, menuBorder) + menuIndicatorStyle(window, dark) +
                          blockStyle(window, dark, g_accent) +
                          toolTipStyle(menu, dark ? QColor(0xE0, 0xE0, 0xE0) : QColor(0x25, 0x25, 0x25), menuBorder) +
                          viewStyle(window, dark) + cardStyle(window, dark, g_accent) +
                          buttonStyle(window, dark, g_accent) +
                          tabButtonStyle(window, dark, g_accent, palette.color(QPalette::WindowText));

    QApplication::setPalette(palette);
    qApp->setStyleSheet(sheet);
}
} // namespace wq::gui
