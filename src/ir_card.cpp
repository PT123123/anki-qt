#include "ir_card.h"

#include <QColor>
#include <QFile>
#include <QFont>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>

#include <cmath>

namespace anki::ir {
namespace {

NodeType nodeTypeFromName(const QString &name)
{
    if (name == QLatin1String("text")) return NodeType::Text;
    if (name == QLatin1String("image")) return NodeType::Image;
    if (name == QLatin1String("svg")) return NodeType::Svg;
    if (name == QLatin1String("audio")) return NodeType::Audio;
    if (name == QLatin1String("ruby")) return NodeType::Ruby;
    if (name == QLatin1String("cloze")) return NodeType::Cloze;
    if (name == QLatin1String("input")) return NodeType::Input;
    if (name == QLatin1String("break")) return NodeType::Break;
    return NodeType::Box;
}

Rect rectFromJson(const QJsonValue &value)
{
    Rect r;
    const QJsonObject o = value.toObject();
    r.x = o.value(QStringLiteral("x")).toDouble();
    r.y = o.value(QStringLiteral("y")).toDouble();
    r.w = o.value(QStringLiteral("w")).toDouble();
    r.h = o.value(QStringLiteral("h")).toDouble();
    return r;
}

QHash<QString, QString> stringMapFromJson(const QJsonValue &value)
{
    QHash<QString, QString> out;
    const QJsonObject o = value.toObject();
    for (auto it = o.begin(); it != o.end(); ++it) {
        out.insert(it.key(), it.value().toString());
    }
    return out;
}

Action actionFromJson(const QJsonObject &o)
{
    Action a;
    a.on = o.value(QStringLiteral("on")).toString();
    a.kind = o.value(QStringLiteral("kind")).toString();
    a.trigger = o.value(QStringLiteral("trigger")).toString();
    a.src = o.value(QStringLiteral("src")).toString();
    a.target = o.value(QStringLiteral("target")).toString();
    a.command = o.value(QStringLiteral("command")).toString();
    return a;
}

QVector<Action> actionsFromJson(const QJsonValue &value)
{
    QVector<Action> out;
    const QJsonArray arr = value.toArray();
    out.reserve(arr.size());
    for (const QJsonValue &v : arr) {
        out.append(actionFromJson(v.toObject()));
    }
    return out;
}

Node nodeFromJson(const QJsonObject &o, int *nextId)
{
    Node n;
    n.id = o.value(QStringLiteral("id")).toInt((*nextId)++);
    n.typeName = o.value(QStringLiteral("type")).toString();
    n.type = nodeTypeFromName(n.typeName);
    n.tag = o.value(QStringLiteral("tag")).toString();
    n.attrs = stringMapFromJson(o.value(QStringLiteral("attrs")));
    n.style = stringMapFromJson(o.value(QStringLiteral("style")));
    n.rect = rectFromJson(o.value(QStringLiteral("rect")));
    n.text = o.value(QStringLiteral("text")).toString();
    n.src = o.value(QStringLiteral("src")).toString();
    n.actions = actionsFromJson(o.value(QStringLiteral("actions")));

    const QJsonArray runs = o.value(QStringLiteral("runs")).toArray();
    n.runs.reserve(runs.size());
    for (const QJsonValue &v : runs) {
        const QJsonObject ro = v.toObject();
        TextRun r;
        r.text = ro.value(QStringLiteral("text")).toString();
        r.rect = rectFromJson(ro.value(QStringLiteral("rect")));
        n.runs.append(r);
    }

    const QJsonArray children = o.value(QStringLiteral("children")).toArray();
    n.children.reserve(children.size());
    for (const QJsonValue &v : children) {
        n.children.append(nodeFromJson(v.toObject(), nextId));
    }
    return n;
}

} // namespace

bool Document::parseVariant(const QString &variant, QString *theme, int *width, double *scale)
{
    const int at = variant.indexOf(QLatin1Char('@'));
    if (at <= 0) {
        return false;
    }
    const QString name = variant.left(at);
    const QString rest = variant.mid(at + 1);
    const int x = rest.indexOf(QLatin1Char('x'));
    if (x <= 0) {
        return false;
    }
    bool okWidth = false;
    bool okScale = false;
    const int w = rest.left(x).toInt(&okWidth);
    const double s = rest.mid(x + 1).toDouble(&okScale);
    if (!okWidth || !okScale || w <= 0 || s <= 0.0) {
        return false;
    }
    if (theme) {
        *theme = name;
    }
    if (width) {
        *width = w;
    }
    if (scale) {
        *scale = s;
    }
    return true;
}

bool Document::load(const QString &path, QString *error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) {
            *error = QStringLiteral("cannot open %1: %2").arg(path, f.errorString());
        }
        return false;
    }
    return loadFromData(f.readAll(), error);
}

bool Document::loadFromData(const QByteArray &data, QString *error)
{
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        if (error) {
            *error = QStringLiteral("invalid IR JSON at %1: %2")
                         .arg(parseError.offset)
                         .arg(parseError.errorString());
        }
        return false;
    }
    if (!doc.isObject()) {
        if (error) {
            *error = QStringLiteral("IR root is not an object");
        }
        return false;
    }

    const QJsonObject root = doc.object();
    irVersion = root.value(QStringLiteral("ir_version")).toString();
    notetype = root.value(QStringLiteral("notetype")).toString();
    layoutMode = root.value(QStringLiteral("layout_mode")).toString();
    cardId = static_cast<qint64>(root.value(QStringLiteral("card_id")).toDouble());
    behaviors = actionsFromJson(root.value(QStringLiteral("behaviors")));

    for (const QJsonValue &v : root.value(QStringLiteral("variants")).toArray()) {
        variants.append(v.toString());
    }
    for (const QJsonValue &v : root.value(QStringLiteral("warnings")).toArray()) {
        warnings.append(v.toString());
    }
    for (const QJsonValue &v : root.value(QStringLiteral("unsupported")).toArray()) {
        unsupported.append(v.toString());
    }

    const QJsonArray assetArray = root.value(QStringLiteral("assets")).toArray();
    for (const QJsonValue &v : assetArray) {
        const QJsonObject ao = v.toObject();
        Asset a;
        a.name = ao.value(QStringLiteral("name")).toString();
        a.kind = ao.value(QStringLiteral("kind")).toString();
        a.sha256 = ao.value(QStringLiteral("sha256")).toString();
        a.bytes = static_cast<qint64>(ao.value(QStringLiteral("bytes")).toDouble());
        assets.append(a);
    }

    const QJsonObject sidesObj = root.value(QStringLiteral("sides")).toObject();
    for (auto it = sidesObj.begin(); it != sidesObj.end(); ++it) {
        const QJsonObject variantsObj = it.value().toObject();
        for (auto vit = variantsObj.begin(); vit != variantsObj.end(); ++vit) {
            const QJsonObject fo = vit.value().toObject();
            Frame frame;
            int nextId = 0;
            frame.root = nodeFromJson(fo.value(QStringLiteral("root")).toObject(), &nextId);
            frame.page = stringMapFromJson(fo.value(QStringLiteral("page")));
            frame.width = fo.value(QStringLiteral("width")).toDouble();
            frame.height = fo.value(QStringLiteral("height")).toDouble();
            frame.nodeCount = fo.value(QStringLiteral("node_count")).toInt();
            frame.textRunCount = fo.value(QStringLiteral("text_run_count")).toInt();
            frame.hoverRuleCount = fo.value(QStringLiteral("hover_rule_count")).toInt();
            frame.hoverTriggerCount = fo.value(QStringLiteral("hover_trigger_count")).toInt();
            sides[it.key()].insert(vit.key(), frame);
        }
    }

    if (sides.isEmpty()) {
        if (error) {
            *error = QStringLiteral("IR has no sides");
        }
        return false;
    }
    return true;
}

const Frame *Document::frame(const QString &side, const QString &variant) const
{
    const auto sideIt = sides.constFind(side);
    if (sideIt == sides.constEnd()) {
        return nullptr;
    }
    const auto variantIt = sideIt->constFind(variant);
    if (variantIt == sideIt->constEnd()) {
        return nullptr;
    }
    return &variantIt.value();
}

const Frame *Document::selectFrame(const QString &side, const QString &theme, int width, double scale,
                                   QString *usedVariant) const
{
    const auto sideIt = sides.constFind(side);
    if (sideIt == sides.constEnd() || sideIt->isEmpty()) {
        return nullptr;
    }

    // Exact match first: same theme, same width, same scale.
    for (auto it = sideIt->constBegin(); it != sideIt->constEnd(); ++it) {
        QString vTheme;
        int vWidth = 0;
        double vScale = 0;
        if (!parseVariant(it.key(), &vTheme, &vWidth, &vScale)) {
            continue;
        }
        if (vTheme == theme && vWidth == width && qFuzzyCompare(vScale, scale)) {
            if (usedVariant) {
                *usedVariant = it.key();
            }
            return &it.value();
        }
    }

    // Then: same theme, nearest width (scale ignored beyond a tiebreak).
    const Frame *best = nullptr;
    QString bestKey;
    int bestDistance = 0;
    for (auto it = sideIt->constBegin(); it != sideIt->constEnd(); ++it) {
        QString vTheme;
        int vWidth = 0;
        double vScale = 0;
        if (!parseVariant(it.key(), &vTheme, &vWidth, &vScale)) {
            continue;
        }
        if (vTheme != theme) {
            continue;
        }
        const int distance = std::abs(vWidth - width);
        if (!best || distance < bestDistance) {
            best = &it.value();
            bestKey = it.key();
            bestDistance = distance;
        }
    }
    if (best) {
        if (usedVariant) {
            *usedVariant = bestKey;
        }
        return best;
    }

    // Fall back to any variant of this side.
    auto it = sideIt->constBegin();
    if (usedVariant) {
        *usedVariant = it.key();
    }
    return &it.value();
}

QVector<Node> Document::flatten(const Frame &frame)
{
    QVector<Node> out;
    std::function<void(const Node &)> walk = [&](const Node &n) {
        out.append(n);
        for (const Node &c : n.children) {
            walk(c);
        }
    };
    walk(frame.root);
    return out;
}

StyleMap mergeStyle(const StyleMap &parent, const StyleMap &child)
{
    StyleMap out = parent;
    for (auto it = child.constBegin(); it != child.constEnd(); ++it) {
        out.insert(it.key(), it.value());
    }
    return out;
}

QColor parseColor(const QString &value, bool *ok)
{
    if (ok) {
        *ok = false;
    }
    const QString v = value.trimmed();
    if (v.isEmpty()) {
        return QColor();
    }
    if (v.startsWith(QLatin1String("rgba"), Qt::CaseInsensitive)
        || v.startsWith(QLatin1String("rgb"), Qt::CaseInsensitive)) {
        const int open = v.indexOf(QLatin1Char('('));
        const int close = v.lastIndexOf(QLatin1Char(')'));
        if (open < 0 || close <= open) {
            return QColor();
        }
        const QStringList parts =
            v.mid(open + 1, close - open - 1).split(QLatin1Char(','), Qt::SkipEmptyParts);
        if (parts.size() < 3) {
            return QColor();
        }
        bool okR = false;
        bool okG = false;
        bool okB = false;
        const int r = parts[0].trimmed().toInt(&okR);
        const int g = parts[1].trimmed().toInt(&okG);
        const int b = parts[2].trimmed().toInt(&okB);
        if (!okR || !okG || !okB) {
            return QColor();
        }
        int a = 255;
        if (parts.size() >= 4) {
            bool okA = false;
            const double alpha = parts[3].trimmed().toDouble(&okA);
            if (okA) {
                // CSS rounds the alpha to the nearest 0-255 step; truncating
                // would make `rgba(0, 0, 0, 0.5)` one step too transparent.
                a = qRound(qBound(0.0, alpha * 255.0, 255.0));
            }
        }
        if (ok) {
            *ok = true;
        }
        return QColor(r, g, b, a);
    }
    QColor c(v);
    if (c.isValid() && ok) {
        *ok = true;
    }
    return c;
}

double parseLength(const QString &value, double fontSizePx)
{
    const QString v = value.trimmed();
    if (v.isEmpty()) {
        return 0.0;
    }
    if (v.endsWith(QLatin1String("px"), Qt::CaseInsensitive)) {
        return v.left(v.size() - 2).trimmed().toDouble();
    }
    if (v.endsWith(QLatin1String("em"), Qt::CaseInsensitive)) {
        const double em = v.left(v.size() - 2).trimmed().toDouble();
        return em * (fontSizePx > 0 ? fontSizePx : 16.0);
    }
    if (v.endsWith(QLatin1String("rem"), Qt::CaseInsensitive)) {
        const double rem = v.left(v.size() - 3).trimmed().toDouble();
        return rem * 16.0;
    }
    if (v.endsWith(QLatin1String("pt"), Qt::CaseInsensitive)) {
        const double pt = v.left(v.size() - 2).trimmed().toDouble();
        return pt * 96.0 / 72.0;
    }
    bool ok = false;
    const double bare = v.toDouble(&ok);
    return ok ? bare : 0.0;
}

QFont fontFromStyle(const StyleMap &style)
{
    QFont font;
    const QString families = style.value(QStringLiteral("font-family"));
    if (!families.isEmpty()) {
        // CSS font stacks are quoted, comma separated. Qt wants a plain list.
        QStringList wanted;
        const QStringList parts = families.split(QLatin1Char(','), Qt::SkipEmptyParts);
        for (const QString &raw : parts) {
            QString name = raw.trimmed();
            if (name.startsWith(QLatin1Char('"')) && name.endsWith(QLatin1Char('"')) && name.size() >= 2) {
                name = name.mid(1, name.size() - 2);
            } else if (name.startsWith(QLatin1Char('\'')) && name.endsWith(QLatin1Char('\''))
                       && name.size() >= 2) {
                name = name.mid(1, name.size() - 2);
            }
            if (!name.isEmpty()) {
                wanted.append(name);
            }
        }
        // The IR is compiled on the machine that owns the media folder; the
        // custom fonts may not be installed here. Keep the CSS stack order
        // and append the generic families plus an emoji-capable fallback:
        // Chromium resolves missing glyphs per character, so a card that
        // shows an emoji next to CJK text renders both. Qt walks the family
        // list per character too, but only the families it is handed, so the
        // fallback has to be spelled out.
        //
        // The tail is appended unconditionally: Qt silently ignores families
        // it cannot resolve, and filtering by the local font database would
        // drop the emoji fallback exactly when the font database is empty
        // (the offscreen platform plugin ships no system fonts at all).
        QStringList resolved;
        for (const QString &name : wanted) {
            if (!resolved.contains(name, Qt::CaseInsensitive)) {
                resolved.append(name);
            }
        }
        for (const QString &generic : {QStringLiteral("Segoe UI Emoji"),
                                        QStringLiteral("Segoe UI Symbol"),
                                        QStringLiteral("Microsoft YaHei"),
                                        QStringLiteral("Arial"),
                                        QStringLiteral("sans-serif")}) {
            if (!resolved.contains(generic, Qt::CaseInsensitive)) {
                resolved.append(generic);
            }
        }
        if (!resolved.isEmpty()) {
            font.setFamilies(resolved);
        }
    }

    const double size = parseLength(style.value(QStringLiteral("font-size")), 0.0);
    if (size > 0) {
        font.setPixelSize(static_cast<int>(std::lround(size)));
    }

    const QString weight = style.value(QStringLiteral("font-weight"));
    if (!weight.isEmpty()) {
        const int w = weight.toInt();
        if (w >= 600) {
            font.setWeight(QFont::Bold);
        } else if (w > 0) {
            font.setWeight(QFont::Normal);
        }
    }
    if (style.value(QStringLiteral("font-style")) == QLatin1String("italic")) {
        font.setItalic(true);
    }
    return font;
}

} // namespace anki::ir
