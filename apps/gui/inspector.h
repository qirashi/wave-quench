#pragma once

#include <QString>
#include <QWidget>

#include <cstdint>
#include <span>
#include <vector>

class QFormLayout;
class QGroupBox;
class QHBoxLayout;
class QLabel;
class QVBoxLayout;

// The right-hand panel of the views: a title, then sections as rounded
// groups of name/value rows and notes, and buttons between them; rebuilt for
// each selection.

namespace wq::gui {

class Inspector final : public QWidget {
    Q_OBJECT

public:
    explicit Inspector(QWidget* parent = nullptr);

    void clear();
    // Groups side by side in that many columns, until the next clear().
    void set_columns(int count);
    void set_title(const QString& title, const QString& subtitle = {});
    // Starts a group; rows and texts go into it until a widget is added.
    void add_section(const QString& title);
    QLabel* add_row(const QString& label, const QString& value, bool mono = false);
    // A row with an editor or a button instead of the value.
    void add_row(const QString& label, QWidget* widget);
    // In the open group, or under the title. Styles: muted, warning, hint.
    QLabel* add_text(const QString& text, const QString& style = QStringLiteral("muted"));
    // Buttons and editors: after the groups, or into the open one.
    void add_widget(QWidget* widget, bool in_group = false);
    // Codec, channels, rate and length from the header of a .wem.
    void add_wem_rows(std::span<const std::uint8_t> bytes, bool start_only = false);
    void finish();  // pushes the content up

private:
    QVBoxLayout* target();
    QFormLayout* rows();

    QVBoxLayout* content_ = nullptr;
    QHBoxLayout* columns_row_ = nullptr;  // the columns, made at the first group
    std::vector<QVBoxLayout*> columns_;
    int column_count_ = 1;
    int groups_ = 0;
    QGroupBox* group_ = nullptr;   // the open group
    QFormLayout* rows_ = nullptr;  // its rows since the last text
    QWidget* body_ = nullptr;
};

}  // namespace wq::gui
