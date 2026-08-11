#include "dictionaryrepository.h"

#include "trie.h"

#include <QDir>
#include <QFileInfo>
#include <QSqlError>
#include <QSqlQuery>
#include <QStringList>
#include <QUuid>
#include <QVariant>

#include <utility>

namespace {

void setError(QString *errorMessage, const QString &message) {
    if (errorMessage != nullptr) {
        *errorMessage = message;
    }
}

QString escapedSqlString(QString value) {
    value.replace(u'\'', QStringLiteral("''"));
    return value;
}

bool queryExists(QSqlDatabase database, const QString &sql, const QString &word,
                 bool *exists, QString *errorMessage) {
    QSqlQuery query(database);
    query.prepare(sql);
    query.addBindValue(word);
    if (!query.exec()) {
        setError(errorMessage, query.lastError().text());
        return false;
    }

    *exists = query.next();
    return true;
}

} // namespace

DictionaryRepository::DictionaryRepository(QString baseDatabaseFile,
                                           QString userDatabaseFile)
    : baseDatabaseFile_(QFileInfo(std::move(baseDatabaseFile)).absoluteFilePath()),
      userDatabaseFile_(QFileInfo(std::move(userDatabaseFile)).absoluteFilePath()),
      connectionName_(QStringLiteral("dictionary-%1").arg(
          QUuid::createUuid().toString(QUuid::WithoutBraces))) {
}

DictionaryRepository::~DictionaryRepository() {
    close();
}

bool DictionaryRepository::open(QString *errorMessage) {
    if (database_.isOpen()) {
        return true;
    }

    if (!QFileInfo::exists(baseDatabaseFile_)) {
        setError(errorMessage, QStringLiteral("找不到基础词典数据库：%1").arg(baseDatabaseFile_));
        return false;
    }

    if (!QDir().mkpath(QFileInfo(userDatabaseFile_).absolutePath())) {
        setError(errorMessage, QStringLiteral("无法创建用户数据目录。"));
        return false;
    }

    database_ = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName_);
    database_.setDatabaseName(baseDatabaseFile_);
    if (!database_.open()) {
        setError(errorMessage, database_.lastError().text());
        return false;
    }

    const QString attachSql = QStringLiteral("ATTACH DATABASE '%1' AS userdb")
        .arg(escapedSqlString(userDatabaseFile_));
    if (!execute(attachSql, errorMessage) || !ensureUserSchema(errorMessage)) {
        close();
        return false;
    }

    QSqlQuery versionQuery(database_);
    if (!versionQuery.exec(QStringLiteral(
            "SELECT value FROM metadata WHERE key = 'schema_version'"))
        || !versionQuery.next() || versionQuery.value(0).toString() != QStringLiteral("1")) {
        setError(errorMessage, QStringLiteral("不支持的词典数据库版本。"));
        close();
        return false;
    }

    return true;
}

bool DictionaryRepository::buildIndex(Trie &trie, std::size_t *wordCount,
                                      QString *errorMessage) const {
    QSqlQuery query(database_);
    const QString sql = QStringLiteral(R"SQL(
        SELECT id, word, COALESCE(bnc_rank, 0), 1 AS source
        FROM userdb.entries
        UNION ALL
        SELECT base.id, base.word, COALESCE(base.bnc_rank, 0), 0 AS source
        FROM main.entries AS base
        WHERE NOT EXISTS (
            SELECT 1 FROM userdb.entries AS custom
            WHERE custom.word = base.word COLLATE NOCASE
        )
        AND NOT EXISTS (
            SELECT 1 FROM userdb.deleted_words AS deleted
            WHERE deleted.word = base.word COLLATE NOCASE
        )
        ORDER BY word COLLATE NOCASE
    )SQL");

    if (!query.exec(sql)) {
        setError(errorMessage, query.lastError().text());
        return false;
    }

    std::size_t count = 0;
    while (query.next()) {
        const QString word = query.value(1).toString().toLower();
        const EntryReference reference{
            query.value(0).toLongLong(),
            query.value(3).toInt() == 1 ? EntrySource::User : EntrySource::Base,
            query.value(2).toInt()
        };
        if (trie.insert(word.toUtf8().toStdString(), reference)) {
            ++count;
        }
    }

    if (wordCount != nullptr) {
        *wordCount = count;
    }
    return true;
}

std::optional<DictionaryEntry> DictionaryRepository::loadEntry(
    const EntryReference &reference, QString *errorMessage) const {
    const QString schema = reference.source == EntrySource::User
        ? QStringLiteral("userdb")
        : QStringLiteral("main");

    QSqlQuery entryQuery(database_);
    entryQuery.prepare(QStringLiteral(
        "SELECT word, phonetic, bnc_rank, raw_definition "
        "FROM %1.entries WHERE id = ?").arg(schema));
    entryQuery.addBindValue(static_cast<qlonglong>(reference.entryId));
    if (!entryQuery.exec()) {
        setError(errorMessage, entryQuery.lastError().text());
        return std::nullopt;
    }
    if (!entryQuery.next()) {
        return std::nullopt;
    }

    DictionaryEntry entry;
    entry.reference = reference;
    entry.word = entryQuery.value(0).toString();
    entry.phonetic = entryQuery.value(1).toString();
    if (!entryQuery.value(2).isNull()) {
        entry.bncRank = entryQuery.value(2).toInt();
    }
    entry.rawDefinition = entryQuery.value(3).toString();

    QSqlQuery sensesQuery(database_);
    sensesQuery.prepare(QStringLiteral(
        "SELECT sense_order, part_of_speech, english, chinese "
        "FROM %1.senses WHERE entry_id = ? ORDER BY sense_order").arg(schema));
    sensesQuery.addBindValue(static_cast<qlonglong>(reference.entryId));
    if (!sensesQuery.exec()) {
        setError(errorMessage, sensesQuery.lastError().text());
        return std::nullopt;
    }

    while (sensesQuery.next()) {
        entry.senses.push_back({
            sensesQuery.value(0).toInt(),
            sensesQuery.value(1).toString(),
            sensesQuery.value(2).toString(),
            sensesQuery.value(3).toString()
        });
    }
    return entry;
}

bool DictionaryRepository::upsertWord(const QString &word, const QString &chineseDefinition,
                                      EntryReference *reference, QString *errorMessage) {
    QString phonetic;
    QVariant bncRank;
    QSqlQuery baseQuery(database_);
    baseQuery.prepare(QStringLiteral(
        "SELECT phonetic, bnc_rank FROM main.entries WHERE word = ? COLLATE NOCASE"));
    baseQuery.addBindValue(word);
    if (!baseQuery.exec()) {
        setError(errorMessage, baseQuery.lastError().text());
        return false;
    }
    if (baseQuery.next()) {
        phonetic = baseQuery.value(0).toString();
        bncRank = baseQuery.value(1);
    }

    if (!database_.transaction()) {
        setError(errorMessage, database_.lastError().text());
        return false;
    }

    const QString rawDefinition = QStringLiteral("[] (BNC:0) || || %1")
        .arg(chineseDefinition);
    QSqlQuery upsert(database_);
    upsert.prepare(QStringLiteral(R"SQL(
        INSERT INTO userdb.entries(word, phonetic, bnc_rank, raw_definition)
        VALUES(?, ?, ?, ?)
        ON CONFLICT(word) DO UPDATE SET
            phonetic = excluded.phonetic,
            bnc_rank = excluded.bnc_rank,
            raw_definition = excluded.raw_definition
    )SQL"));
    upsert.addBindValue(word.toLower());
    upsert.addBindValue(phonetic);
    upsert.addBindValue(bncRank);
    upsert.addBindValue(rawDefinition);
    if (!upsert.exec()) {
        database_.rollback();
        setError(errorMessage, upsert.lastError().text());
        return false;
    }

    QSqlQuery idQuery(database_);
    idQuery.prepare(QStringLiteral(
        "SELECT id FROM userdb.entries WHERE word = ? COLLATE NOCASE"));
    idQuery.addBindValue(word);
    if (!idQuery.exec() || !idQuery.next()) {
        database_.rollback();
        setError(errorMessage, idQuery.lastError().text());
        return false;
    }
    const qlonglong entryId = idQuery.value(0).toLongLong();

    QSqlQuery deleteSenses(database_);
    deleteSenses.prepare(QStringLiteral("DELETE FROM userdb.senses WHERE entry_id = ?"));
    deleteSenses.addBindValue(entryId);
    if (!deleteSenses.exec()) {
        database_.rollback();
        setError(errorMessage, deleteSenses.lastError().text());
        return false;
    }

    QSqlQuery insertSense(database_);
    insertSense.prepare(QStringLiteral(
        "INSERT INTO userdb.senses(entry_id, sense_order, part_of_speech, english, chinese) "
        "VALUES(?, 0, '', '', ?)"));
    insertSense.addBindValue(entryId);
    insertSense.addBindValue(chineseDefinition);
    if (!insertSense.exec()) {
        database_.rollback();
        setError(errorMessage, insertSense.lastError().text());
        return false;
    }

    QSqlQuery restore(database_);
    restore.prepare(QStringLiteral(
        "DELETE FROM userdb.deleted_words WHERE word = ? COLLATE NOCASE"));
    restore.addBindValue(word);
    if (!restore.exec() || !database_.commit()) {
        database_.rollback();
        setError(errorMessage, restore.lastError().text());
        return false;
    }

    if (reference != nullptr) {
        *reference = {
            entryId,
            EntrySource::User,
            bncRank.isNull() ? 0 : bncRank.toInt()
        };
    }
    return true;
}

bool DictionaryRepository::removeWord(const QString &word, bool *removed,
                                      QString *errorMessage) {
    bool baseExists = false;
    bool userExists = false;
    if (!queryExists(database_, QStringLiteral(
            "SELECT 1 FROM main.entries WHERE word = ? COLLATE NOCASE"),
            word, &baseExists, errorMessage)
        || !queryExists(database_, QStringLiteral(
            "SELECT 1 FROM userdb.entries WHERE word = ? COLLATE NOCASE"),
            word, &userExists, errorMessage)) {
        return false;
    }

    if (!baseExists && !userExists) {
        if (removed != nullptr) {
            *removed = false;
        }
        return true;
    }

    if (!database_.transaction()) {
        setError(errorMessage, database_.lastError().text());
        return false;
    }

    QSqlQuery deleteSenses(database_);
    deleteSenses.prepare(QStringLiteral(
        "DELETE FROM userdb.senses WHERE entry_id IN "
        "(SELECT id FROM userdb.entries WHERE word = ? COLLATE NOCASE)"));
    deleteSenses.addBindValue(word);

    QSqlQuery deleteEntry(database_);
    deleteEntry.prepare(QStringLiteral(
        "DELETE FROM userdb.entries WHERE word = ? COLLATE NOCASE"));
    deleteEntry.addBindValue(word);

    if (!deleteSenses.exec() || !deleteEntry.exec()) {
        database_.rollback();
        setError(errorMessage, deleteEntry.lastError().text());
        return false;
    }

    QSqlQuery deletionMarker(database_);
    if (baseExists) {
        deletionMarker.prepare(QStringLiteral(
            "INSERT OR IGNORE INTO userdb.deleted_words(word) VALUES(?)"));
    } else {
        deletionMarker.prepare(QStringLiteral(
            "DELETE FROM userdb.deleted_words WHERE word = ? COLLATE NOCASE"));
    }
    deletionMarker.addBindValue(word.toLower());
    if (!deletionMarker.exec() || !database_.commit()) {
        database_.rollback();
        setError(errorMessage, deletionMarker.lastError().text());
        return false;
    }

    if (removed != nullptr) {
        *removed = true;
    }
    return true;
}

bool DictionaryRepository::ensureUserSchema(QString *errorMessage) {
    const QStringList statements{
        QStringLiteral(R"SQL(
            CREATE TABLE IF NOT EXISTS userdb.entries (
                id INTEGER PRIMARY KEY,
                word TEXT NOT NULL UNIQUE COLLATE NOCASE,
                phonetic TEXT,
                bnc_rank INTEGER,
                raw_definition TEXT NOT NULL DEFAULT ''
            )
        )SQL"),
        QStringLiteral(R"SQL(
            CREATE TABLE IF NOT EXISTS userdb.senses (
                id INTEGER PRIMARY KEY,
                entry_id INTEGER NOT NULL,
                sense_order INTEGER NOT NULL,
                part_of_speech TEXT,
                english TEXT,
                chinese TEXT,
                FOREIGN KEY(entry_id) REFERENCES entries(id) ON DELETE CASCADE
            )
        )SQL"),
        QStringLiteral(
            "CREATE INDEX IF NOT EXISTS userdb.idx_senses_entry "
            "ON senses(entry_id, sense_order)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS userdb.deleted_words ("
            "word TEXT PRIMARY KEY COLLATE NOCASE)"),
        QStringLiteral(
            "CREATE TABLE IF NOT EXISTS userdb.metadata ("
            "key TEXT PRIMARY KEY, value TEXT NOT NULL)"),
        QStringLiteral(
            "INSERT OR REPLACE INTO userdb.metadata(key, value) "
            "VALUES('schema_version', '1')")
    };

    for (const QString &statement : statements) {
        if (!execute(statement, errorMessage)) {
            return false;
        }
    }
    return true;
}

bool DictionaryRepository::execute(const QString &sql, QString *errorMessage) const {
    QSqlQuery query(database_);
    if (!query.exec(sql)) {
        setError(errorMessage, query.lastError().text());
        return false;
    }
    return true;
}

void DictionaryRepository::close() {
    if (!database_.isValid()) {
        return;
    }

    database_.close();
    database_ = QSqlDatabase();
    QSqlDatabase::removeDatabase(connectionName_);
}
