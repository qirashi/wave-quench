#pragma once

#include <QDialog>

#include <functional>

class QLabel;
class QProgressBar;
class QPushButton;

// The one window for long work: the program's title bar, a line of text, the
// percent and a thin bar; a gliding bar while the total is unknown. With a
// stop action it has "Остановить", and closing the window stops the work too;
// without one it can't be closed until finish(). Window modal: the open files stay as they
// are while a worker reads them.

namespace wq::gui {

class BusyBar;

class ProgressWindow : public QDialog {
public:
    // `stop` is called once, on the first request; empty: the work can't be stopped.
    ProgressWindow(const QString& title, const QString& text, QWidget* parent, std::function<void()> stop = {});

    void set_text(const QString& text);
    // A total of 0: unknown, the gliding bar.
    void set_progress(qint64 done, qint64 total);
    // The work is over: the window closes. Any other close is a request to stop.
    void finish();

protected:
    void closeEvent(QCloseEvent* event) override;
    void reject() override;

private:
    void request_stop();

    QLabel* text_ = nullptr;
    QLabel* percent_ = nullptr;
    QProgressBar* bar_ = nullptr;
    BusyBar* busy_ = nullptr;
    QPushButton* stop_button_ = nullptr;
    std::function<void()> stop_;
    bool stopping_ = false;
    bool finished_ = false;
};

}  // namespace wq::gui
