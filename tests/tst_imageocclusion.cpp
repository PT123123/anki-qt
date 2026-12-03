#include <QtTest>

#include <QDir>
#include <QImage>
#include <QLineEdit>
#include <QApplication>
#include <QPushButton>
#include <QSet>
#include <QWheelEvent>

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

QByteArray propertyMessage(const QString &name, const QString &value)
{
    QByteArray body;
    ankiwire::appendString(body, 1, name);
    ankiwire::appendString(body, 2, value);
    return body;
}

QByteArray shapeMessage(const QString &kind, const QVector<QPair<QString, QString>> &properties)
{
    QByteArray body;
    ankiwire::appendString(body, 1, kind);
    for (const auto &property : properties) {
        ankiwire::appendMessage(body, 2, propertyMessage(property.first, property.second));
    }
    return body;
}

QByteArray occlusionMessage(uint32_t ordinal, const QVector<QByteArray> &shapes)
{
    QByteArray body;
    for (const QByteArray &shape : shapes) {
        ankiwire::appendMessage(body, 1, shape);
    }
    ankiwire::appendInt64(body, 2, ordinal);
    return body;
}

/// Builds a GetImageOcclusionNoteResponse carrying a note (oneof field 1).
QByteArray noteResponse(const QByteArray &imageData, const QVector<QByteArray> &occlusions,
                        const QString &header, const QString &backExtra, const QStringList &tags,
                        const QString &fileName, bool occludeInactive)
{
    QByteArray note;
    ankiwire::appendBytes(note, 1, imageData);
    for (const QByteArray &occlusion : occlusions) {
        ankiwire::appendMessage(note, 2, occlusion);
    }
    ankiwire::appendString(note, 3, header);
    ankiwire::appendString(note, 4, backExtra);
    for (const QString &tag : tags) {
        ankiwire::appendString(note, 5, tag);
    }
    ankiwire::appendString(note, 6, fileName);
    ankiwire::appendBool(note, 7, occludeInactive);
    QByteArray response;
    ankiwire::appendMessage(response, 1, note);
    return response;
}

} // namespace

class TestImageOcclusion : public QObject
{
    Q_OBJECT

private slots:
    void encodesRectAndEllipse();
    void encodesAddNoteRequest();
    void encodesUpdateRequest();
    void decodesNoteResponse();
    void decodesBackendError();
    void backendCreatesIoNote();
    void backendEditsIoNote();
    void backendRejectsNonIoNote();
    void dialogGatesSaveUntilShape();
    void dialogEditsExistingNote();
    void canvasMultiSelectUndoAndResize();
    void canvasZoomsAndPans();
    void canvasAlignsAndGroups();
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

void TestImageOcclusion::encodesUpdateRequest()
{
    QCOMPARE(varintOf(ankio::encodeGetImageOcclusionNote(9), 1), quint64(9));

    const QByteArray request = ankio::encodeUpdateImageOcclusionNote(
        7, QStringLiteral("{{c1::image-occlusion:rect}}"), QStringLiteral("新标题"),
        QStringLiteral("新补充"), {QStringLiteral("a"), QStringLiteral("b")});
    QCOMPARE(varintOf(request, 1), quint64(7));
    QCOMPARE(QString::fromUtf8(fieldBody(request, 2, 2)),
             QStringLiteral("{{c1::image-occlusion:rect}}"));
    QCOMPARE(QString::fromUtf8(fieldBody(request, 3, 2)), QStringLiteral("新标题"));
    QCOMPARE(QString::fromUtf8(fieldBody(request, 4, 2)), QStringLiteral("新补充"));
    QCOMPARE(repeatedCount(request, 5), 2);

    // Empty strings are elided by proto3, same as the add request.
    const QByteArray minimal =
        ankio::encodeUpdateImageOcclusionNote(3, QStringLiteral("x"), {}, {}, {});
    QCOMPARE(varintOf(minimal, 1), quint64(3));
    QCOMPARE(repeatedCount(minimal, 5), 0);
}

void TestImageOcclusion::decodesNoteResponse()
{
    const QByteArray rect = shapeMessage(
        QStringLiteral("rect"),
        {{QStringLiteral("left"), QStringLiteral("10.0000")},
         {QStringLiteral("top"), QStringLiteral("20.0000")},
         {QStringLiteral("width"), QStringLiteral("30.0000")},
         {QStringLiteral("height"), QStringLiteral("40.0000")}});
    const QByteArray ellipse = shapeMessage(
        QStringLiteral("ellipse"),
        {{QStringLiteral("left"), QStringLiteral("55.0000")},
         {QStringLiteral("top"), QStringLiteral("67.0000")},
         {QStringLiteral("rx"), QStringLiteral("5.0000")},
         {QStringLiteral("ry"), QStringLiteral("7.0000")}});
    const QByteArray response =
        noteResponse(QByteArray("PNGDATA"),
                     {occlusionMessage(1, {rect}), occlusionMessage(2, {ellipse})},
                     QStringLiteral("标题"), QStringLiteral("补充"),
                     {QStringLiteral("io")}, QStringLiteral("a.png"), true);

    ankio::ImageOcclusionNote note;
    QVERIFY(ankio::decodeGetImageOcclusionNoteResponse(response, &note));
    QVERIFY(note.error.isEmpty());
    QCOMPARE(note.imageData, QByteArray("PNGDATA"));
    QCOMPARE(note.imageFileName, QStringLiteral("a.png"));
    QCOMPARE(note.header, QStringLiteral("标题"));
    QCOMPARE(note.backExtra, QStringLiteral("补充"));
    QCOMPARE(note.tags, QStringList{QStringLiteral("io")});
    QVERIFY(note.occludeInactive);
    QCOMPARE(note.shapes.size(), 2);
    QCOMPARE(note.shapes.at(0).kind, QStringLiteral("rect"));
    QCOMPARE(note.shapes.at(0).ordinal, 1u);
    QCOMPARE(note.shapes.at(0).rect, QRectF(10, 20, 30, 40));
    QCOMPARE(note.shapes.at(1).kind, QStringLiteral("ellipse"));
    QCOMPARE(note.shapes.at(1).ordinal, 2u);
    // The ellipse stores its centre and radii; the editor draws a bounding box.
    QCOMPARE(note.shapes.at(1).rect, QRectF(50, 60, 10, 14));
}

void TestImageOcclusion::decodesBackendError()
{
    QByteArray reply;
    ankiwire::appendString(reply, 2, QStringLiteral("not an image occlusion note"));
    ankio::ImageOcclusionNote note;
    QVERIFY(ankio::decodeGetImageOcclusionNoteResponse(reply, &note));
    QCOMPARE(note.error, QStringLiteral("not an image occlusion note"));
    QVERIFY(note.shapes.isEmpty());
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

void TestImageOcclusion::backendEditsIoNote()
{
    const QString dir = freshDir(QStringLiteral("edit"));
    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dllPath(), &error), qPrintable(error));
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"), dir + QStringLiteral("/media"),
                           dir + QStringLiteral("/media.db"), &error),
             qPrintable(error));

    const QString imagePath = makeImage(dir + QStringLiteral("/edit.png"));
    QVector<ImageOcclusionShape> shapes{
        {QStringLiteral("rect"), QRectF(5, 6, 20, 18), 1},
    };
    QVERIFY2(backend.addImageOcclusionNote(imagePath, ankio::encodeOcclusionField(shapes),
                                           QStringLiteral("标题"), QStringLiteral("补充"),
                                           {QStringLiteral("io-edit")}, 0, &error),
             qPrintable(error));
    QVector<qint64> notes = backend.searchNotes(QStringLiteral("tag:io-edit"), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(notes.size(), 1);

    // 37/1 must hand back the image bytes and the parsed geometry so the
    // dialog can rebuild the canvas without the raw cloze string.
    const ankio::ImageOcclusionNote loaded = backend.imageOcclusionNote(notes.first(), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(loaded.error.isEmpty(), qPrintable(loaded.error));
    QVERIFY(!loaded.imageData.isEmpty());
    QCOMPARE(loaded.header, QStringLiteral("标题"));
    QCOMPARE(loaded.backExtra, QStringLiteral("补充"));
    QVERIFY(loaded.tags.contains(QStringLiteral("io-edit")));
    QCOMPARE(loaded.shapes.size(), 1);
    QCOMPARE(loaded.shapes.first().kind, QStringLiteral("rect"));
    QCOMPARE(loaded.shapes.first().ordinal, 1u);
    QVERIFY(qAbs(loaded.shapes.first().rect.left() - 5.0) < 0.01);
    QVERIFY(qAbs(loaded.shapes.first().rect.width() - 20.0) < 0.01);

    QVector<ImageOcclusionShape> updated{
        {QStringLiteral("rect"), QRectF(1, 2, 3, 4), 1},
        {QStringLiteral("ellipse"), QRectF(20, 20, 8, 8), 2},
    };
    QVERIFY2(backend.updateImageOcclusionNote(notes.first(), ankio::encodeOcclusionField(updated),
                                              QStringLiteral("改后标题"), QString(),
                                              {QStringLiteral("io-edit"), QStringLiteral("io-edit2")},
                                              &error),
             qPrintable(error));

    const ankio::ImageOcclusionNote reloaded = backend.imageOcclusionNote(notes.first(), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(reloaded.error.isEmpty(), qPrintable(reloaded.error));
    QCOMPARE(reloaded.header, QStringLiteral("改后标题"));
    QVERIFY(reloaded.backExtra.isEmpty());
    QVERIFY(reloaded.tags.contains(QStringLiteral("io-edit2")));
    QCOMPARE(reloaded.shapes.size(), 2);
    QCOMPARE(reloaded.shapes.at(1).kind, QStringLiteral("ellipse"));
    QCOMPARE(reloaded.shapes.at(1).ordinal, 2u);
    backend.shutdown();
}

void TestImageOcclusion::backendRejectsNonIoNote()
{
    const QString dir = freshDir(QStringLiteral("nonio"));
    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dllPath(), &error), qPrintable(error));
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"), dir + QStringLiteral("/media"),
                           dir + QStringLiteral("/media.db"), &error),
             qPrintable(error));

    const qint64 notetypeId = backend.defaultNotetypeId(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    const qint64 noteId =
        backend.addNote(notetypeId, 1, {QStringLiteral("Front"), QStringLiteral("Back")}, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(noteId > 0);

    const ankio::ImageOcclusionNote note = backend.imageOcclusionNote(noteId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(!note.error.isEmpty(), "a plain note must not decode as an I/O note");
    QVERIFY(note.shapes.isEmpty());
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

void TestImageOcclusion::dialogEditsExistingNote()
{
    const QString dir = freshDir(QStringLiteral("dialog-edit"));
    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dllPath(), &error), qPrintable(error));
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"), dir + QStringLiteral("/media"),
                           dir + QStringLiteral("/media.db"), &error),
             qPrintable(error));

    const QString imagePath = makeImage(dir + QStringLiteral("/dialog-edit.png"));
    QVector<ImageOcclusionShape> shapes{
        {QStringLiteral("rect"), QRectF(5, 6, 20, 18), 1},
    };
    QVERIFY2(backend.addImageOcclusionNote(imagePath, ankio::encodeOcclusionField(shapes),
                                           QStringLiteral("原标题"), QStringLiteral("原补充"),
                                           {QStringLiteral("io-dialog-edit")}, 0, &error),
             qPrintable(error));
    const QVector<qint64> notes =
        backend.searchNotes(QStringLiteral("tag:io-dialog-edit"), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(notes.size(), 1);

    const ankio::ImageOcclusionNote loaded = backend.imageOcclusionNote(notes.first(), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(loaded.error.isEmpty(), qPrintable(loaded.error));

    ImageOcclusionDialog dialog(&backend, 0);
    QVERIFY(dialog.loadNote(notes.first(), loaded));
    QVERIFY(dialog.editing());
    QCOMPARE(dialog.noteId(), notes.first());
    QCOMPARE(dialog.shapeCount(), 1);
    QVERIFY(dialog.occlusionField().startsWith(QStringLiteral("{{c1::image-occlusion:rect:")));

    auto *header = dialog.findChild<QLineEdit *>(QStringLiteral("ioHeader"));
    QVERIFY(header != nullptr);
    QCOMPARE(header->text(), QStringLiteral("原标题"));
    auto *tags = dialog.findChild<QLineEdit *>(QStringLiteral("ioTags"));
    QVERIFY(tags != nullptr);
    QVERIFY(tags->text().contains(QStringLiteral("io-dialog-edit")));
    auto *choose = dialog.findChild<QPushButton *>(QStringLiteral("chooseImage"));
    QVERIFY(choose != nullptr);
    QVERIFY2(!choose->isEnabled(), "37/5 cannot change the image, so the picker is locked");

    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));

    auto *canvas = dialog.findChild<QWidget *>(QStringLiteral("canvas"));
    QVERIFY(canvas != nullptr);
    const QPoint center = canvas->rect().center();
    QTest::mousePress(canvas, Qt::LeftButton, {}, center + QPoint(10, 10));
    QTest::mouseMove(canvas, center + QPoint(50, 40));
    QTest::mouseRelease(canvas, Qt::LeftButton, {}, center + QPoint(50, 40));
    QCOMPARE(dialog.shapeCount(), 2);

    const QString snapDir = qEnvironmentVariable("ANKI_QT_SNAP_DIR");
    if (!snapDir.isEmpty()) {
        QDir().mkpath(snapDir);
        dialog.grab().save(snapDir + QStringLiteral("/imageocclusion-edit.png"));
    }

    header->setText(QStringLiteral("改后标题"));
    QMetaObject::invokeMethod(&dialog, "save", Qt::DirectConnection);
    QCOMPARE(dialog.result(), int(QDialog::Accepted));

    const ankio::ImageOcclusionNote reloaded = backend.imageOcclusionNote(notes.first(), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(reloaded.error.isEmpty(), qPrintable(reloaded.error));
    QCOMPARE(reloaded.header, QStringLiteral("改后标题"));
    QCOMPARE(reloaded.shapes.size(), 2);
    QCOMPARE(reloaded.shapes.at(1).ordinal, 2u);
    backend.shutdown();
}

void TestImageOcclusion::canvasMultiSelectUndoAndResize()
{
    const QString dir = freshDir(QStringLiteral("canvas-edit"));
    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dllPath(), &error), qPrintable(error));
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"), dir + QStringLiteral("/media"),
                           dir + QStringLiteral("/media.db"), &error),
             qPrintable(error));

    ImageOcclusionDialog dialog(&backend, 1);
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    QVERIFY(dialog.loadImage(makeImage(dir + QStringLiteral("/canvas.png"))));

    auto *canvas = dialog.findChild<QWidget *>(QStringLiteral("canvas"));
    QVERIFY(canvas != nullptr);
    auto *save = dialog.findChild<QPushButton *>(QStringLiteral("save"));
    QVERIFY(save != nullptr);
    canvas->setFocus(Qt::OtherFocusReason);

    const QPoint center = canvas->rect().center();
    const QPoint firstA = center - QPoint(90, 70);
    const QPoint firstB = center - QPoint(50, 40);
    const QPoint secondA = center + QPoint(30, 20);
    const QPoint secondB = center + QPoint(70, 50);
    auto draw = [canvas](const QPoint &from, const QPoint &to) {
        QTest::mousePress(canvas, Qt::LeftButton, {}, from);
        QTest::mouseMove(canvas, to);
        QTest::mouseRelease(canvas, Qt::LeftButton, {}, to);
    };
    draw(firstA, firstB);
    draw(secondA, secondB);
    QCOMPARE(dialog.shapeCount(), 2);
    QCOMPARE(dialog.selectedCount(), 1);

    auto *selectTool = dialog.findChild<QPushButton *>(QStringLiteral("toolSelect"));
    QVERIFY(selectTool != nullptr);
    QTest::mouseClick(selectTool, Qt::LeftButton);

    // Plain click selects one; Shift+click extends the selection.
    QTest::mouseClick(canvas, Qt::LeftButton, {}, (firstA + firstB) / 2);
    QCOMPARE(dialog.selectedCount(), 1);
    QTest::mouseClick(canvas, Qt::LeftButton, Qt::ShiftModifier, (secondA + secondB) / 2);
    QCOMPARE(dialog.selectedCount(), 2);

    // Ctrl+D duplicates the selection with fresh ordinals, Ctrl+Z reverts it.
    QTest::keyClick(canvas, Qt::Key_D, Qt::ControlModifier);
    QCOMPARE(dialog.shapeCount(), 4);
    QCOMPARE(dialog.selectedCount(), 2);
    QSet<uint32_t> ordinals;
    for (const ImageOcclusionShape &shape : dialog.shapes()) {
        ordinals.insert(shape.ordinal);
    }
    QCOMPARE(ordinals.size(), 4);
    QVERIFY(ordinals.contains(1) && ordinals.contains(2) && ordinals.contains(3)
            && ordinals.contains(4));
    QTest::keyClick(canvas, Qt::Key_Z, Qt::ControlModifier);
    QCOMPARE(dialog.shapeCount(), 2);
    QTest::keyClick(canvas, Qt::Key_Y, Qt::ControlModifier);
    QCOMPARE(dialog.shapeCount(), 4);

    // Ctrl+A + Delete empties the canvas and re-disables saving.
    QTest::keyClick(canvas, Qt::Key_A, Qt::ControlModifier);
    QCOMPARE(dialog.selectedCount(), 4);
    QTest::keyClick(canvas, Qt::Key_Delete);
    QCOMPARE(dialog.shapeCount(), 0);
    QVERIFY(!save->isEnabled());
    QTest::keyClick(canvas, Qt::Key_Z, Qt::ControlModifier);
    QCOMPARE(dialog.shapeCount(), 4);
    QTest::keyClick(canvas, Qt::Key_Z, Qt::ControlModifier);
    QCOMPARE(dialog.shapeCount(), 2);

    // Dragging the bottom-right handle grows the selected shape; Ctrl+Z
    // restores the pre-drag geometry.
    QTest::mouseClick(canvas, Qt::LeftButton, {}, (firstA + firstB) / 2);
    QCOMPARE(dialog.selectedCount(), 1);
    const double beforeWidth = dialog.shapes().first().rect.width();
    const QPoint handle = firstB;
    QTest::mousePress(canvas, Qt::LeftButton, {}, handle);
    QTest::mouseMove(canvas, handle + QPoint(30, 15));
    QTest::mouseRelease(canvas, Qt::LeftButton, {}, handle + QPoint(30, 15));
    QVERIFY2(dialog.shapes().first().rect.width() > beforeWidth + 1.0,
             "bottom-right handle must enlarge the shape");
    QTest::keyClick(canvas, Qt::Key_Z, Qt::ControlModifier);
    QVERIFY(qAbs(dialog.shapes().first().rect.width() - beforeWidth) < 0.01);

    // Rubber-band selection over empty space picks up both shapes.
    QTest::mouseClick(canvas, Qt::LeftButton, {}, QPoint(4, 4)); // deselect
    QCOMPARE(dialog.selectedCount(), 0);
    QTest::mousePress(canvas, Qt::LeftButton, {}, QPoint(4, 4));
    QTest::mouseMove(canvas, secondB + QPoint(10, 10));
    QTest::mouseRelease(canvas, Qt::LeftButton, {}, secondB + QPoint(10, 10));
    QCOMPARE(dialog.selectedCount(), 2);

    const QString snapDir = qEnvironmentVariable("ANKI_QT_SNAP_DIR");
    if (!snapDir.isEmpty()) {
        QDir().mkpath(snapDir);
        dialog.grab().save(snapDir + QStringLiteral("/imageocclusion-handles.png"));
    }
    backend.shutdown();
}

void TestImageOcclusion::canvasZoomsAndPans()
{
    const QString dir = freshDir(QStringLiteral("canvas-view"));
    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dllPath(), &error), qPrintable(error));
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"), dir + QStringLiteral("/media"),
                           dir + QStringLiteral("/media.db"), &error),
             qPrintable(error));

    ImageOcclusionDialog dialog(&backend, 1);
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    QVERIFY(dialog.loadImage(makeImage(dir + QStringLiteral("/view.png"))));

    auto *canvas = dialog.findChild<QWidget *>(QStringLiteral("canvas"));
    QVERIFY(canvas != nullptr);
    QCOMPARE(dialog.zoom(), 1.0);
    QCOMPARE(dialog.pan(), QPointF());

    const QPoint anchor = canvas->rect().center();
    auto sendWheel = [canvas](const QPoint &pos, int delta, Qt::KeyboardModifiers modifiers) {
        QWheelEvent event(QPointF(pos), QPointF(canvas->mapToGlobal(pos)), QPoint(),
                          QPoint(0, delta), Qt::NoButton, modifiers, Qt::NoScrollPhase, false);
        QApplication::sendEvent(canvas, &event);
    };
    sendWheel(anchor, 120, Qt::ControlModifier);
    QVERIFY2(dialog.zoom() > 1.0, "Ctrl+wheel must zoom in");
    sendWheel(anchor, -120, Qt::ControlModifier);
    QVERIFY(qAbs(dialog.zoom() - 1.0) < 0.01);

    // Plain wheel pans instead of zooming.
    sendWheel(anchor, 120, Qt::NoModifier);
    QCOMPARE(dialog.zoom(), 1.0);
    QCOMPARE(dialog.pan().y(), 60.0);
    QCOMPARE(dialog.pan().x(), 0.0);

    auto *resetView = dialog.findChild<QPushButton *>(QStringLiteral("resetView"));
    QVERIFY(resetView != nullptr);
    QTest::mouseClick(resetView, Qt::LeftButton);
    QCOMPARE(dialog.pan(), QPointF());

    // Middle-drag pans by the pointer delta.
    const QPoint from = canvas->rect().center();
    QTest::mousePress(canvas, Qt::MiddleButton, {}, from);
    QTest::mouseMove(canvas, from + QPoint(30, 15));
    QTest::mouseRelease(canvas, Qt::MiddleButton, {}, from + QPoint(30, 15));
    QCOMPARE(dialog.pan(), QPointF(30, 15));

    // Zooming around the image centre must not shift the pan.
    QTest::mouseClick(resetView, Qt::LeftButton);
    sendWheel(anchor, 240, Qt::ControlModifier);
    QVERIFY(dialog.zoom() > 1.05);
    QVERIFY2(qAbs(dialog.pan().x()) < 1.0 && qAbs(dialog.pan().y()) < 1.0,
             "zooming around the widget centre must not shift the pan");
    backend.shutdown();
}

void TestImageOcclusion::canvasAlignsAndGroups()
{
    const QString dir = freshDir(QStringLiteral("canvas-align"));
    AnkiBackend backend;
    QString error;
    QVERIFY2(backend.load(dllPath(), &error), qPrintable(error));
    QVERIFY2(backend.start(dir + QStringLiteral("/collection.anki2"), dir + QStringLiteral("/media"),
                           dir + QStringLiteral("/media.db"), &error),
             qPrintable(error));

    ImageOcclusionDialog dialog(&backend, 1);
    dialog.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dialog));
    QVERIFY(dialog.loadImage(makeImage(dir + QStringLiteral("/align.png"))));

    auto *canvas = dialog.findChild<QWidget *>(QStringLiteral("canvas"));
    QVERIFY(canvas != nullptr);
    canvas->setFocus(Qt::OtherFocusReason);
    const QPoint center = canvas->rect().center();
    auto draw = [canvas](const QPoint &from, const QPoint &to) {
        QTest::mousePress(canvas, Qt::LeftButton, {}, from);
        QTest::mouseMove(canvas, to);
        QTest::mouseRelease(canvas, Qt::LeftButton, {}, to);
    };
    draw(center - QPoint(90, 70), center - QPoint(50, 40));
    draw(center + QPoint(20, 30), center + QPoint(90, 70));
    QCOMPARE(dialog.shapeCount(), 2);

    auto *selectTool = dialog.findChild<QPushButton *>(QStringLiteral("toolSelect"));
    QVERIFY(selectTool != nullptr);
    QTest::mouseClick(selectTool, Qt::LeftButton);
    QTest::keyClick(canvas, Qt::Key_A, Qt::ControlModifier);
    QCOMPARE(dialog.selectedCount(), 2);

    // Align to the group box: both tops / lefts / rights meet.
    QTest::keyClick(canvas, Qt::Key_T, Qt::ShiftModifier);
    QVERIFY(qAbs(dialog.shapes().at(0).rect.top() - dialog.shapes().at(1).rect.top()) < 0.01);
    QTest::keyClick(canvas, Qt::Key_L, Qt::ShiftModifier);
    QVERIFY(qAbs(dialog.shapes().at(0).rect.left() - dialog.shapes().at(1).rect.left()) < 0.01);
    QTest::keyClick(canvas, Qt::Key_R, Qt::ShiftModifier);
    QVERIFY(qAbs(dialog.shapes().at(0).rect.right() - dialog.shapes().at(1).rect.right()) < 0.01);
    QTest::keyClick(canvas, Qt::Key_B, Qt::ShiftModifier);
    QVERIFY(qAbs(dialog.shapes().at(0).rect.bottom() - dialog.shapes().at(1).rect.bottom()) < 0.01);

    // Undo unwinds each alignment.
    QTest::keyClick(canvas, Qt::Key_Z, Qt::ControlModifier);
    QVERIFY(qAbs(dialog.shapes().at(0).rect.bottom() - dialog.shapes().at(1).rect.bottom()) > 1.0);
    QTest::keyClick(canvas, Qt::Key_Y, Qt::ControlModifier);
    QVERIFY(qAbs(dialog.shapes().at(0).rect.bottom() - dialog.shapes().at(1).rect.bottom()) < 0.01);

    // Merge: one shared ordinal; split: the second shape gets a fresh one.
    auto *groupButton = dialog.findChild<QPushButton *>(QStringLiteral("groupShapes"));
    auto *splitButton = dialog.findChild<QPushButton *>(QStringLiteral("splitShapes"));
    QVERIFY(groupButton != nullptr && splitButton != nullptr);
    QTest::keyClick(canvas, Qt::Key_A, Qt::ControlModifier); // undo/redo cleared it
    QCOMPARE(dialog.selectedCount(), 2);
    QTest::mouseClick(groupButton, Qt::LeftButton);
    QCOMPARE(dialog.shapes().at(0).ordinal, dialog.shapes().at(1).ordinal);
    QTest::mouseClick(splitButton, Qt::LeftButton);
    QVERIFY(dialog.shapes().at(0).ordinal != dialog.shapes().at(1).ordinal);
    QTest::keyClick(canvas, Qt::Key_Z, Qt::ControlModifier);
    QCOMPARE(dialog.shapes().at(0).ordinal, dialog.shapes().at(1).ordinal);

    const QString snapDir = qEnvironmentVariable("ANKI_QT_SNAP_DIR");
    if (!snapDir.isEmpty()) {
        QDir().mkpath(snapDir);
        dialog.grab().save(snapDir + QStringLiteral("/imageocclusion-align.png"));
    }
    backend.shutdown();
}

QTEST_MAIN(TestImageOcclusion)
#include "tst_imageocclusion.moc"
