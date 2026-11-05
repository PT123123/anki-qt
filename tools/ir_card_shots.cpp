// Renders compiled Card IR fixtures to PNG so the QA gate can compare them
// against the compile-time Chromium screenshots.
//
// Usage:
//   ir_card_shots <fixture-dir> <out-dir> [--media <dir>] [--assets <dir>]
//
// Writes <out-dir>/<notetype>_<side>_<theme>_<width>x<scale>.png for every
// face and variant of every fixture, plus a manifest.json describing them.

#include <QDir>
#include <QFile>
#include <QApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>

#include "ir_card.h"
#include "ir_card_widget.h"

using namespace anki::ir;

namespace {

// The offscreen platform plugin ships no system fonts, so a headless run has
// to be told where the system fonts live or every glyph turns into tofu.
// The gate gets this from CMake; the command line tool sets it itself.
void ensureFontDirectory()
{
    if (!qEnvironmentVariableIsEmpty("QT_QPA_FONTDIR")) {
        return;
    }
    const QString windir = qEnvironmentVariable("WINDIR");
    if (!windir.isEmpty()) {
        const QString dir = QDir(windir).filePath(QStringLiteral("Fonts"));
        if (QDir(dir).exists()) {
            qputenv("QT_QPA_FONTDIR", dir.toLocal8Bit());
        }
    }
}

} // namespace

int main(int argc, char **argv)
{
    ensureFontDirectory();
    // IrCardWidget is a QWidget, so the widget stack (QApplication) is required,
    // not the bare QGuiApplication.
    QApplication app(argc, argv);
    QTextStream out(stdout);

    QStringList args = app.arguments();
    if (args.size() < 3) {
        out << "usage: ir_card_shots <fixture-dir> <out-dir> [--media <dir>]\n";
        return 2;
    }
    const QString fixtureDir = args.at(1);
    const QString outDir = args.at(2);
    QString mediaDir;
    QString assetsDir;
    for (int i = 3; i + 1 < args.size(); i += 2) {
        if (args.at(i) == QStringLiteral("--media")) {
            mediaDir = args.at(i + 1);
        } else if (args.at(i) == QStringLiteral("--assets")) {
            assetsDir = args.at(i + 1);
        }
    }

    QDir inDir(fixtureDir);
    const QStringList filters{QStringLiteral("*.card.json")};
    const QStringList files = inDir.entryList(filters, QDir::Files, QDir::Name);
    if (files.isEmpty()) {
        out << "no fixtures in " << fixtureDir << "\n";
        return 1;
    }

    QDir().mkpath(outDir);
    QJsonArray manifest;

    for (const QString &file : files) {
        Document doc;
        QString error;
        if (!doc.load(inDir.filePath(file), &error)) {
            out << "skip " << file << ": " << error << "\n";
            continue;
        }

        IrCardWidget widget;
        if (!widget.loadIr(inDir.filePath(file), &error)) {
            out << "skip " << file << ": " << error << "\n";
            continue;
        }
        if (!mediaDir.isEmpty()) {
            widget.setMediaDirectory(mediaDir);
        }
        if (!assetsDir.isEmpty()) {
            widget.setAssetsDirectory(assetsDir);
        }

        const QString notetype = doc.notetype.isEmpty() ? file : doc.notetype;
        for (const QString &side : {QStringLiteral("question"), QStringLiteral("answer")}) {
            for (const QString &variant : doc.variants) {
                QString theme;
                int width = 0;
                double scale = 0;
                if (!Document::parseVariant(variant, &theme, &width, &scale)) {
                    continue;
                }
                widget.setSide(side);
                widget.setTheme(theme);

                const QSize cardSize = widget.cardSize();
                if (cardSize.isEmpty()) {
                    continue;
                }
                const QImage image = widget.renderToImage(cardSize);
                // Name the file after the IR variant key so the QA gate can
                // match it against the compile-time Chromium shot without a
                // lookup table: <notetype>_<side>_<theme>_<width>x<scale>.png
                const QString name = QStringLiteral("%1_%2_%3")
                                         .arg(notetype, side, variant)
                                         .replace(QLatin1Char('@'), QLatin1Char('_'));
                const QString path = QDir(outDir).filePath(name + QStringLiteral(".png"));
                if (!image.save(path, "PNG")) {
                    out << "failed to write " << path << "\n";
                    continue;
                }

                QJsonObject entry;
                entry.insert(QStringLiteral("notetype"), notetype);
                entry.insert(QStringLiteral("side"), side);
                entry.insert(QStringLiteral("theme"), theme);
                entry.insert(QStringLiteral("width"), width);
                entry.insert(QStringLiteral("scale"), scale);
                entry.insert(QStringLiteral("variant"), variant);
                entry.insert(QStringLiteral("file"), name + QStringLiteral(".png"));
                entry.insert(QStringLiteral("cardWidth"), cardSize.width());
                entry.insert(QStringLiteral("cardHeight"), cardSize.height());
                manifest.append(entry);
                out << "wrote " << path << " (" << cardSize.width() << "x" << cardSize.height() << ")\n";
            }
        }
    }

    QFile manifestFile(QDir(outDir).filePath(QStringLiteral("manifest.json")));
    if (manifestFile.open(QIODevice::WriteOnly)) {
        QJsonObject root;
        root.insert(QStringLiteral("shots"), manifest);
        manifestFile.write(QJsonDocument(root).toJson());
    }
    return 0;
}
