#pragma once
#include <QMainWindow>

class QListWidget;
class QTabWidget;
class TablePage;
class ReaderView;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow();

private:
    qint64 currentWork() const;
    void refreshWorks(qint64 selectId = -1);
    void onWorkChanged();
    void newWork();
    void editWork();
    void deleteWork();
    void importWork();
    void exportWork();

    QListWidget *worksList_;
    QTabWidget *tabs_;
    ReaderView *reader_;
    TablePage *words_;
    TablePage *sentences_;
    TablePage *grammar_;
};
