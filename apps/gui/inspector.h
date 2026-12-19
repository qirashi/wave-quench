#pragma once

#include <QString>
#include <QWidget>

#include <cstdint>
#include <span>
#include <vector>

class QFormLayout;
class QFrame;
class QHBoxLayout;
class QLabel;
class QScrollArea;
class QToolButton;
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
    void add_band(const QString& title, const QString& key);
    void set_title(const QString& title, const QString& subtitle = {});
    // Starts a group; rows and texts go into it until a widget is added.
    void add_section(const QString& title);
    QLabel* add_row(const QString& label, const QString& value, bool mono = false);
    // A row with an editor or a button instead of the value; returns its label.
    QLabel* add_row(const QString& label, QWidget* widget);
    // In the open group, or under the title.
    QLabel* add_text(const QString& text, const QString& style = QStringLiteral("muted"));
    void add_hint(const QString& text);
    // Buttons and editors: after the groups, or into the open one.
    void add_widget(QWidget* widget, bool in_group = false);
    // Codec, channels, rate and length from the header of a .wem.
    void add_wem_rows(std::span<const std::uint8_t> bytes, bool start_only = false);
    void finish();  // pushes the content up

private:
    struct Band {
        QWidget* header;
        QWidget* panel;
        QHBoxLayout* row;
        std::vector<QFrame*> groups;
        int column_count = 0;
    };

    bool eventFilter(QObject* watched, QEvent* event) override;
    void reflow_groups();
    void reflow_band(Band& band, int available);
    QVBoxLayout* section_container() const;
    QVBoxLayout* target();
    QFormLayout* rows();

    QVBoxLayout* content_ = nullptr;
    QHBoxLayout* columns_row_ = nullptr;  // the columns, made at the first group
    std::vector<QVBoxLayout*> columns_;
    int column_count_ = 1;
    int groups_ = 0;
    bool finished_ = false;
    std::vector<Band> bands_;
    QFrame* group_ = nullptr;  // the open group
    QHBoxLayout* group_header_ = nullptr;
    QToolButton* group_info_ = nullptr;
    QFormLayout* rows_ = nullptr;  // its rows since the last text
    QWidget* body_ = nullptr;
    QScrollArea* scroll_ = nullptr;
};

}  // namespace wq::gui
