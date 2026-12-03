#include <QtTest>

#include <QDir>
#include <QImage>
#include <QLineEdit>
#include <QPushButton>

#include "anki_backend.h"
#include "imageocclusion.h"
#include "proto_wire.h"

// B63 gate: the occlusion field must match Anki's `{{cN::image-occlusion:…}}`
// syntax byte-for-byte, the real dll must create an Image Occlusion note, and
// the dialog must stay un-saveable until an image and a shape both exist.

namespace {

QString dllPath()
{
    const QString fromEnv = qEnvironmentVariable("ANKI_QT_BACKEND_DLL");
    return fromEnv.isEmpty() ? QStringLiteral(ANKI_CXX_DLL_DEFAULT) : fromEnv;
}

QString freshDir(const QString &tag)
{
    QString root = qEnvironmentVariable("ANKI_QT_COL_DIR");
    if (root.isEmpty()) {
        root = QDir::tempPath() + QStringLiteral("/anki-qt-imageocclusion-collection");
    }
    const QString dir = root + QStringLiteral("/") + tag;
    if (QDir(dir).exists()) {
        QDir(dir).removeRecursively();
    }
    QDir().mkpath(dir + QStringLiteral("/media"));
    return dir;
}

QByteArray fieldBody(const QByteArray &message, int field, int wireType)
{
    ankiwire::Reader reader(message);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            return {};
        }
        if (tag->first == field && tag->second == wireType) {
            const auto body = reader.readLengthDelimited();
            return body ? *body : QByteArray();
        }
        if (!reader.skip(tag->second)) {
            return {};
        }
    }
    return {};
}

quint64 varintOf(const QByteArray &message, int field)
{
    ankiwire::Reader reader(message);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            return 0;
        }
        if (tag->first == field && tag->second == 0) {
            const auto value = reader.readVarint();
            return value ? *value : 0;
        }
        if (!reader.skip(tag->second)) {
            return 0;
        }
    }
    return 0;
}

int repeatedCount(const QByteArray &message, int field)
{
    int count = 0;
    ankiwire::Reader reader(message);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            return count;
        }
        if (tag->first == field) {
            ++count;
        }
        if (!reader.skip(tag->second)) {
            return count;
        }
    }
    return count;
}

QString makeImage(const QString &path)
{
    QImage image(80, 60, QImage::Format_RGB32);
    image.fill(QColor(30, 90, 160));
    image.save(path, "PNG");
    return path;
}

} // namespace

class TestImageOcclusion : public QObject
{
    Q_OBJECT

private slots:
    void encodesRectAndEllipse();
    void encodesAddNoteRequest();
    void backendCreatesIoNote();
    void dialogGatesSaveUntilShape();
};

void TestImageOcclusion::encodesRectAndEllipse()
{
    QVector<ImageOcclusionShape> shapes{
        {QStringLiteral("rect"), QRectF(10, 20, 30, 40), 1},
        {QStringLiteral("ellipse"), QRectF(50, 60, 10, 14), 2},
    };
    const QString field = ankio::encodeOcclusionField(shapes);
    QCOMPARE(field,
             QStringLiteral("{{c1::image-occlusion:rect:left=10.0000:top=20.0000:"
                            "width=30.0000:height=40.0000}}<br>"
                            "{{c2::image-occlusion:ellipse:left=55.0000:top=67.0000:"
                            "rx=5.0000:ry=7.0000}}<br>"));
}

void TestImageOcclusion::encodesAddNoteRequest()
{
    const QByteArray request = ankio::encodeAddImageOcclusionNote(
        QStringLiteral("C:/tmp/a.png"), QStringLiteral("{{c1::image-occlusion:rect}}"),
        QStringLiteral("标题"), QStringLiteral("补充"),
        {QStringLiteral("io"), QStringLiteral("test")}, 42);
    QCOMPARE(QString::fromUtf8(fieldBody(request, 1, 2)), QStringLiteral("C:/tmp/a.png"));
    QCOMPARE(QString::fromUtf8(fieldBody(request, 2, 2)),
             QStringLiteral("{{c1::image-occlusion:rect}}"));
    QCOMPARE(QString::fromUtf8(fieldBody(request, 3, 2)), QStringLiteral("标题"));
    QCOMPARE(QString::fromUtf8(fieldBody(request, 4, 2)), QStringLiteral("补充"));
    QCOMPARE(repeatedCount(request, 5), 2);
    QCOMPARE(varintOf(request, 6), quint64(42));

    // notetype_id 0 tells Anki to create/use its stock type and must be elided.
    const QByteArray automatic = ankio::encodeAddImageOcclusionNote(
        QStringLiteral("a.png"), QStringLiteral("x"), {}, {}, {}, 0);
    QCOMPARE(varintOf(automatic, 6), quint64(0));
    QVERIFY(!automatic.contains(QByteArray("\x30\x00", 2)));
}

void TestImageOcclusion::backendCreatesIoNote()
{
    const QString dir = freshDir(QStringLiteral("note"));
    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dllPath(), &error), qPrintable(error));
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"), dir + QStringLiteral("/media"),
                           dir + QStringLiteral("/media.db"), &error),
             qPrintable(error));

    const QString imagePath = makeImage(dir + QStringLiteral("/source.png"));
    QVector<ImageOcclusionShape> shapes{
        {QStringLiteral("rect"), QRectF(5, 6, 20, 18), 1},
    };
    QVERIFY2(backend.addImageOcclusionNote(imagePath, ankio::encodeOcclusionField(shapes),
                                           QStringLiteral("标题"), QStringLiteral("补充"),
                                           {QStringLiteral("io-test")}, 0, &error),
             qPrintable(error));

    const QVector<qint64> notes = backend.searchNotes(QStringLiteral("tag:io-test"), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(notes.size(), 1);
    backend.shutdown();
}

void TestImageOcclusion::dialogGatesSaveUntilShape()
{
    const QString dir = freshDir(QStringLiteral("dialog"));
    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dllPath(), &error), qPrintable(error));
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"), dir + QStringLiteral("/media"),
                           dir + QStringLiteral("/media.db"), &error),
             qPrintable(error));

    ImageOcclusionDialog dialog(&backend, 1);
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));

    auto *save = dialog.findChild<QPushButton *>(QStringLiteral("save"));
    QVERIFY(save != nullptr);
    QVERIFY(!save->isEnabled());
    QCOMPARE(dialog.shapeCount(), 0);

    const QString imagePath = makeImage(dir + QStringLiteral("/dialog.png"));
    QVERIFY(dialog.loadImage(imagePath));
    QVERIFY(dialog.imageLoaded());
    QVERIFY(!save->isEnabled());

    auto *canvas = dialog.findChild<QWidget *>(QStringLiteral("canvas"));
    QVERIFY(canvas != nullptr);
    const QPoint center = canvas->rect().center();
    QTest::mousePress(canvas, Qt::LeftButton, {}, center - QPoint(30, 20));
    QTest::mouseMove(canvas, center + QPoint(30, 20));
    QTest::mouseRelease(canvas, Qt::LeftButton, {}, center + QPoint(30, 20));
    QCOMPARE(dialog.shapeCount(), 1);
    QVERIFY(save->isEnabled());
    QVERIFY(dialog.occlusionField().startsWith(QStringLiteral("{{c1::image-occlusion:rect:")));
    QVERIFY(dialog.occlusionField().contains(QStringLiteral("width=")));

    const QString snapDir = qEnvironmentVariable("ANKI_QT_SNAP_DIR");
    if (!snapDir.isEmpty()) {
        QDir().mkpath(snapDir);
        dialog.grab().save(snapDir + QStringLiteral("/imageocclusion-dialog.png"));
    }
    backend.shutdown();
}

QTEST_MAIN(TestImageOcclusion)
#include "tst_imageocclusion.moc"
