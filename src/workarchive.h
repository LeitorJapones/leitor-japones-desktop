#pragma once
#include <QString>
#include <QtGlobal>
class WorkArchive {
public:
    static QString exportWork(qint64 id, const QString &path);
    // Primeiro inspeciona o UUID; a importação real valida novamente o pacote.
    static QString inspect(const QString &path, qint64 *existing);
    static QString importWork(const QString &path, bool replace, qint64 *id);
};
