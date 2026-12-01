#pragma once
#include <QFile>
#include <QStringConverter>
#include <QStringList>
#include <QList>
#include <QHash>
#include <QSet>
#include <QDialog>
#include <QDialogButtonBox>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QPushButton>
#include <QHeaderView>
#include "database.h"

namespace SentenceImport {
inline const QStringList columns{"jp", "pt_literal", "pt_natural", "en_literal", "en_natural"};
using Rows = QList<QStringList>;

// CSV/TSV: aspas duplas, aspas escapadas e quebras de linha dentro de campos.
inline QString parseDelimited(const QString &text, QChar sep, Rows &rows) {
    QString field; QStringList row;
    enum State { Start, Plain, Quoted, Closed } state = Start;
    auto finishField = [&] { row.append(field); field.clear(); state = Start; };
    auto finishRow = [&] { finishField(); if (row.size() != 1 || !row.first().trimmed().isEmpty()) rows.append(row); row.clear(); };
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (state == Quoted) {
            if (c == '"') {
                if (i + 1 < text.size() && text.at(i+1) == '"') { field += c; ++i; }
                else state = Closed;
            } else field += c;
            continue;
        }
        if (c == sep) { finishField(); continue; }
        if (c == '\r' || c == '\n') {
            if (c == '\r' && i+1 < text.size() && text.at(i+1) == '\n') ++i;
            finishRow(); continue;
        }
        if (state == Closed) return QString("Registro %1: caractere após aspas de fechamento.").arg(rows.size()+1);
        if (c == '"') {
            if (state != Start) return QString("Registro %1: aspas inválidas.").arg(rows.size()+1);
            state = Quoted;
        } else { field += c; state = Plain; }
    }
    if (state == Quoted) return "Campo entre aspas não foi fechado.";
    if (state != Start || !row.isEmpty() || !field.isEmpty()) finishRow();
    return {};
}

inline QString parse(const QString &text, bool txt, QChar sep, bool header, Rows &out) {
    out.clear();
    if (txt) {
        for (const QString &line : text.split('\n')) if (!line.trimmed().isEmpty())
            out.append(QStringList{line.trimmed(), "", "", "", ""});
    } else {
        Rows raw; const QString error = parseDelimited(text, sep, raw);
        if (!error.isEmpty()) return error;
        if (raw.isEmpty()) return "Arquivo sem registros.";
        QList<int> indices{0,1,2,3,4}; int width = 5;
        if (header) {
            QStringList names = raw.takeFirst(); width = names.size(); indices.clear();
            for (QString &name : names) name = name.trimmed().toLower();
            if (width != 5) return "O cabeçalho deve conter exatamente as cinco colunas esperadas.";
            for (const QString &name : columns) {
                if (names.count(name) != 1) return "Cabeçalho ausente ou repetido: " + name;
                indices.append(names.indexOf(name));
            }
        }
        for (qsizetype i=0; i<raw.size(); ++i) {
            if (raw[i].size() != width) return QString("Registro %1: esperadas %2 colunas, encontradas %3.").arg(i+1+(header?1:0)).arg(width).arg(raw[i].size());
            QStringList row; for (int index : indices) row.append(raw[i][index]);
            if (row.first().trimmed().isEmpty()) return QString("Registro %1: frase japonesa vazia.").arg(i+1+(header?1:0));
            out.append(row);
        }
    }
    return out.isEmpty() ? QString("Nenhuma frase para importar.") : QString();
}

// Pré-visualiza até 100 registros; valida o arquivo inteiro antes de habilitar Importar.
inline bool preview(QWidget *parent, const QString &text, bool txt, bool tsv, Rows &rows, bool &skip) {
    QDialog dlg(parent); dlg.setWindowTitle("Importar frases — pré-visualização"); dlg.resize(950, 550);
    auto *layout = new QVBoxLayout(&dlg);
    auto *sep = new QComboBox; sep->addItem("Vírgula (,)", ","); sep->addItem("Ponto e vírgula (;)", ";"); sep->addItem("Tabulação", "\t"); sep->setCurrentIndex(tsv?2:0);
    auto *header = new QCheckBox("Primeira linha contém cabeçalho"); header->setChecked(!txt);
    auto *mode = new QComboBox; mode->addItems({"Adicionar ao final", "Ignorar frases japonesas já existentes (comparação exata)"});
    auto *status = new QLabel; status->setWordWrap(true);
    auto *table = new QTableWidget; table->setColumnCount(5); table->setHorizontalHeaderLabels(columns); table->setEditTriggers(QAbstractItemView::NoEditTriggers); table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch); table->setWordWrap(true);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel); buttons->button(QDialogButtonBox::Ok)->setText("Importar");
    if (!txt) { layout->addWidget(new QLabel("Separador:")); layout->addWidget(sep); layout->addWidget(header); }
    layout->addWidget(new QLabel("Modo de importação:")); layout->addWidget(mode); layout->addWidget(status); layout->addWidget(table); layout->addWidget(buttons);
    auto refresh = [&] {
        const QString error = parse(text, txt, sep->currentData().toString().at(0), header->isChecked(), rows);
        table->clearContents(); table->setRowCount(0);
        buttons->button(QDialogButtonBox::Ok)->setEnabled(error.isEmpty());
        if (!error.isEmpty()) { status->setText(error); return; }
        const int count = int(qMin<qsizetype>(100, rows.size())); table->setRowCount(count);
        for (int r=0; r<count; ++r) for (int c=0; c<5; ++c) table->setItem(r,c,new QTableWidgetItem(rows[r][c]));
        table->resizeRowsToContents(); status->setText(QString("%1 frases válidas. Exibindo %2 para conferência. UTF-8.").arg(rows.size()).arg(count));
    };
    QObject::connect(sep, &QComboBox::currentIndexChanged, &dlg, refresh);
    QObject::connect(header, &QCheckBox::toggled, &dlg, refresh);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    refresh(); if (dlg.exec() != QDialog::Accepted) return false;
    skip = mode->currentIndex() == 1; return true;
}

inline QString save(qint64 work, const Rows &rows, bool skip, qsizetype &added, qsizetype &ignored) {
    added=ignored=0; auto db=QSqlDatabase::database();
    if (!db.transaction()) return db.lastError().text();
    auto fail = [&](const QString &error) { db.rollback(); added=ignored=0; return error; };
    QSet<QString> existing;
    if (skip) {
        QSqlQuery q(db); q.prepare("SELECT jp FROM sentences WHERE work_id=:w"); q.bindValue(":w",work);
        if (!q.exec()) return fail(q.lastError().text());
        while (q.next()) existing.insert(q.value(0).toString());
        if (q.lastError().isValid()) return fail(q.lastError().text());
    }
    QSqlQuery max(db); max.prepare("SELECT COALESCE(MAX(position),0), COALESCE(MAX(number),0) FROM sentences WHERE work_id=:w"); max.bindValue(":w",work);
    if (!max.exec() || !max.next()) return fail("Não foi possível obter a numeração: " + max.lastError().text());
    qint64 pos=max.value(0).toLongLong(), num=max.value(1).toLongLong(); max.finish();
    QSqlQuery insert(db); if (!insert.prepare("INSERT INTO sentences(work_id,position,number,jp,pt_literal,pt_natural,en_literal,en_natural) VALUES(?,?,?,?,?,?,?,?)")) return fail(insert.lastError().text());
    for (const auto &row : rows) {
        if (skip && existing.contains(row[0])) { ++ignored; continue; }
        insert.bindValue(0,work); insert.bindValue(1,++pos); insert.bindValue(2,++num);
        for (int i=0;i<5;++i) insert.bindValue(i+3,row[i]);
        if (!insert.exec()) return fail(QString("Falha no registro %1: %2").arg(added+ignored+1).arg(insert.lastError().text()));
        ++added; if (skip) existing.insert(row[0]);
    }
    insert.finish(); if (!db.commit()) return fail(db.lastError().text()); return {};
}
}
