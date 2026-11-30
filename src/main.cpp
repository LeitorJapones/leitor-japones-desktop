#include <QApplication>
#include <QIcon>
#include <QDebug>
#include <QFile>

#include "database.h"
#include "mainwindow.h"

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);

    QApplication::setOrganizationName("LeitorJapones");
    QApplication::setApplicationName("LeitorJapones");

    // Verifica se o recurso existe
    qDebug() << "Recurso existe:"
             << QFile::exists(":/icons/app.png");

    // Carrega o ícone
    QIcon appIcon(":/icons/app.png");

    qDebug() << "Ícone nulo:" << appIcon.isNull();
    qDebug() << "Tamanhos disponíveis:"
             << appIcon.availableSizes();

    QApplication::setWindowIcon(appIcon);

    if (!Database::open())
        return 1;

    MainWindow w;

    w.setWindowIcon(appIcon);
    w.resize(1200, 800);
    w.show();

    return app.exec();
}