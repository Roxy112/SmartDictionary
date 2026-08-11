#ifndef DICTIONARYREPOSITORY_H
#define DICTIONARYREPOSITORY_H

#include <QSqlDatabase>
#include <QString>
#include <QVector>

#include <cstddef>
#include <optional>

#include "dictionarytypes.h"

class Trie;

struct DictionarySense {
    int order = 0;
    QString partOfSpeech;
    QString english;
    QString chinese;
};

struct DictionaryEntry {
    EntryReference reference;
    QString word;
    QString phonetic;
    std::optional<int> bncRank;
    QString rawDefinition;
    QVector<DictionarySense> senses;
};

class DictionaryRepository final {
public:
    DictionaryRepository(QString baseDatabaseFile, QString userDatabaseFile);
    ~DictionaryRepository();

    DictionaryRepository(const DictionaryRepository &) = delete;
    DictionaryRepository &operator=(const DictionaryRepository &) = delete;

    bool open(QString *errorMessage = nullptr);
    bool buildIndex(Trie &trie, std::size_t *wordCount = nullptr,
                    QString *errorMessage = nullptr) const;
    std::optional<DictionaryEntry> loadEntry(const EntryReference &reference,
                                             QString *errorMessage = nullptr) const;
    bool upsertWord(const QString &word, const QString &chineseDefinition,
                    EntryReference *reference, QString *errorMessage = nullptr);
    bool removeWord(const QString &word, bool *removed,
                    QString *errorMessage = nullptr);

private:
    bool ensureUserSchema(QString *errorMessage);
    bool execute(const QString &sql, QString *errorMessage) const;
    void close();

    QString baseDatabaseFile_;
    QString userDatabaseFile_;
    QString connectionName_;
    QSqlDatabase database_;
};

#endif // DICTIONARYREPOSITORY_H
