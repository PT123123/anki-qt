// Verifies a *packaged* anki-qt folder: launched with no Qt on PATH, no developer
// shell and no cargo, so a missing DLL/plugin really does fail here.
// One line per step; exits 0 only after PASS.

#include <QApplication>
#include <QDir>
#include <QDateTime>
#include <QStandardPaths>
#include <QThread>

#include <cstdio>

#include "anki_backend.h"
#include "card_host.h"

namespace {

void log(const QString &line)
{
    printf("%s\n", line.toUtf8().constData());
    fflush(stdout);
}

int fail(int code, const QString &stage, const QString &message)
{
    log(QStringLiteral("FAIL[%1] %2").arg(stage, message));
    return code;
}

} // namespace

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    const QString exeDir = QCoreApplication::applicationDirPath();
    log(QStringLiteral("exeDir %1").arg(exeDir));

    // The packaged layout is part of what is under test: the backend dll must be
    // resolved from the exe's own directory, not from a compile-time absolute path.
    AnkiBackend backend;
    QString error;
    const QString dll = exeDir + QStringLiteral("/anki_cxx.dll");
    if (!backend.load(dll, &error)) {
        return fail(2, QStringLiteral("load"), error);
    }
    log(QStringLiteral("buildhash %1").arg(backend.buildhash()));
    if (backend.buildhash().isEmpty()) {
        return fail(2, QStringLiteral("buildhash"), QStringLiteral("empty"));
    }

    QString dir = qEnvironmentVariable("ANKI_QT_SMOKE_DIR");
    if (dir.isEmpty()) {
        dir = QDir::tempPath() + QStringLiteral("/anki-qt-smoke-")
            + QString::number(QCoreApplication::applicationPid());
    }
    QDir().mkpath(dir);
    log(QStringLiteral("collection %1").arg(dir));

    if (!backend.start(dir + QStringLiteral("/collection.anki2"),
                       dir + QStringLiteral("/media"),
                       dir + QStringLiteral("/media.db"),
                       &error)) {
        return fail(3, QStringLiteral("start"), error);
    }

    const auto before = backend.deckNames(&error);
    if (!error.isEmpty() || before.isEmpty()) {
        return fail(3, QStringLiteral("deckNames"), error.isEmpty() ? QStringLiteral("no decks") : error);
    }
    log(QStringLiteral("decks %1").arg(before.size()));

    // Unique per run so repeated smoke passes do not collide on a reused dir.
    const QString probeDeck = QStringLiteral("出包冒烟-")
        + QString::number(QDateTime::currentSecsSinceEpoch());
    const qint64 deckId = backend.addDeck(probeDeck, &error);
    if (deckId <= 0) {
        return fail(3, QStringLiteral("addDeck"), error);
    }
    bool listed = false;
    for (const auto &deck : backend.deckNames(&error)) {
        listed = listed || deck.name == probeDeck;
    }
    if (!listed) {
        return fail(3, QStringLiteral("addDeck"), QStringLiteral("%1 not listed after add").arg(probeDeck));
    }
    log(QStringLiteral("deck round-trip ok id=%1").arg(deckId));

    CardHost host;
    host.resize(640, 400);
    host.show();
    if (!host.waitUntilReady(90000)) {
        return fail(4, QStringLiteral("webview2"), QStringLiteral("card host did not initialize"));
    }
    host.setHtml(QStringLiteral(
        "<!doctype html><meta charset=\"utf-8\"><title>smoke</title>"
        "<body><div id=\"card\">出包卡面</div></body>"));

    QString json;
    bool rendered = false;
    for (int attempt = 0; attempt < 300 && !rendered; ++attempt) {
        if (!host.evalJs(QStringLiteral("document.getElementById('card') ? document.getElementById('card').textContent : 'NO-DOM'"),
                         &json, &error)) {
            return fail(4, QStringLiteral("evalJs"), error);
        }
        rendered = (json != QStringLiteral("\"NO-DOM\""));
        if (!rendered) {
            QThread::msleep(50);
        }
    }
    // Compared here, not by whoever reads the log: the console this line lands in
    // is rarely UTF-8, so the text would print as '?' and prove nothing.
    const QString expected = QStringLiteral("\"出包卡面\"");
    if (json != expected) {
        return fail(4, QStringLiteral("render"),
                    QStringLiteral("card dom is %1 chars, expected %2").arg(json.length()).arg(expected.length()));
    }
    log(QStringLiteral("card dom ok (%1 chars)").arg(json.length()));

    backend.shutdown();
    log(QStringLiteral("PASS"));
    return 0;
}
