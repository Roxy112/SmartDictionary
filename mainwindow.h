#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QFutureWatcher>
#include <QMainWindow>
#include <QString>
#include <QTimer>

#include <cstddef>
#include <memory>

#include "trie.h"

class DictionaryRepository;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QTextEdit;

class MainWindow final : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

private slots:
    void onSearchClicked();
    void onInputTextChanged(const QString &text);
    void onAddWordClicked();
    void onDeleteWordClicked();
    void onSuggestionClicked(QListWidgetItem *item);

private:
    struct DictionaryLoadResult {
        std::shared_ptr<Trie> dictionary;
        QString baseDatabaseFile;
        QString userDatabaseFile;
        QString errorMessage;
        std::size_t wordCount = 0;
    };

    void buildUi();
    void connectSignals();
    void startDictionaryLoad();
    void onDictionaryLoadFinished();
    void updateSuggestions();
    void setDictionaryControlsEnabled(bool enabled);

    QLineEdit *inputBox_ = nullptr;
    QPushButton *searchButton_ = nullptr;
    QTextEdit *resultArea_ = nullptr;
    QListWidget *suggestionList_ = nullptr;
    QPushButton *addButton_ = nullptr;
    QPushButton *deleteButton_ = nullptr;

    std::shared_ptr<Trie> dictionary_;
    std::unique_ptr<DictionaryRepository> repository_;
    QFutureWatcher<DictionaryLoadResult> dictionaryLoadWatcher_;
    QTimer autocompleteTimer_;
    QString pendingPrefix_;
};

#endif // MAINWINDOW_H
