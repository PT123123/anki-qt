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

/// anki.image_occlusion.GetImageOcclusionNoteRequest: note_id=1.
QByteArray encodeGetImageOcclusionNote(qint64 noteId);

/// anki.image_occlusion.UpdateImageOcclusionNoteRequest:
/// note_id=1, occlusions=2, header=3, back_extra=4, tags=5.
QByteArray encodeUpdateImageOcclusionNote(qint64 noteId, const QString &occlusions,
                                          const QString &header, const QString &backExtra,
                                          const QStringList &tags);

/// B64 · an existing Image Occlusion note, as returned by
/// GetImageOcclusionNoteResponse (oneof: note=1, error=2). Shapes carry the
/// same image-pixel rect/ellipse geometry the dialog draws with, so the
/// editor can round-trip them without seeing the raw cloze string.
struct ImageOcclusionNote
{
    QByteArray imageData;
    QString imageFileName;
    QString header;
    QString backExtra;
    QStringList tags;
    bool occludeInactive = false;
    QVector<ImageOcclusionShape> shapes;
    /// Non-empty when the backend refused the note (not an I/O notetype).
    QString error;
};

/// Decodes GetImageOcclusionNoteResponse. Returns false only on a malformed
/// message; a protocol-level `error` oneof is reported in `note.error`.
bool decodeGetImageOcclusionNoteResponse(const QByteArray &reply, ImageOcclusionNote *note);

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
    /// B65 · current geometry and selection, for tests and callers.
    QVector<ImageOcclusionShape> shapes() const;
    int selectedCount() const;
    /// B66 · view state (zoom 0.5–5.0, pan in widget pixels).
    double zoom() const;
    QPointF pan() const;
    /// Loads an image from disk. Drag/drop and the file picker both land here.
    bool loadImage(const QString &path);
    /// B64 · switches the dialog to edit mode for an existing note: fills the
    /// canvas from the decoded image bytes and shapes, restores the fields and
    /// routes save() through UpdateImageOcclusionNote (37/5) instead of add.
    bool loadNote(qint64 noteId, const ankio::ImageOcclusionNote &note);
    qint64 noteId() const { return m_noteId; }
    bool editing() const { return m_noteId > 0; }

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
    qint64 m_noteId = 0;
    QImage m_image;
    QString m_imagePath;
    IoCanvas *m_canvas = nullptr;
    QLabel *m_imageName = nullptr;
    QPushButton *m_chooseImage = nullptr;
    QLineEdit *m_header = nullptr;
    QLineEdit *m_backExtra = nullptr;
    QLineEdit *m_tags = nullptr;
    QPushButton *m_saveButton = nullptr;
};
