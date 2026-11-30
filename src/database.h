#pragma once
#include <QDebug>
#include <QDir>
#include <QHash>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QStandardPaths>
#include <QVariantMap>
#include <QUuid>

struct Word {
    QString surface, reading, pt, en, dictionaryForm, wordClass, wordForm;
};
struct Sentence {
    qint64 id = 0;
    QString jp, literal, natural;
    int number = 0;  // número visível da frase na ordem de leitura
};

// Acesso ao banco. Nomes de tabelas/colunas vêm só do nosso código (nunca do usuário).
class Database {
public:
    static QString dataDir() {
        const QString d = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        QDir().mkpath(d + "/covers");
        return d;
    }

    static bool open() {
        QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE");
        db.setDatabaseName(dataDir() + "/leitor.db");
        if (!db.open()) {
            qCritical() << db.lastError().text();
            return false;
        }
        QSqlQuery q;
        q.exec("PRAGMA foreign_keys = ON");  // para o ON DELETE CASCADE funcionar

        // Migração de bancos criados na versão anterior: "structures" virou "grammar"
        if (tableExists("structures") && !tableExists("grammar"))
            q.exec("ALTER TABLE structures RENAME TO grammar");
        const QStringList schema = {
            "CREATE TABLE IF NOT EXISTS works("
            " id INTEGER PRIMARY KEY, title TEXT NOT NULL, title_translated TEXT,"
            " author TEXT, cover_path TEXT)",

            "CREATE TABLE IF NOT EXISTS words("
            " id INTEGER PRIMARY KEY,"
            " work_id INTEGER NOT NULL REFERENCES works(id) ON DELETE CASCADE,"
            " surface TEXT NOT NULL, dictionary_form TEXT, reading TEXT, translation_pt TEXT, gloss_en TEXT,"
            " word_class TEXT, word_form TEXT, sentence_number INTEGER,"
            " UNIQUE(work_id, surface))",

            "CREATE TABLE IF NOT EXISTS sentences("
            " id INTEGER PRIMARY KEY,"
            " work_id INTEGER NOT NULL REFERENCES works(id) ON DELETE CASCADE,"
            " position INTEGER NOT NULL, number INTEGER, jp TEXT NOT NULL,"
            " pt_literal TEXT, pt_natural TEXT, en_literal TEXT, en_natural TEXT)",

            "CREATE TABLE IF NOT EXISTS grammar("
            " id INTEGER PRIMARY KEY,"
            " work_id INTEGER NOT NULL REFERENCES works(id) ON DELETE CASCADE,"
            " category TEXT, pattern TEXT NOT NULL, explanation TEXT)",
        };
        for (const QString &sql : schema) {
            if (!q.exec(sql)) {
                qCritical() << q.lastError().text();
                return false;
            }
        }

        // Migração: colunas novas em bancos criados na versão anterior
        if (!hasColumn("works", "title_translated"))
            q.exec("ALTER TABLE works ADD COLUMN title_translated TEXT");
        if (!hasColumn("grammar", "category"))
            q.exec("ALTER TABLE grammar ADD COLUMN category TEXT");
        if (!hasColumn("words", "dictionary_form")) {
            if (!q.exec("ALTER TABLE words ADD COLUMN dictionary_form TEXT")) {
                qCritical() << q.lastError().text();
                return false;
            }
        }
        for (const QString &col : QStringList{"word_class", "word_form"})
            if (!hasColumn("words", col))
                q.exec(QString("ALTER TABLE words ADD COLUMN %1 TEXT").arg(col));
        if (!hasColumn("words", "sentence_number"))
            q.exec("ALTER TABLE words ADD COLUMN sentence_number INTEGER");
        if (!hasColumn("sentences", "number"))
            q.exec("ALTER TABLE sentences ADD COLUMN number INTEGER");
        for (const QString &col : QStringList{"en_literal", "en_natural"}) {
            if (!hasColumn("sentences", col) &&
                !q.exec(QString("ALTER TABLE sentences ADD COLUMN %1 TEXT").arg(col))) {
                qCritical() << q.lastError().text();
                return false;
            }
        }
        // Frases antigas: numera 1, 2, 3... pela ordem atual, separadamente em cada obra
        q.exec("UPDATE sentences SET number = (SELECT COUNT(*) FROM sentences s2 "
               "WHERE s2.work_id = sentences.work_id AND (s2.position < sentences.position "
               "OR (s2.position = sentences.position AND s2.id <= sentences.id))) "
               "WHERE number IS NULL");
        q.exec("CREATE UNIQUE INDEX IF NOT EXISTS sentences_work_number "
               "ON sentences(work_id, number)");

        if (!hasColumn("works", "uuid") && !q.exec("ALTER TABLE works ADD COLUMN uuid TEXT")) {
            qCritical() << q.lastError().text(); return false;
        }
        if (!q.exec("UPDATE works SET uuid=lower(hex(randomblob(4)) || '-' || hex(randomblob(2)) || '-4' || substr(hex(randomblob(2)),2) || '-8' || substr(hex(randomblob(2)),2) || '-' || hex(randomblob(6))) WHERE uuid IS NULL OR uuid=''" ) ||
            !q.exec("CREATE UNIQUE INDEX IF NOT EXISTS works_uuid ON works(uuid)")) {
            qCritical() << q.lastError().text(); return false;
        }
        // Compacta a numeração antiga, mantendo as referências das palavras.
        if (!db.transaction()) return false;
        QList<qint64> works;
        if (!q.exec("SELECT id FROM works")) { db.rollback(); return false; }
        while (q.next()) works << q.value(0).toLongLong();
        q.finish();
        for (qint64 work : works) {
            const QString e = renumberSentences(work);
            if (!e.isEmpty()) { qCritical() << e; db.rollback(); return false; }
        }
        if (!db.commit()) { db.rollback(); return false; }
        return true;
    }

    static bool tableExists(const QString &name) {
        return QSqlDatabase::database().tables().contains(name);
    }

    static bool hasColumn(const QString &table, const QString &column) {
        QSqlQuery q("PRAGMA table_info(" + table + ")");
        while (q.next())
            if (q.value(1).toString() == column) return true;
        return false;
    }

    // ---- CRUD genérico: devolvem "" se deu certo, ou a mensagem de erro ----
    static QString insertRow(const QString &table, const QVariantMap &values, qint64 *newId = nullptr) {
        QVariantMap v = values;
        if (table == "works" && !v.contains("uuid"))
            v["uuid"] = QUuid::createUuid().toString(QUuid::WithoutBraces);
        QStringList cols, ph;
        for (auto it = v.begin(); it != v.end(); ++it) {
            cols << it.key();
            ph << ":" + it.key();
        }
        QSqlQuery q;
        q.prepare(QString("INSERT INTO %1(%2) VALUES(%3)").arg(table, cols.join(','), ph.join(',')));
        for (auto it = v.begin(); it != v.end(); ++it) q.bindValue(":" + it.key(), it.value());
        if (!q.exec()) return q.lastError().text();
        if (newId) *newId = q.lastInsertId().toLongLong();
        return {};
    }

    static QString updateRow(const QString &table, qint64 id, const QVariantMap &v) {
        QStringList sets;
        for (auto it = v.begin(); it != v.end(); ++it) sets << it.key() + "=:" + it.key();
        QSqlQuery q;
        q.prepare(QString("UPDATE %1 SET %2 WHERE id=:id").arg(table, sets.join(',')));
        for (auto it = v.begin(); it != v.end(); ++it) q.bindValue(":" + it.key(), it.value());
        q.bindValue(":id", id);
        return q.exec() ? QString() : q.lastError().text();
    }

    static QString deleteRow(const QString &table, qint64 id) {
        QSqlQuery q;
        q.prepare(QString("DELETE FROM %1 WHERE id=:id").arg(table));
        q.bindValue(":id", id);
        return q.exec() ? QString() : q.lastError().text();
    }

    static QVariantMap record(const QString &table, qint64 id) {
        QSqlQuery q;
        q.prepare(QString("SELECT * FROM %1 WHERE id=:id").arg(table));
        q.bindValue(":id", id);
        q.exec();
        QVariantMap m;
        if (q.next()) {
            const QSqlRecord r = q.record();
            for (int i = 0; i < r.count(); ++i) m[r.fieldName(i)] = q.value(i);
        }
        return m;
    }

    // ---- consultas usadas pela tela de leitura ----
    static int nextPosition(qint64 workId) {
        QSqlQuery q;
        q.prepare("SELECT COALESCE(MAX(position),0)+1 FROM sentences WHERE work_id=:w");
        q.bindValue(":w", workId);
        q.exec();
        return q.next() ? q.value(0).toInt() : 1;
    }

    // Próximo número visível da frase na obra.
    static int nextNumber(qint64 workId) {
        QSqlQuery q;
        q.prepare("SELECT COALESCE(MAX(number),0)+1 FROM sentences WHERE work_id=:w");
        q.bindValue(":w", workId);
        q.exec();
        return q.next() ? q.value(0).toInt() : 1;
    }

    // Deve ser chamada dentro de uma transação. A ordem atual de position define
    // a numeração visível. IDs internos permanecem intactos.
    static QString renumberSentences(qint64 workId) {
        QSqlQuery q;
        q.prepare("SELECT id, number, position FROM sentences WHERE work_id=:w "
                  "ORDER BY position, id");
        q.bindValue(":w", workId);
        if (!q.exec()) return q.lastError().text();
        struct Entry { qint64 id, number, position; };
        QList<Entry> rows;
        bool changed = false;
        while (q.next()) {
            rows.append({q.value(0).toLongLong(), q.value(1).toLongLong(),
                         q.value(2).toLongLong()});
            if (rows.last().number != rows.size() || rows.last().position != rows.size())
                changed = true;
        }
        q.finish();
        // Vínculos órfãos não devem passar a apontar para outra frase.
        q.prepare("UPDATE words SET sentence_number=NULL WHERE work_id=:w "
                  "AND sentence_number IS NOT NULL AND NOT EXISTS "
                  "(SELECT 1 FROM sentences s WHERE s.work_id=words.work_id "
                  "AND s.number=words.sentence_number)");
        q.bindValue(":w", workId);
        if (!q.exec()) return q.lastError().text();
        if (!changed) return {};

        // Usa números negativos temporários para evitar colisões no índice UNIQUE.
        QSqlQuery sentence, word;
        sentence.prepare("UPDATE sentences SET number=:n, position=:p WHERE id=:id");
        word.prepare("UPDATE words SET sentence_number=:new WHERE work_id=:w "
                     "AND sentence_number=:old");
        for (qsizetype i = 0; i < rows.size(); ++i) {
            const qint64 n = i + 1;
            word.bindValue(":new", -n);
            word.bindValue(":w", workId);
            word.bindValue(":old", rows[i].number);
            if (!word.exec()) return word.lastError().text();
            sentence.bindValue(":n", -n);
            sentence.bindValue(":p", n);
            sentence.bindValue(":id", rows[i].id);
            if (!sentence.exec()) return sentence.lastError().text();
        }
        for (const QString &sql : QStringList{
                "UPDATE sentences SET number=-number WHERE work_id=:w AND number<0",
                "UPDATE words SET sentence_number=-sentence_number WHERE work_id=:w AND sentence_number<0"}) {
            q.prepare(sql);
            q.bindValue(":w", workId);
            if (!q.exec()) return q.lastError().text();
        }
        return {};
    }

    // Apaga a frase, desvincula seu vocabulário e compacta os números restantes.
    static QString deleteSentence(qint64 id) {
        const QVariantMap s = record("sentences", id);
        if (s.isEmpty()) return {};
        QSqlDatabase db = QSqlDatabase::database();
        if (!db.transaction()) return db.lastError().text();
        auto fail = [&db](const QString &e) { db.rollback(); return e; };
        QSqlQuery q;
        q.prepare("UPDATE words SET sentence_number=NULL "
                  "WHERE work_id=:w AND sentence_number=:n");
        q.bindValue(":w", s.value("work_id"));
        q.bindValue(":n", s.value("number"));
        if (!q.exec()) return fail(q.lastError().text());
        QString err = deleteRow("sentences", id);
        if (err.isEmpty()) err = renumberSentences(s.value("work_id").toLongLong());
        if (!err.isEmpty()) return fail(err);
        if (!db.commit()) return fail(db.lastError().text());
        return {};
    }

    static QList<Sentence> sentences(qint64 workId) {
        QList<Sentence> out;
        QSqlQuery q;
        q.prepare("SELECT id, jp, pt_literal, pt_natural, number FROM sentences "
                  "WHERE work_id=:w ORDER BY position, id");
        q.bindValue(":w", workId);
        q.exec();
        while (q.next())
            out.append({q.value(0).toLongLong(), q.value(1).toString(), q.value(2).toString(),
                        q.value(3).toString(), q.value(4).toInt()});
        return out;
    }

    static QHash<QString, Word> words(qint64 workId) {
        QHash<QString, Word> out;
        QSqlQuery q;
        q.prepare("SELECT surface, reading, translation_pt, gloss_en, dictionary_form, "
                  "word_class, word_form FROM words WHERE work_id=:w");
        q.bindValue(":w", workId);
        q.exec();
        while (q.next())
            out.insert(q.value(0).toString(), {q.value(0).toString(), q.value(1).toString(),
                                               q.value(2).toString(), q.value(3).toString(),
                                               q.value(4).toString(), q.value(5).toString(),
                                               q.value(6).toString()});
        return out;
    }
};
