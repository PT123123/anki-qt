// Console probe for the LAN sync transport: boots a LanSyncNode (with a real
// collection via anki_cxx.dll) on a chosen port and serves until killed or the
// --seconds budget elapses. The Python interop bench
// (`anki-desktop/tools/lansync_e2e.py`, arm_cpp) launches this binary and
// drives pairing + apkg rounds against it — the strongest no-device
// interop proof. Qt's bin dir must be on PATH (the bench adds it).

#include <QCoreApplication>
#include <QDir>
#include <QTimer>

#include <memory>

#include <cstdio>

#include "anki_backend.h"
#include "lansync_node.h"

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);

    QString dir;
    int port = 5600;
    int seconds = 600;
    const QStringList args = app.arguments();
    for (int i = 1; i < args.size(); ++i) {
        const QString &argument = args.at(i);
        const QString next = i + 1 < args.size() ? args.at(i + 1) : QString();
        if (argument == QLatin1String("--dir") && !next.isEmpty()) {
            dir = next;
            ++i;
        } else if (argument == QLatin1String("--port") && !next.isEmpty()) {
            port = next.toInt();
            ++i;
        } else if (argument == QLatin1String("--seconds") && !next.isEmpty()) {
            seconds = next.toInt();
            ++i;
        }
    }
    if (dir.isEmpty()) {
        std::fprintf(stderr, "FAIL no --dir\n");
        std::fflush(stderr);
        return 2;
    }
    QDir().mkpath(dir);

    const QString dllFromEnv = qEnvironmentVariable("ANKI_QT_BACKEND_DLL");
    const QString dll = !dllFromEnv.isEmpty()
        ? dllFromEnv
        : QCoreApplication::applicationDirPath() + QStringLiteral("/anki_cxx.dll");

    const auto backend = std::make_unique<AnkiBackend>();
    QString error;
    if (!backend->load(dll, &error)) {
        std::fprintf(stderr, "FAIL load: %s\n", qPrintable(error));
        std::fflush(stderr);
        return 2;
    }
    const QString media = QDir(dir).filePath(QStringLiteral("media"));
    if (!backend->start(QDir(dir).filePath(QStringLiteral("collection.anki2")), media,
                        QDir(dir).filePath(QStringLiteral("media.db")), &error)) {
        std::fprintf(stderr, "FAIL open: %s\n", qPrintable(error));
        std::fflush(stderr);
        return 2;
    }

    auto *node = new lansync::LanSyncNode(&app);
    node->setBackend(backend.get());
    if (!node->start(dir, port, &error)) {
        std::fprintf(stderr, "FAIL node: %s\n", qPrintable(error));
        std::fflush(stderr);
        return 2;
    }
    // the probe must be discoverable even when the machine has no site-local
    // address the bench could guess: announce loopback explicitly
    std::fprintf(stdout, "READY port=%d id=%s\n", node->port(), qPrintable(node->deviceId()));
    std::fflush(stdout);

    QTimer::singleShot(seconds * 1000, &app, &QCoreApplication::quit);
    QObject::connect(&app, &QCoreApplication::aboutToQuit, [&]() {
        node->stop();
        backend->shutdown();
    });

    const int code = app.exec();
    std::fprintf(stdout, "BYE\n");
    std::fflush(stdout);
    return code;
}
