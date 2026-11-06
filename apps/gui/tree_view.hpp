#pragma once

#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QTreeView;

namespace wwiser {
class Field;
class Node;
class Object;
class Root;
}  // namespace wwiser

// Screen 2: the structure of one bank, a search through it and an editor
// for the selected field.

namespace wwgui {

class Inspector;
class Session;
class TreeModel;

class TreeView final : public QWidget {
    Q_OBJECT

public:
    explicit TreeView(Session& session, QWidget* parent = nullptr);

    void rebuild();
    void refresh();
    void show_bank(const wwiser::Root* bank);
    void select(const wwiser::Node* node);
    // HIRC object with that id in any bank; false if there is none.
    bool select_object(std::int64_t id);

private:
    QWidget* make_header();
    void fill_banks();
    void find_next();
    void show_details();
    void show_field(wwiser::Field& field);
    void show_node(const wwiser::Node& node);
    void add_hex(const wwiser::Field& field);
    void apply(wwiser::Field& field, const QString& text);

    Session& session_;
    TreeModel* model_ = nullptr;
    QTreeView* tree_ = nullptr;
    Inspector* inspector_ = nullptr;
    QComboBox* bank_ = nullptr;
    QLineEdit* search_ = nullptr;
    QLabel* found_ = nullptr;
};

}  // namespace wwgui
