#include "workarchive.h"
#include "database.h"
#include <archive.h>
#include <archive_entry.h>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QBuffer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QUuid>
#include <QSet>
#include <memory>

namespace {
const QStringList tables{"words", "sentences", "grammar"};
const QList<QStringList> columns{{"surface","dictionary_form","reading","translation_pt","gloss_en","word_class","word_form","sentence_number"},
    {"number","position","jp","pt_literal","pt_natural","en_literal","en_natural"}, {"category","pattern","explanation"}};
// Colunas que são números inteiros no JSON, e colunas que pacotes antigos podem não ter
const QSet<QString> intCols{"position","number","sentence_number"};
const QSet<QString> optionalCols{"word_class","word_form","number","sentence_number","en_literal","en_natural"};
const QStringList workCols{"title","title_translated","author"};
using Parts = QMap<QString,QByteArray>;
constexpr qint64 limit = 64 * 1024 * 1024;
QString uuid() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }
QByteArray json(const QJsonObject &o) { return QJsonDocument(o).toJson(); }
QJsonObject object(const QVariantMap &m, const QStringList &cols) {
    QJsonObject o; for (const auto &c : cols) o[c] = intCols.contains(c) ? QJsonValue(m.value(c).toInt()) : QJsonValue(m.value(c).toString()); return o;
}
QString err(archive *a) { return QString::fromUtf8(archive_error_string(a) ? archive_error_string(a) : "Erro ZIP"); }
la_ssize_t writeChunk(archive *, void *p, const void *data, size_t n) {
    return static_cast<QSaveFile *>(p)->write(static_cast<const char *>(data), qint64(n));
}
QString writeZip(const QString &path, const Parts &parts) {
    QSaveFile f(path); if (!f.open(QIODevice::WriteOnly)) return f.errorString();
    std::unique_ptr<archive, decltype(&archive_write_free)> a(archive_write_new(), archive_write_free);
    if (archive_write_set_format_zip(a.get()) != ARCHIVE_OK || archive_write_open(a.get(), &f, nullptr, writeChunk, nullptr) != ARCHIVE_OK) return err(a.get());
    for (auto it=parts.cbegin(); it!=parts.cend(); ++it) {
        std::unique_ptr<archive_entry, decltype(&archive_entry_free)> e(archive_entry_new(), archive_entry_free);
        archive_entry_set_pathname(e.get(), it.key().toUtf8().constData());
        archive_entry_set_filetype(e.get(), AE_IFREG); archive_entry_set_perm(e.get(), 0644); archive_entry_set_size(e.get(), it.value().size());
        if (archive_write_header(a.get(), e.get()) != ARCHIVE_OK || archive_write_data(a.get(), it.value().constData(), it.value().size()) != it.value().size()) return err(a.get());
    }
    if (archive_write_close(a.get()) != ARCHIVE_OK) return err(a.get());
    return f.commit() ? QString() : f.errorString();
}
QString readZip(const QString &path, Parts &parts) {
    QFile f(path); if (!f.open(QIODevice::ReadOnly)) return f.errorString();
    if (f.size()>limit) return "Arquivo muito grande.";
    const QByteArray bytes=f.readAll();
    std::unique_ptr<archive, decltype(&archive_read_free)> a(archive_read_new(), archive_read_free);
    archive_read_support_format_zip(a.get());
    if (archive_read_open_memory(a.get(), bytes.constData(), bytes.size()) != ARCHIVE_OK) return err(a.get());
    const QSet<QString> allowed{"manifest.json","work.json","words.json","sentences.json","grammar.json","assets/cover"};
    archive_entry *e=nullptr; int status; qint64 total=0;
    while ((status=archive_read_next_header(a.get(), &e)) == ARCHIVE_OK) {
        const QString name=QString::fromUtf8(archive_entry_pathname(e));
        if (!allowed.contains(name) || parts.contains(name) || archive_entry_filetype(e)!=AE_IFREG) return "Entrada ZIP inválida: " + name;
        QByteArray data; char buf[16384]; la_ssize_t n;
        while ((n=archive_read_data(a.get(),buf,sizeof(buf)))>0) {
            total+=n; if(total>limit) return "Conteúdo descompactado muito grande."; data.append(buf,n);
        }
        if(n<0) return err(a.get()); parts.insert(name,data);
    }
    return status==ARCHIVE_EOF ? QString() : err(a.get());
}
struct Package { QString uuid; QVariantMap work; QList<QList<QVariantMap>> rows; QByteArray cover; };
QString parse(const QString &path, Package &p) {
    Parts parts; QString error=readZip(path,parts); if(!error.isEmpty()) return error;
    auto doc=[&](const QString &name){return QJsonDocument::fromJson(parts.value(name));};
    const auto m=doc("manifest.json").object();
    if(m.value("format").toString()!="readjpn" || m.value("format_version").toInt()!=1) return "Formato ou versão incompatível.";
    const QUuid u(m.value("work_uuid").toString()); if(u.isNull()) return "UUID inválido."; p.uuid=u.toString(QUuid::WithoutBraces);
    const auto w=doc("work.json").object();
    for(const auto &c:workCols) {if(!w.value(c).isString()) return "Campo de obra inválido: "+c; p.work[c]=w.value(c).toString();}
    if(p.work.value("title").toString().trimmed().isEmpty()) return "Título obrigatório.";
    const auto coverPath=w.value("cover_path").toString();
    if(!coverPath.isEmpty()) {
        if(coverPath!="assets/cover" || !parts.contains(coverPath)) return "Capa ausente ou inválida.";
        p.cover=parts.value(coverPath); QBuffer b(&p.cover); b.open(QIODevice::ReadOnly); QImageReader r(&b); const QSize s=r.size();
        if(!s.isValid() || s.width()>10000 || s.height()>10000 || qint64(s.width())*s.height()>40000000 || r.read().isNull()) return "Imagem de capa inválida.";
    }
    for(int i=0;i<tables.size();++i) {
        const auto d=doc(tables[i]+".json"); if(!d.isArray()) return "Lista inválida: "+tables[i];
        QList<QVariantMap> rows; QSet<QString> surfaces;
        for(const auto &v:d.array()) {
            if(!v.isObject()) return "Registro inválido."; const auto o=v.toObject(); QVariantMap row;
            for(const auto &c:columns[i]) {
                const auto x=o.value(c);
                if(!o.contains(c) && optionalCols.contains(c)) {row[c]=intCols.contains(c)?QVariant(0):QVariant(QString()); continue;}
                if(intCols.contains(c)) {
                    if(!x.isDouble() || x.toDouble()!=x.toInt() || x.toInt(-1)<(c=="sentence_number"?0:1)) return "Número inválido: "+c;
                    row[c]=x.toInt();
                } else {if(!x.isString()) return "Campo inválido: "+c; row[c]=x.toString();}
            }
            const QString required=i==0?"surface":i==1?"jp":"pattern";
            if(row.value(required).toString().trimmed().isEmpty()) return "Campo obrigatório vazio: "+required;
            if(i==0) {const auto s=row.value("surface").toString(); if(surfaces.contains(s)) return "Palavra duplicada."; surfaces.insert(s);}
            rows.append(row);
        }
        if(i==1) for(int k=0;k<rows.size();++k) if(rows[k].value("number").toInt()<1) rows[k]["number"]=k+1;
        p.rows.append(rows);
    } return {};
}
QString lookup(const QString &uuid, qint64 *id) {
    QSqlQuery q; q.prepare("SELECT id FROM works WHERE uuid=:u"); q.bindValue(":u",uuid); if(!q.exec()) return q.lastError().text(); *id=q.next()?q.value(0).toLongLong():-1; return {};
}
}
QString WorkArchive::exportWork(qint64 id,const QString &path) {
    const auto w=Database::record("works",id); if(w.isEmpty()) return "Obra não encontrada.";
    Parts parts; auto o=object(w,workCols); const auto cover=w.value("cover_path").toString();
    if(!cover.isEmpty()) {QFile f(cover); if(!f.open(QIODevice::ReadOnly) || f.size()>limit) return "Não foi possível ler a capa."; parts["assets/cover"]=f.readAll(); o["cover_path"]="assets/cover";} else o["cover_path"]="";
    parts["manifest.json"]=json(QJsonObject{{"format","readjpn"},{"format_version",1},{"work_uuid",w.value("uuid").toString()},{"encoding","UTF-8"}});
    parts["work.json"]=json(o);
    for(int i=0;i<tables.size();++i) {
        QSqlQuery q; q.prepare("SELECT * FROM "+tables[i]+" WHERE work_id=:w ORDER BY "+(i==1?QString("position,id"):QString("id"))); q.bindValue(":w",id); if(!q.exec()) return q.lastError().text();
        QJsonArray arr; while(q.next()) {QVariantMap row; for(const auto &c:columns[i]) row[c]=q.value(q.record().indexOf(c)); arr.append(object(row,columns[i]));}
        parts[tables[i]+".json"]=QJsonDocument(arr).toJson();
    }
    qint64 total=0; for(const auto &v:parts) total+=v.size(); if(total>limit) return "Obra muito grande.";
    return writeZip(path,parts);
}
QString WorkArchive::inspect(const QString &path,qint64 *existing) {Package p; const auto e=parse(path,p); return e.isEmpty()?lookup(p.uuid,existing):e;}
QString WorkArchive::importWork(const QString &path,bool replace,qint64 *id) {
    Package p; QString error=parse(path,p); if(!error.isEmpty()) return error;
    qint64 existing=-1; error=lookup(p.uuid,&existing); if(!error.isEmpty()) return error;
    auto db=QSqlDatabase::database(); if(!db.transaction()) return db.lastError().text();
    QString coverPath; auto fail=[&](const QString &e){db.rollback(); if(!coverPath.isEmpty()) QFile::remove(coverPath); return e;};
    if(!p.cover.isEmpty()) {coverPath=Database::dataDir()+"/covers/"+uuid(); QSaveFile f(coverPath); if(!f.open(QIODevice::WriteOnly)||f.write(p.cover)!=p.cover.size()||!f.commit()) return fail("Falha ao gravar a capa.");}
    p.work["cover_path"]=coverPath; p.work["uuid"]=(existing>0&&!replace)?uuid():p.uuid;
    qint64 newId=existing;
    if(existing>0&&replace) {
        error=Database::updateRow("works",existing,p.work); if(!error.isEmpty()) return fail(error);
        for(const auto &t:tables) {QSqlQuery q; q.prepare("DELETE FROM "+t+" WHERE work_id=:w"); q.bindValue(":w",existing); if(!q.exec()) return fail(q.lastError().text());}
    } else {error=Database::insertRow("works",p.work,&newId); if(!error.isEmpty()) return fail(error);}
    for(int i=0;i<tables.size();++i) for(auto row:p.rows[i]) {row["work_id"]=newId; if(i==0 && row.value("sentence_number").toInt()<1) row["sentence_number"]=QVariant(); error=Database::insertRow(tables[i],row); if(!error.isEmpty()) return fail(error);}
    error=Database::renumberSentences(newId); if(!error.isEmpty()) return fail(error);
    if(!db.commit()) return fail(db.lastError().text()); *id=newId; return {};
}
