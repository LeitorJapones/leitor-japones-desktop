#pragma once
#include <QDialog>
#include <QHash>
#include <QList>
#include <QPair>
#include <QStringList>
#include <QVariant>
#include <QVariantMap>
#include <functional>

class QDialogButtonBox;

// Descreve um campo do formulário: coluna do banco, rótulo e tipo de editor.
struct FieldSpec {
    enum Kind { Line, Multi, Image, Combo, Choice };
    QString column, label;
    Kind kind = Line;
    bool required = false;
    QStringList options;  // usado só quando kind == Combo
    bool inForm = true;   // false = a coluna aparece na tabela, mas não no formulário
};

// Formulário genérico: serve para criar e editar qualquer registro.
class RecordDialog : public QDialog {
    Q_OBJECT
public:
    RecordDialog(const QString &title, const QList<FieldSpec> &fields,
                 const QVariantMap &initial, QWidget *parent = nullptr);

    QVariantMap values() const;
    QString value(const QString &column) const;
    void setValue(const QString &column, const QString &text);
    void addExtraButton(const QString &text, std::function<void(RecordDialog *)> fn);
    void accept() override;

    QWidget *editor(const QString &column) const { return editors_.value(column); }
    // Preenche um campo do tipo Choice com pares (valor, texto) e seleciona o valor já salvo
    void setChoices(const QString &column, const QList<QPair<QVariant, QString>> &items);

private:
    QList<FieldSpec> fields_;
    QVariantMap initial_;
    QHash<QString, QWidget *> editors_;
    QDialogButtonBox *buttons_;
};

// Acrescenta ao formulário de palavras o botão "Buscar no Jisho",
// que preenche a leitura e os significados em inglês.
void attachJisho(RecordDialog *dlg);

// Regras do formulário de palavras: o campo "Forma" só vale para verbos e adjetivos.
void attachWordRules(RecordDialog *dlg);

// Preenche o campo "Frase de origem" com as frases da obra (número + começo do texto).
void attachSentenceChoices(RecordDialog *dlg, qint64 workId);
