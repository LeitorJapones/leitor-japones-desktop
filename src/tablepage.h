#pragma once
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QPainter>
#include <QStyleOptionHeader>
#include <QTimer>
#include <QFontMetrics>
#include <QMessageBox>
#include <QPushButton>
#include <QSqlRecord>
#include <QSqlTableModel>
#include <QStringConverter>
#include <QTableView>
#include <QTextStream>
#include <QVBoxLayout>
#include <QWidget>
#include <functional>

#include "database.h"
#include "recorddialog.h"
#include "sentenceimport.h"
#include "wordimport.h"
#include <QFileInfo>

// Cabeçalho com quebra automática, mantendo o desenho do tema Qt.
class WrappedHeader : public QHeaderView {
public:
    explicit WrappedHeader(QWidget *parent = nullptr)
        : QHeaderView(Qt::Horizontal, parent) {
        setDefaultAlignment(Qt::AlignCenter);
        setMinimumSectionSize(100);
        auto *timer = new QTimer(this);
        timer->setSingleShot(true);
        connect(timer, &QTimer::timeout, this, [this] { adjustHeight(); });
        connect(this, &QHeaderView::sectionResized, this,
                [timer](int, int, int) { timer->start(0); });
        connect(this, &QHeaderView::geometriesChanged, this,
                [timer] { timer->start(0); });
        timer->start(0);
    }

protected:
    void paintSection(QPainter *p, const QRect &rect, int logical) const override {
        if (!rect.isValid() || !model()) return;
        QStyleOptionHeader option;
        initStyleOption(&option);
        initStyleOptionForIndex(&option, logical);
        option.rect = rect;
        const QString text = option.text;
        option.text.clear();
        p->save();
        style()->drawControl(QStyle::CE_Header, &option, p, this);
        p->setFont(font());
        p->setPen(option.palette.color(QPalette::ButtonText));
        p->setClipRect(rect);
        p->drawText(rect.adjusted(6, 4, -6, -4),
                    Qt::AlignCenter | Qt::TextWordWrap, text);
        p->restore();
    }

private:
    void adjustHeight() {
        if (!model()) return;
        const QFontMetrics fm(font());
        int height = fm.height() + 12;
        for (int i = 0; i < count(); ++i) {
            if (isSectionHidden(i)) continue;
            const QString text = model()->headerData(i, Qt::Horizontal).toString();
            const QRect bounds = fm.boundingRect(
                QRect(0, 0, qMax(1, sectionSize(i) - 12), 10000),
                Qt::AlignCenter | Qt::TextWordWrap, text);
            height = qMax(height, bounds.height() + 12);
        }
        if (minimumHeight() != height || maximumHeight() != height)
            setFixedHeight(height);
        viewport()->update();
    }
};

// Modelo que permite começar a arrastar uma linha. A reordenação em si é feita pela
// TablePage (gravando a coluna "position"), então o modelo nunca remove linhas sozinho.
class RowModel : public QSqlTableModel {
public:
    using QSqlTableModel::QSqlTableModel;
    Qt::ItemFlags flags(const QModelIndex &i) const override {
        return QSqlTableModel::flags(i) | Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled;
    }
    Qt::DropActions supportedDropActions() const override { return Qt::MoveAction; }
    bool removeRows(int, int, const QModelIndex & = QModelIndex()) override { return false; }
};

// Tabela que avisa (rowDropped) quando uma linha é solta em outra posição.
class RowDragView : public QTableView {
    Q_OBJECT
public:
    using QTableView::QTableView;

signals:
    void rowDropped(int from, int to);  // "to" = posição de inserção, antes da retirada

protected:
    void dropEvent(QDropEvent *e) override {
        if (!currentIndex().isValid()) {
            e->ignore();
            return;
        }
        const int from = currentIndex().row();
        const QModelIndex idx = indexAt(e->position().toPoint());
        int to = model()->rowCount();  // soltou no espaço vazio: vai para o fim
        if (idx.isValid()) to = idx.row() + (dropIndicatorPosition() == BelowItem ? 1 : 0);

        e->setDropAction(Qt::IgnoreAction);  // quem move somos nós; o Qt não deve apagar nada
        e->accept();
        stopAutoScroll();
        setState(QAbstractItemView::NoState);
        viewport()->update();
        emit rowDropped(from, to);
    }
};

// Uma aba com tabela + botões Adicionar / Editar / Excluir para uma tabela do banco,
// sempre filtrada pela obra selecionada.
class TablePage : public QWidget {
    Q_OBJECT
public:
    TablePage(const QString &table, const QList<FieldSpec> &fields, const QString &orderBy,
              bool canImport = false, bool canReorder = false, QWidget *parent = nullptr)
        : QWidget(parent), table_(table), fields_(fields) {
        view_ = new RowDragView;
        view_->setHorizontalHeader(new WrappedHeader(view_));
        view_->setSelectionBehavior(QAbstractItemView::SelectRows);
        view_->setSelectionMode(QAbstractItemView::SingleSelection);
        view_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        view_->setWordWrap(true);
        view_->setTextElideMode(Qt::ElideNone);
        view_->verticalHeader()->hide();  // evita duplicar a coluna Nº
        view_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);

        if (canReorder) {  // arrastar uma linha para cima ou para baixo muda a ordem
            view_->setDragEnabled(true);
            view_->setAcceptDrops(true);
            view_->viewport()->setAcceptDrops(true);
            view_->setDropIndicatorShown(true);
            view_->setDragDropOverwriteMode(false);
            view_->setDragDropMode(QAbstractItemView::InternalMove);
            view_->setDefaultDropAction(Qt::MoveAction);
            connect(view_, &RowDragView::rowDropped, this, &TablePage::reorder);
        }

        model_ = new RowModel(this);
        model_->setTable(table);
        model_->setSort(model_->fieldIndex(orderBy), Qt::AscendingOrder);
        view_->setModel(model_);

        // Mostra só as colunas do formulário (esconde id, work_id, position...)
        for (int i = 0; i < model_->columnCount(); ++i) {
            const QString name = model_->record().fieldName(i);
            bool shown = false;
            for (const FieldSpec &f : fields_) {
                if (f.column == name) {
                    model_->setHeaderData(i, Qt::Horizontal, f.label);
                    shown = true;
                }
            }
            view_->setColumnHidden(i, !shown);
        }

        // Mantém a ordem do formulário mesmo em bancos migrados (ALTER TABLE
        // acrescenta a coluna nova ao final da estrutura física).
        QHeaderView *header = view_->horizontalHeader();
        int target = 0;
        for (const FieldSpec &f : fields_) {
            const int logical = model_->fieldIndex(f.column);
            if (logical >= 0) header->moveSection(header->visualIndex(logical), target++);
        }

        if (table_ == "sentences") {
            const int number = model_->fieldIndex("number");
            if (number >= 0) {
                header->setMinimumSectionSize(60);
                header->setSectionResizeMode(number, QHeaderView::Fixed);
                const QFontMetrics fm(view_->font());
                header->resizeSection(number, qMax(90, fm.horizontalAdvance("99999999") + 20));
            }
        }

        // Recalcula a altura das linhas após redimensionar a tabela.
        auto *rowResizeTimer = new QTimer(this);
        rowResizeTimer->setSingleShot(true);
        connect(header, &QHeaderView::sectionResized, this,
                [rowResizeTimer](int, int, int) { rowResizeTimer->start(120); });
        connect(rowResizeTimer, &QTimer::timeout, view_, &QTableView::resizeRowsToContents);

        auto *add = new QPushButton("Adicionar");
        auto *edit = new QPushButton("Editar");
        auto *del = new QPushButton("Excluir");
        auto *bar = new QHBoxLayout;
        bar->addWidget(add);
        bar->addWidget(edit);
        bar->addWidget(del);
        if (table_ == "words") {
            auto *imp = new QPushButton("Importar palavras…");
            imp->setToolTip("Importar CSV ou TSV de vocabulário");
            connect(imp, &QPushButton::clicked, this, &TablePage::importWords);
            bar->addWidget(imp);
        }
        if (canImport) {
            auto *imp = new QPushButton("Importar frases…");
            imp->setToolTip("Importar TXT, CSV ou TSV com pré-visualização");
            connect(imp, &QPushButton::clicked, this, &TablePage::importText);
            bar->addWidget(imp);
        }
        bar->addStretch();

        auto *lay = new QVBoxLayout(this);
        lay->addLayout(bar);
        lay->addWidget(view_);

        connect(add, &QPushButton::clicked, this, &TablePage::add);
        connect(edit, &QPushButton::clicked, this, &TablePage::edit);
        connect(del, &QPushButton::clicked, this, &TablePage::remove);
        connect(view_, &QTableView::doubleClicked, this, &TablePage::edit);
    }

    // Ajuste opcional do formulário (usado para ligar o botão do Jisho)
    void setDialogHook(std::function<void(RecordDialog *, qint64)> hook) {
        hook_ = std::move(hook);
    }

    void setWork(qint64 id) {
        work_ = id;
        model_->setFilter(QString("work_id=%1").arg(id));
        refresh();
    }

signals:
    void changed();

private:
    qint64 currentId() const {
        const QModelIndex idx = view_->currentIndex();
        if (!idx.isValid()) return -1;
        return model_->data(model_->index(idx.row(), model_->fieldIndex("id"))).toLongLong();
    }

    void refresh() {
        model_->select();
        while (model_->canFetchMore()) model_->fetchMore();  // todas as linhas, não só as 256 primeiras
        view_->resizeRowsToContents();
    }

    // Move a linha "from" para a posição "to" e regrava a coluna position (1, 2, 3...)
    void reorder(int from, int to) {
        const int n = model_->rowCount();
        if (from < 0 || from >= n || to < 0 || to > n) return;

        QList<qint64> ids;
        for (int r = 0; r < n; ++r)
            ids << model_->data(model_->index(r, model_->fieldIndex("id"))).toLongLong();

        const qint64 moved = ids.takeAt(from);
        if (to > from) --to;  // a retirada deslocou tudo uma posição para cima
        ids.insert(to, moved);

        auto db = QSqlDatabase::database();
        if (!db.transaction()) { done(db.lastError().text()); return; }
        QSqlQuery q;
        q.prepare("UPDATE sentences SET position=:p WHERE id=:id AND work_id=:w");
        for (int i = 0; i < ids.size(); ++i) {
            q.bindValue(":p", i + 1);
            q.bindValue(":id", ids[i]);
            q.bindValue(":w", work_);
            if (!q.exec()) {
                const QString e = q.lastError().text();
                db.rollback(); done(e); return;
            }
        }
        const QString error = Database::renumberSentences(work_);
        if (!error.isEmpty()) { db.rollback(); done(error); return; }
        if (!db.commit()) {
            const QString e = db.lastError().text();
            db.rollback(); done(e); return;
        }

        refresh();
        view_->selectRow(to);
        emit changed();
    }

    void done(const QString &error) {
        if (!error.isEmpty()) QMessageBox::warning(this, "Erro", error);
        refresh();
        emit changed();
    }

    void add() {
        if (work_ < 0) return;
        RecordDialog dlg("Adicionar", fields_, {}, this);
        if (hook_) hook_(&dlg, work_);
        if (dlg.exec() != QDialog::Accepted) return;
        QVariantMap v = dlg.values();
        v["work_id"] = work_;
        if (table_ == "sentences") {
            v["position"] = Database::nextPosition(work_);  // ordem de leitura (muda ao arrastar)
            v["number"] = Database::nextNumber(work_);      // número visível da frase
        }
        done(Database::insertRow(table_, v));
    }

    void edit() {
        const qint64 id = currentId();
        if (id < 0) return;
        RecordDialog dlg("Editar", fields_, Database::record(table_, id), this);
        if (hook_) hook_(&dlg, work_);
        if (dlg.exec() != QDialog::Accepted) return;
        done(Database::updateRow(table_, id, dlg.values()));
    }

    void remove() {
        const qint64 id = currentId();
        if (id < 0) return;
        if (QMessageBox::question(this, "Excluir", "Excluir o registro selecionado?") !=
            QMessageBox::Yes)
            return;
        done(table_ == "sentences" ? Database::deleteSentence(id)
                                   : Database::deleteRow(table_, id));
    }

    // Importa frases e traduções sem alterar os registros existentes.
    void importText() {
        if (work_ < 0) return;
        const QString path = QFileDialog::getOpenFileName(this, "Importar frases", {},
            "Frases (*.txt *.csv *.tsv);;Texto (*.txt);;CSV (*.csv);;TSV (*.tsv)");
        if (path.isEmpty()) return;
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) { QMessageBox::warning(this, "Importar", f.errorString()); return; }
        constexpr qint64 limit = 32 * 1024 * 1024;
        if (f.size() > limit) { QMessageBox::warning(this, "Importar", "Arquivo maior que 32 MiB."); return; }
        const QByteArray bytes = f.read(limit + 1);
        if (f.error() != QFileDevice::NoError || bytes.size() > limit) { QMessageBox::warning(this, "Importar", "Falha de leitura ou arquivo muito grande."); return; }
        QStringDecoder decoder(QStringDecoder::Utf8);
        QString text = decoder(bytes);
        if (decoder.hasError()) { QMessageBox::warning(this, "Importar", "Arquivo inválido. Salve em UTF-8."); return; }
        if (text.startsWith(QChar(0xFEFF))) text.remove(0,1);
        const QString ext = QFileInfo(path).suffix().toLower();
        SentenceImport::Rows rows; bool skip = false;
        if (!SentenceImport::preview(this, text, ext == "txt", ext == "tsv", rows, skip)) return;
        qsizetype added=0, ignored=0;
        const QString error = SentenceImport::save(work_, rows, skip, added, ignored);
        if (!error.isEmpty()) { QMessageBox::warning(this, "Importar", error); return; }
        refresh(); emit changed();
        QMessageBox::information(this, "Importar", QString("%1 frases adicionadas. %2 ignoradas.").arg(added).arg(ignored));
    }

    void importWords() {
        if (work_ < 0) return;
        const QString path = QFileDialog::getOpenFileName(this, "Importar palavras", {},
            "Vocabulário (*.csv *.tsv);;CSV (*.csv);;TSV (*.tsv)");
        if (path.isEmpty()) return;
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) { QMessageBox::warning(this, "Importar", f.errorString()); return; }
        constexpr qint64 limit = 32 * 1024 * 1024;
        if (f.size() > limit) { QMessageBox::warning(this, "Importar", "Arquivo maior que 32 MiB."); return; }
        const QByteArray bytes = f.read(limit + 1);
        if (f.error() != QFileDevice::NoError || bytes.size() > limit) { QMessageBox::warning(this, "Importar", "Falha de leitura ou arquivo muito grande."); return; }
        QStringDecoder decoder(QStringDecoder::Utf8);
        QString text = decoder(bytes);
        if (decoder.hasError()) { QMessageBox::warning(this, "Importar", "Arquivo inválido. Salve em UTF-8."); return; }
        if (text.startsWith(QChar(0xFEFF))) text.remove(0,1);
        WordImport::Rows rows; bool skip = true;
        if (!WordImport::preview(this, work_, text, QFileInfo(path).suffix().toLower() == "tsv", rows, skip)) return;
        qsizetype added=0, ignored=0;
        const QString error=WordImport::save(work_, rows, skip, added, ignored);
        if (!error.isEmpty()) { QMessageBox::warning(this,"Importar",error); return; }
        refresh(); emit changed();
        QMessageBox::information(this,"Importar",QString("%1 palavras adicionadas. %2 ignoradas.").arg(added).arg(ignored));
    }

    QString table_;
    QList<FieldSpec> fields_;
    QSqlTableModel *model_;
    RowDragView *view_;
    std::function<void(RecordDialog *, qint64)> hook_;
    qint64 work_ = -1;
};
