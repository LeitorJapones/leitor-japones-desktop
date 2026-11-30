#include <QApplication>

#include "database.h"
#include "mainwindow.h"

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    // Os nomes definem a pasta de dados (~/.local/share/LeitorJapones/LeitorJapones)
    QApplication::setOrganizationName("LeitorJapones");
    QApplication::setApplicationName("LeitorJapones");

    if (!Database::open()) return 1;

    MainWindow w;
    w.resize(1200, 800);
    w.show();
    return app.exec();
}
