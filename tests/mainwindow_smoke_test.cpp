#include "mainwindow.h"

#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QTextEdit>
#include <QtTest>

class MainWindowSmokeTest final : public QObject {
    Q_OBJECT

private slots:
    void loadsDictionaryWithoutBlockingControls() {
        MainWindow window;

        auto *input = window.findChild<QLineEdit *>(QStringLiteral("wordInput"));
        auto *searchButton = window.findChild<QPushButton *>(QStringLiteral("searchButton"));
        auto *suggestionList = window.findChild<QListWidget *>(QStringLiteral("suggestionList"));
        auto *resultArea = window.findChild<QTextEdit *>(QStringLiteral("resultArea"));
        QVERIFY(input != nullptr);
        QVERIFY(searchButton != nullptr);
        QVERIFY(suggestionList != nullptr);
        QVERIFY(resultArea != nullptr);
        QVERIFY(!input->isEnabled());

        QTRY_VERIFY_WITH_TIMEOUT(input->isEnabled(), 30000);
        QVERIFY(searchButton->isEnabled());
        QVERIFY(resultArea->toPlainText().contains(QStringLiteral("词典加载完成")));

        input->setText(QStringLiteral("app"));
        QTRY_VERIFY_WITH_TIMEOUT(suggestionList->count() > 0, 3000);

        input->setText(QStringLiteral("a"));
        QTest::mouseClick(searchButton, Qt::LeftButton);
        QTRY_VERIFY(!resultArea->toPlainText().isEmpty());
    }
};

QTEST_MAIN(MainWindowSmokeTest)

#include "mainwindow_smoke_test.moc"
