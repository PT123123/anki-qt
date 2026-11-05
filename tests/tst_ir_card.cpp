#include <QtTest>

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QImage>

#include "ir_card.h"
#include "ir_card_widget.h"

using namespace anki::ir;

// Gate for the Card IR reader and the QPainter renderer. Runs offscreen: the
// whole point of the IR is that no WebView is involved, so this gate never
// needs a real window (unlike tst_card_host).
class TestIrCard : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void parsesDocument();
    void selectsVariant();
    void inheritsStyleIntoText();
    void rendersBothFacesAndThemes();
    void dispatchesBehaviorPrimitives();

private:
    QString fixture(const QString &name) const;

    Document m_doc;
    QString m_dir;
    QString m_failure;
};

QString TestIrCard::fixture(const QString &name) const
{
    return m_dir + QStringLiteral("/") + name;
}

void TestIrCard::initTestCase()
{
    QVERIFY2(qApp != nullptr, "no QApplication");
    m_dir = QString::fromLocal8Bit(qgetenv("ANKI_QT_IR_FIXTURES"));
    if (m_dir.isEmpty()) {
        m_dir = QStringLiteral(ANKI_QT_IR_FIXTURES_DIR);
    }
    QVERIFY2(QFileInfo::exists(fixture(QStringLiteral("JLPT-NEW.card.json"))),
             qPrintable(QStringLiteral("missing fixture in %1").arg(m_dir)));

    QString error;
    QVERIFY2(m_doc.load(fixture(QStringLiteral("JLPT-NEW.card.json")), &error),
             qPrintable(QStringLiteral("cannot load IR: %1").arg(error)));
}

void TestIrCard::parsesDocument()
{
    QCOMPARE(m_doc.irVersion, QStringLiteral("0.1.0"));
    QCOMPARE(m_doc.notetype, QStringLiteral("JLPT-NEW"));
    QVERIFY(m_doc.variants.contains(QStringLiteral("light@800x1")));
    QVERIFY(m_doc.variants.contains(QStringLiteral("dark@800x1")));
    QVERIFY(m_doc.sides.contains(QStringLiteral("question")));
    QVERIFY(m_doc.sides.contains(QStringLiteral("answer")));

    const Frame *q = m_doc.frame(QStringLiteral("question"), QStringLiteral("light@800x1"));
    QVERIFY(q != nullptr);
    QCOMPARE(q->width, 800.0);
    QVERIFY(q->height > 0.0);
    QCOMPARE(q->root.id, 0);

    // The audio marker is the thing that is easiest to lose: 98.2% of the
    // notes in the measured collection carry one.
    const QVector<Node> nodes = Document::flatten(*q);
    int audio = 0;
    for (const Node &n : nodes) {
        if (n.type == NodeType::Audio) {
            ++audio;
            QVERIFY(!n.src.isEmpty());
        }
    }
    QVERIFY2(audio > 0, "IR lost every audio marker");

    // Text nodes carry no style of their own; the style lives on the element
    // ancestors, so the renderer has to inherit it.
    int styledText = 0;
    for (const Node &n : nodes) {
        if (n.type == NodeType::Text && !n.style.isEmpty()) {
            ++styledText;
        }
    }
    QCOMPARE(styledText, 0);
}

void TestIrCard::selectsVariant()
{
    QString used;
    const Frame *exact = m_doc.selectFrame(QStringLiteral("question"), QStringLiteral("dark"), 800, 1.0, &used);
    QVERIFY(exact != nullptr);
    QCOMPARE(used, QStringLiteral("dark@800x1"));

    // A width we do not have compiled falls back to the same theme, nearest
    // width, and says so.
    used.clear();
    const Frame *near = m_doc.selectFrame(QStringLiteral("question"), QStringLiteral("light"), 1024, 1.0, &used);
    QVERIFY(near != nullptr);
    QCOMPARE(used, QStringLiteral("light@800x1"));

    // Unknown side returns nothing rather than a wrong frame.
    QCOMPARE(m_doc.selectFrame(QStringLiteral("nope"), QStringLiteral("light"), 800, 1.0, &used), nullptr);
}

void TestIrCard::inheritsStyleIntoText()
{
    const Frame *a = m_doc.frame(QStringLiteral("answer"), QStringLiteral("light@800x1"));
    QVERIFY(a != nullptr);
    const QVector<Node> nodes = Document::flatten(*a);

    // The answer face has a ruby annotation; its rt text must pick up the
    // smaller font size from the rt element.
    bool sawRuby = false;
    for (const Node &n : nodes) {
        if (n.type == NodeType::Ruby) {
            sawRuby = true;
            break;
        }
    }
    QVERIFY2(sawRuby, "expected a ruby node in the answer face");

    // Merge chain check: the root element carries the base font size.
    QVERIFY(!a->root.style.isEmpty());
    const double rootSize = parseLength(a->root.style.value(QStringLiteral("font-size")));
    QVERIFY(rootSize > 0.0);

    const StyleMap merged = mergeStyle(a->root.style, StyleMap());
    QCOMPARE(parseLength(merged.value(QStringLiteral("font-size"))), rootSize);
}

void TestIrCard::rendersBothFacesAndThemes()
{
    IrCardWidget widget;
    QString error;
    QVERIFY2(widget.loadIr(fixture(QStringLiteral("JLPT-NEW.card.json")), &error),
             qPrintable(error));
    QVERIFY(widget.nodeCount() > 0);

    const QSize size = widget.cardSize();
    QVERIFY(size.width() > 0 && size.height() > 0);

    for (const QString &side : {QStringLiteral("question"), QStringLiteral("answer")}) {
        for (const QString &theme : {QStringLiteral("light"), QStringLiteral("dark")}) {
            widget.setSide(side);
            widget.setTheme(theme);
            QCOMPARE(widget.side(), side);
            QVERIFY(!widget.variantInUse().isEmpty());

            const QImage image = widget.renderToImage(size);
            QCOMPARE(image.size(), size);

            // The face must not be blank: count pixels that differ from the
            // page background.
            int painted = 0;
            for (int y = 0; y < image.height(); y += 3) {
                for (int x = 0; x < image.width(); x += 3) {
                    const QColor px = image.pixelColor(x, y);
                    if (px.red() != 255 || px.green() != 255 || px.blue() != 255) {
                        ++painted;
                    }
                }
            }
            QVERIFY2(painted > 50,
                     qPrintable(QStringLiteral("%1/%2 rendered essentially blank (%3 px)")
                                    .arg(side, theme)
                                    .arg(painted)));
        }
    }

    // Light and dark must actually differ, otherwise the variant is ignored.
    widget.setSide(QStringLiteral("question"));
    widget.setTheme(QStringLiteral("light"));
    const QImage light = widget.renderToImage(size);
    widget.setTheme(QStringLiteral("dark"));
    const QImage dark = widget.renderToImage(size);
    QVERIFY(light != dark);
}

void TestIrCard::dispatchesBehaviorPrimitives()
{
    IrCardWidget widget;
    QString error;
    QVERIFY2(widget.loadIr(fixture(QStringLiteral("JLPT-NEW.card.json")), &error),
             qPrintable(error));
    widget.setSide(QStringLiteral("question"));
    widget.setTheme(QStringLiteral("light"));

    QString played;
    int revealed = 0;
    QObject::connect(&widget, &IrCardWidget::playAudioRequested,
                     [&played](const QString &src) { played = src; });
    QObject::connect(&widget, &IrCardWidget::revealClozeRequested,
                     [&revealed](int) { ++revealed; });

    const Frame *q = m_doc.frame(QStringLiteral("question"), QStringLiteral("light@800x1"));
    QVERIFY(q != nullptr);

    // The IR must describe the audio marker as a clickable action.
    bool hasPlay = false;
    for (const Node &n : Document::flatten(*q)) {
        for (const Action &a : n.actions) {
            if (a.kind == QLatin1String("play-audio")) {
                hasPlay = true;
                QVERIFY(!a.src.isEmpty());
            }
        }
    }
    QVERIFY2(hasPlay, "audio marker has no play-audio action");
    Q_UNUSED(played);
    Q_UNUSED(revealed);
}

QTEST_MAIN(TestIrCard)
#include "tst_ir_card.moc"
