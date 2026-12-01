#include "mainwindow.h"
#include "workarchive.h"
#include <QFileDialog>
#include <QMenuBar>
#include <QMenu>
#include <QAction>

#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QSplitter>
#include <QSizePolicy>
#include <QTimer>
#include <QStatusBar>
#include <QTabWidget>
#include <QVBoxLayout>

#include "database.h"
#include "readerview.h"
#include "recorddialog.h"
#include "tablepage.h"

namespace {

const QList<FieldSpec> kWorkFields = {
    {"title", "Título original", FieldSpec::Line, true},
    {"title_translated", "Título traduzido", FieldSpec::Line, false},
    {"author", "Autor", FieldSpec::Line, false},
    {"cover_path", "Capa", FieldSpec::Image, false},
};

const QList<FieldSpec> kWordFields = {
    {"surface", "Palavra (como aparece no texto)", FieldSpec::Line, true},
    
    {"reading", "Leitura (furigana)", FieldSpec::Line, false},
    {"word_class", "Classe de palavra", FieldSpec::Combo, false,
    {
        "Substantivo", 
        "Substantivo verbal (サ変名詞)",
        "Verbo",
        "Verbo Godan (五段動詞)",
        "Verbo Ichidan (一段動詞)",
        "Verbo Suru (サ変動詞)",
        "Verbo Kuru (カ変動詞)",
        "Adjetivo-i",
        "Adjetivo-na",
        "Adjetivo pré-nominal (連体詞)",
        "Advérbio",
        "Pronome",
        "Partícula",
        "Conjunção",
        "Interjeição",
        "Contador",
        "Expressão",
        "Outro"}},
    {"dictionary_form", "Forma de dicionário", FieldSpec::Line, false},
    {"word_form", "Forma (verbos e adjetivos)", FieldSpec::Combo, false,
    {
        "Básica (dicionário)",
        "Radical da forma ます",
        "Passiva",
        "Causativa",
        "Causativa-passiva",
        "Potencial",
        "Volitiva",
        "Imperativa",
        "Proibitiva",
        "Negativa",
        "Passado",
        "Forma て",
        "Condicional ば",
        "Condicional たら",
        "Desiderativa (〜たい)",
        "Outra"
 }},
    {"translation_pt", "Tradução (português)", FieldSpec::Line, false},
    {"gloss_en", "Significados em inglês (Jisho)", FieldSpec::Multi, false},
    {"sentence_number", "Frase de origem", FieldSpec::Choice, false},
};

const QList<FieldSpec> kSentenceFields = {
    {"number", "Nº", FieldSpec::Line, false, {}, /*inForm=*/false},
    {"jp", "Frase em japonês", FieldSpec::Multi, true},
    {"pt_literal", "Português (literal)", FieldSpec::Multi, false},
    {"pt_natural", "Português (natural)", FieldSpec::Multi, false},
    {"en_literal", "Inglês (literal)", FieldSpec::Multi, false},
    {"en_natural", "Inglês (natural)", FieldSpec::Multi, false},
};

const QList<FieldSpec> kGrammarFields = {
    {"category", "Categoria", FieldSpec::Combo, false,
     {"Estrutura", "Partícula", "Forma verbal", "Expressão", "Conjunção", "Outro"}},
    {"pattern", "Item (ex.: ～てしまう, は, 受身形)", FieldSpec::Line, true},
    {"explanation", "Explicação de como funciona", FieldSpec::Multi, false},
};

}  // namespace

MainWindow::MainWindow() {
    setWindowTitle("Leitor de japonês");

    // ---- painel esquerdo: obras ----
    worksList_ = new QListWidget;
    worksList_->setIconSize(QSize(48, 64));
    worksList_->setMinimumWidth(0);
    worksList_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    worksList_->setTextElideMode(Qt::ElideRight);
    auto *newBtn = new QPushButton("Nova");
    auto *editBtn = new QPushButton("Editar");
    auto *delBtn = new QPushButton("Excluir");
    auto *workBar = new QHBoxLayout;
    workBar->addWidget(newBtn);
    workBar->addWidget(editBtn);
    workBar->addWidget(delBtn);

    auto *left = new QWidget;
    left->setMinimumWidth(105);
    left->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto *leftLay = new QVBoxLayout(left);
    leftLay->addWidget(new QLabel("<b>Obras</b>"));
    leftLay->addWidget(worksList_);
    leftLay->addLayout(workBar);

    // ---- aba de leitura ----
    reader_ = new ReaderView;
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setWidget(reader_);

    auto *furiBox = new QCheckBox("Furigana");
    furiBox->setChecked(true);
    auto *modeBox = new QComboBox;
    modeBox->addItems({"Tradução natural", "Tradução literal", "Ocultar tradução"});
    auto *readBar = new QHBoxLayout;
    readBar->addWidget(furiBox);
    readBar->addWidget(modeBox);
    readBar->addStretch();

    auto *readPage = new QWidget;
    auto *readLay = new QVBoxLayout(readPage);
    readLay->addLayout(readBar);
    readLay->addWidget(scroll);

    // ---- abas de CRUD ----
    words_ = new TablePage("words", kWordFields, "surface");
    words_->setDialogHook([](RecordDialog *d, qint64 workId) {
        attachJisho(d);
        attachWordRules(d);
        attachSentenceChoices(d, workId);
    });
    sentences_ = new TablePage("sentences", kSentenceFields, "position",
                               /*canImport=*/true, /*canReorder=*/true);
    grammar_ = new TablePage("grammar", kGrammarFields, "category");

    tabs_ = new QTabWidget;
    tabs_->addTab(readPage, "Leitura");
    tabs_->addTab(words_, "Palavras");
    tabs_->addTab(sentences_, "Frases");
    tabs_->addTab(grammar_, "Gramática");

    auto *split = new QSplitter;
    split->addWidget(left);
    split->addWidget(tabs_);
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    split->setCollapsible(0, true);
    split->setCollapsible(1, false);
    split->setSizes({260, 900});
    setCentralWidget(split);

    // ---- ligações ----
    connect(newBtn, &QPushButton::clicked, this, &MainWindow::newWork);
    connect(editBtn, &QPushButton::clicked, this, &MainWindow::editWork);
    connect(delBtn, &QPushButton::clicked, this, &MainWindow::deleteWork);
    connect(worksList_, &QListWidget::itemDoubleClicked, this, &MainWindow::editWork);
    connect(worksList_, &QListWidget::currentItemChanged, this, &MainWindow::onWorkChanged);

    connect(furiBox, &QCheckBox::toggled, reader_, &ReaderView::setShowFurigana);
    connect(modeBox, &QComboBox::currentIndexChanged, this, [this](int i) {
        reader_->setPtMode(static_cast<ReaderView::PtMode>(i));
    });

    // Qualquer alteração em palavras/frases atualiza a leitura
    for (TablePage *page : {words_, sentences_, grammar_})
        connect(page, &TablePage::changed, reader_, &ReaderView::reload);

    connect(sentences_, &TablePage::changed, this, [this] {
        words_->setWork(currentWork());
    });

    auto *fileMenu = menuBar()->addMenu("Arquivo");
    fileMenu->addAction("Importar obra (.readjpn)", this, &MainWindow::importWork);
    fileMenu->addAction("Exportar obra (.readjpn)", this, &MainWindow::exportWork);
    auto *importBtn = new QPushButton("Importar obra…");
    auto *exportBtn = new QPushButton("Exportar obra…");
    leftLay->addWidget(importBtn);
    leftLay->addWidget(exportBtn);

    // Os rótulos completos ficam disponíveis mesmo com o painel compacto.
    for (QPushButton *b : {newBtn, editBtn, delBtn, importBtn, exportBtn}) {
        b->setToolTip(b->text());
        b->setAccessibleName(b->text());
        b->setMinimumWidth(0);
        b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    }
    auto adaptSidebar = [left, newBtn, editBtn, delBtn, importBtn, exportBtn] {
        const bool compact = left->width() < 235;
        newBtn->setText(compact ? "+" : "Nova");
        editBtn->setText(compact ? "✎" : "Editar");
        delBtn->setText(compact ? "−" : "Excluir");
        importBtn->setText(compact ? "Importar" : "Importar obra…");
        exportBtn->setText(compact ? "Exportar" : "Exportar obra…");
    };
    connect(split, &QSplitter::splitterMoved, this, adaptSidebar);
    QTimer::singleShot(0, this, adaptSidebar);

    connect(importBtn, &QPushButton::clicked, this, &MainWindow::importWork);
    connect(exportBtn, &QPushButton::clicked, this, &MainWindow::exportWork);
    refreshWorks();
}

qint64 MainWindow::currentWork() const {
    const QListWidgetItem *it = worksList_->currentItem();
    return it ? it->data(Qt::UserRole).toLongLong() : -1;
}

void MainWindow::refreshWorks(qint64 selectId) {
    if (selectId < 0) selectId = currentWork();

    worksList_->blockSignals(true);
    worksList_->clear();
    QSqlQuery q("SELECT id, title, title_translated, author, cover_path "
                "FROM works ORDER BY title");
    int selectedRow = 0, row = 0;
    while (q.next()) {
        const qint64 id = q.value(0).toLongLong();
        const QString translated = q.value(2).toString();
        const QString author = q.value(3).toString();

        QStringList lines{q.value(1).toString()};
        if (!translated.isEmpty()) lines << translated;
        if (!author.isEmpty()) lines << author;

        auto *item = new QListWidgetItem(lines.join('\n'));
        item->setData(Qt::UserRole, id);
        item->setToolTip(lines.join('\n'));
        const QString cover = q.value(4).toString();
        if (!cover.isEmpty() && QFile::exists(cover))
            item->setIcon(QIcon(QPixmap(cover).scaled(48, 64, Qt::KeepAspectRatio,
                                                      Qt::SmoothTransformation)));
        worksList_->addItem(item);
        if (id == selectId) selectedRow = row;
        ++row;
    }
    worksList_->blockSignals(false);

    if (worksList_->count() > 0) worksList_->setCurrentRow(selectedRow);
    onWorkChanged();
}

void MainWindow::onWorkChanged() {
    const qint64 id = currentWork();
    tabs_->setEnabled(id > 0);
    words_->setWork(id);
    sentences_->setWork(id);
    grammar_->setWork(id);
    reader_->setWork(id);

    const QListWidgetItem *it = worksList_->currentItem();
    setWindowTitle(it ? "Leitor de japonês — " + it->text().section('\n', 0, 0)
                      : "Leitor de japonês");
    statusBar()->showMessage(id > 0 ? QString() : "Crie uma obra para começar.");
}

void MainWindow::newWork() {
    RecordDialog dlg("Nova obra", kWorkFields, {}, this);
    if (dlg.exec() != QDialog::Accepted) return;
    qint64 id = -1;
    const QString err = Database::insertRow("works", dlg.values(), &id);
    if (!err.isEmpty()) QMessageBox::warning(this, "Erro", err);
    refreshWorks(id);
}

void MainWindow::editWork() {
    const qint64 id = currentWork();
    if (id < 0) return;
    RecordDialog dlg("Editar obra", kWorkFields, Database::record("works", id), this);
    if (dlg.exec() != QDialog::Accepted) return;
    const QString err = Database::updateRow("works", id, dlg.values());
    if (!err.isEmpty()) QMessageBox::warning(this, "Erro", err);
    refreshWorks(id);
}

void MainWindow::deleteWork() {
    const qint64 id = currentWork();
    if (id < 0) return;
    if (QMessageBox::question(this, "Excluir obra",
                              "Excluir a obra e TODAS as suas palavras, frases e estruturas?") !=
        QMessageBox::Yes)
        return;
    const QString err = Database::deleteRow("works", id);
    if (!err.isEmpty()) QMessageBox::warning(this, "Erro", err);
    refreshWorks(-1);
}

void MainWindow::exportWork() {
    const auto id = currentWork();
    if (id < 0) { QMessageBox::information(this,"Exportar","Selecione uma obra."); return; }
    QString path = QFileDialog::getSaveFileName(this,"Exportar obra",QString(),"Leitor de Japonês (*.readjpn)");
    if (path.isEmpty()) return;
    if (!path.endsWith(".readjpn", Qt::CaseInsensitive)) path += ".readjpn";
    const auto e = WorkArchive::exportWork(id,path);
    if (!e.isEmpty()) QMessageBox::warning(this,"Exportar",e);
    else statusBar()->showMessage("Obra exportada com sucesso.",5000);
}
void MainWindow::importWork() {
    const auto path = QFileDialog::getOpenFileName(this,"Importar obra",QString(),"Leitor de Japonês (*.readjpn)");
    if (path.isEmpty()) return;
    qint64 existing=-1, id=-1;
    auto e=WorkArchive::inspect(path,&existing);
    if (!e.isEmpty()) { QMessageBox::warning(this,"Importar",e); return; }
    bool replace=false;
    if(existing>0) {
        QMessageBox box(QMessageBox::Question,"Obra existente","Esta obra já existe. Substituir apagará seus registros locais.",QMessageBox::Cancel,this);
        auto *overwrite=box.addButton("Substituir",QMessageBox::DestructiveRole);
        auto *copy=box.addButton("Importar cópia",QMessageBox::AcceptRole);
        box.exec();
        if(box.clickedButton()!=overwrite && box.clickedButton()!=copy) return;
        replace=box.clickedButton()==overwrite;
    }
    e=WorkArchive::importWork(path,replace,&id);
    if(!e.isEmpty()) QMessageBox::warning(this,"Importar",e);
    else {refreshWorks(id); statusBar()->showMessage("Obra importada com sucesso.",5000);}
}
