#include "mainwindow.h"

#include "dictionaryrepository.h"

#include <QtConcurrent/QtConcurrentRun>

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMessageBox>
#include <QPushButton>
#include <QStandardPaths>
#include <QStringList>
#include <QTextEdit>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace {

const QString kBaseDatabaseFile = QStringLiteral("dictionary.db");
const QString kUserDatabaseFile = QStringLiteral("user_dictionary.db");
constexpr int kAutocompleteDebounceMs = 250;
constexpr std::size_t kAutocompleteScanLimit = 1000;
constexpr std::size_t kDisplayedSuggestions = 50;
constexpr std::size_t kSimilarWordLimit = 15;

QString fromUtf8(const std::string &value) {
    return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

std::string toUtf8(const QString &value) {
    return value.toUtf8().toStdString();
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

QString normalizedWord(const QString &word) {
    return word.trimmed().toLower();
}

QString dataDirectory() {
    const QString configured = qEnvironmentVariable("SMART_DICTIONARY_DATA_DIR");
    return configured.isEmpty() ? QDir::currentPath() : QDir(configured).absolutePath();
}

QString userDatabasePath(const QString &baseDirectory) {
    const QString configured = qEnvironmentVariable("SMART_DICTIONARY_USER_DIR");
    if (!configured.isEmpty()) {
        return QDir(configured).filePath(kUserDatabaseFile);
    }

    // 兼容从旧版 clean_dict.txt 迁移出的同目录用户数据库。
    const QString migratedDatabase = QDir(baseDirectory).filePath(kUserDatabaseFile);
    if (QFileInfo::exists(migratedDatabase)) {
        return migratedDatabase;
    }

    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation))
        .filePath(kUserDatabaseFile);
}

QString briefDefinition(const DictionaryEntry &entry) {
    for (const DictionarySense &sense : entry.senses) {
        const QString text = !sense.chinese.trimmed().isEmpty()
            ? sense.chinese.trimmed()
            : sense.english.trimmed();
        if (!text.isEmpty()) {
            return text.simplified();
        }
    }
    return entry.rawDefinition.simplified();
}

QString formatDefinition(const DictionaryEntry &entry) {
    QString html = QStringLiteral(
        "<div style='font-family: Arial, sans-serif; line-height: 1.5;'>"
        "<span style='font-size: 24px; font-weight: bold; color: #2c3e50;'>%1</span>")
        .arg(entry.word.toHtmlEscaped());

    QStringList metadata;
    if (!entry.phonetic.isEmpty()) {
        metadata.push_back(QStringLiteral("[%1]").arg(entry.phonetic.toHtmlEscaped()));
    }
    if (entry.bncRank.has_value()) {
        metadata.push_back(QStringLiteral("BNC %1").arg(*entry.bncRank));
    }
    if (!metadata.isEmpty()) {
        html += QStringLiteral("<br><span style='font-size: 14px; color: #7f8c8d;'>%1</span>")
            .arg(metadata.join(QStringLiteral(" · ")));
    }

    if (entry.senses.isEmpty()) {
        return html + QStringLiteral("<br><br><div style='font-size: 16px;'>%1</div></div>")
            .arg(entry.rawDefinition.toHtmlEscaped());
    }

    html += QStringLiteral("<br><br>");
    for (const DictionarySense &sense : entry.senses) {
        html += QStringLiteral("<div style='margin-bottom: 12px;'>");
        if (!sense.partOfSpeech.isEmpty()) {
            html += QStringLiteral(
                "<span style='font-weight: bold; color: #8e44ad;'>%1</span> ")
                .arg(sense.partOfSpeech.toHtmlEscaped());
        }
        if (!sense.english.isEmpty()) {
            html += QStringLiteral("<span style='font-size: 15px; color: #2980b9;'>%1</span>")
                .arg(sense.english.toHtmlEscaped());
        }
        if (!sense.chinese.isEmpty()) {
            html += QStringLiteral("<div style='font-size: 16px; color: #34495e;'>%1</div>")
                .arg(sense.chinese.toHtmlEscaped());
        }
        html += QStringLiteral("</div>");
    }
    return html + QStringLiteral("</div>");
}

void addSuggestionItem(QListWidget *list, const DictionaryEntry &entry) {
    const QString displayText = QStringLiteral("%1 - %2")
        .arg(entry.word, briefDefinition(entry));
    auto *item = new QListWidgetItem(displayText, list);
    item->setData(Qt::UserRole, entry.word);
}

bool rankBefore(const TrieMatch &left, const TrieMatch &right) {
    if (left.reference.bncRank == 0 && right.reference.bncRank != 0) {
        return false;
    }
    if (left.reference.bncRank != 0 && right.reference.bncRank == 0) {
        return true;
    }
    if (left.reference.bncRank != right.reference.bncRank) {
        return left.reference.bncRank < right.reference.bncRank;
    }
    return left.word < right.word;
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent) {
    buildUi();
    connectSignals();
    startDictionaryLoad();
}

MainWindow::~MainWindow() {
    if (dictionaryLoadWatcher_.isRunning()) {
        dictionaryLoadWatcher_.waitForFinished();
    }
}

void MainWindow::buildUi() {
    setWindowTitle(QStringLiteral("智能英文词典"));
    resize(560, 640);

    auto *centralWidget = new QWidget(this);
    auto *mainLayout = new QVBoxLayout(centralWidget);
    auto *searchLayout = new QHBoxLayout();
    auto *managementLayout = new QHBoxLayout();

    inputBox_ = new QLineEdit(centralWidget);
    inputBox_->setObjectName(QStringLiteral("wordInput"));
    inputBox_->setPlaceholderText(QStringLiteral("输入英文单词或前缀"));
    searchButton_ = new QPushButton(QStringLiteral("查询"), centralWidget);
    searchButton_->setObjectName(QStringLiteral("searchButton"));
    searchLayout->addWidget(inputBox_);
    searchLayout->addWidget(searchButton_);

    suggestionList_ = new QListWidget(centralWidget);
    suggestionList_->setObjectName(QStringLiteral("suggestionList"));
    suggestionList_->setFixedHeight(140);

    resultArea_ = new QTextEdit(centralWidget);
    resultArea_->setObjectName(QStringLiteral("resultArea"));
    resultArea_->setReadOnly(true);

    addButton_ = new QPushButton(QStringLiteral("添加单词"), centralWidget);
    addButton_->setObjectName(QStringLiteral("addButton"));
    deleteButton_ = new QPushButton(QStringLiteral("删除单词"), centralWidget);
    deleteButton_->setObjectName(QStringLiteral("deleteButton"));
    managementLayout->addWidget(addButton_);
    managementLayout->addWidget(deleteButton_);

    mainLayout->addLayout(searchLayout);
    mainLayout->addWidget(new QLabel(QStringLiteral("补全与拼写建议"), centralWidget));
    mainLayout->addWidget(suggestionList_);
    mainLayout->addWidget(new QLabel(QStringLiteral("查询结果"), centralWidget));
    mainLayout->addWidget(resultArea_);
    mainLayout->addLayout(managementLayout);
    setCentralWidget(centralWidget);
    setDictionaryControlsEnabled(false);
}

void MainWindow::connectSignals() {
    autocompleteTimer_.setInterval(kAutocompleteDebounceMs);
    autocompleteTimer_.setSingleShot(true);

    connect(searchButton_, &QPushButton::clicked, this, &MainWindow::onSearchClicked);
    connect(inputBox_, &QLineEdit::returnPressed, this, &MainWindow::onSearchClicked);
    connect(inputBox_, &QLineEdit::textChanged, this, &MainWindow::onInputTextChanged);
    connect(addButton_, &QPushButton::clicked, this, &MainWindow::onAddWordClicked);
    connect(deleteButton_, &QPushButton::clicked, this, &MainWindow::onDeleteWordClicked);
    connect(suggestionList_, &QListWidget::itemClicked, this, &MainWindow::onSuggestionClicked);
    connect(&autocompleteTimer_, &QTimer::timeout, this, &MainWindow::updateSuggestions);
    connect(&dictionaryLoadWatcher_, &QFutureWatcher<DictionaryLoadResult>::finished,
            this, &MainWindow::onDictionaryLoadFinished);
}

void MainWindow::startDictionaryLoad() {
    autocompleteTimer_.stop();
    suggestionList_->clear();
    setDictionaryControlsEnabled(false);
    resultArea_->setPlainText(QStringLiteral("正在后台加载词典，请稍候…"));

    const QString baseDirectory = dataDirectory();
    const QString baseDatabase = QDir(baseDirectory).filePath(kBaseDatabaseFile);
    const QString userDatabase = userDatabasePath(baseDirectory);

    dictionaryLoadWatcher_.setFuture(QtConcurrent::run([baseDatabase, userDatabase] {
        DictionaryLoadResult result;
        result.baseDatabaseFile = baseDatabase;
        result.userDatabaseFile = userDatabase;
        result.dictionary = std::make_shared<Trie>();

        DictionaryRepository repository(baseDatabase, userDatabase);
        if (!repository.open(&result.errorMessage)
            || !repository.buildIndex(*result.dictionary, &result.wordCount,
                                      &result.errorMessage)) {
            result.dictionary.reset();
        }
        return result;
    }));
}

void MainWindow::onDictionaryLoadFinished() {
    const DictionaryLoadResult result = dictionaryLoadWatcher_.result();
    if (!result.dictionary) {
        resultArea_->setPlainText(result.errorMessage);
        return;
    }

    auto repository = std::make_unique<DictionaryRepository>(
        result.baseDatabaseFile, result.userDatabaseFile);
    QString errorMessage;
    if (!repository->open(&errorMessage)) {
        resultArea_->setPlainText(errorMessage);
        return;
    }

    dictionary_ = result.dictionary;
    repository_ = std::move(repository);
    resultArea_->setPlainText(
        QStringLiteral("词典加载完成：%1 个单词")
            .arg(static_cast<qulonglong>(result.wordCount)));
    setDictionaryControlsEnabled(true);
}

void MainWindow::setDictionaryControlsEnabled(bool enabled) {
    inputBox_->setEnabled(enabled);
    searchButton_->setEnabled(enabled);
    suggestionList_->setEnabled(enabled);
    addButton_->setEnabled(enabled);
    deleteButton_->setEnabled(enabled);
}

void MainWindow::onSearchClicked() {
    autocompleteTimer_.stop();
    if (!dictionary_ || !repository_) {
        resultArea_->setPlainText(QStringLiteral("词典仍在加载，请稍后再试。"));
        return;
    }

    const QString word = normalizedWord(inputBox_->text());
    if (!isAsciiWord(word)) {
        resultArea_->setPlainText(QStringLiteral("请输入仅包含 A-Z 的英文单词。"));
        return;
    }

    const std::string key = toUtf8(word);
    const auto reference = dictionary_->find(key);
    if (reference.has_value()) {
        const auto entry = repository_->loadEntry(*reference);
        if (entry.has_value()) {
            suggestionList_->clear();
            resultArea_->setHtml(formatDefinition(*entry));
            return;
        }
    }

    suggestionList_->clear();
    resultArea_->setPlainText(QStringLiteral("未找到该单词，正在查找相近拼写…"));
    QApplication::processEvents();

    std::vector<TrieMatch> similarWords = dictionary_->searchSimilar(
        key, 2, kSimilarWordLimit);
    if (similarWords.empty()) {
        resultArea_->append(QStringLiteral("没有找到相近的拼写建议。"));
        return;
    }

    QString html = QStringLiteral("<p>你是否想查询：</p>");
    for (const TrieMatch &match : similarWords) {
        const auto entry = repository_->loadEntry(match.reference);
        if (!entry.has_value()) {
            continue;
        }
        addSuggestionItem(suggestionList_, *entry);
        html += formatDefinition(*entry)
            + QStringLiteral("<hr style='border: 1px solid #bdc3c7;'>");
    }
    resultArea_->setHtml(html);
}

void MainWindow::onInputTextChanged(const QString &text) {
    autocompleteTimer_.stop();
    suggestionList_->clear();
    pendingPrefix_ = normalizedWord(text);
    if (dictionary_ && isAsciiWord(pendingPrefix_)) {
        autocompleteTimer_.start();
    }
}

void MainWindow::updateSuggestions() {
    if (!dictionary_ || !repository_) {
        return;
    }

    const QString prefix = normalizedWord(inputBox_->text());
    if (prefix != pendingPrefix_ || !isAsciiWord(prefix)) {
        return;
    }

    std::vector<TrieMatch> matches = dictionary_->autocomplete(
        toUtf8(prefix), kAutocompleteScanLimit);
    std::sort(matches.begin(), matches.end(), rankBefore);

    const std::size_t displayCount = std::min(kDisplayedSuggestions, matches.size());
    for (std::size_t index = 0; index < displayCount; ++index) {
        const auto entry = repository_->loadEntry(matches[index].reference);
        if (entry.has_value()) {
            addSuggestionItem(suggestionList_, *entry);
        }
    }
}

void MainWindow::onAddWordClicked() {
    if (!dictionary_ || !repository_) {
        return;
    }

    bool accepted = false;
    const QString word = normalizedWord(QInputDialog::getText(
        this, QStringLiteral("添加单词"), QStringLiteral("请输入英文单词："),
        QLineEdit::Normal, QString{}, &accepted));
    if (!accepted) {
        return;
    }
    if (!isAsciiWord(word)) {
        QMessageBox::warning(this, QStringLiteral("格式错误"),
                             QStringLiteral("单词只能包含 A-Z 英文字母。"));
        return;
    }

    if (dictionary_->find(toUtf8(word)).has_value()) {
        const auto answer = QMessageBox::question(
            this, QStringLiteral("单词已存在"),
            QStringLiteral("“%1”已存在，是否覆盖现有释义？").arg(word));
        if (answer != QMessageBox::Yes) {
            return;
        }
    }

    const QString definition = QInputDialog::getText(
        this, QStringLiteral("添加单词"), QStringLiteral("请输入中文释义："),
        QLineEdit::Normal, QString{}, &accepted).trimmed();
    if (!accepted || definition.isEmpty()) {
        return;
    }

    EntryReference reference;
    QString errorMessage;
    if (!repository_->upsertWord(word, definition, &reference, &errorMessage)
        || !dictionary_->insert(toUtf8(word), reference)) {
        QMessageBox::warning(this, QStringLiteral("添加失败"), errorMessage);
        return;
    }
    QMessageBox::information(this, QStringLiteral("添加成功"),
                             QStringLiteral("已添加“%1”，修改已保存。").arg(word));
}

void MainWindow::onDeleteWordClicked() {
    if (!dictionary_ || !repository_) {
        return;
    }

    const QString word = normalizedWord(inputBox_->text());
    if (!isAsciiWord(word)) {
        QMessageBox::warning(this, QStringLiteral("格式错误"),
                             QStringLiteral("请在输入框中填写仅包含 A-Z 的英文单词。"));
        return;
    }

    bool removed = false;
    QString errorMessage;
    if (!repository_->removeWord(word, &removed, &errorMessage)) {
        QMessageBox::warning(this, QStringLiteral("删除失败"), errorMessage);
        return;
    }
    if (!removed) {
        QMessageBox::information(this, QStringLiteral("未找到单词"),
                                 QStringLiteral("词典中没有“%1”。").arg(word));
        return;
    }

    dictionary_->remove(toUtf8(word));
    suggestionList_->clear();
    resultArea_->setPlainText(QStringLiteral("已删除“%1”，修改已保存。").arg(word));
}

void MainWindow::onSuggestionClicked(QListWidgetItem *item) {
    if (item == nullptr) {
        return;
    }
    const QString word = item->data(Qt::UserRole).toString();
    if (word.isEmpty()) {
        return;
    }

    inputBox_->blockSignals(true);
    inputBox_->setText(word);
    inputBox_->blockSignals(false);
    onSearchClicked();
}
