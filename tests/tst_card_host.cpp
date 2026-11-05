#include <QtTest>

#include <QApplication>

#include "card_host.h"

// WebView2 needs a real HWND, so this gate deliberately does not run on the
// offscreen platform. The assertions read back the DOM that the render process
// actually built (via ExecuteScript), not pixels.
class TestCardHost : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void showsHtmlAndReadsBackDom();
    void reportsScriptErrors();

private:
    bool bringUp(CardHost *host);

    QString m_failure;
};

void TestCardHost::initTestCase()
{
    QVERIFY2(qApp != nullptr, "no QApplication: this gate cannot run offscreen");
}

bool TestCardHost::bringUp(CardHost *host)
{
    QObject::connect(host, &CardHost::failedToInitialize, this,
                     [this](const QString &message) { m_failure = message; });
    host->resize(640, 400);
    host->show();
    if (host->waitUntilReady(90000)) {
        return true;
    }
    if (m_failure.isEmpty()) {
        m_failure = QStringLiteral("等待 WebView2 初始化超时");
    }
    return false;
}

void TestCardHost::showsHtmlAndReadsBackDom()
{
    CardHost host;
    QVERIFY2(bringUp(&host), qPrintable(m_failure));
    QVERIFY(host.isReady());

    host.setHtml(QStringLiteral(
        "<!doctype html><html><head><title>卡面门</title>"
        "<style>.答案{font-weight:700}</style></head><body>"
        "<div id=\"probe\" class=\"答案\">卡面正文</div>"
        "<script>window.__arith = 6 * 7;</script></body></html>"));

    QString json;
    QString error;
    bool domUp = false;
    for (int attempt = 0; attempt < 300 && !domUp; ++attempt) {
        if (host.evalJs(QStringLiteral("document.getElementById('probe') ? document.getElementById('probe').textContent : 'NO-DOM'"),
                        &json, &error)) {
            domUp = (json != QStringLiteral("\"NO-DOM\""));
        } else {
            QFAIL(qPrintable(QStringLiteral("evalJs failed: %1").arg(error)));
        }
        if (!domUp) {
            QTest::qWait(50);
        }
    }
    QVERIFY2(domUp, "NavigateToString never produced the expected element");
    QCOMPARE(json, QStringLiteral("\"卡面正文\""));

    // document.title proves <head> was parsed, and a number proves the return
    // value is decoded rather than stringified.
    QVERIFY(host.evalJs(QStringLiteral("document.title"), &json, &error));
    QCOMPARE(json, QStringLiteral("\"卡面门\""));
    QVERIFY(host.evalJs(QStringLiteral("window.__arith"), &json, &error));
    QCOMPARE(json, QStringLiteral("42"));

    // CSS from the same document is live too, so styling a real card face is
    // not silently falling back to unstyled text.
    QVERIFY(host.evalJs(QStringLiteral("getComputedStyle(document.getElementById('probe')).fontWeight"), &json, &error));
    QVERIFY2(json.contains(QStringLiteral("bold")) || json.contains(QStringLiteral("700")),
             qPrintable(QStringLiteral("unexpected font weight: %1").arg(json)));
}

void TestCardHost::reportsScriptErrors()
{
    CardHost host;
    QVERIFY2(bringUp(&host), qPrintable(m_failure));
    host.setHtml(QStringLiteral("<!doctype html><body><p>控制组</p></body>"));
    QTest::qWait(200);

    QString json;
    QString error;

    // A throwing script must be reported as a failure, with the exception name.
    QVERIFY(!host.evalJs(QStringLiteral("undefinedThing.property"), &json, &error));
    QVERIFY2(!error.isEmpty(), "control failed: no error text for a throwing script");
    QVERIFY2(error.contains(QStringLiteral("ReferenceError")), qPrintable(QStringLiteral("error text was: %1").arg(error)));

    // control: a script that legitimately returns null must be reported as a
    // success. Plain ExecuteScript answered S_OK + "null" for both cases above
    // and below, which is why this host uses ExecuteScriptWithResult.
    QVERIFY2(host.evalJs(QStringLiteral("null"), &json, &error), qPrintable(error));
    QCOMPARE(json, QStringLiteral("null"));

    // Timeout: the renderer is busy for 4s, so the wait must give up at 800ms
    // rather than block the gate.
    QVERIFY(!host.evalJs(QStringLiteral("(function(){const t=Date.now();while(Date.now()-t<4000);return 7})()"),
                          &json, &error, 800));
    // The completion callback now lands after evalJs' stack frame is gone; it
    // may only touch its own heap slot. If that goes wrong the process dies
    // here, and the next call proves the host is still usable afterwards.
    QTest::qWait(5000);
    QVERIFY2(host.evalJs(QStringLiteral("document.body.tagName"), &json, &error), qPrintable(error));
    QCOMPARE(json, QStringLiteral("\"BODY\""));

    // A host that never initialized fails closed instead of hanging.
    CardHost cold;
    QVERIFY(!cold.evalJs(QStringLiteral("1"), &json, &error));
    QVERIFY2(error.contains(QStringLiteral("未就绪")), qPrintable(error));
}

QTEST_MAIN(TestCardHost)
#include "tst_card_host.moc"
