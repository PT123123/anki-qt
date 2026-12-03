#include "imageocclusion.h"

#include "anki_backend.h"
#include "proto_wire.h"

#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QImageReader>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRegularExpression>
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
        m_selected = -1;
        update();
    }

    const QVector<ImageOcclusionShape> &shapes() const { return m_shapes; }

    void setTool(const QString &tool)
    {
        m_tool = tool;
        setCursor(tool == QLatin1String("select") ? Qt::ArrowCursor : Qt::CrossCursor);
    }

    void removeSelected()
    {
        if (m_selected >= 0 && m_selected < m_shapes.size()) {
            m_shapes.remove(m_selected);
            m_selected = -1;
            update();
        }
    }

    QRectF imageRect() const
    {
        if (m_image.isNull()) {
            return {};
        }
        const QRectF area = rect().adjusted(8, 8, -8, -8);
        const QSizeF fitted = QSizeF(m_image.size()).scaled(area.size(), Qt::KeepAspectRatio);
        return QRectF(area.center().x() - fitted.width() / 2.0,
                      area.center().y() - fitted.height() / 2.0,
                      fitted.width(), fitted.height());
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
        uint32_t next = 1;
        for (const ImageOcclusionShape &shape : m_shapes) {
            next = std::max(next, shape.ordinal + 1);
        }
        m_shapes.push_back(ImageOcclusionShape{kind, imageCoords, next});
        m_selected = m_shapes.size() - 1;
        update();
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
            painter.fillPath(path, QColor(232, 84, 84, i == m_selected ? 130 : 90));
            painter.setPen(QPen(i == m_selected ? QColor(255, 214, 102) : QColor(255, 120, 120),
                                i == m_selected ? 2.2 : 1.4,
                                i == m_selected ? Qt::DashLine : Qt::SolidLine));
            painter.drawPath(path);
            painter.setPen(Qt::white);
            painter.drawText(box, Qt::AlignCenter, QString::number(shape.ordinal));
        }

        if (m_dragging && !m_rubber.isNull()) {
            const QRectF box = toWidget(m_rubber.normalized());
            painter.setPen(QPen(QColor(255, 214, 102), 1.6, Qt::DashLine));
            painter.setBrush(QColor(255, 214, 102, 45));
            if (m_tool == QLatin1String("ellipse")) {
                painter.drawEllipse(box);
            } else {
                painter.drawRect(box);
            }
        }
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton || m_image.isNull()) {
            return;
        }
        const QPointF imagePoint = toImage(event->position());
        if (m_tool == QLatin1String("select")) {
            m_selected = -1;
            for (int i = m_shapes.size() - 1; i >= 0; --i) {
                if (m_shapes.at(i).rect.contains(imagePoint)) {
                    m_selected = i;
                    m_moveOrigin = imagePoint;
                    m_moveRect = m_shapes.at(i).rect;
                    break;
                }
            }
            update();
            return;
        }
        m_dragging = true;
        m_dragStart = imagePoint;
        m_rubber = QRectF(imagePoint, QSizeF());
        update();
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (m_image.isNull()) {
            return;
        }
        const QPointF imagePoint = toImage(event->position());
        if (m_dragging) {
            m_rubber = QRectF(m_dragStart, imagePoint).normalized();
            update();
            return;
        }
        if (m_selected >= 0 && m_selected < m_shapes.size() && event->buttons() & Qt::LeftButton) {
            const QPointF delta = imagePoint - m_moveOrigin;
            m_shapes[m_selected].rect = m_moveRect.translated(delta);
            update();
        }
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() != Qt::LeftButton) {
            return;
        }
        if (m_dragging) {
            m_dragging = false;
            const QRectF box = QRectF(m_dragStart, toImage(event->position())).normalized();
            m_rubber = QRectF();
            if (box.width() >= 4 && box.height() >= 4) {
                addShape(m_tool == QLatin1String("ellipse") ? QStringLiteral("ellipse")
                                                            : QStringLiteral("rect"),
                         box);
            } else {
                update();
            }
            if (QWidget *dialog = parentWidget()) {
                QMetaObject::invokeMethod(dialog, "updateSaveState", Qt::DirectConnection);
            }
        }
    }

    void keyPressEvent(QKeyEvent *event) override
    {
        if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) {
            removeSelected();
            if (QWidget *dialog = parentWidget()) {
                QMetaObject::invokeMethod(dialog, "updateSaveState", Qt::DirectConnection);
            }
            return;
        }
        QWidget::keyPressEvent(event);
    }

private:
    QImage m_image;
    QVector<ImageOcclusionShape> m_shapes;
    int m_selected = -1;
    QString m_tool = QStringLiteral("rect");
    bool m_dragging = false;
    QPointF m_dragStart;
    QRectF m_rubber;
    QPointF m_moveOrigin;
    QRectF m_moveRect;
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
    auto *hint = new QLabel(QStringLiteral("在图上拖动绘制；选择后拖动可移动，Delete 删除"), this);
    hint->setObjectName(QStringLiteral("hint"));
    toolRow->addWidget(rect);
    toolRow->addWidget(ellipse);
    toolRow->addWidget(select);
    toolRow->addWidget(remove);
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
    if (m_deckId > 0 && !m_backend->setCurrentDeck(m_deckId, &error)) {
        QMessageBox::warning(this, QStringLiteral("图像遮挡"),
                             error.isEmpty() ? QStringLiteral("无法切换到当前牌组") : error);
        return;
    }
    const QStringList tags = m_tags->text().split(QRegularExpression(QStringLiteral("[\\s,]+")),
                                                  Qt::SkipEmptyParts);
    // notetype_id 0 asks Anki to create/use its stock Image Occlusion type.
    if (!m_backend->addImageOcclusionNote(m_imagePath, occlusionField(), m_header->text(),
                                          m_backExtra->text(), tags, 0, &error)) {
        QMessageBox::warning(this, QStringLiteral("图像遮挡"),
                             error.isEmpty() ? QStringLiteral("保存遮挡笔记失败") : error);
        return;
    }
    accept();
}
