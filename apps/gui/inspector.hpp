#pragma once

#include <QString>
#include <QWidget>

#include <cstdint>
#include <span>

class QFormLayout;
class QGroupBox;
class QLabel;
class QVBoxLayout;

// The right-hand panel of the views: a title, then sections as rounded
// groups of name/value rows and notes, and buttons between them; rebuilt for
// each selection.

namespace wwgui {

class Inspector final : public QWidget {
    Q_OBJECT

public:
    explicit Inspector(QWidget* parent = nullptr);

    void clear();
    void set_title(const QString& title, const QString& subtitle = {});
    // Starts a group; rows and texts go into it until a widget is added.
    void add_section(const QString& title);
    QLabel* add_row(const QString& label, const QString& value, bool mono = false);
    // In the open group, or under the title. Styles: muted, warning, hint.
    QLabel* add_text(const QString& text, const QString& style = QStringLiteral("muted"));
    // Buttons and editors: after the groups, or into the open one.
    void add_widget(QWidget* widget, bool in_group = false);
    // Codec, channels, rate and length from the header of a .wem.
    void add_wem_rows(std::span<const std::uint8_t> bytes, bool start_only = false);
    void finish();  // pushes the content up

private:
    QVBoxLayout* target();

    QVBoxLayout* content_ = nullptr;
    QGroupBox* group_ = nullptr;   // the open group
    QFormLayout* rows_ = nullptr;  // its rows since the last text
    QWidget* body_ = nullptr;
};

}  // namespace wwgui
