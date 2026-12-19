#pragma once

#include <QApplication>
#include <QWidget>

namespace wq::gui {

// Before widgets inside `holder` hide or go: if one of them has the focus,
// `holder` takes it. Passed on by Qt to the next widget of the window
// instead, it could make a list there choose its first row and show another
// thing while `holder` is being changed.
inline void hold_focus(QWidget& holder) {
    if (holder.isAncestorOf(QApplication::focusWidget())) {
        if (holder.focusPolicy() == Qt::NoFocus) {
            holder.setFocusPolicy(Qt::ClickFocus);
        }
        holder.setFocus(Qt::OtherFocusReason);
    }
}

}  // namespace wq::gui
