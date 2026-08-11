#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QPair>
#include <QRegularExpression>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QStringConverter>
#include <QStringList>
#include <QTextStream>
#include <QUuid>
#include <QVariant>
#include <QVector>

#include <algorithm>
#include <optional>

namespace {

constexpr int kSchemaVersion = 1;

struct ParsedSense {
    QString partOfSpeech;
    QString english;
    QString chinese;
};

struct ParsedEntry {
    QString word;
    QString phonetic;
    QVariant bncRank;
    QString rawDefinition;
    QVector<ParsedSense> senses;
};

QString escapedSqlString(QString value) {
    value.replace(u'\'', QStringLiteral("''"));
    return value;
}

bool execute(QSqlDatabase database, const QString &sql, QString *errorMessage) {
    QSqlQuery query(database);
    if (!query.exec(sql)) {
        *errorMessage = query.lastError().text();
        return false;
    }
    return true;
}

bool createBaseSchema(QSqlDatabase database, QString *errorMessage) {
    const QStringList statements{
        QStringLiteral(R"SQL(
            CREATE TABLE entries (
                id INTEGER PRIMARY KEY,
                word TEXT NOT NULL UNIQUE COLLATE NOCASE,
                phonetic TEXT,
                bnc_rank INTEGER,
                raw_definition TEXT NOT NULL
            )
        )SQL"),
        QStringLiteral(R"SQL(
            CREATE TABLE senses (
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
            "CREATE TABLE metadata (key TEXT PRIMARY KEY, value TEXT NOT NULL)")
    };

    return std::all_of(statements.cbegin(), statements.cend(),
                       [database, errorMessage](const QString &statement) {
                           return execute(database, statement, errorMessage);
                       });
}

bool createUserSchema(QSqlDatabase database, QString *errorMessage) {
    const QStringList statements{
        QStringLiteral(R"SQL(
            CREATE TABLE userdb.entries (
                id INTEGER PRIMARY KEY,
                word TEXT NOT NULL UNIQUE COLLATE NOCASE,
                phonetic TEXT,
                bnc_rank INTEGER,
                raw_definition TEXT NOT NULL DEFAULT ''
            )
        )SQL"),
        QStringLiteral(R"SQL(
            CREATE TABLE userdb.senses (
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
            "CREATE INDEX userdb.idx_senses_entry ON senses(entry_id, sense_order)"),
        QStringLiteral(
            "CREATE TABLE userdb.deleted_words (word TEXT PRIMARY KEY COLLATE NOCASE)"),
        QStringLiteral(
            "CREATE TABLE userdb.metadata (key TEXT PRIMARY KEY, value TEXT NOT NULL)")
    };

    return std::all_of(statements.cbegin(), statements.cend(),
                       [database, errorMessage](const QString &statement) {
                           return execute(database, statement, errorMessage);
                       });
}

bool isAsciiWord(const QString &word) {
    if (word.isEmpty()) {
        return false;
    }
    return std::all_of(word.cbegin(), word.cend(), [](QChar character) {
        const ushort code = character.unicode();
        return (code >= 'a' && code <= 'z') || (code >= 'A' && code <= 'Z');
    });
}

QStringList splitDefinitionLines(QString definition) {
    definition.replace(QStringLiteral("\\r\\n"), QStringLiteral("\n"));
    definition.replace(QStringLiteral("\\n"), QStringLiteral("\n"));
    definition.replace(QStringLiteral("\\r"), QStringLiteral("\n"));
    return definition.split(u'\n', Qt::SkipEmptyParts);
}

QString extractPartOfSpeech(QString *definition) {
    static const QRegularExpression pattern(
        QStringLiteral(R"(^\s*((?:n|v|vt|vi|adj|adv|prep|pron|conj|interj|int|art|aux|num|abbr)\.?)(?:\s+|$))"),
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch match = pattern.match(*definition);
    if (!match.hasMatch()) {
        return {};
    }

    const QString partOfSpeech = match.captured(1).toLower();
    definition->remove(0, match.capturedLength());
    *definition = definition->trimmed();
    return partOfSpeech;
}

std::optional<ParsedEntry> parseLine(const QString &line) {
    int separator = 0;
    while (separator < line.size() && !line.at(separator).isSpace()) {
        ++separator;
    }

    const QString word = line.left(separator).toLower();
    if (!isAsciiWord(word)) {
        return std::nullopt;
    }

    const QString rawDefinition = line.mid(separator).trimmed();
    const QStringList parts = rawDefinition.split(QStringLiteral("||"), Qt::KeepEmptyParts);
    const QString metadata = parts.value(0).trimmed();
    const QString englishDefinition = parts.size() >= 2 ? parts.at(1).trimmed() : QString{};
    const QString chineseDefinition = parts.size() >= 3
        ? parts.mid(2).join(QStringLiteral("||")).trimmed()
        : (parts.size() == 1 ? rawDefinition : QString{});

    static const QRegularExpression phoneticPattern(QStringLiteral(R"(\[([^\]]*)\])"));
    static const QRegularExpression bncPattern(QStringLiteral(R"(\(BNC:(\d+)\))"));
    const auto phoneticMatch = phoneticPattern.match(metadata);
    const auto bncMatch = bncPattern.match(metadata);

    ParsedEntry entry;
    entry.word = word;
    entry.phonetic = phoneticMatch.hasMatch() ? phoneticMatch.captured(1).trimmed() : QString{};
    if (bncMatch.hasMatch() && bncMatch.captured(1).toInt() > 0) {
        entry.bncRank = bncMatch.captured(1).toInt();
    }
    entry.rawDefinition = rawDefinition;

    const QStringList englishLines = splitDefinitionLines(englishDefinition);
    const QStringList chineseLines = splitDefinitionLines(chineseDefinition);
    const qsizetype senseCount = std::max(englishLines.size(), chineseLines.size());
    entry.senses.reserve(senseCount);

    for (qsizetype index = 0; index < senseCount; ++index) {
        QString english = index < englishLines.size() ? englishLines.at(index).trimmed() : QString{};
        QString chinese = index < chineseLines.size() ? chineseLines.at(index).trimmed() : QString{};
        QString partOfSpeech = extractPartOfSpeech(&english);
        if (partOfSpeech.isEmpty()) {
            partOfSpeech = extractPartOfSpeech(&chinese);
        }
        entry.senses.push_back({partOfSpeech, english, chinese});
    }

    return entry;
}

QString sha256(const QString &filename) {
    QFile file(filename);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }

    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!file.atEnd()) {
        hash.addData(file.read(1024 * 1024));
    }
    return QString::fromLatin1(hash.result().toHex());
}

bool replaceFile(const QString &temporaryFile, const QString &destinationFile,
                 QString *errorMessage) {
    if (QFile::exists(destinationFile) && !QFile::remove(destinationFile)) {
        *errorMessage = QStringLiteral("Cannot replace existing database: %1").arg(destinationFile);
        return false;
    }
    if (!QFile::rename(temporaryFile, destinationFile)) {
        *errorMessage = QStringLiteral("Cannot move database to destination: %1").arg(destinationFile);
        return false;
    }
    return true;
}

bool importTextFile(const QString &sourceFile, const QString &destinationFile,
                    QString *errorMessage) {
    const QString temporaryFile = destinationFile + QStringLiteral(".tmp");
    QFile::remove(temporaryFile);

    QFile input(sourceFile);
    if (!input.open(QIODevice::ReadOnly | QIODevice::Text)) {
        *errorMessage = QStringLiteral("Cannot read source dictionary: %1").arg(sourceFile);
        return false;
    }

    const QString connectionName = QStringLiteral("import-%1").arg(
        QUuid::createUuid().toString(QUuid::WithoutBraces));
    QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
    database.setDatabaseName(temporaryFile);
    if (!database.open()) {
        *errorMessage = database.lastError().text();
        return false;
    }

    bool success = execute(database, QStringLiteral("PRAGMA journal_mode = OFF"), errorMessage)
        && execute(database, QStringLiteral("PRAGMA synchronous = OFF"), errorMessage)
        && execute(database, QStringLiteral("PRAGMA temp_store = MEMORY"), errorMessage)
        && createBaseSchema(database, errorMessage)
        && database.transaction();

    QSqlQuery insertEntry(database);
    insertEntry.prepare(QStringLiteral(
        "INSERT INTO entries(word, phonetic, bnc_rank, raw_definition) VALUES(?, ?, ?, ?)"));
    QSqlQuery insertSense(database);
    insertSense.prepare(QStringLiteral(
        "INSERT INTO senses(entry_id, sense_order, part_of_speech, english, chinese) "
        "VALUES(?, ?, ?, ?, ?)"));

    QTextStream stream(&input);
    stream.setEncoding(QStringConverter::Utf8);
    qlonglong importedEntries = 0;
    qlonglong importedSenses = 0;
    qlonglong rejectedLines = 0;

    while (success && !stream.atEnd()) {
        const auto parsedEntry = parseLine(stream.readLine());
        if (!parsedEntry.has_value()) {
            ++rejectedLines;
            continue;
        }

        insertEntry.bindValue(0, parsedEntry->word);
        insertEntry.bindValue(1, parsedEntry->phonetic);
        insertEntry.bindValue(2, parsedEntry->bncRank);
        insertEntry.bindValue(3, parsedEntry->rawDefinition);
        if (!insertEntry.exec()) {
            *errorMessage = QStringLiteral("Failed to import %1: %2")
                .arg(parsedEntry->word, insertEntry.lastError().text());
            success = false;
            break;
        }

        const qlonglong entryId = insertEntry.lastInsertId().toLongLong();
        for (qsizetype index = 0; index < parsedEntry->senses.size(); ++index) {
            const ParsedSense &sense = parsedEntry->senses.at(index);
            insertSense.bindValue(0, entryId);
            insertSense.bindValue(1, index);
            insertSense.bindValue(2, sense.partOfSpeech);
            insertSense.bindValue(3, sense.english);
            insertSense.bindValue(4, sense.chinese);
            if (!insertSense.exec()) {
                *errorMessage = insertSense.lastError().text();
                success = false;
                break;
            }
            ++importedSenses;
        }

        ++importedEntries;
        if (importedEntries % 50000 == 0) {
            qInfo().noquote() << QStringLiteral("Imported %1 entries...").arg(importedEntries);
        }
    }

    if (success) {
        success = database.commit()
            && execute(database, QStringLiteral(
                "CREATE INDEX idx_entries_bnc ON entries(bnc_rank)"), errorMessage)
            && execute(database, QStringLiteral(
                "CREATE INDEX idx_senses_entry ON senses(entry_id, sense_order)"), errorMessage);
    } else {
        database.rollback();
    }

    if (success) {
        QSqlQuery metadata(database);
        metadata.prepare(QStringLiteral("INSERT INTO metadata(key, value) VALUES(?, ?)"));
        const QVector<QPair<QString, QString>> values{
            {QStringLiteral("schema_version"), QString::number(kSchemaVersion)},
            {QStringLiteral("word_count"), QString::number(importedEntries)},
            {QStringLiteral("sense_count"), QString::number(importedSenses)},
            {QStringLiteral("rejected_lines"), QString::number(rejectedLines)},
            {QStringLiteral("source_file"), QFileInfo(sourceFile).fileName()},
            {QStringLiteral("source_sha256"), sha256(sourceFile)},
            {QStringLiteral("imported_at"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}
        };
        for (const auto &[key, value] : values) {
            metadata.bindValue(0, key);
            metadata.bindValue(1, value);
            if (!metadata.exec()) {
                *errorMessage = metadata.lastError().text();
                success = false;
                break;
            }
        }
    }

    insertEntry = QSqlQuery();
    insertSense = QSqlQuery();
    database.close();
    database = QSqlDatabase();
    QSqlDatabase::removeDatabase(connectionName);

    if (!success) {
        QFile::remove(temporaryFile);
        return false;
    }

    qInfo().noquote() << QStringLiteral(
        "Import complete: %1 entries, %2 senses, %3 rejected lines.")
        .arg(importedEntries).arg(importedSenses).arg(rejectedLines);
    return replaceFile(temporaryFile, destinationFile, errorMessage);
}

bool createUserDiff(const QString &baseDatabase, const QString &stateDatabase,
                    const QString &userDatabase, QString *errorMessage) {
    QFile::remove(userDatabase);
    const QString connectionName = QStringLiteral("diff-%1").arg(
        QUuid::createUuid().toString(QUuid::WithoutBraces));
    QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
    database.setDatabaseName(baseDatabase);
    if (!database.open()) {
        *errorMessage = database.lastError().text();
        return false;
    }

    const QString attachState = QStringLiteral("ATTACH DATABASE '%1' AS state")
        .arg(escapedSqlString(QFileInfo(stateDatabase).absoluteFilePath()));
    const QString attachUser = QStringLiteral("ATTACH DATABASE '%1' AS userdb")
        .arg(escapedSqlString(QFileInfo(userDatabase).absoluteFilePath()));
    bool success = execute(database, attachState, errorMessage)
        && execute(database, attachUser, errorMessage)
        && createUserSchema(database, errorMessage)
        && database.transaction();

    const QStringList migrationStatements{
        QStringLiteral(R"SQL(
            INSERT INTO userdb.deleted_words(word)
            SELECT base.word
            FROM main.entries AS base
            LEFT JOIN state.entries AS snapshot ON snapshot.word = base.word COLLATE NOCASE
            WHERE snapshot.id IS NULL
        )SQL"),
        QStringLiteral(R"SQL(
            INSERT INTO userdb.entries(word, phonetic, bnc_rank, raw_definition)
            SELECT snapshot.word, snapshot.phonetic, snapshot.bnc_rank, snapshot.raw_definition
            FROM state.entries AS snapshot
            LEFT JOIN main.entries AS base ON base.word = snapshot.word COLLATE NOCASE
            WHERE base.id IS NULL OR base.raw_definition <> snapshot.raw_definition
        )SQL"),
        QStringLiteral(R"SQL(
            INSERT INTO userdb.senses(entry_id, sense_order, part_of_speech, english, chinese)
            SELECT custom.id, sense.sense_order, sense.part_of_speech, sense.english, sense.chinese
            FROM userdb.entries AS custom
            JOIN state.entries AS snapshot ON snapshot.word = custom.word COLLATE NOCASE
            JOIN state.senses AS sense ON sense.entry_id = snapshot.id
        )SQL"),
        QStringLiteral(
            "INSERT INTO userdb.metadata(key, value) VALUES('schema_version', '1')"),
        QStringLiteral(
            "INSERT INTO userdb.metadata(key, value) VALUES('migrated_from', 'clean_dict.txt')")
    };

    for (const QString &statement : migrationStatements) {
        if (success && !execute(database, statement, errorMessage)) {
            success = false;
        }
    }

    if (success) {
        success = database.commit();
    } else {
        database.rollback();
    }

    if (success) {
        {
            QSqlQuery counts(database);
            counts.exec(QStringLiteral(
                "SELECT (SELECT COUNT(*) FROM userdb.entries), "
                "(SELECT COUNT(*) FROM userdb.deleted_words)"));
            if (counts.next()) {
                qInfo().noquote() << QStringLiteral(
                    "User state migrated: %1 additions/overrides, %2 deletions.")
                    .arg(counts.value(0).toLongLong())
                    .arg(counts.value(1).toLongLong());
            }
        }
    }

    database.close();
    database = QSqlDatabase();
    QSqlDatabase::removeDatabase(connectionName);
    return success;
}

} // namespace

int main(int argc, char *argv[]) {
    QCoreApplication application(argc, argv);
    const QStringList arguments = application.arguments();
    if (arguments.size() != 3 && arguments.size() != 5) {
        qCritical().noquote()
            << QStringLiteral(
                "Usage: dictionary_importer <real_dict.txt> <dictionary.db> "
                "[clean_dict.txt user_dictionary.db]");
        return 2;
    }

    QString errorMessage;
    if (!importTextFile(arguments.at(1), arguments.at(2), &errorMessage)) {
        qCritical().noquote() << errorMessage;
        return 1;
    }

    if (arguments.size() == 5) {
        const QString stateDatabase = arguments.at(4) + QStringLiteral(".state.tmp.db");
        if (!importTextFile(arguments.at(3), stateDatabase, &errorMessage)
            || !createUserDiff(arguments.at(2), stateDatabase, arguments.at(4), &errorMessage)) {
            QFile::remove(stateDatabase);
            qCritical().noquote() << errorMessage;
            return 1;
        }
        QFile::remove(stateDatabase);
    }

    return 0;
}
