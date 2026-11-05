#include "ir_card_widget.h"

#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QImage>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPaintEvent>
#include <QSvgRenderer>

#include <algorithm>

using namespace anki::ir;

namespace {

/// Applies a scale factor to a rect.
Rect scaled(const Rect &r, double factor)
{
    Rect out = r;
    out.x *= factor;
    out.y *= factor;
    out.w *= factor;
    out.h *= factor;
    return out;
}

QString firstAttr(const Node &node, const char *name)
{
    return node.attrs.value(QLatin1String(name));
}

} // namespace

struct IrCardWidget::Private
{
    Document doc;
    QString mediaDir;
    QString assetsDir;
    const Frame *frame = nullptr;
    double scale = 1.0;
    QColor pageBackground = QColor(255, 255, 255);

    /// Font files that were registered from the media folder, by the CSS
    /// family name they satisfy. The IR names families the way CSS does
    /// ("Source Han Serif JP"), while the media folder stores them with
    /// underscores and a style suffix ("_SourceHanSerifJP-Medium.otf"),
    /// so the mapping has to be reconstructed.
    QHash<QString, QString> familyToFile;

    /// Background colour of the page frame (html/body). The card tree starts
    /// at #qa, so without this the grey card frame is missing.
    QColor pageBackgroundFor(const Frame &frame) const
    {
        bool ok = false;
        const QColor color = parseColor(frame.page.value(QStringLiteral("background-color")), &ok);
        if (ok && color.alpha() > 0) {
            return color;
        }
        return QColor(255, 255, 255);
    }

    /// Registers every font file in the media folder. Qt's font database
    /// takes otf/ttf; woff2 has to be converted before it reaches here.
    void registerFonts(const QString &dir)
    {
        familyToFile.clear();
        if (dir.isEmpty()) {
            return;
        }
        QDir d(dir);
        const QStringList filters{QStringLiteral("*.otf"), QStringLiteral("*.ttf"),
                                  QStringLiteral("*.ttc"), QStringLiteral("*.otc")};
        const QStringList files = d.entryList(filters, QDir::Files, QDir::Name);
        for (const QString &file : files) {
            const int id = QFontDatabase::addApplicationFont(d.filePath(file));
            if (id < 0) {
                continue;
            }
            const QStringList families = QFontDatabase::applicationFontFamilies(id);
            for (const QString &family : families) {
                familyToFile.insert(family.toLower(), file);
            }
        }
    }

    /// Resolves the frame for the given side/theme and returns the variant
    /// key that was actually used.
    QString refresh(const QString &side, const QString &theme)
    {
        const QString wanted = side.isEmpty() ? QStringLiteral("question") : side;
        const auto sideIt = doc.sides.constFind(wanted);
        const QString resolved = sideIt == doc.sides.constEnd() ? QStringLiteral("question") : wanted;
        QString variant;
        frame = doc.selectFrame(resolved, theme, 800, 1.0, &variant);
        if (frame) {
            pageBackground = pageBackgroundFor(*frame);
        }
        return variant;
    }

    /// Draws one node and its subtree.
    void drawNode(QPainter &painter, const Node &node, const StyleMap &inherited, double factor)
    {
        const StyleMap style = mergeStyle(inherited, node.style);

        if (node.type == NodeType::Text) {
            drawText(painter, node, style, factor);
            return;
        }

        // Anki renders the replay button as an <a> holding an inline SVG, so
        // the compiler freezes the artwork into an svg child node. When that
        // artwork is present the native renderer must not draw its own
        // generic glyph on top of it.
        const bool hasArtwork = std::any_of(
            node.children.begin(), node.children.end(),
            [](const Node &child) { return child.type == NodeType::Svg; });

        switch (node.type) {
        case NodeType::Image:
            drawImage(painter, node, style, factor);
            break;
        case NodeType::Svg:
            drawSvg(painter, node, style, factor);
            break;
        case NodeType::Audio:
            if (!hasArtwork) {
                drawAudio(painter, node, style, factor);
            }
            break;
        case NodeType::Input:
            drawInput(painter, node, style, factor);
            break;
        default:
            break;
        }

        if (node.type != NodeType::Audio) {
            drawBox(painter, node, style, factor);
        }

        for (const Node &child : node.children) {
            drawNode(painter, child, style, factor);
        }
    }

    /// Background, border and rounded corners of an element.
    void drawBox(QPainter &painter, const Node &node, const StyleMap &style, double factor)
    {
        const Rect r = scaled(node.rect, factor);
        if (r.isEmpty()) {
            return;
        }

        const QString bg = style.value(QStringLiteral("background-color"));
        if (!bg.isEmpty()) {
            bool ok = false;
            const QColor color = parseColor(bg, &ok);
            if (ok && color.alpha() > 0) {
                painter.save();
                painter.setPen(Qt::NoPen);
                painter.setBrush(color);
                painter.drawRoundedRect(QRectF(r.x, r.y, r.w, r.h), 0, 0);
                painter.restore();
            }
        }

        // The IR stores borders per side (border-top-width, border-bottom-width,
        // ...), so each edge has to be drawn from its own properties.
        const double top = parseLength(style.value(QStringLiteral("border-top-width")), 0.0) * factor;
        const double right = parseLength(style.value(QStringLiteral("border-right-width")), 0.0) * factor;
        const double bottom = parseLength(style.value(QStringLiteral("border-bottom-width")), 0.0) * factor;
        const double left = parseLength(style.value(QStringLiteral("border-left-width")), 0.0) * factor;
        if (top <= 0 && right <= 0 && bottom <= 0 && left <= 0) {
            return;
        }

        const double radiusTopLeft =
            parseLength(style.value(QStringLiteral("border-top-left-radius")), 0.0) * factor;
        const double radiusTopRight =
            parseLength(style.value(QStringLiteral("border-top-right-radius")), 0.0) * factor;
        const double radiusBottomRight =
            parseLength(style.value(QStringLiteral("border-bottom-right-radius")), 0.0) * factor;
        const double radiusBottomLeft =
            parseLength(style.value(QStringLiteral("border-bottom-left-radius")), 0.0) * factor;

        painter.save();
        painter.setBrush(Qt::NoBrush);

        // Each edge is drawn as its own line so that per-side widths and
        // colours survive; the rounded corners are clipped out afterwards.
        auto edgePen = [&](const QString &side) {
            bool ok = false;
            QColor color = parseColor(style.value(QStringLiteral("border-%1-color").arg(side)), &ok);
            if (!ok) {
                color = QColor(0, 0, 0);
            }
            const QString lineStyle = style.value(QStringLiteral("border-%1-style").arg(side));
            const double width =
                parseLength(style.value(QStringLiteral("border-%1-width").arg(side)), 0.0) * factor;
            QPen pen(color);
            pen.setWidthF(std::max(width, 0.0));
            if (lineStyle == QLatin1String("dashed")) {
                pen.setStyle(Qt::DashLine);
            } else if (lineStyle == QLatin1String("dotted")) {
                pen.setStyle(Qt::DotLine);
            }
            return pen;
        };

        const QRectF box(r.x, r.y, r.w, r.h);
        const bool round = radiusTopLeft > 0 || radiusTopRight > 0 || radiusBottomRight > 0
            || radiusBottomLeft > 0;
        QPainterPath clip;
        if (round) {
            clip.addRoundedRect(box, radiusTopLeft, radiusTopLeft);
            painter.setClipPath(clip, Qt::IntersectClip);
        }

        if (top > 0) {
            painter.setPen(edgePen(QStringLiteral("top")));
            painter.drawLine(QPointF(r.x, r.y + top / 2.0), QPointF(r.x + r.w, r.y + top / 2.0));
        }
        if (bottom > 0) {
            painter.setPen(edgePen(QStringLiteral("bottom")));
            painter.drawLine(QPointF(r.x, r.y + r.h - bottom / 2.0),
                             QPointF(r.x + r.w, r.y + r.h - bottom / 2.0));
        }
        if (left > 0) {
            painter.setPen(edgePen(QStringLiteral("left")));
            painter.drawLine(QPointF(r.x + left / 2.0, r.y), QPointF(r.x + left / 2.0, r.y + r.h));
        }
        if (right > 0) {
            painter.setPen(edgePen(QStringLiteral("right")));
            painter.drawLine(QPointF(r.x + r.w - right / 2.0, r.y),
                             QPointF(r.x + r.w - right / 2.0, r.y + r.h));
        }
        painter.restore();
    }

    /// Text: one drawText per line run, using the run's own rect.
    void drawText(QPainter &painter, const Node &node, const StyleMap &style, double factor)
    {
        if (node.runs.isEmpty()) {
            return;
        }
        QFont font = fontFromStyle(style);
        const double fontSize = parseLength(style.value(QStringLiteral("font-size")), 0.0);
        if (fontSize > 0) {
            font.setPixelSize(static_cast<int>(std::lround(fontSize * factor)));
        }
        painter.save();
        painter.setFont(font);

        bool ok = false;
        QColor color = parseColor(style.value(QStringLiteral("color")), &ok);
        if (!ok) {
            color = QColor(0, 0, 0);
        }
        painter.setPen(color);

        const QFontMetricsF metrics(font);
        const double ascent = metrics.ascent();
        const QString textAlign = style.value(QStringLiteral("text-align"));

        for (const TextRun &run : node.runs) {
            if (run.text.trimmed().isEmpty()) {
                continue;
            }
            const Rect r = scaled(run.rect, factor);
            if (r.isEmpty()) {
                continue;
            }
            // The IR stores the text's own box; the baseline sits at the
            // bottom of the font's ascent inside that box.
            const double baseline = r.y + ascent + (r.h - metrics.height()) / 2.0;
            QPointF origin(r.x, baseline);
            if (textAlign == QLatin1String("center")) {
                origin.setX(r.x + (r.w - metrics.horizontalAdvance(run.text)) / 2.0);
            } else if (textAlign == QLatin1String("right") || textAlign == QLatin1String("end")) {
                origin.setX(r.x + r.w - metrics.horizontalAdvance(run.text));
            }
            painter.drawText(origin, run.text);
        }
        painter.restore();
    }

    /// Resolves a referenced file: the collection media folder first, then the
    /// derived asset folder the compiler wrote the hoisted artwork into.
    QString resolveAsset(const QString &name) const
    {
        if (name.isEmpty()) {
            return QString();
        }
        if (!mediaDir.isEmpty()) {
            const QString inMedia = QDir(mediaDir).filePath(name);
            if (QFileInfo::exists(inMedia)) {
                return inMedia;
            }
        }
        if (!assetsDir.isEmpty()) {
            const QString inAssets = QDir(assetsDir).filePath(name);
            if (QFileInfo::exists(inAssets)) {
                return inAssets;
            }
        }
        return QString();
    }

    void drawImage(QPainter &painter, const Node &node, const StyleMap &style, double factor)
    {
        const Rect r = scaled(node.rect, factor);
        if (r.isEmpty() || node.src.isEmpty()) {
            return;
        }
        const QString path = resolveAsset(node.src);
        if (path.isEmpty()) {
            return;
        }
        const QImage image(path);
        if (image.isNull()) {
            return;
        }
        painter.save();
        const QString fit = style.value(QStringLiteral("object-fit"));
        if (fit == QLatin1String("contain") || fit == QLatin1String("cover")) {
            painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
            const QSizeF target(r.w, r.h);
            const QSize scaledSize = image.size().scaled(target.toSize(), Qt::KeepAspectRatio);
            const QRectF dst(r.x + (r.w - scaledSize.width()) / 2.0,
                             r.y + (r.h - scaledSize.height()) / 2.0,
                             scaledSize.width(),
                             scaledSize.height());
            painter.drawImage(dst, image);
        } else {
            painter.drawImage(QRectF(r.x, r.y, r.w, r.h), image);
        }
        painter.restore();
    }

    void drawSvg(QPainter &painter, const Node &node, const StyleMap &style, double factor)
    {
        const Rect r = scaled(node.rect, factor);
        if (r.isEmpty() || node.src.isEmpty()) {
            return;
        }
        const QString path = resolveAsset(node.src);
        if (path.isEmpty()) {
            return;
        }
        QSvgRenderer renderer(path);
        if (!renderer.isValid()) {
            return;
        }
        painter.save();
        renderer.render(&painter, QRectF(r.x, r.y, r.w, r.h));
        painter.restore();
    }

    /// Audio markers are zero-sized in the IR (they are play buttons in the
    /// browser); they get a small glyph so the face is not silently empty.
    void drawAudio(QPainter &painter, const Node &node, const StyleMap &style, double factor)
    {
        Rect r = scaled(node.rect, factor);
        const double side = 26.0 * factor;
        if (r.w <= 0 || r.h <= 0) {
            r = Rect{r.x, r.y, side, side};
        }
        bool ok = false;
        QColor color = parseColor(style.value(QStringLiteral("color")), &ok);
        if (!ok) {
            color = QColor(90, 90, 90);
        }
        painter.save();
        painter.setPen(QPen(color, 1.5 * factor));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(QRectF(r.x, r.y, r.w, r.h));
        QPainterPath triangle;
        triangle.moveTo(r.x + r.w * 0.38, r.y + r.h * 0.28);
        triangle.lineTo(r.x + r.w * 0.72, r.y + r.h * 0.5);
        triangle.lineTo(r.x + r.w * 0.38, r.y + r.h * 0.72);
        triangle.closeSubpath();
        painter.setBrush(color);
        painter.drawPath(triangle);
        painter.restore();
    }

    void drawInput(QPainter &painter, const Node &node, const StyleMap &style, double factor)
    {
        const Rect r = scaled(node.rect, factor);
        if (r.isEmpty()) {
            return;
        }
        bool ok = false;
        QColor color = parseColor(style.value(QStringLiteral("color")), &ok);
        if (!ok) {
            color = QColor(40, 40, 40);
        }
        painter.save();
        painter.setPen(QPen(color, 1.0 * factor));
        painter.setBrush(Qt::NoBrush);
        painter.drawRect(QRectF(r.x, r.y, r.w, r.h));
        painter.restore();
    }

    /// Finds the deepest node with actions under a card-space point.
    static const Node *findActionable(const Node &node, double px, double py)
    {
        for (const Node &child : node.children) {
            if (const Node *hit = findActionable(child, px, py)) {
                return hit;
            }
        }
        if (node.actions.isEmpty()) {
            return nullptr;
        }
        if (!node.rect.isEmpty() && !node.rect.contains(px, py)) {
            return nullptr;
        }
        return &node;
    }
};

IrCardWidget::IrCardWidget(QWidget *parent)
    : QWidget(parent)
    , d(new Private)
{
    setAutoFillBackground(false);
    setMouseTracking(false);
    m_side = QStringLiteral("question");
    m_theme = QStringLiteral("light");
}

IrCardWidget::~IrCardWidget() = default;

bool IrCardWidget::loadIr(const QString &path, QString *error)
{
    if (!d->doc.load(path, error)) {
        return false;
    }
    m_usedVariant = d->refresh(m_side, m_theme);
    update();
    return true;
}

bool IrCardWidget::loadIrFromData(const QByteArray &data, QString *error)
{
    if (!d->doc.loadFromData(data, error)) {
        return false;
    }
    m_usedVariant = d->refresh(m_side, m_theme);
    update();
    return true;
}

void IrCardWidget::setMediaDirectory(const QString &dir)
{
    d->mediaDir = dir;
    // The card's own fonts live next to the media; without them every CJK
    // glyph renders as a tofu box.
    d->registerFonts(dir);
    update();
}

void IrCardWidget::setAssetsDirectory(const QString &dir)
{
    d->assetsDir = dir;
    update();
}

void IrCardWidget::setSide(const QString &side)
{
    if (side == m_side) {
        return;
    }
    m_side = side;
    m_usedVariant = d->refresh(m_side, m_theme);
    update();
}

void IrCardWidget::setTheme(const QString &theme)
{
    if (theme == m_theme) {
        return;
    }
    m_theme = theme;
    m_usedVariant = d->refresh(m_side, m_theme);
    update();
}

QSize IrCardWidget::cardSize() const
{
    if (!d->frame) {
        return {};
    }
    return QSize(static_cast<int>(d->frame->width), static_cast<int>(d->frame->height));
}

int IrCardWidget::nodeCount() const
{
    return d->frame ? d->frame->nodeCount : 0;
}

QImage IrCardWidget::renderToImage(const QSize &size, QColor *background) const
{
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    image.fill(background ? *background : d->pageBackground);
    if (!d->frame || size.isEmpty()) {
        return image;
    }
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);
    d->scale = size.width() / (d->frame->width > 0 ? d->frame->width : 1.0);
    d->drawNode(painter, d->frame->root, d->frame->page, d->scale);
    painter.end();
    return image;
}

void IrCardWidget::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);
    painter.fillRect(rect(), d->pageBackground);
    if (!d->frame) {
        return;
    }
    d->scale = width() / (d->frame->width > 0 ? d->frame->width : 1.0);
    // The page style inherits into the tree: font family, size and colour
    // come from html/body when the element does not override them.
    d->drawNode(painter, d->frame->root, d->frame->page, d->scale);
}

void IrCardWidget::mousePressEvent(QMouseEvent *event)
{
    if (!d->frame) {
        QWidget::mousePressEvent(event);
        return;
    }
    const double factor = width() / (d->frame->width > 0 ? d->frame->width : 1.0);
    const double px = event->position().x() / factor;
    const double py = event->position().y() / factor;

    const Node *hit = Private::findActionable(d->frame->root, px, py);
    if (!hit) {
        QWidget::mousePressEvent(event);
        return;
    }
    for (const Action &action : hit->actions) {
        if (action.kind == QLatin1String("play-audio")) {
            emit playAudioRequested(action.src);
        } else if (action.kind == QLatin1String("reveal-cloze")) {
            emit revealClozeRequested(hit->id);
        } else if (action.kind == QLatin1String("toggle")) {
            emit toggleRequested(hit->id);
        } else if (action.kind == QLatin1String("show-panel")) {
            emit showPanelRequested(action.target, hit->id);
        } else if (action.kind == QLatin1String("open-link")) {
            emit openLinkRequested(action.target);
        } else if (action.kind == QLatin1String("host-command")) {
            emit hostCommandRequested(action.command);
        }
    }
    event->accept();
}
