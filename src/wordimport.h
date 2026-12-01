#pragma once
#include "sentenceimport.h"
#include <QSpinBox>
#include <QMessageBox>
#include <QVariant>

namespace WordImport {
using Rows = SentenceImport::Rows;
inline const QStringList columns{"surface", "reading", "word_class", "dictionary_form", "word_form", "translation_pt", "gloss_en", "sentence_number"};

inline QString loadSentences(qint64 work, QSet<qint64> &numbers) {
    numbers.clear();
    QSqlQuery q;
    q.prepare("SELECT number FROM sentences WHERE work_id=?");
    q.addBindValue(work);
    if (!q.exec()) return q.lastError().text();
    while (q.next()) numbers.insert(q.value(0).toLongLong());
    return q.lastError().isValid() ? q.lastError().text() : QString();
}

inline QString parse(const QString &text, QChar sep, bool header, bool relative,
                     int start, const QSet<qint64> &numbers, Rows &out) {
    out.clear(); Rows raw;
    const QString error = SentenceImport::parseDelimited(text, sep, raw);
    if (!error.isEmpty()) return error;
    if (raw.isEmpty()) return "Arquivo sem registros.";
    QList<int> indices{0,1,2,3,4,5,6,7};
    if (header) {
        QStringList names = raw.takeFirst(); indices.clear();
        for (auto &name : names) name = name.trimmed().toLower();
        if (names.size() != 8) return "O cabeçalho deve conter oito colunas.";
        for (const auto &name : columns) {
            if (names.count(name) != 1) return "Cabeçalho ausente ou repetido: " + name;
            indices.append(names.indexOf(name));
        }
    }
    for (qsizetype i=0; i<raw.size(); ++i) {
        const QString prefix = QString("Registro %1: ").arg(i+1+(header?1:0));
        if (raw[i].size()!=8) return prefix + "esperadas oito colunas.";
        QStringList row;
        for (int index : indices) row.append(raw[i][index].trimmed());
        if (row[0].isEmpty()) return prefix + "palavra vazia.";
        const QString cls = row[2].toLower();
        const bool verb = cls.startsWith("verbo"), adj = cls.startsWith("adjetivo");
        // Não descarta silenciosamente informações que vieram no arquivo.
        if (!verb && !row[3].isEmpty()) return prefix + "forma de dicionário reservada a verbos.";
        if (!verb && !adj && !row[4].isEmpty()) return prefix + "forma gramatical reservada a verbos e adjetivos.";
        if (!row[7].isEmpty()) {
            bool ok=false; const qint64 n=row[7].toLongLong(&ok);
            if (!ok || n<1 || n>99999999) return prefix + "número de frase inválido.";
            const qint64 target=relative ? n+qint64(start)-1 : n;
            if (!numbers.contains(target)) return prefix + QString("frase %1 não existe nesta obra.").arg(target);
            row[7]=QString::number(target);
        }
        out.append(row);
    }
    return out.isEmpty() ? QString("Nenhuma palavra para importar.") : QString();
}

inline bool preview(QWidget *parent, qint64 work, const QString &text, bool tsv, Rows &rows, bool &skip) {
    QSet<qint64> numbers;
    const QString err=loadSentences(work,numbers);
    if (!err.isEmpty()) { QMessageBox::warning(parent,"Importar palavras",err); return false; }
    QDialog dlg(parent); dlg.setWindowTitle("Importar palavras — pré-visualização"); dlg.resize(1100,650);
    auto *layout=new QVBoxLayout(&dlg);
    auto *sep=new QComboBox; sep->addItem("Vírgula (,)",","); sep->addItem("Ponto e vírgula (;)",";"); sep->addItem("Tabulação","\t"); sep->setCurrentIndex(tsv?2:0);
    auto *header=new QCheckBox("Primeira linha contém cabeçalho"); header->setChecked(true);
    auto *relative=new QCheckBox("Usar numeração relativa das frases (1, 2, 3...) "); relative->setChecked(true);
    auto *start=new QSpinBox; start->setRange(1,99999999); start->setValue(1);
    auto *mode=new QComboBox; mode->addItems({"Ignorar palavras já cadastradas", "Cancelar importação se houver duplicatas"});
    auto *status=new QLabel; status->setWordWrap(true);
    auto *table=new QTableWidget; table->setColumnCount(8); table->setHorizontalHeaderLabels(columns);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers); table->setWordWrap(true);
    table->horizontalHeader()->setMinimumSectionSize(100); table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel); buttons->button(QDialogButtonBox::Ok)->setText("Importar");
    layout->addWidget(new QLabel("Separador:")); layout->addWidget(sep); layout->addWidget(header);
    layout->addWidget(relative); layout->addWidget(new QLabel("Começar a partir da frase nº:")); layout->addWidget(start);
    layout->addWidget(new QLabel("Duplicatas (mesma palavra na obra):")); layout->addWidget(mode);
    layout->addWidget(status); layout->addWidget(table); layout->addWidget(buttons);
    auto refresh=[&] {
        start->setEnabled(relative->isChecked());
        const QString error=parse(text,sep->currentData().toString().at(0),header->isChecked(),relative->isChecked(),start->value(),numbers,rows);
        table->clearContents(); table->setRowCount(0); buttons->button(QDialogButtonBox::Ok)->setEnabled(error.isEmpty());
        if (!error.isEmpty()) { status->setText(error); return; }
        const int count=int(qMin<qsizetype>(100,rows.size())); table->setRowCount(count);
        for(int r=0;r<count;++r) for(int c=0;c<8;++c) table->setItem(r,c,new QTableWidgetItem(rows[r][c]));
        table->resizeRowsToContents(); status->setText(QString("%1 palavras válidas. Exibindo %2. A última coluna mostra os números finais das frases.").arg(rows.size()).arg(count));
    };
    QObject::connect(sep,&QComboBox::currentIndexChanged,&dlg,refresh);
    QObject::connect(header,&QCheckBox::toggled,&dlg,refresh);
    QObject::connect(relative,&QCheckBox::toggled,&dlg,refresh);
    QObject::connect(start,&QSpinBox::valueChanged,&dlg,refresh);
    QObject::connect(buttons,&QDialogButtonBox::accepted,&dlg,&QDialog::accept);
    QObject::connect(buttons,&QDialogButtonBox::rejected,&dlg,&QDialog::reject);
    refresh(); if(dlg.exec()!=QDialog::Accepted) return false;
    skip=mode->currentIndex()==0; return true;
}

inline QString save(qint64 work, const Rows &rows, bool skip, qsizetype &added, qsizetype &ignored) {
    added=ignored=0; auto db=QSqlDatabase::database();
    if (!db.transaction()) return db.lastError().text();
    auto fail=[&](const QString &error){db.rollback(); added=ignored=0; return error;};
    QSet<qint64> numbers; const QString err=loadSentences(work,numbers); if(!err.isEmpty()) return fail(err);
    QSet<QString> existing;
    QSqlQuery q(db); q.prepare("SELECT surface FROM words WHERE work_id=?"); q.addBindValue(work);
    if(!q.exec()) return fail(q.lastError().text());
    while(q.next()) existing.insert(q.value(0).toString());
    if(q.lastError().isValid()) return fail(q.lastError().text()); q.finish();
    QSqlQuery insert(db);
    if(!insert.prepare("INSERT INTO words(work_id,surface,reading,word_class,dictionary_form,word_form,translation_pt,gloss_en,sentence_number) VALUES(?,?,?,?,?,?,?,?,?)")) return fail(insert.lastError().text());
    for(const auto &row:rows) {
        if(row.size()!=8) return fail("Registro inválido.");
        if(existing.contains(row[0])) { if(skip){++ignored;continue;} return fail("Palavra duplicada: "+row[0]); }
        if(!row[7].isEmpty() && !numbers.contains(row[7].toLongLong())) return fail("Frase de origem não existe: "+row[7]);
        insert.bindValue(0,work); for(int i=0;i<7;++i) insert.bindValue(i+1,row[i]);
        insert.bindValue(8,row[7].isEmpty()?QVariant():QVariant(row[7].toLongLong()));
        if(!insert.exec()) return fail(insert.lastError().text());
        existing.insert(row[0]); ++added;
    }
    insert.finish(); if(!db.commit()) return fail(db.lastError().text()); return {};
}
}
