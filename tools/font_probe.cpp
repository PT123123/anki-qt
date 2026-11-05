#include <QDir>
#include <QGuiApplication>
#include <QFontDatabase>
#include <QImage>
#include <QPainter>
#include <QTextStream>

#include <QList>
#include <QStringList>

#include <cstdio>

namespace {

#define MARK(msg)                                                                            \
    do {                                                                                     \
        std::fprintf(stderr, "[fp] %s\n", msg);                                              \
        std::fflush(stderr);                                                                 \
    } while (0)

int inkPixels(const QImage &img)
{
    int ink = 0;
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            const QColor c = img.pixelColor(x, y);
            if (c.red() < 200) {
                ++ink;
            }
        }
    }
    return ink;
}

void probe(const QString &label, const QStringList &stack, const QString &text)
{
    QFont f;
    f.setFamilies(stack);
    f.setPixelSize(28);
    QFontMetricsF m(f);
    const double adv = m.horizontalAdvance(text);
    bool inFont = true;
    for (const QChar c : text) {
        if (c.isHighSurrogate()) {
            continue;
        }
        if (!m.inFont(c)) {
            inFont = false;
        }
    }

    QImage img(64, 64, QImage::Format_ARGB32);
    img.fill(Qt::white);
    QPainter p(&img);
    p.setFont(f);
    p.setPen(Qt::black);
    p.drawText(QPointF(4, 44), text);
    p.end();

    std::fprintf(stderr,
                 "[fp] %-10s adv=%.1f inFont=%s ink=%d families=%s\n",
                 qPrintable(label),
                 adv,
                 inFont ? "yes" : "no",
                 inkPixels(img),
                 qPrintable(stack.join(QLatin1Char(','))));
    std::fflush(stderr);
}

} // namespace

int main(int argc, char **argv)
{
    MARK("start");
    QGuiApplication app(argc, argv);
    MARK("app constructed");

    // Register the fonts of a media folder the way the renderer does, then
    // report the family names Qt exposes for them. The CSS @font-face alias
    // and the family name inside the font file are often different
    // ("Source Han Serif JP" vs "Source Han Serif JP Medium").
    if (argc > 1) {
        const QString mediaDir = QString::fromLocal8Bit(argv[1]);
        const QStringList files = QDir(mediaDir).entryList(
            {QStringLiteral("*.otf"), QStringLiteral("*.ttf"), QStringLiteral("*.ttc"),
             QStringLiteral("*.otc")},
            QDir::Files, QDir::Name);
        for (const QString &f : files) {
            const int id = QFontDatabase::addApplicationFont(QDir(mediaDir).filePath(f));
            if (id < 0) {
                std::fprintf(stderr, "[fp] addApplicationFont failed: %s\n", qPrintable(f));
                continue;
            }
            const QStringList fams = QFontDatabase::applicationFontFamilies(id);
            std::fprintf(stderr, "[fp] %s -> %s\n", qPrintable(f), qPrintable(fams.join(", ")));
        }
        std::fflush(stderr);
    }

    const QStringList fams = QFontDatabase::families();
    std::fprintf(stderr, "[fp] families=%lld\n", static_cast<long long>(fams.size()));
    std::fflush(stderr);

    QStringList emojiFams;
    for (const QString &f : fams) {
        if (f.contains(QStringLiteral("Emoji"), Qt::CaseInsensitive)
            || f.contains(QStringLiteral("Symbol"), Qt::CaseInsensitive)) {
            emojiFams.append(f);
        }
    }
    std::fprintf(stderr, "[fp] emoji/symbol families: %s\n", qPrintable(emojiFams.join(QStringLiteral(", "))));
    std::fflush(stderr);

    MARK("before magnifier");
    // U+1F50D is outside the BMP: QChar(int) would truncate it to the private
    // use area, so build the surrogate pair explicitly.
    const char32_t magnifierCp = 0x1F50D;
    const QString magnifier = QString::fromUcs4(&magnifierCp, 1);
    MARK("magnifier built");

    QList<QStringList> stacks;
    stacks.append(QStringList{QStringLiteral("Segoe UI Emoji")});
    stacks.append(QStringList{QStringLiteral("Source Han Serif JP"), QStringLiteral("Segoe UI Emoji")});
    stacks.append(QStringList{QStringLiteral("Microsoft YaHei"), QStringLiteral("Segoe UI Emoji")});
    stacks.append(QStringList{QStringLiteral("Segoe UI Symbol")});
    MARK("stacks built");

    for (const QStringList &stack : stacks) {
        probe(QStringLiteral("magnifier"), stack, magnifier);
        probe(QStringLiteral("plainA"), stack, QStringLiteral("A"));
    }

    MARK("done");
    return 0;
}
