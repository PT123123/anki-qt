#include "imageocclusion.h"

#include "anki_backend.h"
#include "proto_wire.h"

#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHash>
#include <QHBoxLayout>
#include <QImageReader>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace {

QString formatNumber(double value)
{
    return QString::number(value, 'f', 4);
}

void appendShapeProperty(QString *out, const QString &name, const QString &value)
{
    QString escaped = value;
    escaped.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    escaped.replace(QLatin1Char(':'), QStringLiteral("\\:"));
    out->append(QLatin1Char(':'));
    out->append(name);
    out->append(QLatin1Char('='));
    out->append(escaped);
}

} // namespace

namespace ankio {

QString encodeShapeData(const ImageOcclusionShape &shape)
{
    QString out = shape.kind;
    if (shape.kind == QLatin1String("ellipse")) {
        appendShapeProperty(&out, QStringLiteral("left"), formatNumber(shape.rect.center().x()));
        appendShapeProperty(&out, QStringLiteral("top"), formatNumber(shape.rect.center().y()));
        appendShapeProperty(&out, QStringLiteral("rx"), formatNumber(shape.rect.width() / 2.0));
        appendShapeProperty(&out, QStringLiteral("ry"), formatNumber(shape.rect.height() / 2.0));
    } else {
        appendShapeProperty(&out, QStringLiteral("left"), formatNumber(shape.rect.left()));
        appendShapeProperty(&out, QStringLiteral("top"), formatNumber(shape.rect.top()));
        appendShapeProperty(&out, QStringLiteral("width"), formatNumber(shape.rect.width()));
        appendShapeProperty(&out, QStringLiteral("height"), formatNumber(shape.rect.height()));
    }
    return out;
}

QString encodeOcclusionField(const QVector<ImageOcclusionShape> &shapes)
{
    QString out;
    for (const ImageOcclusionShape &shape : shapes) {
        out += QStringLiteral("{{c%1::image-occlusion:%2}}<br>")
                   .arg(shape.ordinal)
                   .arg(encodeShapeData(shape));
    }
    return out;
}

QByteArray encodeAddImageOcclusionNote(const QString &imagePath, const QString &occlusions,
                                       const QString &header, const QString &backExtra,
                                       const QStringList &tags, qint64 notetypeId)
{
    QByteArray out;
    ankiwire::appendString(out, 1, imagePath);
    ankiwire::appendString(out, 2, occlusions);
    ankiwire::appendString(out, 3, header);
    ankiwire::appendString(out, 4, backExtra);
    for (const QString &tag : tags) {
        ankiwire::appendString(out, 5, tag);
    }
    if (notetypeId != 0) {
        ankiwire::appendInt64(out, 6, notetypeId);
    }
    return out;
}

QByteArray encodeGetImageOcclusionNote(qint64 noteId)
{
    QByteArray out;
    ankiwire::appendInt64(out, 1, noteId);
    return out;
}

QByteArray encodeUpdateImageOcclusionNote(qint64 noteId, const QString &occlusions,
                                          const QString &header, const QString &backExtra,
                                          const QStringList &tags)
{
    QByteArray out;
    ankiwire::appendInt64(out, 1, noteId);
    ankiwire::appendString(out, 2, occlusions);
    ankiwire::appendString(out, 3, header);
    ankiwire::appendString(out, 4, backExtra);
    for (const QString &tag : tags) {
        ankiwire::appendString(out, 5, tag);
    }
    return out;
}

namespace {

/// Reverses appendShapeProperty: `\:` becomes `:` and `\\` becomes `\`.
QString unescapeProperty(const QString &value)
{
    QString out;
    out.reserve(value.size());
    for (int i = 0; i < value.size(); ++i) {
        if (value.at(i) == QLatin1Char('\\') && i + 1 < value.size()) {
            out.append(value.at(++i));
        } else {
            out.append(value.at(i));
        }
    }
    return out;
}

ImageOcclusionShape shapeFromProto(const QString &kind, const QHash<QString, QString> &properties)
{
    ImageOcclusionShape shape;
    shape.kind = kind.isEmpty() ? QStringLiteral("rect") : kind;
    const double left = properties.value(QStringLiteral("left")).toDouble();
    const double top = properties.value(QStringLiteral("top")).toDouble();
    if (shape.kind == QLatin1String("ellipse")) {
        const double rx = properties.value(QStringLiteral("rx")).toDouble();
        const double ry = properties.value(QStringLiteral("ry")).toDouble();
        shape.rect = QRectF(left - rx, top - ry, rx * 2.0, ry * 2.0);
    } else {
        shape.rect = QRectF(left, top, properties.value(QStringLiteral("width")).toDouble(),
                            properties.value(QStringLiteral("height")).toDouble());
    }
    return shape;
}

/// Reads the repeated ImageOcclusionShape.properties (name=1, value=2).
QHash<QString, QString> decodeProperties(const QByteArray &body)
{
    QHash<QString, QString> properties;
    QString name;
    ankiwire::Reader reader(body);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            break;
        }
        if (tag->first == 1 && tag->second == 2) {
            const auto value = reader.readLengthDelimited();
            if (!value) {
                break;
            }
            name = QString::fromUtf8(*value);
            continue;
        }
        if (tag->first == 2 && tag->second == 2) {
            const auto value = reader.readLengthDelimited();
            if (!value) {
                break;
            }
            if (!name.isEmpty()) {
                properties.insert(name, unescapeProperty(QString::fromUtf8(*value)));
            }
            continue;
        }
        if (!reader.skip(tag->second)) {
            break;
        }
    }
    return properties;
}

/// Reads one ImageOcclusionShape message (shape=1, properties=2).
ImageOcclusionShape decodeShape(const QByteArray &body)
{
    QString kind;
    QHash<QString, QString> properties;
    ankiwire::Reader reader(body);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            break;
        }
        if (tag->first == 1 && tag->second == 2) {
            const auto value = reader.readLengthDelimited();
            if (!value) {
                break;
            }
            kind = QString::fromUtf8(*value);
            continue;
        }
        if (tag->first == 2 && tag->second == 2) {
            const auto value = reader.readLengthDelimited();
            if (!value) {
                break;
            }
            // properties is a repeated field: merge each property message into
            // the accumulated map instead of replacing it with the last one.
            const QHash<QString, QString> decoded = decodeProperties(*value);
            for (auto it = decoded.constBegin(); it != decoded.constEnd(); ++it) {
                properties.insert(it.key(), it.value());
            }
            continue;
        }
        if (!reader.skip(tag->second)) {
            break;
        }
    }
    return shapeFromProto(kind, properties);
}

/// Reads one ImageOcclusion message (shapes=1, ordinal=2) and appends each
/// shape with the group ordinal, matching the `cN` numbering in the field.
void decodeOcclusion(const QByteArray &body, QVector<ImageOcclusionShape> *out)
{
    uint32_t ordinal = 0;
    QVector<ImageOcclusionShape> shapes;
    ankiwire::Reader reader(body);
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            break;
        }
        if (tag->first == 1 && tag->second == 2) {
            const auto value = reader.readLengthDelimited();
            if (!value) {
                break;
            }
            shapes.push_back(decodeShape(*value));
            continue;
        }
        if (tag->first == 2 && tag->second == 0) {
            const auto value = reader.readVarint();
            if (!value) {
                break;
            }
            ordinal = static_cast<uint32_t>(*value);
            continue;
        }
        if (!reader.skip(tag->second)) {
            break;
        }
    }
    for (ImageOcclusionShape &shape : shapes) {
        shape.ordinal = ordinal;
        out->push_back(shape);
    }
}

} // namespace

bool decodeGetImageOcclusionNoteResponse(const QByteArray &reply, ImageOcclusionNote *note)
{
    if (!note) {
        return false;
    }
    *note = ImageOcclusionNote();
    ankiwire::Reader reader(reply);
    bool sawValue = false;
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        if (!tag) {
            return false;
        }
        if (tag->first == 1 && tag->second == 2) {
            const auto body = reader.readLengthDelimited();
            if (!body) {
                return false;
            }
            sawValue = true;
            ankiwire::Reader inner(*body);
            while (!inner.atEnd()) {
                const auto field = inner.nextTag();
                if (!field) {
                    return false;
                }
                if (field->first == 1 && field->second == 2) {
                    const auto data = inner.readLengthDelimited();
                    if (!data) {
                        return false;
                    }
                    note->imageData = *data;
                    continue;
                }
                if (field->first == 2 && field->second == 2) {
                    const auto data = inner.readLengthDelimited();
                    if (!data) {
                        return false;
                    }
                    decodeOcclusion(*data, &note->shapes);
                    continue;
                }
                if (field->second == 2 && field->first >= 3 && field->first <= 6) {
                    const auto data = inner.readLengthDelimited();
                    if (!data) {
                        return false;
                    }
                    const QString text = QString::fromUtf8(*data);
                    switch (field->first) {
                    case 3: note->header = text; break;
                    case 4: note->backExtra = text; break;
                    case 5: note->tags.push_back(text); break;
                    case 6: note->imageFileName = text; break;
                    default: break;
                    }
                    continue;
                }
                if (field->first == 7 && field->second == 0) {
                    const auto data = inner.readVarint();
                    if (!data) {
                        return false;
                    }
                    note->occludeInactive = *data != 0;
                    continue;
                }
                if (!inner.skip(field->second)) {
                    return false;
                }
            }
            continue;
        }
        if (tag->first == 2 && tag->second == 2) {
            const auto body = reader.readLengthDelimited();
            if (!body) {
                return false;
            }
            sawValue = true;
            note->error = QString::fromUtf8(*body);
            continue;
        }
        if (!reader.skip(tag->second)) {
            return false;
        }
    }
    // The backend stores occlusions in a hash map, so the group order in the
    // reply is not stable. Sorting by ordinal (stable, so shapes sharing one
    // cloze keep their order) makes the editor and tests deterministic.
    std::stable_sort(note->shapes.begin(), note->shapes.end(),
                     [](const ImageOcclusionShape &a, const ImageOcclusionShape &b) {
                         return a.ordinal < b.ordinal;
                     });
    return sawValue;
}

} // namespace ankio

/// Drawing surface: image fitted with an 8px margin, shapes in image pixels.
class IoCanvas : public QWidget
{
public:
    explicit IoCanvas(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setObjectName(QStringLiteral("canvas"));
        setMinimumSize(520, 320);
        setFocusPolicy(Qt::StrongFocus);
        setMouseTracking(true);
        setAttribute(Qt::WA_OpaquePaintEvent);
    }

    void setImage(const QImage &image)
    {
        m_image = image;
        m_shapes.clear();
        m_selected.clear();
        resetHistory();
        update();
    }

    const QVector<ImageOcclusionShape> &shapes() const { return m_shapes; }

    /// B64 · restores shapes decoded from an existing note (imageCoords are
    /// the same image pixels paintEvent maps back through toWidget()).
    void setShapes(const QVector<ImageOcclusionShape> &shapes)
    {
        m_shapes = shapes;
        m_selected.clear();
        resetHistory();
        update();
    }

    int selectionCount() const { return m_selected.size(); }
    bool isSelected(int index) const { return m_selected.contains(index); }
    bool canUndo() const { return !m_undo.isEmpty(); }
    bool canRedo() const { return !m_redo.isEmpty(); }

    void setTool(const QString &tool)
    {
        m_tool = tool;
        setCursor(tool == QLatin1String("select") ? Qt::ArrowCursor : Qt::CrossCursor);
        update();
    }

    /// B65 · structural edits are undoable; each entry is a full shape
    /// snapshot, which is cheap at the scale of one image occlusion note.
    void undo()
    {
        if (m_undo.isEmpty()) {
            return;
        }
        m_redo.push_back(m_shapes);
        m_shapes = m_undo.takeLast();
        trimSelection();
        changed();
    }

    void redo()
    {
        if (m_redo.isEmpty()) {
            return;
        }
        m_undo.push_back(m_shapes);
        m_shapes = m_redo.takeLast();
        trimSelection();
        changed();
    }

    void selectAll()
    {
        m_selected.clear();
        for (int i = 0; i < m_shapes.size(); ++i) {
            m_selected.push_back(i);
        }
        update();
    }

    void removeSelected()
    {
        if (m_selected.isEmpty()) {
            return;
        }
        pushUndo();
        for (int i = m_selected.size() - 1; i >= 0; --i) {
            m_shapes.remove(m_selected.at(i));
        }
        m_selected.clear();
        changed();
    }

    /// Copies the selected shapes and gives each distinct cloze ordinal a new
    /// one, so a duplicate becomes its own card group (matching Anki).
    void duplicateSelected()
    {
        if (m_selected.isEmpty()) {
            return;
        }
        pushUndo();
        uint32_t next = 1;
        for (const ImageOcclusionShape &shape : m_shapes) {
            next = std::max(next, shape.ordinal + 1);
        }
        QHash<uint32_t, uint32_t> remap;
        QVector<ImageOcclusionShape> copies;
        for (int index : m_selected) {
            ImageOcclusionShape copy = m_shapes.at(index);
            auto it = remap.constFind(copy.ordinal);
            if (it == remap.constEnd()) {
                remap.insert(copy.ordinal, next);
                copy.ordinal = next;
                ++next;
            } else {
                copy.ordinal = it.value();
            }
            copy.rect.translate(10, 10);
            copies.push_back(copy);
        }
        const int firstNew = m_shapes.size();
        m_shapes += copies;
        m_selected.clear();
        for (int i = firstNew; i < m_shapes.size(); ++i) {
            m_selected.push_back(i);
        }
        changed();
    }

    /// B67 · alignment targets the group box for 2+ shapes and the image
    /// canvas for a single shape, matching Anki's editor.
    void alignSelected(const QString &mode)
    {
        if (m_selected.isEmpty()) {
            return;
        }
        const QRectF target = m_selected.size() > 1 ? selectionBounds()
                                                     : QRectF(QPointF(0, 0), QSizeF(m_image.size()));
        QVector<int> indexes;
        QVector<QRectF> rects;
        for (int index : m_selected) {
            QRectF rect = m_shapes.at(index).rect;
            if (mode == QLatin1String("left")) {
                rect.moveLeft(target.left());
            } else if (mode == QLatin1String("hcenter")) {
                rect.moveLeft(target.center().x() - rect.width() / 2.0);
            } else if (mode == QLatin1String("right")) {
                rect.moveLeft(target.right() - rect.width());
            } else if (mode == QLatin1String("top")) {
                rect.moveTop(target.top());
            } else if (mode == QLatin1String("vcenter")) {
                rect.moveTop(target.center().y() - rect.height() / 2.0);
            } else if (mode == QLatin1String("bottom")) {
                rect.moveTop(target.bottom() - rect.height());
            }
            if (rect != m_shapes.at(index).rect) {
                indexes.push_back(index);
                rects.push_back(rect);
            }
        }
        if (indexes.isEmpty()) {
            return;
        }
        pushUndo();
        for (int k = 0; k < indexes.size(); ++k) {
            m_shapes[indexes.at(k)].rect = rects.at(k);
        }
        changed();
    }

    /// B67 · merge groups: every selected shape shares the smallest selected
    /// cloze ordinal, so they reveal together as one card.
    void mergeSelected()
    {
        if (m_selected.size() < 2) {
            return;
        }
        uint32_t ordinal = m_shapes.at(m_selected.first()).ordinal;
        for (int index : m_selected) {
            ordinal = std::min(ordinal, m_shapes.at(index).ordinal);
        }
        bool anyDifferent = false;
        for (int index : m_selected) {
            anyDifferent = anyDifferent || m_shapes.at(index).ordinal != ordinal;
        }
        if (!anyDifferent) {
            return;
        }
        pushUndo();
        for (int index : m_selected) {
            m_shapes[index].ordinal = ordinal;
        }
        changed();
    }

    /// B67 · split groups: the first shape of a shared ordinal keeps it, the
    /// rest get fresh ordinals so each becomes its own card.
    void splitSelected()
    {
        if (m_selected.isEmpty()) {
            return;
        }
        uint32_t next = 1;
        for (const ImageOcclusionShape &shape : m_shapes) {
            next = std::max(next, shape.ordinal + 1);
        }
        QSet<uint32_t> seen;
        QVector<int> changedIndexes;
        for (int index : m_selected) {
            const uint32_t ordinal = m_shapes.at(index).ordinal;
            if (seen.contains(ordinal)) {
                changedIndexes.push_back(index);
            } else {
                seen.insert(ordinal);
            }
        }
        if (changedIndexes.isEmpty()) {
            return;
        }
        pushUndo();
        for (int index : changedIndexes) {
            m_shapes[index].ordinal = next++;
        }
        changed();
    }

    QRectF imageRect() const
    {
        if (m_image.isNull()) {
            return {};
        }
        const QRectF area = rect().adjusted(8, 8, -8, -8);
        const QSizeF fitted = QSizeF(m_image.size()).scaled(area.size(), Qt::KeepAspectRatio);
        const QSizeF scaled = fitted * m_zoom;
        const QPointF center = area.center() + m_pan;
        return QRectF(center.x() - scaled.width() / 2.0, center.y() - scaled.height() / 2.0,
                      scaled.width(), scaled.height());
    }

    /// B66 · view state is presentation only: shapes stay in image pixels.
    double zoom() const { return m_zoom; }
    QPointF pan() const { return m_pan; }

    void setZoom(double zoom, const QPointF &widgetAnchor = QPointF(-1, -1))
    {
        const double clamped = std::clamp(zoom, 0.5, 5.0);
        if (qFuzzyCompare(clamped, m_zoom)) {
            return;
        }
        // Keep the image point under the cursor fixed while zooming.
        const bool hasAnchor = widgetAnchor.x() >= 0 && widgetAnchor.y() >= 0;
        const QPointF anchorImage = hasAnchor ? toImage(widgetAnchor) : QPointF();
        m_zoom = clamped;
        if (hasAnchor) {
            const QRectF box = imageRect();
            const QPointF after = box.topLeft()
                + QPointF(anchorImage.x() * box.width() / m_image.width(),
                          anchorImage.y() * box.height() / m_image.height());
            m_pan += widgetAnchor - after;
        }
        update();
    }

    void resetView()
    {
        m_zoom = 1.0;
        m_pan = QPointF();
        update();
    }

    QPointF toImage(const QPointF &widgetPoint) const
    {
        const QRectF display = imageRect();
        if (display.isEmpty()) {
            return {};
        }
        return QPointF((widgetPoint.x() - display.left()) * m_image.width() / display.width(),
                       (widgetPoint.y() - display.top()) * m_image.height() / display.height());
    }

    QRectF toWidget(const QRectF &imageCoords) const
    {
        const QRectF display = imageRect();
        if (display.isEmpty() || m_image.isNull()) {
            return {};
        }
        const double sx = display.width() / m_image.width();
        const double sy = display.height() / m_image.height();
        return QRectF(display.left() + imageCoords.left() * sx,
                      display.top() + imageCoords.top() * sy,
                      imageCoords.width() * sx, imageCoords.height() * sy);
    }

    void addShape(const QString &kind, const QRectF &imageCoords)
    {
        pushUndo();
        uint32_t next = 1;
        for (const ImageOcclusionShape &shape : m_shapes) {
            next = std::max(next, shape.ordinal + 1);
        }
        m_shapes.push_back(ImageOcclusionShape{kind, imageCoords, next});
        m_selected = {int(m_shapes.size() - 1)};
        changed();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), QColor(24, 26, 31));
        if (m_image.isNull()) {
            painter.setPen(QColor(150, 156, 168));
            painter.drawText(rect(), Qt::AlignCenter,
                             QStringLiteral("选择或拖入一张图片开始绘制遮挡"));
            return;
        }
        const QRectF display = imageRect();
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(display, m_image);

        QFont numberFont = font();
        numberFont.setBold(true);
        numberFont.setPointSizeF(10.5);
        painter.setFont(numberFont);
        for (int i = 0; i < m_shapes.size(); ++i) {
            const ImageOcclusionShape &shape = m_shapes.at(i);
            const QRectF box = toWidget(shape.rect);
            QPainterPath path;
            if (shape.kind == QLatin1String("ellipse")) {
                path.addEllipse(box);
            } else {
                path.addRect(box);
            }
            painter.fillPath(path, QColor(232, 84, 84, isSelected(i) ? 130 : 90));
            painter.setPen(QPen(isSelected(i) ? QColor(255, 214, 102) : QColor(255, 120, 120),
                                isSelected(i) ? 2.2 : 1.4,
                                isSelected(i) ? Qt::DashLine : Qt::SolidLine));
            painter.drawPath(path);
            painter.setPen(Qt::white);
            painter.drawText(box, Qt::AlignCenter, QString::number(shape.ordinal));
        }

        // B65 · eight resize handles around the selection (single shape or
        // group box); they only accept the mouse in the select tool.
        if (m_tool == QLatin1String("select") && !m_selected.isEmpty()) {
            painter.setPen(QPen(QColor(255, 214, 102), 1.4, Qt::DashLine));
            painter.setBrush(Qt::NoBrush);
            painter.drawRect(toWidget(selectionBounds()));
            painter.setBrush(QColor(255, 255, 255));
            painter.setPen(QPen(QColor(40, 44, 52), 1.2));
            for (int handle = TopLeft; handle <= BottomRight; ++handle) {
                painter.drawRect(handleRect(handle));
            }
        }

        if (m_gesture == DrawGesture || m_gesture == RubberGesture) {
            const QRectF box = toWidget(m_rubber.normalized());
            const bool rubber = m_gesture == RubberGesture;
            painter.setPen(QPen(QColor(255, 214, 102), 1.6, Qt::DashLine));
            painter.setBrush(QColor(255, 214, 102, rubber ? 30 : 45));
            if (!rubber && m_tool == QLatin1String("ellipse")) {
                painter.drawEllipse(box);
            } else {
                painter.drawRect(box);
            }
        }
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (m_image.isNull()) {
            return;
        }
        // B66 · view panning: middle-drag or Space+left-drag, never undoable.
        if (event->button() == Qt::MiddleButton
            || (event->button() == Qt::LeftButton && m_spaceHeld)) {
            m_gesture = PanGesture;
            m_panStart = event->position();
            m_panOrigin = m_pan;
            setCursor(Qt::ClosedHandCursor);
            return;
        }
        if (event->button() != Qt::LeftButton) {
            return;
        }
        const QPointF imagePoint = toImage(event->position());
        if (m_tool == QLatin1String("select")) {
            if (!m_selected.isEmpty()) {
                const int handle = handleAt(event->position());
                if (handle != None) {
                    m_gesture = ResizeGesture;
                    m_activeHandle = handle;
                    m_gestureBounds = selectionBounds();
                    for (int index : m_selected) {
                        m_gestureRects.push_back(m_shapes.at(index).rect);
                    }
                    return;
                }
            }
            int hit = -1;
            for (int i = m_shapes.size() - 1; i >= 0; --i) {
                if (m_shapes.at(i).rect.contains(imagePoint)) {
                    hit = i;
                    break;
                }
            }
            if (hit >= 0) {
                if (event->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier)) {
                    if (m_selected.contains(hit)) {
                        m_selected.removeAll(hit);
                    } else {
                        m_selected.push_back(hit);
                        std::sort(m_selected.begin(), m_selected.end());
                    }
                    update();
                    return;
                }
                if (!m_selected.contains(hit)) {
                    m_selected = {hit};
                }
                m_gesture = MoveGesture;
                m_gestureStart = imagePoint;
                m_gestureRects.clear();
                for (int index : m_selected) {
                    m_gestureRects.push_back(m_shapes.at(index).rect);
                }
                m_moved = false;
                update();
                return;
            }
            if (!(event->modifiers() & Qt::ShiftModifier)) {
                m_selected.clear();
            }
            m_gesture = RubberGesture;
            m_gestureStart = imagePoint;
            m_rubber = QRectF(imagePoint, QSizeF());
            update();
            return;
        }
        m_gesture = DrawGesture;
        m_gestureStart = imagePoint;
        m_rubber = QRectF(imagePoint, QSizeF());
        update();
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (m_image.isNull()) {
            return;
        }
        const QPointF imagePoint = toImage(event->position());
        switch (m_gesture) {
        case PanGesture:
            m_pan = m_panOrigin + (event->position() - m_panStart);
            update();
            return;
        case DrawGesture:
        case RubberGesture:
            m_rubber = QRectF(m_gestureStart, imagePoint).normalized();
            update();
            return;
        case MoveGesture: {
            const QPointF delta = imagePoint - m_gestureStart;
            if (!delta.isNull()) {
                m_moved = true;
            }
            for (int k = 0; k < m_selected.size() && k < m_gestureRects.size(); ++k) {
                m_shapes[m_selected.at(k)].rect = m_gestureRects.at(k).translated(delta);
            }
            update();
            return;
        }
        case ResizeGesture: {
            const QRectF bounds = resizedBounds(m_gestureBounds, m_activeHandle, imagePoint);
            if (m_selected.size() == 1) {
                m_shapes[m_selected.first()].rect = bounds;
            } else if (!m_gestureBounds.isEmpty()) {
                const double sx = bounds.width() / m_gestureBounds.width();
                const double sy = bounds.height() / m_gestureBounds.height();
                for (int k = 0; k < m_selected.size() && k < m_gestureRects.size(); ++k) {
                    const QRectF original = m_gestureRects.at(k);
                    m_shapes[m_selected.at(k)].rect =
                        QRectF(bounds.left() + (original.left() - m_gestureBounds.left()) * sx,
                               bounds.top() + (original.top() - m_gestureBounds.top()) * sy,
                               original.width() * sx, original.height() * sy);
                }
            }
            m_moved = true;
            update();
            return;
        }
        case NoGesture:
            break;
        }
        if (m_tool == QLatin1String("select")) {
            updateCursor(event->position());
        }
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (m_gesture == PanGesture) {
            m_gesture = NoGesture;
            setCursor(m_tool == QLatin1String("select") ? Qt::ArrowCursor : Qt::CrossCursor);
            return;
        }
        if (event->button() != Qt::LeftButton) {
            return;
        }
        switch (m_gesture) {
        case DrawGesture: {
            const QRectF box = QRectF(m_gestureStart, toImage(event->position())).normalized();
            m_rubber = QRectF();
            m_gesture = NoGesture;
            if (box.width() >= 4 && box.height() >= 4) {
                addShape(m_tool == QLatin1String("ellipse") ? QStringLiteral("ellipse")
                                                            : QStringLiteral("rect"),
                         box);
            } else {
                update();
            }
            return;
        }
        case RubberGesture: {
            const QRectF box = QRectF(m_gestureStart, toImage(event->position())).normalized();
            m_rubber = QRectF();
            m_gesture = NoGesture;
            for (int i = 0; i < m_shapes.size(); ++i) {
                if (m_shapes.at(i).rect.intersects(box) && !m_selected.contains(i)) {
                    m_selected.push_back(i);
                }
            }
            std::sort(m_selected.begin(), m_selected.end());
            update();
            return;
        }
        case MoveGesture:
            if (m_moved) {
                QVector<ImageOcclusionShape> before = m_shapes;
                for (int k = 0; k < m_selected.size() && k < m_gestureRects.size(); ++k) {
                    before[m_selected.at(k)] = ImageOcclusionShape{
                        before.at(m_selected.at(k)).kind, m_gestureRects.at(k),
                        before.at(m_selected.at(k)).ordinal};
                }
                pushUndoSnapshot(before);
            }
            m_gesture = NoGesture;
            m_gestureRects.clear();
            m_moved = false;
            update();
            return;
        case ResizeGesture:
            if (m_moved) {
                QVector<ImageOcclusionShape> before = m_shapes;
                for (int k = 0; k < m_selected.size() && k < m_gestureRects.size(); ++k) {
                    before[m_selected.at(k)] = ImageOcclusionShape{
                        before.at(m_selected.at(k)).kind, m_gestureRects.at(k),
                        before.at(m_selected.at(k)).ordinal};
                }
                pushUndoSnapshot(before);
            }
            m_gesture = NoGesture;
            m_activeHandle = None;
            m_gestureRects.clear();
            m_moved = false;
            update();
            return;
        case NoGesture:
            break;
        }
    }

    /// B66 · Ctrl+wheel zooms around the pointer (50%–500%), plain wheel pans
    /// vertically. Neither touches the shapes, so neither is undoable.
    void wheelEvent(QWheelEvent *event) override
    {
        if (m_image.isNull()) {
            QWidget::wheelEvent(event);
            return;
        }
        if (event->modifiers() & Qt::ControlModifier) {
            const double step = event->angleDelta().y() > 0 ? 1.1 : 1.0 / 1.1;
            setZoom(m_zoom * step, event->position());
            event->accept();
            return;
        }
        m_pan += QPointF(0, event->angleDelta().y() / 2.0);
        update();
        event->accept();
    }

    void keyPressEvent(QKeyEvent *event) override
    {
        if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
            m_spaceHeld = true;
            setCursor(Qt::OpenHandCursor);
            return;
        }
        const bool control = event->modifiers() & Qt::ControlModifier;
        if (control && event->key() == Qt::Key_A) {
            selectAll();
            return;
        }
        if (control && event->key() == Qt::Key_D) {
            duplicateSelected();
            return;
        }
        if (control && event->key() == Qt::Key_Z) {
            if (event->modifiers() & Qt::ShiftModifier) {
                redo();
            } else {
                undo();
            }
            return;
        }
        if (control && event->key() == Qt::Key_Y) {
            redo();
            return;
        }
        if ((event->modifiers() & Qt::ShiftModifier) && !control) {
            switch (event->key()) {
            case Qt::Key_L: alignSelected(QStringLiteral("left")); return;
            case Qt::Key_H: alignSelected(QStringLiteral("hcenter")); return;
            case Qt::Key_R: alignSelected(QStringLiteral("right")); return;
            case Qt::Key_T: alignSelected(QStringLiteral("top")); return;
            case Qt::Key_V: alignSelected(QStringLiteral("vcenter")); return;
            case Qt::Key_B: alignSelected(QStringLiteral("bottom")); return;
            default: break;
            }
        }
        if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) {
            removeSelected();
            return;
        }
        if (event->key() == Qt::Key_Escape) {
            m_selected.clear();
            update();
            return;
        }
        int dx = 0;
        int dy = 0;
        switch (event->key()) {
        case Qt::Key_Left: dx = -1; break;
        case Qt::Key_Right: dx = 1; break;
        case Qt::Key_Up: dy = -1; break;
        case Qt::Key_Down: dy = 1; break;
        default: break;
        }
        if ((dx != 0 || dy != 0) && !m_selected.isEmpty()) {
            const int step = (event->modifiers() & Qt::ShiftModifier) ? 10 : 1;
            pushUndo();
            for (int index : m_selected) {
                m_shapes[index].rect.translate(dx * step, dy * step);
            }
            changed();
            return;
        }
        QWidget::keyPressEvent(event);
    }

    void keyReleaseEvent(QKeyEvent *event) override
    {
        if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
            m_spaceHeld = false;
            setCursor(m_tool == QLatin1String("select") ? Qt::ArrowCursor : Qt::CrossCursor);
            return;
        }
        QWidget::keyReleaseEvent(event);
    }

private:
    enum Handle
    {
        None = -1,
        TopLeft = 0,
        Top,
        TopRight,
        Left,
        Right,
        BottomLeft,
        Bottom,
        BottomRight,
    };

    enum Gesture
    {
        NoGesture,
        DrawGesture,
        MoveGesture,
        ResizeGesture,
        RubberGesture,
        PanGesture,
    };

    static constexpr double kHandleSize = 7.0;

    void resetHistory()
    {
        m_undo.clear();
        m_redo.clear();
    }

    /// Snapshot the current state before a structural change.
    void pushUndo()
    {
        pushUndoSnapshot(m_shapes);
    }

    void pushUndoSnapshot(const QVector<ImageOcclusionShape> &before)
    {
        m_undo.push_back(before);
        if (m_undo.size() > 100) {
            m_undo.removeFirst();
        }
        m_redo.clear();
    }

    /// Undo/redo can change the shape count; keep only indexes that still
    /// exist so the selection survives where it can.
    void trimSelection()
    {
        QVector<int> kept;
        for (int index : m_selected) {
            if (index >= 0 && index < m_shapes.size()) {
                kept.push_back(index);
            }
        }
        m_selected = kept;
    }

    void changed()
    {
        update();
        if (QWidget *dialog = parentWidget()) {
            QMetaObject::invokeMethod(dialog, "updateSaveState", Qt::DirectConnection);
        }
    }

    QRectF selectionBounds() const
    {
        QRectF bounds;
        for (int index : m_selected) {
            if (index >= 0 && index < m_shapes.size()) {
                bounds = bounds.isNull() ? m_shapes.at(index).rect
                                         : bounds.united(m_shapes.at(index).rect);
            }
        }
        return bounds;
    }

    /// Widget-space centre of one of the eight handles.
    QPointF handleCenter(int handle) const
    {
        const QRectF box = toWidget(selectionBounds());
        const double cx = box.center().x();
        const double cy = box.center().y();
        switch (handle) {
        case TopLeft: return box.topLeft();
        case Top: return QPointF(cx, box.top());
        case TopRight: return box.topRight();
        case Left: return QPointF(box.left(), cy);
        case Right: return QPointF(box.right(), cy);
        case BottomLeft: return box.bottomLeft();
        case Bottom: return QPointF(cx, box.bottom());
        case BottomRight: return box.bottomRight();
        default: return {};
        }
    }

    QRectF handleRect(int handle) const
    {
        const QPointF center = handleCenter(handle);
        return QRectF(center.x() - kHandleSize / 2.0, center.y() - kHandleSize / 2.0,
                      kHandleSize, kHandleSize);
    }

    int handleAt(const QPointF &widgetPoint) const
    {
        for (int handle = TopLeft; handle <= BottomRight; ++handle) {
            if (handleRect(handle).adjusted(-3, -3, 3, 3).contains(widgetPoint)) {
                return handle;
            }
        }
        return None;
    }

    void updateCursor(const QPointF &widgetPoint)
    {
        const int handle = handleAt(widgetPoint);
        switch (handle) {
        case TopLeft:
        case BottomRight:
            setCursor(Qt::SizeFDiagCursor);
            break;
        case TopRight:
        case BottomLeft:
            setCursor(Qt::SizeBDiagCursor);
            break;
        case Top:
        case Bottom:
            setCursor(Qt::SizeVerCursor);
            break;
        case Left:
        case Right:
            setCursor(Qt::SizeHorCursor);
            break;
        default:
            setCursor(Qt::ArrowCursor);
            break;
        }
    }

    /// Moves the grabbed edge/corner to `point`, keeping the opposite edge
    /// fixed and enforcing a 4-pixel minimum.
    static QRectF resizedBounds(const QRectF &start, int handle, const QPointF &point)
    {
        QRectF box = start;
        switch (handle) {
        case TopLeft: box.setTopLeft(point); break;
        case Top: box.setTop(point.y()); break;
        case TopRight: box.setTopRight(point); break;
        case Left: box.setLeft(point.x()); break;
        case Right: box.setRight(point.x()); break;
        case BottomLeft: box.setBottomLeft(point); break;
        case Bottom: box.setBottom(point.y()); break;
        case BottomRight: box.setBottomRight(point); break;
        default: break;
        }
        const double minimum = 4.0;
        if (box.width() < minimum) {
            if (handle == TopLeft || handle == Left || handle == BottomLeft) {
                box.setLeft(box.right() - minimum);
            } else {
                box.setRight(box.left() + minimum);
            }
        }
        if (box.height() < minimum) {
            if (handle == TopLeft || handle == Top || handle == TopRight) {
                box.setTop(box.bottom() - minimum);
            } else {
                box.setBottom(box.top() + minimum);
            }
        }
        return box.normalized();
    }

    QImage m_image;
    QVector<ImageOcclusionShape> m_shapes;
    QVector<int> m_selected;
    QString m_tool = QStringLiteral("rect");
    Gesture m_gesture = NoGesture;
    int m_activeHandle = None;
    QPointF m_gestureStart;
    QRectF m_rubber;
    QRectF m_gestureBounds;
    QVector<QRectF> m_gestureRects;
    bool m_moved = false;
    // B66 · view transform (fit + zoom around the widget centre + pan).
    double m_zoom = 1.0;
    QPointF m_pan;
    bool m_spaceHeld = false;
    QPointF m_panStart;
    QPointF m_panOrigin;
    QVector<QVector<ImageOcclusionShape>> m_undo;
    QVector<QVector<ImageOcclusionShape>> m_redo;
};

ImageOcclusionDialog::ImageOcclusionDialog(AnkiBackend *backend, qint64 deckId, QWidget *parent)
    : QDialog(parent)
    , m_backend(backend)
    , m_deckId(deckId)
{
    setWindowTitle(QStringLiteral("图像遮挡"));
    setAcceptDrops(true);
    resize(860, 680);
    setStyleSheet(QStringLiteral(R"(
QDialog { background: #f6f7fa; }
QLabel#hint { color: #6b7280; }
QLineEdit { background: white; border: 1px solid #d7dae1; border-radius: 6px; padding: 6px 8px; }
QPushButton { border-radius: 6px; padding: 6px 14px; background: #eef0f4; border: 1px solid #d7dae1; }
QPushButton#primary { background: #3b6ef5; border-color: #3b6ef5; color: white; font-weight: 600; }
QPushButton[primary="true"] { background: #3b6ef5; border-color: #3b6ef5; color: white; font-weight: 600; }
QPushButton:disabled { color: #9aa0aa; background: #eceef2; }
QPushButton[tool="true"]:checked { background: #dfe8ff; border-color: #3b6ef5; color: #24408f; }
)"));

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(18, 16, 18, 14);
    layout->setSpacing(10);

    auto *imageRow = new QHBoxLayout;
    auto *choose = new QPushButton(QStringLiteral("选择图片…"), this);
    choose->setObjectName(QStringLiteral("chooseImage"));
    m_chooseImage = choose;
    m_imageName = new QLabel(QStringLiteral("尚未选择图片（也可把图片拖进窗口）"), this);
    m_imageName->setObjectName(QStringLiteral("hint"));
    imageRow->addWidget(choose);
    imageRow->addWidget(m_imageName, 1);
    layout->addLayout(imageRow);

    auto *toolRow = new QHBoxLayout;
    auto *rect = new QPushButton(QStringLiteral("矩形"), this);
    rect->setObjectName(QStringLiteral("toolRect"));
    rect->setCheckable(true);
    rect->setChecked(true);
    rect->setProperty("tool", true);
    auto *ellipse = new QPushButton(QStringLiteral("椭圆"), this);
    ellipse->setObjectName(QStringLiteral("toolEllipse"));
    ellipse->setCheckable(true);
    ellipse->setProperty("tool", true);
    auto *select = new QPushButton(QStringLiteral("选择/移动"), this);
    select->setObjectName(QStringLiteral("toolSelect"));
    select->setCheckable(true);
    select->setProperty("tool", true);
    auto *remove = new QPushButton(QStringLiteral("删除所选"), this);
    remove->setObjectName(QStringLiteral("deleteShape"));
    // B65 · 多选、复制与撤销也能从按钮触发，键盘快捷键同效。
    auto *selectAllButton = new QPushButton(QStringLiteral("全选"), this);
    selectAllButton->setObjectName(QStringLiteral("selectAllShapes"));
    auto *duplicate = new QPushButton(QStringLiteral("复制"), this);
    duplicate->setObjectName(QStringLiteral("duplicateShape"));
    duplicate->setToolTip(QStringLiteral("复制所选遮挡并分配新的序号（Ctrl+D）"));
    auto *resetViewButton = new QPushButton(QStringLiteral("复位视图"), this);
    resetViewButton->setObjectName(QStringLiteral("resetView"));
    resetViewButton->setToolTip(QStringLiteral("Ctrl+滚轮缩放，滚轮平移，空格/中键拖动平移"));
    // B67 · 对齐（多选按组包围盒、单选按画布）+ 成组/拆组。
    auto *alignButton = new QToolButton(this);
    alignButton->setObjectName(QStringLiteral("alignShapes"));
    alignButton->setText(QStringLiteral("对齐"));
    alignButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
    alignButton->setPopupMode(QToolButton::InstantPopup);
    auto *alignMenu = new QMenu(alignButton);
    alignButton->setMenu(alignMenu);
    struct AlignEntry
    {
        const char *text;
        const char *mode;
        const char *objectName;
    };
    const AlignEntry alignEntries[] = {
        {"左对齐 (Shift+L)", "left", "alignLeft"},
        {"水平居中 (Shift+H)", "hcenter", "alignHCenter"},
        {"右对齐 (Shift+R)", "right", "alignRight"},
        {"顶对齐 (Shift+T)", "top", "alignTop"},
        {"垂直居中 (Shift+V)", "vcenter", "alignVCenter"},
        {"底对齐 (Shift+B)", "bottom", "alignBottom"},
    };
    for (const auto &entry : alignEntries) {
        QAction *action = alignMenu->addAction(QString::fromUtf8(entry.text));
        action->setObjectName(QString::fromLatin1(entry.objectName));
        const QString mode = QString::fromLatin1(entry.mode);
        connect(action, &QAction::triggered, this,
                [this, mode]() { m_canvas->alignSelected(mode); });
    }
    auto *groupButton = new QPushButton(QStringLiteral("成组"), this);
    groupButton->setObjectName(QStringLiteral("groupShapes"));
    groupButton->setToolTip(QStringLiteral("把所选遮挡合成同一张卡（共用最小序号）"));
    auto *splitButton = new QPushButton(QStringLiteral("拆组"), this);
    splitButton->setObjectName(QStringLiteral("splitShapes"));
    splitButton->setToolTip(QStringLiteral("把所选里共用序号的遮挡拆成各自一张卡"));
    auto *hint = new QLabel(
        QStringLiteral("拖动绘制；选择后可多选、缩放、对齐；Shift+字母对齐，Ctrl+Z 撤销"), this);
    hint->setObjectName(QStringLiteral("hint"));
    toolRow->addWidget(rect);
    toolRow->addWidget(ellipse);
    toolRow->addWidget(select);
    toolRow->addWidget(remove);
    toolRow->addWidget(selectAllButton);
    toolRow->addWidget(duplicate);
    toolRow->addWidget(alignButton);
    toolRow->addWidget(groupButton);
    toolRow->addWidget(splitButton);
    toolRow->addWidget(resetViewButton);
    toolRow->addWidget(hint, 1);
    layout->addLayout(toolRow);

    m_canvas = new IoCanvas(this);
    layout->addWidget(m_canvas, 1);

    auto *form = new QFormLayout;
    form->setHorizontalSpacing(12);
    form->setVerticalSpacing(8);
    m_header = new QLineEdit(this);
    m_header->setObjectName(QStringLiteral("ioHeader"));
    m_header->setPlaceholderText(QStringLiteral("图像上方的标题（可留空）"));
    m_backExtra = new QLineEdit(this);
    m_backExtra->setObjectName(QStringLiteral("ioBackExtra"));
    m_backExtra->setPlaceholderText(QStringLiteral("答案面的补充说明（可留空）"));
    m_tags = new QLineEdit(this);
    m_tags->setObjectName(QStringLiteral("ioTags"));
    m_tags->setPlaceholderText(QStringLiteral("空格分隔的标签"));
    form->addRow(QStringLiteral("标题"), m_header);
    form->addRow(QStringLiteral("答案补充"), m_backExtra);
    form->addRow(QStringLiteral("标签"), m_tags);
    layout->addLayout(form);

    auto *buttons = new QHBoxLayout;
    buttons->addStretch(1);
    auto *cancel = new QPushButton(QStringLiteral("取消"), this);
    cancel->setObjectName(QStringLiteral("cancel"));
    m_saveButton = new QPushButton(QStringLiteral("保存遮挡笔记"), this);
    m_saveButton->setObjectName(QStringLiteral("save"));
    m_saveButton->setProperty("primary", true);
    m_saveButton->setDefault(true);
    buttons->addWidget(cancel);
    buttons->addWidget(m_saveButton);
    layout->addLayout(buttons);

    connect(choose, &QPushButton::clicked, this, &ImageOcclusionDialog::chooseImage);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(m_saveButton, &QPushButton::clicked, this, &ImageOcclusionDialog::save);
    connect(remove, &QPushButton::clicked, this, [this]() {
        m_canvas->removeSelected();
        updateSaveState();
    });
    connect(selectAllButton, &QPushButton::clicked, this, [this]() {
        m_canvas->setTool(QStringLiteral("select"));
        m_canvas->selectAll();
    });
    connect(duplicate, &QPushButton::clicked, this, [this]() {
        m_canvas->duplicateSelected();
        updateSaveState();
    });
    connect(resetViewButton, &QPushButton::clicked, this, [this]() {
        m_canvas->resetView();
    });
    connect(groupButton, &QPushButton::clicked, this, [this]() {
        m_canvas->mergeSelected();
        updateSaveState();
    });
    connect(splitButton, &QPushButton::clicked, this, [this]() {
        m_canvas->splitSelected();
        updateSaveState();
    });
    connect(rect, &QPushButton::clicked, this, [this, rect, ellipse, select]() {
        m_canvas->setTool(QStringLiteral("rect"));
        rect->setChecked(true);
        ellipse->setChecked(false);
        select->setChecked(false);
    });
    connect(ellipse, &QPushButton::clicked, this, [this, rect, ellipse, select]() {
        m_canvas->setTool(QStringLiteral("ellipse"));
        rect->setChecked(false);
        ellipse->setChecked(true);
        select->setChecked(false);
    });
    connect(select, &QPushButton::clicked, this, [this, rect, ellipse, select]() {
        m_canvas->setTool(QStringLiteral("select"));
        rect->setChecked(false);
        ellipse->setChecked(false);
        select->setChecked(true);
    });

    updateSaveState();
}

bool ImageOcclusionDialog::imageLoaded() const
{
    return !m_image.isNull();
}

int ImageOcclusionDialog::shapeCount() const
{
    return m_canvas ? m_canvas->shapes().size() : 0;
}

QString ImageOcclusionDialog::occlusionField() const
{
    return m_canvas ? ankio::encodeOcclusionField(m_canvas->shapes()) : QString();
}

QVector<ImageOcclusionShape> ImageOcclusionDialog::shapes() const
{
    return m_canvas ? m_canvas->shapes() : QVector<ImageOcclusionShape>();
}

int ImageOcclusionDialog::selectedCount() const
{
    return m_canvas ? m_canvas->selectionCount() : 0;
}

double ImageOcclusionDialog::zoom() const
{
    return m_canvas ? m_canvas->zoom() : 1.0;
}

QPointF ImageOcclusionDialog::pan() const
{
    return m_canvas ? m_canvas->pan() : QPointF();
}

bool ImageOcclusionDialog::loadImage(const QString &path)
{
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QImage image = reader.read();
    if (image.isNull()) {
        QMessageBox::warning(this, QStringLiteral("图像遮挡"),
                             QStringLiteral("无法读取这张图片：%1").arg(reader.errorString()));
        return false;
    }
    m_image = image;
    m_imagePath = path;
    m_imageName->setText(QStringLiteral("%1 · %2×%3")
                             .arg(QFileInfo(path).fileName())
                             .arg(image.width())
                             .arg(image.height()));
    m_canvas->setImage(image);
    updateSaveState();
    return true;
}

bool ImageOcclusionDialog::loadNote(qint64 noteId, const ankio::ImageOcclusionNote &note)
{
    QImage image;
    if (!note.imageData.isEmpty()) {
        image.loadFromData(note.imageData);
    }
    if (image.isNull()) {
        QMessageBox::warning(this, QStringLiteral("图像遮挡"),
                             QStringLiteral("无法读取这条笔记的图片数据。"));
        return false;
    }
    m_noteId = noteId;
    m_image = image;
    m_imagePath.clear();
    m_deckId = 0;
    m_canvas->setImage(image);
    m_canvas->setShapes(note.shapes);
    const QString name = note.imageFileName.isEmpty() ? QStringLiteral("（笔记内图片）")
                                                      : note.imageFileName;
    m_imageName->setText(QStringLiteral("%1 · %2×%3").arg(name).arg(image.width()).arg(image.height()));
    m_header->setText(note.header);
    m_backExtra->setText(note.backExtra);
    m_tags->setText(note.tags.join(QLatin1Char(' ')));
    // 37/5 only carries occlusions + fields; a new image would silently not be
    // persisted, so editing keeps the existing image fixed.
    m_chooseImage->setEnabled(false);
    m_chooseImage->setToolTip(QStringLiteral("编辑已有笔记时不能替换图片"));
    setAcceptDrops(false);
    setWindowTitle(QStringLiteral("编辑图像遮挡"));
    m_saveButton->setText(QStringLiteral("保存修改"));
    updateSaveState();
    return true;
}

void ImageOcclusionDialog::chooseImage()
{
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("选择图像遮挡图片"), QString(),
        QStringLiteral("图片 (*.png *.jpg *.jpeg *.bmp *.gif *.webp *.svg *.avif)"));
    if (!path.isEmpty()) {
        loadImage(path);
    }
}

void ImageOcclusionDialog::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasUrls()) {
        for (const QUrl &url : event->mimeData()->urls()) {
            if (url.isLocalFile()) {
                event->acceptProposedAction();
                return;
            }
        }
    }
}

void ImageOcclusionDialog::dropEvent(QDropEvent *event)
{
    for (const QUrl &url : event->mimeData()->urls()) {
        if (url.isLocalFile() && loadImage(url.toLocalFile())) {
            event->acceptProposedAction();
            return;
        }
    }
}

void ImageOcclusionDialog::updateSaveState()
{
    const bool ready = !m_image.isNull() && shapeCount() > 0;
    if (m_saveButton) {
        m_saveButton->setEnabled(ready);
        m_saveButton->setToolTip(ready ? QString()
                                       : QStringLiteral("先选择图片并至少绘制一个遮挡"));
    }
}

void ImageOcclusionDialog::save()
{
    if (m_image.isNull() || shapeCount() == 0) {
        return;
    }
    QString error;
    const QStringList tags = m_tags->text().split(QRegularExpression(QStringLiteral("[\\s,]+")),
                                                  Qt::SkipEmptyParts);
    if (m_noteId > 0) {
        if (!m_backend->updateImageOcclusionNote(m_noteId, occlusionField(), m_header->text(),
                                                 m_backExtra->text(), tags, &error)) {
            QMessageBox::warning(this, QStringLiteral("图像遮挡"),
                                 error.isEmpty() ? QStringLiteral("保存遮挡笔记失败") : error);
            return;
        }
        accept();
        return;
    }
    if (m_deckId > 0 && !m_backend->setCurrentDeck(m_deckId, &error)) {
        QMessageBox::warning(this, QStringLiteral("图像遮挡"),
                             error.isEmpty() ? QStringLiteral("无法切换到当前牌组") : error);
        return;
    }
    // notetype_id 0 asks Anki to create/use its stock Image Occlusion type.
    if (!m_backend->addImageOcclusionNote(m_imagePath, occlusionField(), m_header->text(),
                                          m_backExtra->text(), tags, 0, &error)) {
        QMessageBox::warning(this, QStringLiteral("图像遮挡"),
                             error.isEmpty() ? QStringLiteral("保存遮挡笔记失败") : error);
        return;
    }
    accept();
}
