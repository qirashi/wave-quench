#include "application.h"
#include "main_window.h"

#include <QApplication>
#include <QStringList>

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    wq::gui::initialize_application(app);

    wq::gui::MainWindow window;
    window.show();
    window.open(QApplication::arguments().mid(1));
    return QApplication::exec();
}
