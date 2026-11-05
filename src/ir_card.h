#pragma once

#include <QFont>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

// Read-only model of a compiled Card IR (see docs/anki-qt/CARD-IR.md).
//
// The IR is the single source of truth for a card face: the template JS has
// already run and the CSS has already been resolved into concrete values at
// compile time. Nothing here parses HTML, CSS or JavaScript.
//
// Contract (docs/anki-qt/CARD-IR.md, "IR v0.1"):
//   sides[side][variant].root  -> node tree
//   node.rect                  -> card-local CSS pixels
//   node.style                 -> resolved computed style of an ELEMENT
//   text nodes                 -> no style of their own; they inherit from
//                                 the nearest element ancestor
//   node.runs                  -> one entry per rendered line, each with
//                                 its own rect, so line breaking is frozen
namespace anki::ir {

/// Resolved style, i.e. the element's own style merged over its ancestors'.
using StyleMap = QHash<QString, QString>;

/// Rect in card-local CSS pixels.
struct Rect
{
    double x = 0;
    double y = 0;
    double w = 0;
    double h = 0;

    bool isEmpty() const { return w <= 0.0 || h <= 0.0; }
    bool contains(double px, double py) const
    {
        return px >= x && px < x + w && py >= y && py < y + h;
    }
};

/// A behavior primitive attached to a node. The renderer never implements the
/// behavior itself: it reports the request, the host decides what to do.
struct Action
{
    QString on;       ///< click | load | reveal | input
    QString kind;     ///< play-audio | reveal-cloze | toggle | show-panel | open-link | host-command | check-answer
    QString trigger;  ///< click | tap | auto | input
    QString src;      ///< media file name, for play-audio
    QString target;   ///< node id or hover group, depending on kind
    QString command;  ///< host command name, for host-command
};

/// One laid-out line of a text node.
struct TextRun
{
    QString text;
    Rect rect;
};

/// Node types in the IR.
enum class NodeType {
    Box,
    Text,
    Image,
    Svg,
    Audio,
    Ruby,
    Cloze,
    Input,
    Break,
};

struct Node
{
    int id = 0;
    NodeType type = NodeType::Box;
    QString typeName;
    QString tag;
    QHash<QString, QString> attrs;
    QHash<QString, QString> style;
    Rect rect;
    QString text;
    QVector<TextRun> runs;
    QString src;
    QVector<Action> actions;
    QVector<Node> children;
};

struct Frame
{
    Node root;
    /// Style of the page frame (html/body): background, colour, font. The
    /// card tree starts at #qa, so the grey card frame Anki draws around a
    /// card would be lost without this.
    StyleMap page;
    double width = 0;
    double height = 0;
    int nodeCount = 0;
    int textRunCount = 0;
    int hoverRuleCount = 0;
    int hoverTriggerCount = 0;
};

struct Asset
{
    QString name;
    QString kind;
    QString sha256;
    qint64 bytes = 0;
};

/// Parsed Card IR document.
class Document
{
public:
    /// Reads and parses an IR file. Returns false and fills `error` on failure.
    bool load(const QString &path, QString *error);
    bool loadFromData(const QByteArray &data, QString *error);

    QString irVersion;
    QString notetype;
    QString layoutMode;
    qint64 cardId = 0;
    QVector<Asset> assets;
    QVector<Action> behaviors;
    QStringList variants;                          ///< "light@800x1", ...
    QHash<QString, QHash<QString, Frame>> sides;   ///< side -> variant -> frame
    QStringList warnings;
    QStringList unsupported;

    /// Exact variant lookup.
    const Frame *frame(const QString &side, const QString &variant) const;

    /// Picks the closest available variant for the requested theme/width/scale.
    /// Theme wins over width; the caller learns which variant was used.
    const Frame *selectFrame(const QString &side, const QString &theme, int width, double scale,
                             QString *usedVariant = nullptr) const;

    /// Depth-first list of every node of one frame (the root included).
    static QVector<Node> flatten(const Frame &frame);

    /// Splits "light@800x1" into its parts. Returns false when malformed.
    static bool parseVariant(const QString &variant, QString *theme, int *width, double *scale);
};

/// Merges `child` over `parent`; keys present in the child win.
StyleMap mergeStyle(const StyleMap &parent, const StyleMap &child);

/// Parses "rgb(31, 41, 55)" / "rgba(0, 0, 0, 0.5)" / "#rrggbb" into a QColor.
QColor parseColor(const QString &value, bool *ok = nullptr);

/// Parses a CSS length ("22px", "1.5em" -> pixels using `fontSizePx`) into pixels.
double parseLength(const QString &value, double fontSizePx = 0.0);

/// Builds a QFont from the resolved style (family fallback list, px size, weight).
QFont fontFromStyle(const StyleMap &style);

} // namespace anki::ir
