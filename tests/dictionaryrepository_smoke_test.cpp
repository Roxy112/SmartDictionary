#include "dictionaryrepository.h"
#include "trie.h"

#include <QCoreApplication>
#include <QDir>
#include <QTemporaryDir>

#include <cassert>

int main(int argc, char *argv[]) {
    QCoreApplication application(argc, argv);
    assert(application.arguments().size() == 2);

    QTemporaryDir temporaryDirectory;
    assert(temporaryDirectory.isValid());

    DictionaryRepository repository(
        application.arguments().at(1),
        QDir(temporaryDirectory.path()).filePath(QStringLiteral("user_dictionary.db")));
    QString errorMessage;
    assert(repository.open(&errorMessage));

    Trie dictionary;
    std::size_t wordCount = 0;
    assert(repository.buildIndex(dictionary, &wordCount, &errorMessage));
    assert(wordCount > 300000);

    const auto appleReference = dictionary.find("apple");
    assert(appleReference.has_value());
    const auto apple = repository.loadEntry(*appleReference, &errorMessage);
    assert(apple.has_value());
    assert(apple->word == QStringLiteral("apple"));
    assert(!apple->rawDefinition.isEmpty());
    assert(!apple->senses.isEmpty());

    EntryReference customReference;
    assert(repository.upsertWord(QStringLiteral("codexfixtureword"),
                                 QStringLiteral("仓储层测试词条"),
                                 &customReference, &errorMessage));
    assert(customReference.source == EntrySource::User);
    assert(dictionary.insert("codexfixtureword", customReference));
    const auto custom = repository.loadEntry(customReference, &errorMessage);
    assert(custom.has_value());
    assert(custom->senses.size() == 1);
    assert(custom->senses.front().chinese == QStringLiteral("仓储层测试词条"));

    bool removed = false;
    assert(repository.removeWord(QStringLiteral("codexfixtureword"), &removed, &errorMessage));
    assert(removed);

    Trie rebuiltDictionary;
    assert(repository.buildIndex(rebuiltDictionary, nullptr, &errorMessage));
    assert(!rebuiltDictionary.find("codexfixtureword").has_value());
    assert(rebuiltDictionary.find("apple").has_value());
    return 0;
}
