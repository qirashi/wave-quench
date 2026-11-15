#pragma once

#include <QSortFilterProxyModel>

#include <cstdint>

// The explorer's filter: rows by name or id, all files or only the changed
// ones. A search may stay among the names of files and folders: the objects
// of a bank are then never read for it, which is quick on a big game.

namespace wq::gui {

class ExplorerModel;

class ExplorerFilter final : public QSortFilterProxyModel {
public:
    enum class Show : std::uint8_t { All, Changed };             // in the order of the menu
    enum class Scope : std::uint8_t { Everywhere, FileNames };  // in the order of the menu

    ExplorerFilter(ExplorerModel& model, QObject* parent);

    void set(const QString& text, Show show, Scope scope);

protected:
    bool filterAcceptsRow(int row, const QModelIndex& parent) const override;

private:
    bool matches(const QModelIndex& index) const;
    bool matches_below(const QModelIndex& index) const;

    const ExplorerModel& model_;
    QString text_;
    Show show_ = Show::All;
    Scope scope_ = Scope::Everywhere;
};

}  // namespace wq::gui
