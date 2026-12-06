#pragma once

#include <wwiser/log.h>

#include <QString>
#include <QVector>
#include <QWidget>

class QCheckBox;
class QPlainTextEdit;

// The log under the views: every message, or only warnings and errors.

namespace wq::gui {

class LogView final : public QWidget {
public:
    explicit LogView(QWidget* parent = nullptr);

    void add(wwiser::LogLevel level, const QString& text);

protected:
    void changeEvent(QEvent* event) override;

private:
    struct Entry {
        wwiser::LogLevel level;
        QString text;
    };

    void refill();
    void append(const Entry& entry);
    bool shown(const Entry& entry) const;
    void clear();

    QPlainTextEdit* text_ = nullptr;
    QCheckBox* only_problems_ = nullptr;
    QVector<Entry> entries_;
};

}  // namespace wq::gui
