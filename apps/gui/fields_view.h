#pragma once

#include <QWidget>

#include <cstdint>

class QComboBox;
class QLabel;
class QLineEdit;
class QTreeView;

namespace wwiser {
class Field;
class FieldRef;
class LutFormatter;
class Node;
class Object;
}  // namespace wwiser

// The fields of a bank or of one object as wwiser reads them, a search
// through them and the editor of the selected field beside the tree.

namespace wq::gui {

class FieldsModel;
class Inspector;
class Session;

class FieldsView final : public QWidget {
    Q_OBJECT

public:
    explicit FieldsView(Session& session, QWidget* parent = nullptr);

    // A bank or an object; nullptr empties the view.
    void set_root(const wwiser::Node* root);
    void refresh();
    void select(const wwiser::Node* node);

signals:
    // "Go to the object" of an id field.
    void navigate(const wwiser::Object* object);

private:
    QWidget* make_header();
    void find_next();
    void show_details();
    void show_field(const wwiser::FieldRef& field);
    QComboBox* value_list(const wwiser::FieldRef& field, const wwiser::LutFormatter& names);
    void show_node(const wwiser::Node& node);
    void add_hex(const wwiser::Field& field);

    Session& session_;
    FieldsModel* model_ = nullptr;
    QTreeView* tree_ = nullptr;
    Inspector* inspector_ = nullptr;
    QLineEdit* search_ = nullptr;
    QLabel* found_ = nullptr;
};

}  // namespace wq::gui
