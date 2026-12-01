#include "recorddialog.h"

#include <QComboBox>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QUrlQuery>
#include <QVBoxLayout>

#include "database.h"

RecordDialog::RecordDialog(const QString &title, const QList<FieldSpec> &fields,
                           const QVariantMap &initial, QWidget *parent)
    : QDialog(parent), fields_(fields), initial_(initial) {
    setWindowTitle(title);
    setMinimumWidth(540);

    auto *main = new QVBoxLayout(this);
    auto *form = new QFormLayout;
    main->addLayout(form);

    for (const FieldSpec &f : fields_) {
        if (!f.inForm) continue;
        const QString text = initial.value(f.column).toString();
        const QString label = f.required ? f.label + " *" : f.label;

        if (f.kind == FieldSpec::Multi) {
            auto *e = new QPlainTextEdit(text);
            e->setMinimumHeight(70);
            editors_[f.column] = e;
            form->addRow(label, e);
        } else if (f.kind == FieldSpec::Image) {
            auto *e = new QLineEdit(text);
            auto *btn = new QPushButton("Escolher…");
            connect(btn, &QPushButton::clicked, this, [this, e] {
                const QString path = QFileDialog::getOpenFileName(
                    this, "Escolher capa", QString(), "Imagens (*.png *.jpg *.jpeg *.webp *.bmp)");
                if (!path.isEmpty()) e->setText(path);
            });
            auto *row = new QHBoxLayout;
            row->addWidget(e);
            row->addWidget(btn);
            editors_[f.column] = e;
            form->addRow(label, row);
        } else if (f.kind == FieldSpec::Choice) {
            auto *e = new QComboBox;  // lista fechada; os itens vêm de setChoices()
            e->addItem("(nenhuma)", QVariant());
            editors_[f.column] = e;
            form->addRow(label, e);
        } else if (f.kind == FieldSpec::Combo) {
            auto *e = new QComboBox;
            e->setEditable(true);  // dá para escolher da lista ou digitar uma categoria nova
            e->addItems(f.options);
            e->setCurrentText(text);
            editors_[f.column] = e;
            form->addRow(label, e);
        } else {
            auto *e = new QLineEdit(text);
            editors_[f.column] = e;
            form->addRow(label, e);
        }
    }

    buttons_ = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    main->addWidget(buttons_);
    connect(buttons_, &QDialogButtonBox::accepted, this, &RecordDialog::accept);
    connect(buttons_, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

QString RecordDialog::value(const QString &column) const {
    QWidget *w = editors_.value(column);
    if (auto *l = qobject_cast<QLineEdit *>(w)) return l->text();
    if (auto *m = qobject_cast<QPlainTextEdit *>(w)) return m->toPlainText();
    if (auto *c = qobject_cast<QComboBox *>(w))
        return c->isEditable() ? c->currentText() : c->currentData().toString();
    return {};
}

void RecordDialog::setValue(const QString &column, const QString &text) {
    QWidget *w = editors_.value(column);
    if (auto *l = qobject_cast<QLineEdit *>(w)) l->setText(text);
    if (auto *m = qobject_cast<QPlainTextEdit *>(w)) m->setPlainText(text);
    if (auto *c = qobject_cast<QComboBox *>(w)) {
        if (c->isEditable()) {
            c->setCurrentText(text);
        } else {
            const int i = c->findData(text.toInt());
            if (i >= 0) c->setCurrentIndex(i);
        }
    }
}

QVariantMap RecordDialog::values() const {
    QVariantMap m;
    for (const FieldSpec &f : fields_) {
        if (!f.inForm) continue;
        // Campos desabilitados não sobrescrevem valores já cadastrados.
        if (auto *e = editors_.value(f.column); e && !e->isEnabled()) continue;
        if (f.kind == FieldSpec::Choice) {
            const auto *c = qobject_cast<QComboBox *>(editors_.value(f.column));
            const QVariant d = c ? c->currentData() : QVariant();
            m[f.column] = (d.isValid() && d.toInt() > 0) ? d : QVariant();  // vazio = NULL
        } else {
            m[f.column] = value(f.column).trimmed();
        }
    }
    return m;
}

void RecordDialog::setChoices(const QString &column,
                              const QList<QPair<QVariant, QString>> &items) {
    auto *c = qobject_cast<QComboBox *>(editors_.value(column));
    if (!c) return;
    c->clear();
    for (const auto &it : items) c->addItem(it.second, it.first);
    const int i = c->findData(initial_.value(column));
    c->setCurrentIndex(i >= 0 ? i : 0);
}

void RecordDialog::addExtraButton(const QString &text, std::function<void(RecordDialog *)> fn) {
    QPushButton *b = buttons_->addButton(text, QDialogButtonBox::ActionRole);
    connect(b, &QPushButton::clicked, this, [this, fn] { fn(this); });
}

void RecordDialog::accept() {
    for (const FieldSpec &f : fields_) {
        if (f.required && value(f.column).trimmed().isEmpty()) {
            QMessageBox::warning(this, "Campo obrigatório", "Preencha: " + f.label);
            return;
        }
    }
    // Capa: copia a imagem para a pasta do aplicativo, para não depender do arquivo original
    for (const FieldSpec &f : fields_) {
        if (f.kind != FieldSpec::Image) continue;
        const QString path = value(f.column).trimmed();
        const QString covers = Database::dataDir() + "/covers/";
        if (path.isEmpty() || path.startsWith(covers)) continue;
        const QString target = covers + QString::number(QDateTime::currentMSecsSinceEpoch()) +
                               "_" + QFileInfo(path).fileName();
        if (QFile::copy(path, target)) setValue(f.column, target);
    }
    QDialog::accept();
}

// ---------------------------------------------------------------------------
// Jisho (API não oficial: https://jisho.org/api/v1/search/words?keyword=...)
// Só é chamada quando você clica no botão, uma busca por vez.
// ---------------------------------------------------------------------------
void attachJisho(RecordDialog *dlg) {
    auto *nam = new QNetworkAccessManager(dlg);

    dlg->addExtraButton("Buscar no Jisho", [nam](RecordDialog *d) {
        const auto *dictionaryEditor = d->editor("dictionary_form");
        const QString dictionary = dictionaryEditor && dictionaryEditor->isEnabled()
            ? d->value("dictionary_form").trimmed() : QString();
        const QString surface = d->value("surface").trimmed();
        const QString kw = dictionary.isEmpty() ? surface : dictionary;
        if (kw.isEmpty()) return;

        QUrl url("https://jisho.org/api/v1/search/words");
        QUrlQuery query;
        query.addQueryItem("keyword", kw);
        url.setQuery(query);

        QNetworkRequest req(url);
        req.setHeader(QNetworkRequest::UserAgentHeader, "LeitorJapones/0.1");
        QNetworkReply *reply = nam->get(req);

        QObject::connect(reply, &QNetworkReply::finished, d, [d, reply, kw, surface] {
            reply->deleteLater();
            if (reply->error() != QNetworkReply::NoError) {
                QMessageBox::warning(d, "Jisho", reply->errorString());
                return;
            }
            const QJsonArray data =
                QJsonDocument::fromJson(reply->readAll()).object().value("data").toArray();
            if (data.isEmpty()) {
                QMessageBox::information(d, "Jisho", "Nada encontrado para: " + kw);
                return;
            }

            // Prefere o resultado cuja escrita ou leitura é exatamente a palavra digitada
            QJsonObject best = data.at(0).toObject();
            QString reading;
            bool found = false;
            for (const QJsonValue &v : data) {
                for (const QJsonValue &jv : v.toObject().value("japanese").toArray()) {
                    const QJsonObject j = jv.toObject();
                    if (j.value("word").toString() == kw || j.value("reading").toString() == kw) {
                        best = v.toObject();
                        reading = j.value("reading").toString();
                        found = true;
                        break;
                    }
                }
                if (found) break;
            }
            if (!found)
                reading = best.value("japanese").toArray().at(0).toObject().value("reading").toString();

            QStringList parts;
            const QJsonArray senses = best.value("senses").toArray();
            for (int i = 0; i < senses.size() && i < 3; ++i) {
                QStringList defs;
                for (const QJsonValue &dv :
                     senses.at(i).toObject().value("english_definitions").toArray())
                    defs << dv.toString();
                parts << QString("%1. %2").arg(i + 1).arg(defs.join("; "));
            }
            // A leitura é da forma encontrada no texto, não do lema consultado.
            if (!reading.isEmpty() && kw == surface && found &&
                d->value("surface").trimmed() == surface)
                d->setValue("reading", reading);
            d->setValue("gloss_en", parts.join("\n"));
        });
    });
}

// ---------------------------------------------------------------------------
// Regras do formulário de palavras
// ---------------------------------------------------------------------------

// O campo "Forma" (passiva, potencial, volitiva...) só faz sentido para verbos e adjetivos.
void attachWordRules(RecordDialog *dlg) {
    auto *cls = qobject_cast<QComboBox *>(dlg->editor("word_class"));
    auto *form = qobject_cast<QComboBox *>(dlg->editor("word_form"));
    auto *dictionary = dlg->editor("dictionary_form");
    if (!cls || !form || !dictionary) return;

    auto apply = [cls, form, dictionary] {
        const QString t = cls->currentText().trimmed().toLower();
        const bool verb = t.startsWith("verbo");
        const bool adjective = t.startsWith("adjetivo");
        dictionary->setEnabled(verb);
        form->setEnabled(verb || adjective);
    };
    QObject::connect(cls, &QComboBox::currentTextChanged, dlg, apply);
    apply();
}

// Lista as frases da obra para escolher de onde a palavra foi tirada.
void attachSentenceChoices(RecordDialog *dlg, qint64 workId) {
    QList<QPair<QVariant, QString>> items;
    items.append({QVariant(), QString("(nenhuma)")});
    for (const Sentence &s : Database::sentences(workId)) {
        QString text = s.jp;
        text.replace('\n', ' ');
        if (text.size() > 40) text = text.left(40) + "…";
        items.append({QVariant(s.number), QString("%1 — %2").arg(s.number).arg(text)});
    }
    dlg->setChoices("sentence_number", items);
}
