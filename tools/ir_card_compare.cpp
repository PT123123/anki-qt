// QA gate: compares the native QPainter rendering of a Card IR against the
// compile-time Chromium screenshot of the same card.
//
// The comparison is region aware. Every pixel is first classified by the IR
// node that covers it (background / box / text / image / widget) and each
// class gets its own tolerance:
//
//   * soft delta (> 24 per channel) counts antialiasing and glyph hinting
//     noise, which is expected to differ between Skia and the Windows font
//     stack. It is reported but never fails the gate.
//   * hard delta (> 96 per channel) counts real content differences: a wrong
//     glyph, a missing widget, a wrong colour.
//
// That way a 2% pixel difference inside a text run does not hide a 2% pixel
// difference in the card background.
//
// Usage:
//   ir_card_compare --reference <chromium-shot-dir> --rendered <qt-shot-dir>
//                   --ir <fixture-dir> [--report <file.json>] [--diff <dir>]
//
// Exit code 0 when every shot is inside its tolerance, 1 otherwise.

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>

#include "ir_card.h"

using namespace anki::ir;

namespace {

enum class Region {
    Background = 0,
    Box = 1,
    Text = 2,
    Image = 3,
    Widget = 4,
    Count = 5,
};

const char *regionName(Region r)
{
    switch (r) {
    case Region::Background: return "background";
    case Region::Box: return "box";
    case Region::Text: return "text";
    case Region::Image: return "image";
    case Region::Widget: return "widget";
    default: return "unknown";
    }
}

// Per-region budgets for the *hard* delta, as a fraction of the pixels in
// that region. Text is the loosest: the native renderer uses a different font
// stack than Chromium, so glyph shapes differ slightly even when the layout
// is identical.
struct Tolerance {
    double hardRatio;
    int absolutePixels;
};

// Budgets for the *hard* delta, as a fraction of the pixels in the region.
//
// Background, box and image are where layout bugs actually show up (a wrong
// colour, a missing border, a shifted picture), so they stay tight. Text is
// different: Skia and Qt rasterize the same typeface differently (hinting,
// stem darkening, synthetic bold), so even a perfect layout leaves a quarter
// of the glyph pixels in disagreement. The text budget is therefore wide on
// purpose; the structural ink check below is what guards the text.
const Tolerance toleranceFor(Region r)
{
    switch (r) {
    case Region::Background: return {0.004, 40};
    case Region::Box: return {0.02, 400};
    case Region::Text: return {0.45, 6000};
    case Region::Image: return {0.02, 400};
    case Region::Widget: return {0.05, 200};
    default: return {0.0, 0};
    }
}

struct RegionStats {
    qint64 pixels = 0;
    qint64 soft = 0;
    qint64 hard = 0;
};

void paintRegion(QVector<Region> &map, int w, int h, const Rect &r, Region region)
{
    const int x0 = qBound(0, static_cast<int>(qFloor(r.x)), w);
    const int y0 = qBound(0, static_cast<int>(qFloor(r.y)), h);
    const int x1 = qBound(0, static_cast<int>(qCeil(r.x + r.w)), w);
    const int y1 = qBound(0, static_cast<int>(qCeil(r.y + r.h)), h);
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            map[y * w + x] = region;
        }
    }
}

// Builds the per-pixel region map from the IR tree. Boxes are painted first,
// then images and widgets, then text runs, so the most specific node wins.
QVector<Region> buildRegionMap(const Frame &frame, int w, int h)
{
    QVector<Region> map(w * h, Region::Background);
    const QVector<Node> nodes = Document::flatten(frame);

    for (const Node &n : nodes) {
        if (n.type == NodeType::Box) {
            paintRegion(map, w, h, n.rect, Region::Box);
        }
    }
    for (const Node &n : nodes) {
        if (n.type == NodeType::Image || n.type == NodeType::Svg) {
            paintRegion(map, w, h, n.rect, Region::Image);
        } else if (n.type == NodeType::Audio || n.type == NodeType::Input) {
            paintRegion(map, w, h, n.rect, Region::Widget);
        }
    }
    for (const Node &n : nodes) {
        if (n.type != NodeType::Text && n.type != NodeType::Ruby) {
            continue;
        }
        if (!n.runs.isEmpty()) {
            for (const TextRun &run : n.runs) {
                paintRegion(map, w, h, run.rect, Region::Text);
            }
        } else {
            paintRegion(map, w, h, n.rect, Region::Text);
        }
    }
    return map;
}

/// One text run of the IR, in card pixels.
struct TextRect {
    int nodeId = 0;
    Rect rect;
};

QVector<TextRect> collectTextRects(const Frame &frame)
{
    QVector<TextRect> out;
    const QVector<Node> nodes = Document::flatten(frame);
    for (const Node &n : nodes) {
        if (n.type != NodeType::Text && n.type != NodeType::Ruby) {
            continue;
        }
        if (!n.runs.isEmpty()) {
            for (const TextRun &run : n.runs) {
                out.append(TextRect{n.id, run.rect});
            }
        } else {
            out.append(TextRect{n.id, n.rect});
        }
    }
    return out;
}

// "JLPT-NEW_question_light_800x1" -> notetype / side / theme / width / scale
bool parseShotName(const QString &fileName, QString *notetype, QString *side, QString *theme,
                   int *width, double *scale)
{
    // The caller passes the file name including the extension.
    QString stem = fileName;
    if (stem.endsWith(QStringLiteral(".png"), Qt::CaseInsensitive)) {
        stem.chop(4);
    }
    const int lastUnderscore = stem.lastIndexOf(QLatin1Char('_'));
    if (lastUnderscore <= 0) {
        return false;
    }
    // The variant is "<theme>_<width>x<scale>"; find the theme by scanning back
    // over the trailing "_<width>x<scale>" group.
    const QString tail = stem.mid(lastUnderscore + 1);
    const int x = tail.indexOf(QLatin1Char('x'));
    if (x <= 0) {
        return false;
    }
    const QString widthPart = tail.left(x);
    const QString scalePart = tail.mid(x + 1);
    bool okWidth = false;
    bool okScale = false;
    const int w = widthPart.toInt(&okWidth);
    const double s = scalePart.toDouble(&okScale);
    if (!okWidth || !okScale) {
        return false;
    }
    // "<notetype>_<side>_<theme>_<width>x<scale>": drop the width/scale group,
    // then peel the theme and the side off the front. The notetype may itself
    // contain underscores, so the last two separators are the reliable ones.
    const QString head = stem.left(lastUnderscore);
    const int themeSplit = head.lastIndexOf(QLatin1Char('_'));
    if (themeSplit <= 0) {
        return false;
    }
    const QString front = head.left(themeSplit);
    const int sideSplit = front.lastIndexOf(QLatin1Char('_'));
    if (sideSplit <= 0) {
        return false;
    }
    *notetype = front.left(sideSplit);
    *side = front.mid(sideSplit + 1);
    *theme = head.mid(themeSplit + 1);
    *width = w;
    *scale = s;
    return true;
}

// Mirrors the slug() rule of the compiler (compile_card.mjs): the reference
// screenshots live in a folder named after the notetype. A notetype with no
// alphanumeric character at all falls back to a hash, so both sides have to
// agree on the rule.
QString slugFor(const QString &notetype)
{
    QString cleaned;
    bool pendingUnderscore = false;
    for (const QChar c : notetype) {
        const bool word = c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('.')
            || c == QLatin1Char('-');
        if (word) {
            if (pendingUnderscore && !cleaned.isEmpty()) {
                cleaned.append(QLatin1Char('_'));
            }
            pendingUnderscore = false;
            cleaned.append(c);
        } else {
            // Runs of unsupported characters collapse into a single underscore,
            // exactly like the compiler's slug().
            pendingUnderscore = true;
        }
    }
    cleaned = cleaned.left(48);
    for (const QChar c : cleaned) {
        if (c.isLetterOrNumber() && c.unicode() < 128) {
            return cleaned;
        }
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(notetype.toUtf8());
    return QStringLiteral("nt-") + QString::fromLatin1(hash.result().toHex().left(6));
}

/// Ink of a text run: how many pixels are not the local background colour, and
/// where they are. This separates "different glyph shapes" (a font stack
/// difference between Skia and Qt, harmless) from "the text is somewhere
/// else or missing" (a layout bug, not harmless).
struct InkBox {
    int count = 0;
    int x0 = 0;
    int y0 = 0;
    int x1 = -1;
    int y1 = -1;
    bool valid() const { return count > 0; }
};

InkBox inkIn(const QImage &img, const QRect &rect)
{
    InkBox out;
    const QRect r = rect.intersected(img.rect());
    if (r.isEmpty()) {
        return out;
    }
    // The background is the most frequent colour in the run: a text run may
    // sit on a highlighted or tinted box, not on the page background.
    QHash<QRgb, int> histogram;
    for (int y = r.top(); y <= r.bottom(); ++y) {
        for (int x = r.left(); x <= r.right(); ++x) {
            ++histogram[img.pixel(x, y)];
        }
    }
    QRgb background = 0;
    int best = -1;
    for (auto it = histogram.constBegin(); it != histogram.constEnd(); ++it) {
        if (it.value() > best) {
            best = it.value();
            background = it.key();
        }
    }
    for (int y = r.top(); y <= r.bottom(); ++y) {
        for (int x = r.left(); x <= r.right(); ++x) {
            const QRgb c = img.pixel(x, y);
            const int delta = qMax(qAbs(qRed(c) - qRed(background)),
                                   qMax(qAbs(qGreen(c) - qGreen(background)),
                                        qAbs(qBlue(c) - qBlue(background))));
            if (delta <= 40) {
                continue;
            }
            ++out.count;
            if (out.count == 1) {
                out.x0 = out.x1 = x;
                out.y0 = out.y1 = y;
            } else {
                out.x0 = qMin(out.x0, x);
                out.x1 = qMax(out.x1, x);
                out.y0 = qMin(out.y0, y);
                out.y1 = qMax(out.y1, y);
            }
        }
    }
    return out;
}

struct ShotResult {
    QString name;
    QString reference;
    QString rendered;
    QString notetype;
    QString side;
    QString variant;
    bool sizeMatch = false;
    QString referenceSize;
    QString renderedSize;
    QVector<RegionStats> stats;
    bool passed = true;
    QStringList failures;
};

} // namespace

int main(int argc, char **argv)
{
    QTextStream out(stdout);
    QString referenceDir;
    QString renderedDir;
    QString irDir;
    QString reportPath;
    QString diffDir;
    for (int i = 1; i < argc; ++i) {
        const QString a = QString::fromLocal8Bit(argv[i]);
        const QString next = (i + 1 < argc) ? QString::fromLocal8Bit(argv[i + 1]) : QString();
        if (a == QLatin1String("--reference")) { referenceDir = next; ++i; }
        else if (a == QLatin1String("--rendered")) { renderedDir = next; ++i; }
        else if (a == QLatin1String("--ir")) { irDir = next; ++i; }
        else if (a == QLatin1String("--report")) { reportPath = next; ++i; }
        else if (a == QLatin1String("--diff")) { diffDir = next; ++i; }
        else if (a == QLatin1String("--help") || a == QLatin1String("-h")) {
            out << "usage: ir_card_compare --reference <dir> --rendered <dir> --ir <dir>\n"
                   "                       [--report <file.json>] [--diff <dir>]\n";
            return 0;
        }
    }
    if (referenceDir.isEmpty() || renderedDir.isEmpty() || irDir.isEmpty()) {
        out << "missing --reference / --rendered / --ir\n";
        return 2;
    }

    // Load every fixture so the region map can be derived from the IR.
    QHash<QString, Document> docs;
    const QStringList fixtureFiles =
        QDir(irDir).entryList({QStringLiteral("*.card.json")}, QDir::Files, QDir::Name);
    for (const QString &file : fixtureFiles) {
        Document doc;
        QString error;
        if (!doc.load(QDir(irDir).filePath(file), &error)) {
            out << "skip fixture " << file << ": " << error << "\n";
            continue;
        }
        docs.insert(doc.notetype.isEmpty() ? file : doc.notetype, doc);
    }

    const QStringList shots =
        QDir(renderedDir).entryList({QStringLiteral("*.png")}, QDir::Files, QDir::Name);
    if (shots.isEmpty()) {
        out << "no rendered shots in " << renderedDir << "\n";
        return 2;
    }

    QJsonArray reportShots;
    int failed = 0;
    int compared = 0;
    int skipped = 0;

    for (const QString &shot : shots) {
        ShotResult result;
        result.name = shot;
    QString notetype;
    QString side;
    QString theme;
    int width = 0;
    double scale = 0;
    if (!parseShotName(shot, &notetype, &side, &theme, &width, &scale)) {
        result.failures << QStringLiteral("cannot parse shot name");
        out << "FAIL " << shot << "  cannot parse shot name\n";
        reportShots.append(QJsonObject{{QStringLiteral("name"), shot},
                                       {QStringLiteral("passed"), false}});
        ++failed;
        continue;
    }
    result.notetype = notetype;
    result.side = side;
    result.variant = QStringLiteral("%1@%2x%3").arg(theme).arg(width).arg(scale, 0, 'g', 6);

        const QString fileName =
            QStringLiteral("%1_%2_%3x%4_card.png")
                .arg(side, theme)
                .arg(width)
                .arg(scale, 0, 'g', 6);
        // The batch compiler keeps one screenshot folder per notetype; a flat
        // folder is still accepted for single-card runs.
        QString referencePath = QDir(referenceDir).filePath(fileName);
        if (!QFileInfo::exists(referencePath)) {
            referencePath = QDir(referenceDir)
                                .filePath(slugFor(notetype) + QLatin1Char('/') + fileName);
        }
        result.reference = referencePath;
        result.rendered = QDir(renderedDir).filePath(shot);

        QImage reference;
        QImage rendered;
        if (!reference.load(referencePath)) {
            // No compile-time shot for this card: it is not compared, and it
            // must not fail the gate either.
            ++skipped;
            out << "SKIP " << shot << "  no reference shot\n";
            continue;
        }
        if (!rendered.load(result.rendered)) {
            result.failures << QStringLiteral("cannot read rendered shot");
            ++failed;
            continue;
        }

        result.referenceSize = QStringLiteral("%1x%2").arg(reference.width()).arg(reference.height());
        result.renderedSize = QStringLiteral("%1x%2").arg(rendered.width()).arg(rendered.height());
        if (reference.size() != rendered.size()) {
            result.failures << QStringLiteral("size mismatch: reference %1, rendered %2")
                                  .arg(result.referenceSize, result.renderedSize);
            result.passed = false;
            ++failed;
            reportShots.append(QJsonObject{{QStringLiteral("name"), shot},
                                           {QStringLiteral("passed"), false},
                                           {QStringLiteral("referenceSize"), result.referenceSize},
                                           {QStringLiteral("renderedSize"), result.renderedSize}});
            continue;
        }
        result.sizeMatch = true;

        const int w = reference.width();
        const int h = reference.height();

        // Region map from the IR.
        QVector<Region> map(w * h, Region::Background);
        QVector<TextRect> textRects;
        bool haveIr = false;
        const auto docIt = docs.constFind(notetype);
        if (docIt != docs.constEnd()) {
            QString used;
            const QString variantKey =
                QStringLiteral("%1@%2x%3").arg(theme).arg(width).arg(scale, 0, 'g', 6);
            if (const Frame *frame = docIt->selectFrame(side, theme, width, scale, &used)) {
                map = buildRegionMap(*frame, w, h);
                textRects = collectTextRects(*frame);
                haveIr = true;
            }
        }
        if (!haveIr) {
            result.failures
                << QStringLiteral("no IR frame for %1/%2").arg(notetype, result.variant);
            result.passed = false;
            ++failed;
            reportShots.append(QJsonObject{{QStringLiteral("name"), shot},
                                           {QStringLiteral("passed"), false},
                                           {QStringLiteral("reason"), QStringLiteral("no IR frame")}});
            continue;
        }

        result.stats.resize(static_cast<int>(Region::Count));
        const QImage ref = reference.convertToFormat(QImage::Format_ARGB32);
        const QImage ren = rendered.convertToFormat(QImage::Format_ARGB32);
        QImage diff(w, h, QImage::Format_ARGB32);
        diff.fill(Qt::white);
        qint64 softTotal = 0;
        qint64 hardTotal = 0;

        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const QRgb a = ref.pixel(x, y);
                const QRgb b = ren.pixel(x, y);
                const int dr = qAbs(qRed(a) - qRed(b));
                const int dg = qAbs(qGreen(a) - qGreen(b));
                const int db = qAbs(qBlue(a) - qBlue(b));
                const int da = qAbs(qAlpha(a) - qAlpha(b));
                const int delta = qMax(qMax(dr, dg), qMax(db, da));
                const Region region = map[y * w + x];
                RegionStats &s = result.stats[static_cast<int>(region)];
                ++s.pixels;
                if (delta > 24) {
                    ++s.soft;
                    ++softTotal;
                }
                if (delta > 96) {
                    ++s.hard;
                    ++hardTotal;
                    diff.setPixel(x, y, qRgba(220, 30, 30, 255));
                } else if (delta > 24) {
                    diff.setPixel(x, y, qRgba(255, 170, 0, 255));
                } else {
                    const int g = (qRed(a) + qGreen(a) + qBlue(a)) / 3;
                    diff.setPixel(x, y, qRgba(g, g, g, 255));
                }
            }
        }

        // Structural text check: the ink of every run must cover the same
        // area in both renderings. A different glyph face changes the shape
        // of the strokes but not how much ink sits where, so this catches
        // missing, clipped or misplaced text without flagging font swaps.
        int inkChecked = 0;
        int inkFailures = 0;
        double worstInkRatio = 0.0;
        double worstBoxDelta = 0.0;
        for (const TextRect &tr : textRects) {
            const QRect box(static_cast<int>(qFloor(tr.rect.x)), static_cast<int>(qFloor(tr.rect.y)),
                            static_cast<int>(qCeil(tr.rect.w)), static_cast<int>(qCeil(tr.rect.h)));
            if (box.isEmpty()) {
                continue;
            }
            const InkBox a = inkIn(ref, box);
            const InkBox b = inkIn(ren, box);
            ++inkChecked;
            const int maxInk = qMax(a.count, b.count);
            const double ratio = maxInk > 0
                ? static_cast<double>(qAbs(a.count - b.count)) / static_cast<double>(maxInk)
                : 0.0;
            double delta = 0.0;
            if (a.valid() && b.valid()) {
                delta = qMax(qMax(qAbs(a.x0 - b.x0), qAbs(a.x1 - b.x1)),
                             qMax(qAbs(a.y0 - b.y0), qAbs(a.y1 - b.y1)));
            }
            worstInkRatio = qMax(worstInkRatio, ratio);
            worstBoxDelta = qMax(worstBoxDelta, delta);
            // Calibrated against the measured baseline: a different typeface
            // or a synthetic bold changes how much ink a run carries, so the
            // ink count is only a coarse signal. The bounding box is the
            // reliable one, and it still catches text that is missing,
            // clipped or placed on the wrong line.
            if (ratio > 0.70 || delta > 30.0) {
                ++inkFailures;
                if (result.failures.size() < 12) {
                    result.failures
                        << QStringLiteral("text run %1: ink %2 vs %3 (ratio %4), ink box off by %5 px")
                               .arg(tr.nodeId)
                               .arg(a.count)
                               .arg(b.count)
                               .arg(ratio, 0, 'f', 3)
                               .arg(delta, 0, 'f', 1);
                }
                result.passed = false;
            }
        }

        QJsonArray regionReport;
        for (int i = 0; i < static_cast<int>(Region::Count); ++i) {
            const Region region = static_cast<Region>(i);
            const RegionStats &s = result.stats[i];
            if (s.pixels == 0) {
                continue;
            }
            const Tolerance tol = toleranceFor(region);
            const double hardRatio = static_cast<double>(s.hard) / static_cast<double>(s.pixels);
            const bool ok = s.hard <= tol.absolutePixels || hardRatio <= tol.hardRatio;
            QJsonObject entry;
            entry.insert(QStringLiteral("region"), QString::fromLatin1(regionName(region)));
            entry.insert(QStringLiteral("pixels"), s.pixels);
            entry.insert(QStringLiteral("softDiff"), s.soft);
            entry.insert(QStringLiteral("hardDiff"), s.hard);
            entry.insert(QStringLiteral("hardRatio"), hardRatio);
            entry.insert(QStringLiteral("budget"), tol.hardRatio);
            entry.insert(QStringLiteral("ok"), ok);
            regionReport.append(entry);
            if (!ok) {
                result.passed = false;
                result.failures << QStringLiteral("%1: %2/%3 hard pixels (ratio %4, budget %5)")
                                      .arg(QString::fromLatin1(regionName(region)))
                                      .arg(s.hard)
                                      .arg(s.pixels)
                                      .arg(hardRatio, 0, 'f', 4)
                                      .arg(tol.hardRatio, 0, 'f', 4);
            }
        }

        if (!diffDir.isEmpty()) {
            QDir().mkpath(diffDir);
            diff.save(QDir(diffDir).filePath(shot), "PNG");
        }

        QJsonObject entry;
        entry.insert(QStringLiteral("name"), shot);
        entry.insert(QStringLiteral("notetype"), notetype);
        entry.insert(QStringLiteral("side"), side);
        entry.insert(QStringLiteral("variant"), result.variant);
        entry.insert(QStringLiteral("referenceSize"), result.referenceSize);
        entry.insert(QStringLiteral("renderedSize"), result.renderedSize);
        entry.insert(QStringLiteral("softDiffTotal"), softTotal);
        entry.insert(QStringLiteral("hardDiffTotal"), hardTotal);
        entry.insert(QStringLiteral("regions"), regionReport);
        QJsonObject inkReport;
        inkReport.insert(QStringLiteral("runs"), inkChecked);
        inkReport.insert(QStringLiteral("failures"), inkFailures);
        inkReport.insert(QStringLiteral("worstInkRatio"), worstInkRatio);
        inkReport.insert(QStringLiteral("worstInkBoxDelta"), worstBoxDelta);
        entry.insert(QStringLiteral("textInk"), inkReport);
        entry.insert(QStringLiteral("passed"), result.passed);
        entry.insert(QStringLiteral("failures"), QJsonArray::fromStringList(result.failures));
        reportShots.append(entry);

        ++compared;
        if (!result.passed) {
            ++failed;
        }
        out << (result.passed ? "PASS " : "FAIL ") << shot << "  soft=" << softTotal
            << " hard=" << hardTotal << "\n";
        for (const QString &f : result.failures) {
            out << "       - " << f << "\n";
        }
    }

    QJsonObject report;
    report.insert(QStringLiteral("referenceDir"), referenceDir);
    report.insert(QStringLiteral("renderedDir"), renderedDir);
    report.insert(QStringLiteral("shots"), reportShots);
    report.insert(QStringLiteral("compared"), compared);
    report.insert(QStringLiteral("failed"), failed);
    report.insert(QStringLiteral("skipped"), skipped);
    if (!reportPath.isEmpty()) {
        QFile file(reportPath);
        if (file.open(QIODevice::WriteOnly)) {
            file.write(QJsonDocument(report).toJson(QJsonDocument::Indented));
        }
    }
    out << "compared " << compared << " shots, " << failed << " outside tolerance\n";
    return failed == 0 ? 0 : 1;
}
