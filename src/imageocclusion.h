#pragma once

#include <QByteArray>
#include <QDialog>
#include <QImage>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QVector>

#include <cstdint>

class AnkiBackend;
class IoCanvas;
class QLabel;
class QLineEdit;
class QPushButton;

/// B63 · one occlusion mask drawn over the image, in image pixel coordinates.
/// `kind` is "rect" or "ellipse"; ordinal is the cloze number (cN) and becomes
/// the card's ordinal inside the note.
struct ImageOcclusionShape
{
    QString kind;
    QRectF rect;
    uint32_t ordinal = 0;
};

namespace ankio {

/// One `rect:left=…:top=…:width=…:height=…` / `ellipse:…:rx=…:ry=…` payload,
/// mirroring Anki's image-occlusion cloze syntax (rslib cloze.rs).
QString encodeShapeData(const ImageOcclusionShape &shape);

/// Joins every shape into the occlusions field body:
/// `{{c1::image-occlusion:…}}<br>{{c2::…}}<br>`.
QString encodeOcclusionField(const QVector<ImageOcclusionShape> &shapes);

/// anki.image_occlusion.AddImageOcclusionNoteRequest:
/// image_path=1, occlusions=2, header=3, back_extra=4, tags=5, notetype_id=6.
QByteArray encodeAddImageOcclusionNote(const QString &imagePath, const QString &occlusions,
                                       const QString &header, const QString &backExtra,
                                       const QStringList &tags, qint64 notetypeId);

} // namespace ankio

/// Standalone Image Occlusion creator, mirroring Anki's I/O page: pick an
/// image, drag rectangles/ellipses over it, then save through the native
/// ImageOcclusionService (which imports the image and creates the notetype).
class ImageOcclusionDialog : public QDialog
{
    Q_OBJECT
public:
    ImageOcclusionDialog(AnkiBackend *backend, qint64 deckId, QWidget *parent = nullptr);

    bool imageLoaded() const;
    int shapeCount() const;
    QString occlusionField() const;
    /// Loads an image from disk. Drag/drop and the file picker both land here.
    bool loadImage(const QString &path);

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private slots:
    void chooseImage();
    void save();
    void updateSaveState();

private:
    AnkiBackend *m_backend = nullptr;
    qint64 m_deckId = 0;
    QImage m_image;
    QString m_imagePath;
    IoCanvas *m_canvas = nullptr;
    QLabel *m_imageName = nullptr;
    QLineEdit *m_header = nullptr;
    QLineEdit *m_backExtra = nullptr;
    QLineEdit *m_tags = nullptr;
    QPushButton *m_saveButton = nullptr;
};
