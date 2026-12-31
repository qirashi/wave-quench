#include "player_window.h"
#include "single_instance.h"

#include "application.h"
#include "file_associations.h"
#include "gui_text.h"

#include <QApplication>
#include <QGuiApplication>
#include <QIcon>
#include <QStringList>

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    const QStringList args = QApplication::arguments().mid(1);
#ifdef _WIN32
    if (args.contains(QStringLiteral("--associations"))) {
        wq::gui::initialize_application(app);
        QGuiApplication::setApplicationDisplayName(wq::gui::tx(wq::i18n::Text::PlayerTitle));
        QApplication::setWindowIcon(QIcon(QStringLiteral(":/player/WaveQuenchPlayer.ico")));
        wq::player::show_file_associations_dialog(nullptr);
        return 0;
    }
#endif
    wq::player::SingleInstance instance(QStringLiteral("WaveQuenchPlayer_SingleInstance"));
    if (!instance.acquire_or_forward(args)) {
        return 0;
    }

    wq::gui::initialize_application(app);
    QGuiApplication::setApplicationDisplayName(wq::gui::tx(wq::i18n::Text::PlayerTitle));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/player/WaveQuenchPlayer.ico")));

    wq::player::PlayerWindow window;
    QObject::connect(&instance, &wq::player::SingleInstance::received, &window,
                     &wq::player::PlayerWindow::activate_from_external);
    window.show();
    if (!args.isEmpty()) {
        window.open_paths(args);
    }
    return QApplication::exec();
}
