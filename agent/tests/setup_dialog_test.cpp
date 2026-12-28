// Clicks through the setup window. By default a few canned answers stand in for
// Cloudflare. To rehearse against a server that really runs, start
// `npm run fake-cloudflare` and set EARSHOT_CLOUDFLARE_STAND_IN.
// EARSHOT_SCREENSHOTS names a folder for pictures of every page.
#include "platform/simulated_source.h"
#include "ui/settings_dialog.h"
#include "ui/setup_dialog.h"

#include "fake_server.h"

#include <QCheckBox>
#include <QClipboard>
#include <QDesktopServices>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QNetworkReply>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QUrlQuery>

class SetupDialogTest : public QObject {
    Q_OBJECT
    QTemporaryDir m_folder;
    FakeServer m_server;
    bool m_real = false;
    QUrl m_opened;
    QString m_password;

    static QWidget *page(QWidget &dialog) { return dialog.findChild<QStackedWidget *>()->currentWidget(); }
    static QPushButton *button(QWidget *in, const QString &text)
    {
        for (auto *candidate : in->findChildren<QPushButton *>())
            if (candidate->text() == text) return candidate;
        qFatal("No button %s", qPrintable(text));
    }
    static void click(QWidget *in, const QString &text) { QTest::mouseClick(button(in, text), Qt::LeftButton); }
    static QLineEdit *field(QWidget *in, const QString &name)
    {
        for (auto *candidate : in->findChildren<QLineEdit *>())
            if (candidate->accessibleName() == name) return candidate;
        qFatal("No field %s", qPrintable(name));
    }
    static bool shows(QWidget *in, const QString &text)
    {
        for (auto *label : in->findChildren<QLabel *>())
            if (label->text().contains(text)) return true;
        return false;
    }
    static void picture(QWidget &window, const char *name)
    {
        const QString folder = qEnvironmentVariable("EARSHOT_SCREENSHOTS");
        if (!folder.isEmpty()) window.grab().save(folder + '/' + name + ".png");
    }
    QString settingsFile(const char *name) const { return m_folder.filePath(name); }

public slots:
    void open(const QUrl &url) { m_opened = url; }

private slots:
    void initTestCase()
    {
        QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
        // Never touch the real login items or browser.
        qputenv("HOME", m_folder.path().toUtf8());
        QDesktopServices::setUrlHandler("https", this, "open");
        QDesktopServices::setUrlHandler("http", this, "open");
        m_real = qEnvironmentVariableIsSet("EARSHOT_CLOUDFLARE_STAND_IN");
        if (m_real) return;
        qputenv("EARSHOT_CLOUDFLARE_STAND_IN", m_server.url().toString().toUtf8());
        m_server.answer = [](const FakeServer::Request &request) -> std::pair<int, QByteArray> {
            if (request.line.contains("/accounts?")) return {200, R"({"success":true,"result":[{"id":"a","name":"A"}]})"};
            if (request.line.contains("/settings")) return {404, R"({"success":false,"errors":[{"code":10007}]})"};
            if (request.line.contains("/setup/devices")) return {201, R"({"token":"es_new"})"};
            if (request.line.contains("/api/now")) return {200, R"({"state":"none"})"};
            if (request.line.contains("/api/")) return {200, R"({"ok":true})"};
            return {200, R"({"success":true,"result":{"subdomain":"me","jwt":"x","buckets":[]}})"};
        };
    }

    void createsAServer()
    {
        Settings settings(settingsFile("first.ini"));
        Agent agent(settings, std::make_unique<SimulatedSource>());
        SetupDialog dialog(agent);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        picture(dialog, "1-welcome");
        QVERIFY(button(page(dialog), "Create my server")->isDefault());
        click(page(dialog), "Create my server");

        click(page(dialog), "Open Cloudflare");
        QCOMPARE(m_opened.host(), "dash.cloudflare.com");
        m_password = field(page(dialog), "Setup password")->text();
        click(page(dialog), "Create my server");
        QVERIFY(shows(page(dialog), "Paste the token from Cloudflare first."));
        field(page(dialog), "Cloudflare token")->setText(" test ");
        field(page(dialog), "Setup password")->setText("short");
        click(page(dialog), "Create my server");
        QVERIFY(shows(page(dialog), "at least 16 characters"));
        QVERIFY(!settings.isConfigured());
        if (m_real) {
            field(page(dialog), "Setup password")->setText(m_password);
            field(page(dialog), "Cloudflare token")->setText("wrong");
            click(page(dialog), "Create my server");
            QTRY_VERIFY(shows(page(dialog), "does not accept this token"));
            picture(dialog, "2-create-error");
            field(page(dialog), "Cloudflare token")->setText("test");
        }
        field(page(dialog), "Setup password")->setText(m_password);
        click(page(dialog), "Create my server");
        QVERIFY(!field(page(dialog), "Cloudflare token")->isEnabled());
        if (m_real) {
            QTRY_VERIFY(shows(page(dialog), "Starting your server"));
            picture(dialog, "3-create-working");
        }
        QTRY_VERIFY_WITH_TIMEOUT(shows(page(dialog), "You are connected"), 20'000);
        QTest::qWait(50);
        picture(dialog, "4-done");

        QVERIFY(settings.isConfigured());
        QVERIFY(settings.token().startsWith("es_"));
        QTRY_COMPARE(agent.reporter().status(), Reporter::Status::Ok);
        const QString code = page(dialog)->findChild<QPlainTextEdit *>()->toPlainText();
        QCOMPARE(code, "<script src=\"" + settings.server() + "/widget.js\" defer></script>\n<now-playing></now-playing>");
        // Neither secret may end up on disk.
        QFile file(settings.path());
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray saved = file.readAll();
        QVERIFY(!saved.contains(m_password.toUtf8()));
        QVERIFY(!saved.contains("test"));

        auto *autostart = page(dialog)->findChild<QCheckBox *>();
        QVERIFY(autostart->isChecked());
        autostart->setChecked(false);
        click(page(dialog), "Finish");
        QVERIFY(!dialog.isVisible());

        SettingsDialog settingsWindow(agent);
        settingsWindow.show();
        QVERIFY(QTest::qWaitForWindowExposed(&settingsWindow));
        picture(settingsWindow, "5-settings");
        QVERIFY(shows(&settingsWindow, settings.server()));
        for (auto *label : settingsWindow.findChildren<QLabel *>())
            QVERIFY2(label->width() >= label->minimumSizeHint().width()
                         && label->height() >= label->heightForWidth(label->width()), qPrintable(label->text()));
    }

    void updatesAServerThatIsThere()
    {
        if (!m_real) QSKIP("Needs npm run fake-cloudflare");
        Settings settings(settingsFile("again.ini"));
        Agent agent(settings, std::make_unique<SimulatedSource>());
        SetupDialog dialog(agent);
        dialog.show();
        click(page(dialog), "Create my server");
        m_password = field(page(dialog), "Setup password")->text();
        field(page(dialog), "Cloudflare token")->setText("test");
        bool asked = false;
        QTimer answer;
        connect(&answer, &QTimer::timeout, this, [&] {
            auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            if (!box) return;
            answer.stop();
            asked = box->text().contains("already have an Earshot server");
            picture(*box, "6-update-question");
            click(box, "Update");
        });
        answer.start(50);
        click(page(dialog), "Create my server");
        QTRY_VERIFY_WITH_TIMEOUT(shows(page(dialog), "You are connected"), 20'000);
        QVERIFY(asked);
        // The computer from the first test still works.
        Settings first(settingsFile("first.ini"));
        QNetworkAccessManager network;
        Reporter reporter(&network);
        reporter.setServer(Settings::parseServer(first.server()), first.token());
        QTRY_COMPARE(reporter.status(), Reporter::Status::Ok);
    }

    void connectsToAnExistingServer()
    {
        Settings settings(settingsFile("second.ini"));
        Agent agent(settings, std::make_unique<SimulatedSource>());
        SetupDialog dialog(agent);
        dialog.show();
        click(page(dialog), "I already have a server");
        click(page(dialog), "Connect");
        QVERIFY(shows(page(dialog), "Enter your server"));
        field(page(dialog), "Server address")->setText(qEnvironmentVariable("EARSHOT_CLOUDFLARE_STAND_IN"));
        m_opened.clear();
        click(page(dialog), "Connect");
        QTRY_VERIFY(!m_opened.isEmpty());
        QCOMPARE(m_opened.path(), "/setup");
        const QString shownCode = QUrlQuery(m_opened).queryItemValue("pair").left(6).toUpper();
        QVERIFY(shows(page(dialog), shownCode.left(3) + ' ' + shownCode.mid(3)));
        if (m_real) {
            picture(dialog, "7-existing");
            QTest::qWait(2'500);
            QVERIFY(!settings.isConfigured());
            approveInBrowser(shownCode);
        }
        QTRY_VERIFY_WITH_TIMEOUT(shows(page(dialog), "You are connected"), 10'000);
        QTRY_COMPARE(agent.reporter().status(), Reporter::Status::Ok);
    }

private:
    /// What the owner does on the page Earshot opened, with real forms.
    void approveInBrowser(const QString &code)
    {
        QNetworkAccessManager browser;  // Keeps the session cookie.
        const QByteArray fields = m_opened.query(QUrl::FullyEncoded).toLatin1();
        const auto post = [&](const QString &path, const QByteArray &body) {
            QUrl url = m_opened;
            url.setQuery(QString());
            const QByteArray origin = url.adjusted(QUrl::RemovePath).toString().toLatin1();
            url.setPath(path);
            QNetworkRequest request(url);
            request.setRawHeader("Origin", origin);
            request.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-www-form-urlencoded");
            QNetworkReply *reply = browser.post(request, body);
            while (!reply->isFinished()) QTest::qWait(20);
            return reply->readAll();
        };
        // Signing in leads back to the question, with the same code.
        const QByteArray page = post("/setup/login", fields + "&token=" + m_password.toUtf8());
        QVERIFY(page.contains("Codes match"));
        QVERIFY(page.contains((code.left(3) + ' ' + code.mid(3)).toLatin1()));
        const QString folder = qEnvironmentVariable("EARSHOT_SCREENSHOTS");
        if (!folder.isEmpty()) {
            QFile file(folder + "/approve.html");
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(page);
        }
        QVERIFY(post("/setup/devices/approve", fields).contains("is connected"));
    }
};

QTEST_MAIN(SetupDialogTest)
#include "setup_dialog_test.moc"
