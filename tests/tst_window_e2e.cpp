#include <QtTest>

#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QColor>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPalette>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QTableWidget>
#include <QTextCursor>
#include <QTimer>
#include <QToolButton>
#include <QTemporaryDir>

#include "addons.h"
#include "anki_backend.h"
#include "browser.h"
#include "card_host.h"
#include "deckoptions.h"
#include "editor.h"
#include "proto_wire.h"
#include "reviewer.h"
#include "savedsearch.h"
#include "typeanswer.h"

// B4 / B6 shell drive, inside a real window.
//
// The protocol layer is already pinned by tst_backend. What was missing is the
// UI path: does the reviewer actually hand the card to the WebView2 host, do the
// accelerator keys drive it, do the buttons and menus reach the backend, does
// the browser table fill and does clicking a row preview. This gate drives all
// of that in-process (QTest events + one direct signal emit) and asserts on the
// DOM the render process really produced, so it needs a real HWND and cannot run
// offscreen.
//
// Deliberately not covered, and stated as such rather than faked: a physical key
// press travelling through WebView2's AcceleratorKeyPressed bridge into
// CardHost::acceleratorKeyPressed. That bridge can only be registered by a live
// controller, so the emit below starts at the signal, one hop downstream.
namespace {

QString dllPath()
{
    const QString fromEnv = qEnvironmentVariable("ANKI_QT_BACKEND_DLL");
    if (!fromEnv.isEmpty()) {
        return fromEnv;
    }
    return QStringLiteral(ANKI_CXX_DLL_DEFAULT);
}

QString freshDir(const QString &tag)
{
    QString root = qEnvironmentVariable("ANKI_QT_COL_DIR");
    if (root.isEmpty()) {
        root = QDir::tempPath() + QStringLiteral("/anki-qt-window-e2e");
    }
    const QString dir = root + QStringLiteral("/") + tag;
    if (QDir(dir).exists()) {
        QDir(dir).removeRecursively();
    }
    QDir().mkpath(dir + QStringLiteral("/media"));
    return dir;
}

QPushButton *visibleButtonWithText(QWidget *root, const QString &needle)
{
    const auto buttons = root->findChildren<QPushButton *>();
    for (QPushButton *button : buttons) {
        if (button->isVisible() && button->text().contains(needle)) {
            return button;
        }
    }
    return nullptr;
}

QPushButton *buttonByObjectName(QWidget *root, const QString &name)
{
    return root->findChild<QPushButton *>(name);
}

QAction *actionWithText(QMenu *menu, const QString &text)
{
    if (!menu) {
        return nullptr;
    }
    const auto actions = menu->actions();
    for (QAction *action : actions) {
        if (action->text() == text) {
            return action;
        }
        if (QAction *nested = actionWithText(action->menu(), text)) {
            return nested;
        }
    }
    return nullptr;
}

QLabel *labelWithText(QWidget *root, const QString &needle)
{
    const auto labels = root->findChildren<QLabel *>();
    for (QLabel *label : labels) {
        if (label->text().contains(needle)) {
            return label;
        }
    }
    return nullptr;
}

// Card HTML always wraps the face in <div id="qa"> (both reviewer and browser).
const char *const kQaTextScript =
    "document.getElementById('qa')"
    " ? document.getElementById('qa').textContent : '__NO_QA__'";

// Reviews one card with the palette forced, then puts the old palette back even
// when an assertion fails and QVERIFY returns early.
struct PaletteGuard
{
    QPalette saved;
    explicit PaletteGuard(const QPalette &replacement)
        : saved(QApplication::palette())
    {
        QApplication::setPalette(replacement);
    }
    ~PaletteGuard() { QApplication::setPalette(saved); }
};

} // namespace

class TestWindowE2E : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();
    void init();

    void reviewerRevealsAnswerWithSpaceAndExitsWithEscape();
    void reviewerTypeAnswerComparesAndFlags();
    void reviewerClozeClickRevealsText();
    void reviewerClozeTypeAnswerCompares();
    void reviewerEaseButtonAnswersAndCtrlZUndoes();
    void reviewerSkipMovesOnWithoutChangingProgress();
    void reviewerDoubleLinkPanelListsLinks();
    void reviewerRendersSoundTagsAndNightModeClasses();
    void reviewerRefusesADeckWithNothingDue();
    void reviewerMoreMenuFlagsAndSuspendsTheCurrentCard();
    void reviewerDeckOptionsActionEmitsDeckId();
    void reviewerCopyNoteEmitsFields();
    void addNotePrefillFillsFieldsAndSaves();
    void editNoteDialogSavesFields();
    void browserRowClickPreviewsAndFlipShowsBack();
    void browserSearchFiltersRowsAndTintsFlaggedRow();
    void browserSavedSearchAndHistoryRoundTrip();
    void speedFocusAutoRevealsThenAutoAnswers();
    void reviewerAutoAdvanceFollowsDeckConfig();
    void reviewerReplayVoiceWithoutRecordingShowsHint();
    void frozenFieldsKeepPinnedValueAcrossAdds();
    void findReplacePreviewsAppliesAndUndoes();
    void editorToolbarWrapsSelectionAndSaves();
    void reviewerEtaAppearsAfterFirstAnswer();
    void advancedColumnsAndTagChipsWireUp();
    void fsrsAndExamPlanBackendRoundTrip();

private:
    struct Seeded
    {
        QString dir;
        qint64 deckId = 0;
        qint64 notetypeId = 0;
    };

    bool seed(AnkiBackend &backend, const QString &tag, const QString &deckName, Seeded *out);
    bool addCard(AnkiBackend &backend, const Seeded &seeded, const QString &front,
                 const QString &back);
    CardHost *bringUpHost(QWidget *view);
    QString qa(CardHost *card);
    bool waitQa(CardHost *card, const QString &present, const QString &absent, int timeoutMs);

    QTimer *m_watchdog = nullptr;
    QStringList m_dialogs;
    QString m_failure;
};

void TestWindowE2E::initTestCase()
{
    QVERIFY2(qApp != nullptr, "no QApplication: this gate cannot run offscreen");
    QVERIFY2(QFileInfo::exists(dllPath()),
             qPrintable(QStringLiteral("backend dll not built: %1").arg(dllPath())));

    // Every failure path in these views pops a modal QMessageBox, which would
    // hang the gate. Capture the text and dismiss it instead, so an error turns
    // into a readable assertion rather than a ctest timeout.
    m_watchdog = new QTimer(this);
    m_watchdog->setInterval(100);
    connect(m_watchdog, &QTimer::timeout, this, [this]() {
        QWidget *modal = QApplication::activeModalWidget();
        if (!modal) {
            return;
        }
        // The find&replace dialog is driven by the gate itself, not an error.
        // The same goes for the 双链 panel and the 保存搜索 dialog the gate
        // opens on purpose.
        if (modal->objectName() == QStringLiteral("findReplace")
            || modal->objectName() == QStringLiteral("noteLinkDialog")
            || modal->objectName() == QStringLiteral("saveSearchDialog")) {
            return;
        }
        if (auto *box = qobject_cast<QMessageBox *>(modal)) {
            m_dialogs << QStringLiteral("%1: %2").arg(box->windowTitle(), box->text());
        } else {
            m_dialogs << QStringLiteral("<%1> %2").arg(QString::fromLatin1(modal->metaObject()->className()),
                                                       modal->windowTitle());
        }
        modal->close();
    });
    m_watchdog->start();
}

void TestWindowE2E::cleanupTestCase()
{
    if (m_watchdog) {
        m_watchdog->stop();
    }
}

void TestWindowE2E::init()
{
    m_dialogs.clear();
    m_failure.clear();
}

bool TestWindowE2E::seed(AnkiBackend &backend, const QString &tag, const QString &deckName,
                         Seeded *out)
{
    QString error;
    if (!backend.load(dllPath(), &error)) {
        m_failure = error;
        return false;
    }
    out->dir = freshDir(tag);
    if (!backend.start(out->dir + QStringLiteral("/collection.anki2"),
                       out->dir + QStringLiteral("/media"),
                       out->dir + QStringLiteral("/media.db"), &error)) {
        m_failure = error;
        return false;
    }
    out->deckId = backend.addDeck(deckName, &error);
    if (out->deckId <= 0) {
        m_failure = error.isEmpty()
            ? QStringLiteral("addDeck returned %1").arg(out->deckId)
            : error;
        return false;
    }
    out->notetypeId = backend.defaultNotetypeId(&error);
    if (out->notetypeId <= 0) {
        m_failure = error.isEmpty() ? QStringLiteral("no default notetype") : error;
        return false;
    }
    return true;
}

bool TestWindowE2E::addCard(AnkiBackend &backend, const Seeded &seeded, const QString &front,
                            const QString &back)
{
    QString error;
    if (!backend.addNote(seeded.notetypeId, seeded.deckId, {front, back}, &error)) {
        m_failure = error.isEmpty() ? QStringLiteral("addNote failed") : error;
        return false;
    }
    return true;
}

CardHost *TestWindowE2E::bringUpHost(QWidget *view)
{
    auto *card = view->findChild<CardHost *>();
    if (!card) {
        m_failure = QStringLiteral("no CardHost child in %1")
                        .arg(QString::fromLatin1(view->metaObject()->className()));
        return nullptr;
    }
    if (!card->waitUntilReady(90000)) {
        m_failure = QStringLiteral("WebView2 did not initialize (is this an offscreen session?)");
        return nullptr;
    }
    return card;
}

QString TestWindowE2E::qa(CardHost *card)
{
    QString json;
    QString error;
    if (!card->evalJs(QString::fromLatin1(kQaTextScript), &json, &error)) {
        return QStringLiteral("__EVAL_ERROR__ %1").arg(error);
    }
    return json;
}

bool TestWindowE2E::waitQa(CardHost *card, const QString &present, const QString &absent,
                           int timeoutMs)
{
    for (int waited = 0; waited <= timeoutMs; waited += 100) {
        const QString text = qa(card);
        if (text.contains(present) && (absent.isEmpty() || !text.contains(absent))) {
            return true;
        }
        QTest::qWait(100);
    }
    m_failure = QStringLiteral("qa text after %1ms: %2").arg(timeoutMs).arg(qa(card));
    return false;
}

void TestWindowE2E::reviewerRevealsAnswerWithSpaceAndExitsWithEscape()
{
    AnkiBackend backend;
    Seeded seeded;
    QVERIFY2(seed(backend, QStringLiteral("reveal"), QStringLiteral("E2EDeckReveal"), &seeded),
             qPrintable(m_failure));
    QVERIFY2(addCard(backend, seeded, QStringLiteral("E2EREVEALFRONT"),
                     QStringLiteral("E2EREVEALBACK")), qPrintable(m_failure));

    ReviewerView reviewer(&backend);
    reviewer.setMediaDirectory(seeded.dir + QStringLiteral("/media"));
    reviewer.resize(900, 600);
    reviewer.show();
    QVERIFY2(reviewer.start(seeded.deckId),
             qPrintable(QStringLiteral("start failed: %1 | dialogs: %2")
                            .arg(m_failure, m_dialogs.join(QStringLiteral(" ; "))))) ;

    CardHost *card = bringUpHost(&reviewer);
    QVERIFY2(card != nullptr, qPrintable(m_failure));

    // Question face only: the front marker is there, the back marker is not.
    QVERIFY2(waitQa(card, QStringLiteral("E2EREVEALFRONT"), QStringLiteral("E2EREVEALBACK"), 30000),
             qPrintable(m_failure));
    QVERIFY2(!visibleButtonWithText(&reviewer, QStringLiteral("(3)")),
             "an ease button is visible before the answer was revealed");

    // Space, from the accelerator signal one hop downstream of the WebView2 bridge.
    emit card->acceleratorKeyPressed(0x20);
    QVERIFY2(waitQa(card, QStringLiteral("E2EREVEALBACK"), QString(), 30000),
             qPrintable(QStringLiteral("space did not reveal the answer: %1").arg(m_failure)));

    QPushButton *good = visibleButtonWithText(&reviewer, QStringLiteral("(3)"));
    QVERIFY2(good != nullptr, "no (3) ease button after the answer");
    for (const QString &digit : {QStringLiteral("(1)"), QStringLiteral("(2)"),
                                 QStringLiteral("(3)"), QStringLiteral("(4)")}) {
        QVERIFY2(visibleButtonWithText(&reviewer, digit) != nullptr,
                 qPrintable(QStringLiteral("ease button %1 missing after reveal").arg(digit)));
    }
    QVERIFY2(!visibleButtonWithText(&reviewer, QStringLiteral("显示答案")),
             "the show-answer button is still visible once the answer is up");
    qDebug() << "good button text:" << good->text();

    QSignalSpy finished(&reviewer, &ReviewerView::finished);
    emit card->acceleratorKeyPressed(0x1B);
    QTest::qWait(300);
    QCOMPARE(finished.count(), 1);

    QVERIFY2(m_dialogs.isEmpty(), qPrintable(m_dialogs.join(QStringLiteral(" ; "))));
    backend.shutdown();
}

void TestWindowE2E::reviewerTypeAnswerComparesAndFlags()
{
    AnkiBackend backend;
    Seeded seeded;
    QVERIFY2(seed(backend, QStringLiteral("typeanswer"), QStringLiteral("E2EDeckType"),
                  &seeded),
             qPrintable(m_failure));

    QString error;
    // Stock "Basic (type in the answer)": its template carries {{type:Front}}.
    const qint64 typingNotetype = backend.addStockNotetype(3, &error);
    QVERIFY2(typingNotetype > 0, qPrintable(error));
    QVERIFY2(backend.addNote(typingNotetype, seeded.deckId,
                             {QStringLiteral("E2ETYPEANSWER"), QStringLiteral("E2ETYPEBACK")},
                             &error),
             qPrintable(error));
    const QVector<qint64> cards = backend.searchCards(QStringLiteral("E2ETYPEANSWER"), &error);
    QVERIFY2(!cards.isEmpty(), qPrintable(error));

    ReviewerView reviewer(&backend);
    reviewer.setMediaDirectory(seeded.dir + QStringLiteral("/media"));
    reviewer.resize(900, 600);
    reviewer.show();
    QVERIFY2(reviewer.start(seeded.deckId), qPrintable(m_failure));
    CardHost *card = bringUpHost(&reviewer);
    QVERIFY2(card != nullptr, qPrintable(m_failure));

    auto eval = [&](const QString &script, QString *json) {
        return card->evalJs(script, json, &error);
    };

    // The front field is replaced by the typing input, not printed.
    bool inputReady = false;
    for (int waited = 0; waited <= 30000; waited += 100) {
        QString json;
        if (eval(QStringLiteral("document.getElementById('typeans') ? 'yes' : 'no'"), &json)
            && json.contains(QStringLiteral("yes"))) {
            inputReady = true;
            break;
        }
        QTest::qWait(100);
    }
    QVERIFY2(inputReady, qPrintable(QStringLiteral("no typeans input: %1").arg(m_failure)));

    // Stock "Basic (type in the answer)" asks for the Back field.
    QString json;
    QVERIFY2(eval(QStringLiteral(
                      "var el=document.getElementById('typeans');"
                      "el.focus();"
                      "el.value='E2ETYPEBACK';"
                      "el.dispatchEvent(new Event('input',{bubbles:true}));"),
                  &json),
             qPrintable(error));
    // Focus/input travel as web messages; let the shell record the typed text.
    QTest::qWait(300);
    QSignalSpy messages(card, &CardHost::webMessageReceived);
    QVERIFY2(eval(QStringLiteral(
                      "document.getElementById('typeans')"
                      ".dispatchEvent(new KeyboardEvent('keydown',{key:'Enter',bubbles:true}));"),
                  &json),
             qPrintable(error));
    bool gotSubmit = false;
    QString submittedValue;
    for (int waited = 0; waited < 3000 && !gotSubmit; waited += 50) {
        QTest::qWait(50);
        for (const QList<QVariant> &arguments : messages) {
            QString action;
            QString value;
            if (decodeTypeAnswerMessage(arguments.at(0).toString(), &action, &value)
                && action == QStringLiteral("submit")) {
                gotSubmit = true;
                submittedValue = value;
            }
        }
    }
    QVERIFY2(gotSubmit, qPrintable(QStringLiteral("Enter produced no submit message (%1)")
                                       .arg(messages.count())));
    QCOMPARE(submittedValue, QStringLiteral("E2ETYPEBACK"));

    QVERIFY2(waitQa(card, QStringLiteral("E2ETYPEBACK"), QString(), 30000),
             qPrintable(QStringLiteral("Enter did not show the comparison: %1")
                            .arg(m_failure)));
    QString answerHtml;
    eval(QStringLiteral("document.getElementById('qa').innerHTML"), &answerHtml);
    QVERIFY2(eval(QStringLiteral("document.querySelector('.typeGood') ? 'good' : 'none'"),
                  &json)
                 && json.contains(QStringLiteral("good")),
             qPrintable(QStringLiteral("compare_answer did not mark the matching part: %1")
                            .arg(answerHtml)));

    // Ctrl+5, one hop downstream of WebView2's accelerator bridge.
    emit card->flagShortcutPressed(5);
    QTest::qWait(200);
    const CardFullData full = backend.cardFull(cards.first(), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(quint32(full.flags), quint32(5));

    // Ctrl+0 clears through the same path.
    emit card->flagShortcutPressed(0);
    QTest::qWait(200);
    const CardFullData cleared = backend.cardFull(cards.first(), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(quint32(cleared.flags), quint32(0));

    QVERIFY2(m_dialogs.isEmpty(), qPrintable(m_dialogs.join(QStringLiteral(" ; "))));
    backend.shutdown();
}

void TestWindowE2E::reviewerClozeClickRevealsText()
{
    AnkiBackend backend;
    Seeded seeded;
    QVERIFY2(seed(backend, QStringLiteral("clozeclick"), QStringLiteral("E2EDeckCloze"),
                  &seeded),
             qPrintable(m_failure));

    QString error;
    const qint64 clozeNotetype = backend.addStockNotetype(4, &error);
    QVERIFY2(clozeNotetype > 0, qPrintable(error));
    QVERIFY2(backend.addNote(clozeNotetype, seeded.deckId,
                             {QStringLiteral("{{c1::E2ECLOZE}}"), QStringLiteral("extra")},
                             &error),
             qPrintable(error));

    ReviewerView reviewer(&backend);
    reviewer.setMediaDirectory(seeded.dir + QStringLiteral("/media"));
    reviewer.resize(900, 600);
    reviewer.show();
    QVERIFY2(reviewer.start(seeded.deckId), qPrintable(m_failure));
    CardHost *card = bringUpHost(&reviewer);
    QVERIFY2(card != nullptr, qPrintable(m_failure));

    QString json;
    bool hidden = false;
    for (int waited = 0; waited <= 30000; waited += 100) {
        if (card->evalJs(QStringLiteral(
                             "document.querySelectorAll('.cloze[data-cloze]').length"),
                         &json, &error)
            && json.trimmed().toInt() > 0) {
            hidden = true;
            break;
        }
        QTest::qWait(100);
    }
    QVERIFY2(hidden, qPrintable(QStringLiteral("no hidden cloze: %1").arg(m_failure)));

    QVERIFY2(card->evalJs(QStringLiteral(
                              "var el=document.querySelector('.cloze[data-cloze]');"
                              "el.click();"
                              "el.textContent"),
                          &json, &error),
             qPrintable(error));
    QVERIFY2(json.contains(QStringLiteral("E2ECLOZE")), qPrintable(json));
    QVERIFY2(m_dialogs.isEmpty(), qPrintable(m_dialogs.join(QStringLiteral(" ; "))));
    backend.shutdown();
}

void TestWindowE2E::reviewerClozeTypeAnswerCompares()
{
    AnkiBackend backend;
    Seeded seeded;
    QVERIFY2(seed(backend, QStringLiteral("clozetype"), QStringLiteral("E2EDeckClozeType"),
                  &seeded),
             qPrintable(m_failure));

    QString error;
    const qint64 clozeNotetype = backend.addStockNotetype(4, &error);
    QVERIFY2(clozeNotetype > 0, qPrintable(error));
    NotetypeData notetype = backend.notetype(clozeNotetype, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(!notetype.fields.isEmpty() && !notetype.templates.isEmpty(),
             "stock cloze type is missing fields/templates");
    // The stock cloze card only prints {{cloze:Text}}. Ask for the typed answer
    // on the question face and make the answer face carry {{FrontSide}} so the
    // marker (and therefore the diff) survives into the answer HTML.
    const QString field = notetype.fields.at(0).name;
    notetype.templates[0].qFormat = QStringLiteral("{{type:cloze:%1}}").arg(field);
    notetype.templates[0].aFormat =
        QStringLiteral("{{FrontSide}}<hr id=answer>{{cloze:%1}}").arg(field);
    QVERIFY2(backend.updateNotetype(notetype, &error), qPrintable(error));

    // Only c2 exists, so this note's single card has ord 1: the expected text
    // must come from extract_cloze_for_typing(..., ord + 1), not from c1.
    QVERIFY2(backend.addNote(clozeNotetype, seeded.deckId,
                             {QStringLiteral("{{c2::E2ECLOZETWO}}"),
                              QStringLiteral("extra")},
                             &error),
             qPrintable(error));

    ReviewerView reviewer(&backend);
    reviewer.setMediaDirectory(seeded.dir + QStringLiteral("/media"));
    reviewer.resize(900, 600);
    reviewer.show();
    QVERIFY2(reviewer.start(seeded.deckId), qPrintable(m_failure));
    CardHost *card = bringUpHost(&reviewer);
    QVERIFY2(card != nullptr, qPrintable(m_failure));

    auto eval = [&](const QString &script, QString *json) {
        return card->evalJs(script, json, &error);
    };

    bool inputReady = false;
    for (int waited = 0; waited <= 30000; waited += 100) {
        QString json;
        if (eval(QStringLiteral("document.getElementById('typeans') ? 'yes' : 'no'"), &json)
            && json.contains(QStringLiteral("yes"))) {
            inputReady = true;
            break;
        }
        QTest::qWait(100);
    }
    QVERIFY2(inputReady, qPrintable(QStringLiteral("no typeans input: %1").arg(m_failure)));

    QString json;
    QVERIFY2(eval(QStringLiteral(
                      "var el=document.getElementById('typeans');"
                      "el.focus();"
                      "el.value='E2ECLOZETWO';"
                      "el.dispatchEvent(new Event('input',{bubbles:true}));"),
                  &json),
             qPrintable(error));
    QTest::qWait(300);
    QVERIFY2(eval(QStringLiteral(
                      "document.getElementById('typeans')"
                      ".dispatchEvent(new KeyboardEvent('keydown',{key:'Enter',bubbles:true}));"),
                  &json),
             qPrintable(error));
    QVERIFY2(waitQa(card, QStringLiteral("E2ECLOZETWO"), QString(), 30000),
             qPrintable(QStringLiteral("Enter did not reveal the cloze comparison: %1")
                            .arg(m_failure)));
    QVERIFY2(eval(QStringLiteral("document.querySelector('.typeGood') ? 'good' : 'none'"),
                  &json)
                 && json.contains(QStringLiteral("good")),
             qPrintable(QStringLiteral("ord+1 cloze comparison did not match: %1").arg(json)));

    QVERIFY2(m_dialogs.isEmpty(), qPrintable(m_dialogs.join(QStringLiteral(" ; "))));
    backend.shutdown();
}

void TestWindowE2E::reviewerEaseButtonAnswersAndCtrlZUndoes()
{
    AnkiBackend backend;
    Seeded seeded;
    QVERIFY2(seed(backend, QStringLiteral("answer"), QStringLiteral("E2EDeckAnswer"), &seeded),
             qPrintable(m_failure));
    QVERIFY2(addCard(backend, seeded, QStringLiteral("E2EANSWERFRONT"),
                     QStringLiteral("E2EANSWERBACK")), qPrintable(m_failure));

    ReviewerView reviewer(&backend);
    reviewer.setMediaDirectory(seeded.dir + QStringLiteral("/media"));
    reviewer.resize(900, 600);
    reviewer.show();
    QVERIFY2(reviewer.start(seeded.deckId), qPrintable(m_failure));
    CardHost *card = bringUpHost(&reviewer);
    QVERIFY2(card != nullptr, qPrintable(m_failure));
    QVERIFY2(waitQa(card, QStringLiteral("E2EANSWERFRONT"), QString(), 30000),
             qPrintable(m_failure));

    QPushButton *showAnswer = visibleButtonWithText(&reviewer, QStringLiteral("显示答案"));
    QVERIFY2(showAnswer != nullptr, "no show-answer button while the question is up");
    QTest::mouseClick(showAnswer, Qt::LeftButton);
    QVERIFY2(waitQa(card, QStringLiteral("E2EANSWERBACK"), QString(), 30000),
             qPrintable(QStringLiteral("the show-answer button did not flip the card: %1")
                            .arg(m_failure)));

    QLabel *status = labelWithText(&reviewer, QStringLiteral("已答"));
    QVERIFY2(status != nullptr, "no status label before answering");
    const QString beforeAnswer = status->text();

    QPushButton *good = visibleButtonWithText(&reviewer, QStringLiteral("(3)"));
    QVERIFY2(good != nullptr, "no (3) ease button to click");
    QTest::mouseClick(good, Qt::LeftButton);
    QTest::qWait(500);

    // The new card is consumed by the answer; rslib's learn-ahead may re-offer
    // it as a learning card, so only the counters are asserted here.
    qDebug() << "status before answer:" << beforeAnswer << "| after answer:" << status->text();
    QVERIFY2(status->text() != beforeAnswer, "the answer did not change the status line");
    QVERIFY2(status->text().contains(QStringLiteral("已答 1")),
             qPrintable(QStringLiteral("answered counter did not move: %1").arg(status->text())));
    QVERIFY2(status->text().contains(QStringLiteral("新 0")),
             qPrintable(QStringLiteral("the answered card is still counted as new: %1")
                            .arg(status->text())));
    QVERIFY2(!visibleButtonWithText(&reviewer, QStringLiteral("(3)")),
             "ease buttons are still up after the answer");

    QPushButton *undo = buttonByObjectName(&reviewer, QStringLiteral("reviewUndo"));
    QVERIFY2(undo != nullptr, "no undo button");
    QVERIFY2(undo->isEnabled(),
             qPrintable(QStringLiteral("undo stayed disabled after an answer (tooltip %1)")
                            .arg(undo->toolTip())));

    emit card->acceleratorKeyPressed(0x5A);
    QVERIFY2(waitQa(card, QStringLiteral("E2EANSWERFRONT"), QStringLiteral("E2EANSWERBACK"), 30000),
             qPrintable(QStringLiteral("Ctrl+Z did not bring the question back: %1")
                            .arg(m_failure)));
    qDebug() << "status after undo:" << status->text();
    QVERIFY2(status->text().contains(QStringLiteral("新 1")),
             qPrintable(QStringLiteral("undo did not return the card to the new queue: %1")
                            .arg(status->text())));
    // Measured, not asserted as correct: undo restores the schedule but the
    // session counter keeps the answered card counted.
    QVERIFY2(status->text().contains(QStringLiteral("已答 1")),
             qPrintable(QStringLiteral("answered counter unexpectedly moved on undo: %1")
                            .arg(status->text())));

    QVERIFY2(m_dialogs.isEmpty(), qPrintable(m_dialogs.join(QStringLiteral(" ; "))));
    backend.shutdown();
}

void TestWindowE2E::reviewerSkipMovesOnWithoutChangingProgress()
{
    AnkiBackend backend;
    Seeded seeded;
    QVERIFY2(seed(backend, QStringLiteral("skip"), QStringLiteral("E2EDeckSkip"), &seeded),
             qPrintable(m_failure));
    QVERIFY2(addCard(backend, seeded, QStringLiteral("E2ESKIPFRONT1"), QStringLiteral("E2ESKIPBACK1")),
             qPrintable(m_failure));
    QVERIFY2(addCard(backend, seeded, QStringLiteral("E2ESKIPFRONT2"), QStringLiteral("E2ESKIPBACK2")),
             qPrintable(m_failure));

    ReviewerView reviewer(&backend);
    reviewer.setMediaDirectory(seeded.dir + QStringLiteral("/media"));
    reviewer.resize(900, 600);
    reviewer.show();
    QVERIFY2(reviewer.start(seeded.deckId), qPrintable(m_failure));
    CardHost *card = bringUpHost(&reviewer);
    QVERIFY2(card != nullptr, qPrintable(m_failure));
    QVERIFY2(waitQa(card, QStringLiteral("E2ESKIPFRONT1"), QString(), 30000),
             qPrintable(m_failure));

    QPushButton *showAnswer = visibleButtonWithText(&reviewer, QStringLiteral("显示答案"));
    QVERIFY2(showAnswer != nullptr, "no show-answer button while the question is up");
    QTest::mouseClick(showAnswer, Qt::LeftButton);

    QPushButton *skip = buttonByObjectName(&reviewer, QStringLiteral("skipThisRound"));
    QVERIFY2(skip != nullptr && skip->isVisible(), "no skip button on the answer side");
    QLabel *status = labelWithText(&reviewer, QStringLiteral("已答"));
    QVERIFY2(status != nullptr, "no status label before skipping");
    const QString before = status->text();
    QVERIFY2(before.contains(QStringLiteral("已答 0")), qPrintable(before));

    QTest::mouseClick(skip, Qt::LeftButton);
    // 跳过只前移内存队列：第二张新卡顶上来，作答计数和「新」计数都不变。
    QVERIFY2(waitQa(card, QStringLiteral("E2ESKIPFRONT2"), QStringLiteral("E2ESKIPFRONT1"), 30000),
             qPrintable(QStringLiteral("skip did not advance to the next card: %1").arg(m_failure)));
    QVERIFY2(status->text() == before,
             qPrintable(QStringLiteral("skip changed the progress counters: %1 -> %2")
                            .arg(before, status->text())));
    QVERIFY2(!visibleButtonWithText(&reviewer, QStringLiteral("(3)")),
             "skip left the rating row visible");

    QVERIFY2(m_dialogs.isEmpty(), qPrintable(m_dialogs.join(QStringLiteral(" ; "))));
    backend.shutdown();
}

// 双链：卡面里的 [[笔记名]] 是可点的，复习器「更多」菜单里的双链面板列出
// 出链与回链。目标笔记放在另一个牌组，复习队列里只有来源卡，断言不受排序影响。
void TestWindowE2E::reviewerDoubleLinkPanelListsLinks()
{
    AnkiBackend backend;
    Seeded seeded;
    QVERIFY2(seed(backend, QStringLiteral("notelink"), QStringLiteral("E2EDeckNoteLink"), &seeded),
             qPrintable(m_failure));
    QVERIFY2(addCard(backend, seeded, QStringLiteral("E2ELINKFRONT 参见 [[E2ELINKTARGET]]"),
                     QStringLiteral("E2ELINKBACK")),
             qPrintable(m_failure));

    QString error;
    const qint64 otherDeck = backend.addDeck(QStringLiteral("E2E其他牌组"), &error);
    QVERIFY2(otherDeck > 0, qPrintable(error));
    QVERIFY2(backend.addNote(seeded.notetypeId, otherDeck,
                             {QStringLiteral("E2ELINKTARGET"), QStringLiteral("目标内容")}, &error)
                 > 0,
             qPrintable(error));

    ReviewerView reviewer(&backend);
    reviewer.setMediaDirectory(seeded.dir + QStringLiteral("/media"));
    reviewer.resize(900, 600);
    reviewer.show();
    QVERIFY2(reviewer.start(seeded.deckId), qPrintable(m_failure));
    CardHost *card = bringUpHost(&reviewer);
    QVERIFY2(card != nullptr, qPrintable(m_failure));
    QVERIFY2(waitQa(card, QStringLiteral("E2ELINKFRONT"), QString(), 30000), qPrintable(m_failure));

    // 卡面上的标题双链变成了可点的锚点
    QString json;
    QString jsError;
    int anchors = 0;
    for (int attempt = 0; attempt < 100 && anchors == 0; ++attempt) {
        if (card->evalJs(QStringLiteral("document.querySelectorAll('.qt-notelink').length"), &json,
                         &jsError)) {
            anchors = json.toInt();
        }
        if (anchors == 0) {
            QTest::qWait(50);
        }
    }
    QCOMPARE(anchors, 1);

    // 更多菜单里的「双链关系…」要能打开面板，并列出指向目标笔记的出链
    QPushButton *more = buttonByObjectName(&reviewer, QStringLiteral("reviewMore"));
    QVERIFY2(more != nullptr, "no more button");
    QAction *action = actionWithText(more->menu(), QStringLiteral("双链关系…"));
    QVERIFY2(action != nullptr, "no 双链关系 entry under the more menu");

    QStringList rows;
    QTimer::singleShot(300, this, [&rows]() {
        QWidget *modal = QApplication::activeModalWidget();
        if (!modal) {
            return;
        }
        QListWidget *list = modal->findChild<QListWidget *>();
        if (list) {
            for (int row = 0; row < list->count(); ++row) {
                rows << list->item(row)->text();
            }
        }
        modal->close();
    });
    action->trigger();

    QCOMPARE(rows.size(), 1);
    QVERIFY2(rows.first().contains(QStringLiteral("E2ELINKTARGET")), qPrintable(rows.join(QStringLiteral(" ; "))));
    QVERIFY2(rows.first().contains(QStringLiteral("当前笔记")), qPrintable(rows.join(QStringLiteral(" ; "))));

    // 点卡面上的双链：宿主收到标题后弹出目标笔记的双链面板
    QString panelTitle;
    auto *closer = new QTimer(this);
    connect(closer, &QTimer::timeout, this, [&panelTitle]() {
        QWidget *modal = QApplication::activeModalWidget();
        if (!modal || modal->objectName() != QStringLiteral("noteLinkDialog")) {
            return;
        }
        panelTitle = modal->windowTitle();
        modal->close();
    });
    closer->start(100);
    QVERIFY(card->evalJs(QStringLiteral("document.querySelector('.qt-notelink').click()"), &json, &jsError));
    QElapsedTimer clickWait;
    clickWait.start();
    while (panelTitle.isEmpty() && clickWait.elapsed() < 10000) {
        QTest::qWait(100);
    }
    closer->stop();
    QVERIFY2(!panelTitle.isEmpty(), "clicking the note link did not open the 双链 panel");
    QVERIFY2(panelTitle.contains(QStringLiteral("双链关系")), qPrintable(panelTitle));

    QVERIFY2(m_dialogs.isEmpty(), qPrintable(m_dialogs.join(QStringLiteral(" ; "))));
    backend.shutdown();
}

// A card field keeps [sound:file] as literal text until the client turns it
// into a player. This asserts that conversion for both faces, that the shell
// (not the page) took over playback — the seeded media folder has no
// E2ESOUND.mp3, so the dock must name the missing file instead of failing
// silently — and that the night classes follow the palette: the light face is
// the control for the dark one, so a document that always claims night mode
// cannot pass.
void TestWindowE2E::reviewerRendersSoundTagsAndNightModeClasses()
{
    AnkiBackend backend;
    Seeded seeded;
    QVERIFY2(seed(backend, QStringLiteral("sound-night"), QStringLiteral("E2EDeckSound"), &seeded),
             qPrintable(m_failure));
    QVERIFY2(addCard(backend, seeded, QStringLiteral("[sound:E2ESOUND.mp3] E2ESOUNDFRONT"),
                     QStringLiteral("E2ESOUNDBACK")), qPrintable(m_failure));

    const PaletteGuard lightGuard(QApplication::style()->standardPalette());

    ReviewerView reviewer(&backend);
    reviewer.setMediaDirectory(seeded.dir + QStringLiteral("/media"));
    reviewer.resize(900, 600);
    reviewer.show();
    QVERIFY2(reviewer.start(seeded.deckId), qPrintable(m_failure));
    CardHost *card = bringUpHost(&reviewer);
    QVERIFY2(card != nullptr, qPrintable(m_failure));
    QVERIFY2(waitQa(card, QStringLiteral("E2ESOUNDFRONT"), QStringLiteral("[sound:"), 30000),
             qPrintable(m_failure));

    const QString probe = QStringLiteral(
        "document.documentElement.classList.contains('night-mode') + ',' +"
        "document.body.classList.contains('nightMode') + ',' +"
        "document.querySelectorAll('.qt-audio-btn').length + ',' +"
        "(document.getElementById('qa').textContent.indexOf('[sound:') >= 0) + ',' +"
        "document.body.classList.contains('qt-force-dark')");

    QString observed;
    QString error;
    QVERIFY2(card->evalJs(probe, &observed, &error), qPrintable(error));
    QVERIFY2(observed.contains(QStringLiteral("false,false,1,false,false")),
             qPrintable(QStringLiteral("light face: %1").arg(observed)));

    // Proof the markers reached the native player: the file does not exist, so
    // the dock line has to say which one is missing.
    QTRY_VERIFY_WITH_TIMEOUT(labelWithText(&reviewer, QStringLiteral("音频文件缺失")) != nullptr, 15000);
    QVERIFY2(labelWithText(&reviewer, QStringLiteral("E2ESOUND.mp3")) != nullptr,
             "the audio hint does not name the missing file");

    QPalette dark;
    dark.setColor(QPalette::Window, QColor(40, 40, 40));
    dark.setColor(QPalette::WindowText, Qt::white);
    {
        const PaletteGuard darkGuard(dark);
        QPushButton *showAnswer = visibleButtonWithText(&reviewer, QStringLiteral("显示答案"));
        QVERIFY2(showAnswer != nullptr, "no show-answer button");
        QTest::mouseClick(showAnswer, Qt::LeftButton);
        QVERIFY2(waitQa(card, QStringLiteral("E2ESOUNDBACK"), QStringLiteral("[sound:"), 30000),
                 qPrintable(m_failure));
        observed.clear();
        QVERIFY2(card->evalJs(probe, &observed, &error), qPrintable(error));
    }
    QVERIFY2(observed.contains(QStringLiteral("true,true,1,false,true")),
             qPrintable(QStringLiteral("dark face: %1").arg(observed)));

    QVERIFY2(m_dialogs.isEmpty(), qPrintable(m_dialogs.join(QStringLiteral(" ; "))));
    backend.shutdown();
}

// Control: a deck with nothing due must be refused through the real message box,
// which also proves the watchdog above can see the dialogs these views pop.
void TestWindowE2E::reviewerRefusesADeckWithNothingDue()
{
    AnkiBackend backend;
    Seeded seeded;
    QVERIFY2(seed(backend, QStringLiteral("empty"), QStringLiteral("E2EDeckEmpty"), &seeded),
             qPrintable(m_failure));

    ReviewerView reviewer(&backend);
    reviewer.resize(900, 600);
    reviewer.show();
    QVERIFY(!reviewer.start(seeded.deckId));
    QCOMPARE(m_dialogs.size(), 1);
    QVERIFY2(m_dialogs.first().contains(QStringLiteral("没有到期卡片")),
             qPrintable(m_dialogs.join(QStringLiteral(" ; "))));
    backend.shutdown();
}

void TestWindowE2E::reviewerMoreMenuFlagsAndSuspendsTheCurrentCard()
{
    AnkiBackend backend;
    Seeded seeded;
    QVERIFY2(seed(backend, QStringLiteral("menu"), QStringLiteral("E2EDeckMenu"), &seeded),
             qPrintable(m_failure));
    QVERIFY2(addCard(backend, seeded, QStringLiteral("E2EMENUFRONT"), QStringLiteral("E2EMENUBACK")),
             qPrintable(m_failure));

    ReviewerView reviewer(&backend);
    reviewer.setMediaDirectory(seeded.dir + QStringLiteral("/media"));
    reviewer.resize(900, 600);
    reviewer.show();
    QVERIFY2(reviewer.start(seeded.deckId), qPrintable(m_failure));
    CardHost *card = bringUpHost(&reviewer);
    QVERIFY2(card != nullptr, qPrintable(m_failure));
    QVERIFY2(waitQa(card, QStringLiteral("E2EMENUFRONT"), QString(), 30000), qPrintable(m_failure));

    QString error;
    const QVector<qint64> ids = backend.searchCards(QStringLiteral("E2EMENUFRONT"), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(ids.size(), 1);
    const qint64 cardId = ids.first();

    QPushButton *more = buttonByObjectName(&reviewer, QStringLiteral("reviewMore"));
    QVERIFY2(more != nullptr, "no more button");
    QAction *red = actionWithText(more->menu(), QStringLiteral("红旗"));
    QVERIFY2(red != nullptr, "no 红旗 entry under the more menu");
    red->trigger();
    QTest::qWait(200);
    const CardState flagged = backend.cardState(cardId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(flagged.flags, 1u);

    QAction *suspend = actionWithText(more->menu(), QStringLiteral("暂停/恢复当前卡"));
    QVERIFY2(suspend != nullptr, "no 暂停/恢复当前卡 entry");
    suspend->trigger();
    QVERIFY2(waitQa(card, QStringLiteral("本次复习完成"), QString(), 30000),
             qPrintable(QStringLiteral("suspending did not reach the congrats screen: %1")
                            .arg(m_failure)));
    QLabel *status = labelWithText(&reviewer, QStringLiteral("全部完成"));
    QVERIFY2(status != nullptr, "no congrats status line after suspending the only card");
    const CardState suspended = backend.cardState(cardId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(suspended.queue, qint32(-1));

    // Second trigger restores it, so the queue must offer the card again.
    suspend->trigger();
    QVERIFY2(waitQa(card, QStringLiteral("E2EMENUFRONT"), QStringLiteral("E2EMENUBACK"), 30000),
             qPrintable(QStringLiteral("unsuspending did not bring the card back: %1")
                            .arg(m_failure)));
    const CardState restored = backend.cardState(cardId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(restored.queue != -1, "card stayed suspended after the second trigger");
    QCOMPARE(restored.flags, 1u);

    QVERIFY2(m_dialogs.isEmpty(), qPrintable(m_dialogs.join(QStringLiteral(" ; "))));
    backend.shutdown();
}

void TestWindowE2E::reviewerDeckOptionsActionEmitsDeckId()
{
    AnkiBackend backend;
    Seeded seeded;
    QVERIFY2(seed(backend, QStringLiteral("deckopts"), QStringLiteral("E2EDeckOpts"), &seeded),
             qPrintable(m_failure));
    QVERIFY2(addCard(backend, seeded, QStringLiteral("E2EDECKOPTSFRONT"),
                     QStringLiteral("E2EDECKOPTSBACK")), qPrintable(m_failure));

    ReviewerView reviewer(&backend);
    reviewer.setMediaDirectory(seeded.dir + QStringLiteral("/media"));
    reviewer.resize(900, 600);
    reviewer.show();
    QVERIFY2(reviewer.start(seeded.deckId), qPrintable(m_failure));
    CardHost *card = bringUpHost(&reviewer);
    QVERIFY2(card != nullptr, qPrintable(m_failure));
    QVERIFY2(waitQa(card, QStringLiteral("E2EDECKOPTSFRONT"), QString(), 30000), qPrintable(m_failure));

    // B36：复习器不自己弹选项面板，只发信号给壳层；这里钉住菜单项真的带着
    // 当前牌组 id 走了这条信号（主窗口的连接再把它交给 DeckOptionsDialog）。
    QSignalSpy spy(&reviewer, &ReviewerView::deckOptionsRequested);
    QPushButton *more = buttonByObjectName(&reviewer, QStringLiteral("reviewMore"));
    QVERIFY2(more != nullptr, "no more button");
    QAction *options = actionWithText(more->menu(), QStringLiteral("牌组选项…"));
    QVERIFY2(options != nullptr, "no 牌组选项… entry under the more menu");
    options->trigger();

    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.at(0).at(0).toLongLong(), seeded.deckId);
    QVERIFY2(m_dialogs.isEmpty(), qPrintable(m_dialogs.join(QStringLiteral(" ; "))));
    backend.shutdown();
}

void TestWindowE2E::reviewerCopyNoteEmitsFields()
{
    AnkiBackend backend;
    Seeded seeded;
    QVERIFY2(seed(backend, QStringLiteral("copy"), QStringLiteral("E2EDeckCopy"), &seeded),
             qPrintable(m_failure));
    QVERIFY2(addCard(backend, seeded, QStringLiteral("E2ECOPYFRONT"),
                     QStringLiteral("E2ECOPYBACK")), qPrintable(m_failure));

    ReviewerView reviewer(&backend);
    reviewer.setMediaDirectory(seeded.dir + QStringLiteral("/media"));
    reviewer.resize(900, 600);
    reviewer.show();
    QVERIFY2(reviewer.start(seeded.deckId), qPrintable(m_failure));
    CardHost *card = bringUpHost(&reviewer);
    QVERIFY2(card != nullptr, qPrintable(m_failure));
    QVERIFY2(waitQa(card, QStringLiteral("E2ECOPYFRONT"), QString(), 30000), qPrintable(m_failure));

    QString error;
    const QVector<qint64> ids = backend.searchCards(QStringLiteral("E2ECOPYFRONT"), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(ids.size(), 1);
    const CardFullData full = backend.cardFull(ids.first(), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    const NoteData note = backend.note(full.noteId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));

    // B38：菜单项把当前笔记的类型和字段原样交给壳层，壳层再用它们预填新增笔记。
    QSignalSpy spy(&reviewer, &ReviewerView::copyNoteRequested);
    QPushButton *more = buttonByObjectName(&reviewer, QStringLiteral("reviewMore"));
    QVERIFY2(more != nullptr, "no more button");
    QAction *copyAction = actionWithText(more->menu(), QStringLiteral("复制到新笔记…"));
    QVERIFY2(copyAction != nullptr, "no 复制到新笔记… entry under the more menu");
    copyAction->trigger();

    QCOMPARE(spy.count(), 1);
    QCOMPARE(spy.at(0).at(0).toLongLong(), note.notetypeId);
    QCOMPARE(spy.at(0).at(1).toStringList(), note.fields);

    // B41：`E` 的菜单入口同样把当前笔记 id 交给壳层去编辑。
    QSignalSpy editSpy(&reviewer, &ReviewerView::editNoteRequested);
    QAction *editAction = actionWithText(more->menu(), QStringLiteral("编辑笔记…"));
    QVERIFY2(editAction != nullptr, "no 编辑笔记… entry under the more menu");
    editAction->trigger();
    QCOMPARE(editSpy.count(), 1);
    QCOMPARE(editSpy.at(0).at(0).toLongLong(), full.noteId);

    QVERIFY2(m_dialogs.isEmpty(), qPrintable(m_dialogs.join(QStringLiteral(" ; "))));
    backend.shutdown();
}

void TestWindowE2E::addNotePrefillFillsFieldsAndSaves()
{
    AnkiBackend backend;
    Seeded seeded;
    QVERIFY2(seed(backend, QStringLiteral("prefill"), QStringLiteral("E2EDeckPrefill"), &seeded),
             qPrintable(m_failure));
    QString error;
    const QStringList names = backend.notetypeFieldNames(seeded.notetypeId, &error);
    QVERIFY2(names.size() >= 2, qPrintable(error));

    AddNoteDialog dialog(&backend);
    dialog.resize(520, 420);
    dialog.show();
    QTest::qWait(200);

    // 字段按 HTML 传入（复习器里就是 HTML），预填后应变成可编辑纯文本。
    dialog.prefill(seeded.notetypeId,
                   {QStringLiteral("<b>E2EPREFFRONT</b><br>second"),
                    QStringLiteral("E2EPREFBACK")});
    QTest::qWait(50);
    const auto editors = dialog.findChildren<QPlainTextEdit *>();
    QCOMPARE(editors.size(), names.size());
    QVERIFY2(editors.at(0)->toPlainText().contains(QStringLiteral("E2EPREFFRONT")),
             qPrintable(editors.at(0)->toPlainText()));
    QVERIFY2(editors.at(0)->toPlainText().contains(QStringLiteral("second")),
             qPrintable(editors.at(0)->toPlainText()));
    QVERIFY2(editors.at(1)->toPlainText().contains(QStringLiteral("E2EPREFBACK")),
             qPrintable(editors.at(1)->toPlainText()));

    QPushButton *save = nullptr;
    for (QPushButton *button : dialog.findChildren<QPushButton *>()) {
        if (button->text() == QStringLiteral("保存")) {
            save = button;
        }
    }
    QVERIFY2(save != nullptr, "no 保存 button in the add-note dialog");
    save->click();
    QCOMPARE(dialog.addedCount(), 1);

    const QVector<qint64> ids = backend.searchCards(QStringLiteral("E2EPREFFRONT"), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(ids.size() >= 1);
    QVERIFY2(m_dialogs.isEmpty(), qPrintable(m_dialogs.join(QStringLiteral(" ; "))));
    backend.shutdown();
}

void TestWindowE2E::editNoteDialogSavesFields()
{
    AnkiBackend backend;
    Seeded seeded;
    QVERIFY2(seed(backend, QStringLiteral("editnote"), QStringLiteral("E2EDeckEditNote"),
                  &seeded), qPrintable(m_failure));
    QVERIFY2(addCard(backend, seeded, QStringLiteral("E2EEDITFRONT"),
                     QStringLiteral("E2EEDITBACK")), qPrintable(m_failure));

    QString error;
    const QVector<qint64> ids = backend.searchCards(QStringLiteral("E2EEDITFRONT"), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(ids.size(), 1);
    const CardFullData full = backend.cardFull(ids.first(), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));

    EditNoteDialog dialog(&backend, full.noteId);
    dialog.resize(520, 420);
    dialog.show();
    QTest::qWait(200);
    const auto editors = dialog.findChildren<QPlainTextEdit *>();
    QVERIFY(!editors.isEmpty());
    QVERIFY2(editors.at(0)->toPlainText().contains(QStringLiteral("E2EEDITFRONT")),
             qPrintable(editors.at(0)->toPlainText()));
    editors.at(0)->setPlainText(QStringLiteral("E2EEDITFRONT2"));

    // 编辑既有笔记与新增对话框保持同一套双链入口。
    QVERIFY2(dialog.findChild<QPushButton *>(QStringLiteral("editInsertCardLink")) != nullptr,
             "edit dialog lost the insert-card-link entry");
    QVERIFY2(dialog.findChild<QPushButton *>(QStringLiteral("editInsertNoteLink")) != nullptr,
             "edit dialog lost the insert-note-link entry");

    QPushButton *save = nullptr;
    for (QPushButton *button : dialog.findChildren<QPushButton *>()) {
        if (button->text() == QStringLiteral("保存")) {
            save = button;
        }
    }
    QVERIFY2(save != nullptr, "no 保存 button in the edit-note dialog");
    save->click();

    const NoteData updated = backend.note(full.noteId, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(updated.fields.at(0).contains(QStringLiteral("E2EEDITFRONT2")),
             qPrintable(updated.fields.at(0)));
    QVERIFY2(!backend.undoStatus(&error).isEmpty(), qPrintable(error));

    const QVector<qint64> found = backend.searchCards(QStringLiteral("E2EEDITFRONT2"), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(found.size() >= 1);
    QVERIFY2(m_dialogs.isEmpty(), qPrintable(m_dialogs.join(QStringLiteral(" ; "))));
    backend.shutdown();
}

void TestWindowE2E::browserRowClickPreviewsAndFlipShowsBack()
{
    AnkiBackend backend;
    Seeded seeded;
    QVERIFY2(seed(backend, QStringLiteral("browse"), QStringLiteral("E2EDeckBrowse"), &seeded),
             qPrintable(m_failure));
    QVERIFY2(addCard(backend, seeded, QStringLiteral("E2EBROWSEFRONT"),
                     QStringLiteral("E2EBROWSEBACK")), qPrintable(m_failure));

    BrowserView browser(&backend);
    browser.setMediaDirectory(seeded.dir + QStringLiteral("/media"));
    browser.resize(900, 600);
    browser.show();
    browser.browse(QStringLiteral("deck:*"));

    auto *table = browser.findChild<QTableWidget *>();
    QVERIFY2(table != nullptr, "no QTableWidget in the browser view");
    QCOMPARE(table->rowCount(), 1);
    QCOMPARE(table->columnCount(), 4);
    QVERIFY2(table->item(0, 0)->text().contains(QStringLiteral("E2EBROWSEFRONT")),
             qPrintable(QStringLiteral("sort field cell was: %1").arg(table->item(0, 0)->text())));
    QVERIFY2(table->item(0, 3)->text().contains(QStringLiteral("E2EDeckBrowse")),
             qPrintable(QStringLiteral("deck cell was: %1").arg(table->item(0, 3)->text())));
    QLabel *status = labelWithText(&browser, QStringLiteral("共"));
    QVERIFY2(status != nullptr && status->text().contains(QStringLiteral("共 1 条")),
             qPrintable(QStringLiteral("count label was: %1")
                            .arg(status ? status->text() : QStringLiteral("<missing>"))));

    CardHost *card = bringUpHost(&browser);
    QVERIFY2(card != nullptr, qPrintable(m_failure));

    QTest::mouseClick(table->viewport(), Qt::LeftButton, Qt::NoModifier,
                      table->visualItemRect(table->item(0, 0)).center());
    QVERIFY2(waitQa(card, QStringLiteral("E2EBROWSEFRONT"), QStringLiteral("E2EBROWSEBACK"), 30000),
             qPrintable(QStringLiteral("clicking the row did not preview the question: %1")
                            .arg(m_failure)));

    QPushButton *flip = visibleButtonWithText(&browser, QStringLiteral("显示答案"));
    QVERIFY2(flip != nullptr, "no flip button after selecting a row");
    QTest::mouseClick(flip, Qt::LeftButton);
    QVERIFY2(waitQa(card, QStringLiteral("E2EBROWSEBACK"), QString(), 30000),
             qPrintable(QStringLiteral("the flip button did not show the answer: %1")
                            .arg(m_failure)));
    QVERIFY2(flip->text().contains(QStringLiteral("显示问题")),
             qPrintable(QStringLiteral("flip button text stayed: %1").arg(flip->text())));

    QVERIFY2(m_dialogs.isEmpty(), qPrintable(m_dialogs.join(QStringLiteral(" ; "))));
    backend.shutdown();
}

void TestWindowE2E::browserSearchFiltersRowsAndTintsFlaggedRow()
{
    AnkiBackend backend;
    Seeded seeded;
    QVERIFY2(seed(backend, QStringLiteral("filter"), QStringLiteral("E2EDeckFilter"), &seeded),
             qPrintable(m_failure));
    QVERIFY2(addCard(backend, seeded, QStringLiteral("E2EALPHA"), QStringLiteral("E2EALPHABACK")),
             qPrintable(m_failure));
    QVERIFY2(addCard(backend, seeded, QStringLiteral("E2EOMEGA"), QStringLiteral("E2EOMEGABACK")),
             qPrintable(m_failure));

    QString error;
    const QVector<qint64> alphaIds = backend.searchCards(QStringLiteral("E2EALPHA"), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(alphaIds.size(), 1);
    const QVector<qint64> omegaIds = backend.searchCards(QStringLiteral("E2EOMEGA"), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(omegaIds.size(), 1);
    QVERIFY2(backend.setActiveBrowserColumns({QStringLiteral("noteFld"), QStringLiteral("template"),
                                              QStringLiteral("cardDue"), QStringLiteral("deck")},
                                             &error),
             qPrintable(error));
    QVERIFY2(backend.setFlag(alphaIds.first(), 1, &error), qPrintable(error));
    const BrowserRowData alphaRowData = backend.browserRowForId(alphaIds.first(), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    const BrowserRowData omegaRowData = backend.browserRowForId(omegaIds.first(), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    qDebug() << "browser row colors (red-flagged / clean):" << alphaRowData.color
             << omegaRowData.color;

    BrowserView browser(&backend);
    browser.setMediaDirectory(seeded.dir + QStringLiteral("/media"));
    browser.resize(900, 600);
    browser.show();
    browser.browse(QStringLiteral("deck:*"));

    auto *table = browser.findChild<QTableWidget *>();
    QVERIFY2(table != nullptr, "no QTableWidget in the browser view");
    QCOMPARE(table->rowCount(), 2);

    int alphaRow = -1;
    for (int row = 0; row < table->rowCount(); ++row) {
        if (table->item(row, 0)->text().contains(QStringLiteral("E2EALPHA"))) {
            alphaRow = row;
        }
    }
    QVERIFY2(alphaRow >= 0, "the flagged card is not listed");
    const int cleanRow = alphaRow == 0 ? 1 : 0;
    QVERIFY2(table->item(alphaRow, 0)->background().style() != Qt::NoBrush,
             "the flagged row carries no tint");
    QVERIFY2(table->item(cleanRow, 0)->background().style() == Qt::NoBrush,
             "the clean row is tinted anyway");
    qDebug() << "flagged row background rgb:" << table->item(alphaRow, 0)->background().color().name();

    auto *search = browser.findChild<QLineEdit *>();
    QVERIFY2(search != nullptr, "no search field");

    // The 搜索 button path.
    search->setText(QStringLiteral("E2EOMEGA"));
    QPushButton *go = visibleButtonWithText(&browser, QStringLiteral("搜索"));
    QVERIFY2(go != nullptr, "no search button");
    QTest::mouseClick(go, Qt::LeftButton);
    QCOMPARE(table->rowCount(), 1);
    QVERIFY2(table->item(0, 0)->text().contains(QStringLiteral("E2EOMEGA")),
             qPrintable(QStringLiteral("button search row was: %1").arg(table->item(0, 0)->text())));

    // The returnPressed path.
    search->setText(QStringLiteral("E2EALPHA"));
    QTest::keyClick(search, Qt::Key_Return);
    QCOMPARE(table->rowCount(), 1);
    QVERIFY2(table->item(0, 0)->text().contains(QStringLiteral("E2EALPHA")),
             qPrintable(QStringLiteral("enter-key search row was: %1").arg(table->item(0, 0)->text())));
    // The tint must follow the reloaded row, not the previous table content.
    QVERIFY2(table->item(0, 0)->background().style() != Qt::NoBrush,
             "the reloaded flagged row lost its tint");

    // Control: a query matching nothing really empties the table.
    search->setText(QStringLiteral("E2EZZZNOSUCHCARD"));
    QTest::mouseClick(go, Qt::LeftButton);
    QCOMPARE(table->rowCount(), 0);
    QLabel *status = labelWithText(&browser, QStringLiteral("共"));
    QVERIFY2(status != nullptr && status->text().contains(QStringLiteral("共 0 条")),
             qPrintable(QStringLiteral("count label was: %1")
                            .arg(status ? status->text() : QStringLiteral("<missing>"))));

    search->setText(QStringLiteral("deck:*"));
    QTest::keyClick(search, Qt::Key_Return);
    QCOMPARE(table->rowCount(), 2);

    QVERIFY2(m_dialogs.isEmpty(), qPrintable(m_dialogs.join(QStringLiteral(" ; "))));
    backend.shutdown();
}

// B30 · 保存搜索 + 搜索历史，真实窗口：搜索要落进「最近搜索」，保存的搜索要
// 真的写进集合的 config 表（官方那个 savedFilters 键），并能从菜单里应用和删除。
void TestWindowE2E::browserSavedSearchAndHistoryRoundTrip()
{
    AnkiBackend backend;
    Seeded seeded;
    QVERIFY2(seed(backend, QStringLiteral("savedsearch"), QStringLiteral("E2EDeckSavedSearch"), &seeded),
             qPrintable(m_failure));
    QVERIFY2(addCard(backend, seeded, QStringLiteral("E2ESAVEDALPHA"), QStringLiteral("E2ESAVEDBACK")),
             qPrintable(m_failure));

    // 历史写到临时 ini，绝不碰用户自己的偏好。
    QTemporaryDir historyDir;
    QVERIFY(historyDir.isValid());

    BrowserView browser(&backend);
    browser.setMediaDirectory(seeded.dir + QStringLiteral("/media"));
    browser.setSearchHistoryFile(historyDir.filePath(QStringLiteral("history.ini")));
    browser.resize(900, 600);
    browser.show();
    browser.browse(QStringLiteral("deck:*"));

    auto *table = browser.findChild<QTableWidget *>();
    QVERIFY2(table != nullptr, "no QTableWidget in the browser view");

    auto *historyButton = browser.findChild<QToolButton *>(QStringLiteral("browserSearchHistory"));
    QVERIFY2(historyButton != nullptr, "no search history button");
    QVERIFY2(historyButton->menu() != nullptr, "the history button has no menu");

    // 搜索一次，查询要进「最近搜索」
    auto *search = browser.findChild<QLineEdit *>();
    QVERIFY2(search != nullptr, "no search field");
    search->setText(QStringLiteral("E2ESAVEDALPHA"));
    QPushButton *go = visibleButtonWithText(&browser, QStringLiteral("搜索"));
    QVERIFY2(go != nullptr, "no search button");
    QTest::mouseClick(go, Qt::LeftButton);
    QCOMPARE(table->rowCount(), 1);

    bool historyHasQuery = false;
    for (QAction *action : historyButton->menu()->actions()) {
        if (action->text() == QStringLiteral("E2ESAVEDALPHA")) {
            historyHasQuery = true;
        }
    }
    QVERIFY2(historyHasQuery, "the search did not reach the history menu");

    // 保存当前搜索：走真实的模态对话框
    auto *savedButton = browser.findChild<QToolButton *>(QStringLiteral("browserSavedSearches"));
    QVERIFY2(savedButton != nullptr, "no saved searches button");
    QVERIFY2(savedButton->menu() != nullptr, "the saved searches button has no menu");
    QAction *saveAction = actionWithText(savedButton->menu(), QStringLiteral("保存当前搜索…"));
    QVERIFY2(saveAction != nullptr, "no 保存当前搜索 entry");

    const QString savedName = QStringLiteral("E2E 保存的搜索");
    QTimer::singleShot(300, this, [this, savedName]() {
        QWidget *modal = QApplication::activeModalWidget();
        if (!modal) {
            return;
        }
        auto *name = modal->findChild<QLineEdit *>(QStringLiteral("saveSearchName"));
        if (name) {
            name->setText(savedName);
        }
        auto *box = modal->findChild<QDialogButtonBox *>();
        if (box) {
            box->button(QDialogButtonBox::Save)->click();
        }
    });
    saveAction->trigger();

    // 保存搜索进了集合的 config 表，用的是官方那个键
    SavedSearchStore store(&backend);
    QString error;
    const QMap<QString, QString> saved = store.load(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(saved.value(savedName), QStringLiteral("E2ESAVEDALPHA"));

    // 菜单里能看到这条保存搜索，并能从子菜单里应用
    QAction *entryAction = actionWithText(savedButton->menu(), savedName);
    QVERIFY2(entryAction != nullptr, "the saved search is not listed");
    QMenu *entry = entryAction->menu();
    QVERIFY2(entry != nullptr, "the saved search has no submenu");
    QAction *apply = actionWithText(entry, QStringLiteral("应用"));
    QVERIFY2(apply != nullptr, "no 应用 entry under the saved search");

    search->setText(QStringLiteral("deck:*"));
    QTest::keyClick(search, Qt::Key_Return);
    QCOMPARE(table->rowCount(), 1);

    apply->trigger();
    QCOMPARE(search->text(), QStringLiteral("E2ESAVEDALPHA"));
    QCOMPARE(table->rowCount(), 1);

    // 删除：菜单里的子项和集合里的记录都要跟着没
    QAction *entryAgain = actionWithText(savedButton->menu(), savedName);
    QVERIFY2(entryAgain != nullptr, "the saved search vanished from the menu");
    QAction *remove = actionWithText(entryAgain->menu(), QStringLiteral("删除"));
    QVERIFY2(remove != nullptr, "no 删除 entry under the saved search");
    remove->trigger();

    const QMap<QString, QString> afterRemove = store.load(&error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(!afterRemove.contains(savedName), "the saved search is still in the collection config");

    QVERIFY2(m_dialogs.isEmpty(), qPrintable(m_dialogs.join(QStringLiteral(" ; "))));
    backend.shutdown();
}

// B17 · Speed Focus Mode, real window: a 1-second question limit must reveal
// the answer with no input at all, and a 1-second answer limit with auto-answer
// must rate the card and fetch the next one. The control arm turns the policy
// off and proves the next card then waits for the user.
void TestWindowE2E::speedFocusAutoRevealsThenAutoAnswers()
{
    AnkiBackend backend;
    Seeded seeded;
    QVERIFY2(seed(backend, QStringLiteral("speedfocus"), QStringLiteral("E2EDeckSpeed"), &seeded),
             qPrintable(m_failure));
    QVERIFY2(addCard(backend, seeded, QStringLiteral("E2ESPEEDFRONT1"),
                     QStringLiteral("E2ESPEEDBACK1")), qPrintable(m_failure));
    QVERIFY2(addCard(backend, seeded, QStringLiteral("E2ESPEEDFRONT2"),
                     QStringLiteral("E2ESPEEDBACK2")), qPrintable(m_failure));

    ReviewerView reviewer(&backend);
    reviewer.setMediaDirectory(seeded.dir + QStringLiteral("/media"));
    reviewer.resize(900, 600);
    reviewer.show();
    QVERIFY2(reviewer.start(seeded.deckId), qPrintable(m_failure));
    CardHost *card = bringUpHost(&reviewer);
    QVERIFY2(card != nullptr, qPrintable(m_failure));
    QVERIFY2(waitQa(card, QStringLiteral("E2ESPEEDFRONT1"), QStringLiteral("E2ESPEEDBACK1"), 30000),
             qPrintable(m_failure));
    QVERIFY2(!visibleButtonWithText(&reviewer, QStringLiteral("(3)")),
             "an ease button is visible before any reveal");

    addons::SpeedFocusPolicy policy;
    policy.enabled = true;
    policy.questionSecs = 1;
    policy.answerSecs = 1;
    policy.autoAnswer = true;
    policy.autoRating = 3;
    reviewer.applySpeedFocusPolicy(policy);

    // No key, no click: the countdown alone must flip the card.
    QVERIFY2(waitQa(card, QStringLiteral("E2ESPEEDBACK1"), QString(), 15000),
             qPrintable(QStringLiteral("speed focus did not auto-reveal: %1").arg(m_failure)));

    // Observe the auto-answer on the native counter, not the next card's DOM:
    // WebView render latency can exceed the 1-second answer limit, and waiting
    // for the DOM would let the still-enabled policy flip the second card too.
    QLabel *status = labelWithText(&reviewer, QStringLiteral("已答"));
    QVERIFY2(status != nullptr, "no status label");
    QElapsedTimer answerWait;
    answerWait.start();
    while (!status->text().contains(QStringLiteral("已答 1")) && answerWait.elapsed() < 15000) {
        QTest::qWait(100);
    }
    QVERIFY2(status->text().contains(QStringLiteral("已答 1")),
             qPrintable(QStringLiteral("speed focus did not auto-answer: %1").arg(status->text())));
    reviewer.applySpeedFocusPolicy(addons::SpeedFocusPolicy{}); // stop the cascade

    QVERIFY2(waitQa(card, QStringLiteral("E2ESPEEDFRONT2"), QStringLiteral("E2ESPEEDBACK2"), 30000),
             qPrintable(QStringLiteral("second card did not arrive question-first: %1").arg(m_failure)));

    // Control: with the policy off the second card stays on the question face
    // well past both limits, so the reveal above really came from the policy.
    QTest::qWait(2500);
    QVERIFY2(!visibleButtonWithText(&reviewer, QStringLiteral("(3)")),
             "policy is off but an ease button appeared anyway");
    QVERIFY2(visibleButtonWithText(&reviewer, QStringLiteral("显示答案")) != nullptr,
             "policy is off but the show-answer button vanished");
    QVERIFY2(waitQa(card, QStringLiteral("E2ESPEEDFRONT2"), QStringLiteral("E2ESPEEDBACK2"), 3000),
             qPrintable(QStringLiteral("control card flipped without the policy: %1").arg(m_failure)));

    QVERIFY2(m_dialogs.isEmpty(), qPrintable(m_dialogs.join(QStringLiteral(" ; "))));
    backend.shutdown();
}

// B18 · Frozen Fields, real dialog: pinning a field keeps its value after
// saving and the dialog stays open for the next note; unpinning restores the
// old clear-and-close behaviour. Registry keys written here are removed again
// so the gate leaves the user's settings untouched.
void TestWindowE2E::frozenFieldsKeepPinnedValueAcrossAdds()
{
    AnkiBackend backend;
    Seeded seeded;
    QVERIFY2(seed(backend, QStringLiteral("frozen"), QStringLiteral("E2EDeckFrozen"), &seeded),
             qPrintable(m_failure));
    QString error;
    const QStringList names = backend.notetypeFieldNames(seeded.notetypeId, &error);
    QVERIFY2(names.size() >= 2, qPrintable(QStringLiteral("need >=2 fields: %1").arg(error)));

    QSettings prefs(QStringLiteral("PT123123"), QStringLiteral("Anki Qt"));
    const QString pinKey = addons::frozenFieldKey(seeded.notetypeId, names.at(0));
    const QString valKey = addons::frozenValueKey(seeded.notetypeId, names.at(0));
    prefs.remove(pinKey);
    prefs.remove(valKey);
    struct RegistryGuard
    {
        QSettings &prefs;
        QString pinKey;
        QString valKey;
        ~RegistryGuard()
        {
            prefs.remove(pinKey);
            prefs.remove(valKey);
        }
    } guard{prefs, pinKey, valKey};

    AddNoteDialog dialog(&backend);
    dialog.resize(520, 420);
    dialog.show(); // non-modal on purpose: the watchdog closes modal dialogs
    QTest::qWait(200);

    // The reused e2e collection may carry extra notetypes, so select the
    // seeded one explicitly instead of assuming combo index 0 is Basic.
    QComboBox *notetypeCombo = nullptr;
    for (QComboBox *combo : dialog.findChildren<QComboBox *>()) {
        if (combo->findData(seeded.notetypeId) >= 0) {
            notetypeCombo = combo;
        }
    }
    QVERIFY2(notetypeCombo != nullptr, "no notetype combo holding the seeded notetype");
    notetypeCombo->setCurrentIndex(notetypeCombo->findData(seeded.notetypeId));
    QTest::qWait(100);

    const auto editors = dialog.findChildren<QPlainTextEdit *>();
    QCOMPARE(editors.size(), names.size());
    QVector<QPushButton *> pins;
    for (QPushButton *button : dialog.findChildren<QPushButton *>()) {
        if (button->text() == QStringLiteral("固定")) {
            pins.push_back(button);
        }
    }
    QCOMPARE(pins.size(), names.size());
    QVERIFY2(!pins.at(0)->isChecked(), "pin survived the registry cleanup");

    editors.at(0)->setPlainText(QStringLiteral("E2EFROZENFRONT"));
    editors.at(1)->setPlainText(QStringLiteral("E2EFROZENBACK1"));
    QTest::mouseClick(pins.at(0), Qt::LeftButton);
    QVERIFY2(pins.at(0)->isChecked(), "clicking the pin did not check it");

    QPushButton *save = visibleButtonWithText(&dialog, QStringLiteral("保存"));
    QVERIFY2(save != nullptr, "no save button");
    QTest::mouseClick(save, Qt::LeftButton);
    QTest::qWait(200);

    QVERIFY2(dialog.isVisible(), "frozen mode closed the dialog after saving");
    QCOMPARE(dialog.addedCount(), 1);
    QCOMPARE(editors.at(0)->toPlainText(), QStringLiteral("E2EFROZENFRONT"));
    QVERIFY2(editors.at(1)->toPlainText().isEmpty(), "the unpinned field was not cleared");
    QVERIFY2(labelWithText(&dialog, QStringLiteral("已添加 1 条")) != nullptr,
             "no saved-count hint after the first add");

    editors.at(1)->setPlainText(QStringLiteral("E2EFROZENBACK2"));
    QTest::mouseClick(save, Qt::LeftButton);
    QTest::qWait(200);
    QCOMPARE(dialog.addedCount(), 2);
    QCOMPARE(editors.at(0)->toPlainText(), QStringLiteral("E2EFROZENFRONT"));
    QCOMPARE(backend.searchNotes(QStringLiteral("E2EFROZENFRONT"), &error).size(), 2);

    // Control: unpinned, saving clears every field and closes the dialog,
    // exactly the pre-B18 behaviour.
    QTest::mouseClick(pins.at(0), Qt::LeftButton);
    QVERIFY2(!pins.at(0)->isChecked(), "second click did not unpin");
    editors.at(0)->setPlainText(QStringLiteral("E2EFROZENLATE"));
    editors.at(1)->setPlainText(QStringLiteral("E2EFROZENLATEBACK"));
    QTest::mouseClick(save, Qt::LeftButton);
    QTest::qWait(200);
    QVERIFY2(!dialog.isVisible(), "unpinned save did not close the dialog");
    QCOMPARE(dialog.addedCount(), 3);
    // the third note's front differs, so count the whole E2EFROZEN* family
    QCOMPARE(backend.searchNotes(QStringLiteral("E2EFROZEN*"), &error).size(), 3);

    QVERIFY2(m_dialogs.isEmpty(), qPrintable(m_dialogs.join(QStringLiteral(" ; "))));
    backend.shutdown();
}

// B20 · Find & Replace, real dialog + real update_notes: a no-match preview
// must leave apply disabled, a matching preview must state the exact counts,
// apply must rewrite only the matched notes and refresh the table, and the
// whole change must be undoable (skip_undo_entry = false on the wire).
void TestWindowE2E::findReplacePreviewsAppliesAndUndoes()
{
    AnkiBackend backend;
    Seeded seeded;
    QVERIFY2(seed(backend, QStringLiteral("replace"), QStringLiteral("E2EDeckReplace"), &seeded),
             qPrintable(m_failure));
    QVERIFY2(addCard(backend, seeded, QStringLiteral("E2EREPLACEME"),
                     QStringLiteral("E2EREPLBACK1")), qPrintable(m_failure));
    QVERIFY2(addCard(backend, seeded, QStringLiteral("E2EREPLACEME"),
                     QStringLiteral("E2EREPLBACK2")), qPrintable(m_failure));

    BrowserView browser(&backend);
    browser.resize(900, 600);
    browser.show();
    browser.browse(QStringLiteral("deck:*"));
    auto *table = browser.findChild<QTableWidget *>();
    QVERIFY2(table != nullptr, "no QTableWidget in the browser view");
    QCOMPARE(table->rowCount(), 2);
    table->clearSelection();
    table->setCurrentCell(-1, -1); // no row selected → scope is the whole list

    QPushButton *open = buttonByObjectName(&browser, QStringLiteral("browserReplace"));
    QVERIFY2(open != nullptr, "no find&replace button");

    QString controlStatus;
    QString previewStatus;
    bool controlApplyDisabled = false;
    bool applied = false;
    // exec() blocks inside the click below; drive the dialog from a timer that
    // fires in its modal loop. The watchdog exempts objectName "findReplace".
    QTimer::singleShot(500, this, [&]() {
        auto *dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dlg) {
            return;
        }
        auto *find = dlg->findChild<QLineEdit *>(QStringLiteral("frFind"));
        auto *repl = dlg->findChild<QLineEdit *>(QStringLiteral("frReplace"));
        auto *status = dlg->findChild<QLabel *>(QStringLiteral("frStatus"));
        auto *previewBtn = dlg->findChild<QPushButton *>(QStringLiteral("frPreviewBtn"));
        auto *applyBtn = dlg->findChild<QPushButton *>(QStringLiteral("frApply"));
        if (!find || !repl || !status || !previewBtn || !applyBtn) {
            dlg->reject();
            return;
        }
        find->setText(QStringLiteral("E2EZZZNOMATCH"));
        repl->setText(QStringLiteral("X"));
        QTest::mouseClick(previewBtn, Qt::LeftButton);
        controlStatus = status->text();
        controlApplyDisabled = !applyBtn->isEnabled();

        find->setText(QStringLiteral("E2EREPLACEME"));
        repl->setText(QStringLiteral("E2EREPLACED"));
        QTest::mouseClick(previewBtn, Qt::LeftButton);
        previewStatus = status->text();
        applied = applyBtn->isEnabled();
        if (applied) {
            QTest::mouseClick(applyBtn, Qt::LeftButton);
        } else {
            dlg->reject();
        }
    });
    QTest::mouseClick(open, Qt::LeftButton);

    QCOMPARE(controlStatus, QStringLiteral("没有匹配，未做任何改动。"));
    QVERIFY2(controlApplyDisabled, "apply was enabled for a no-match preview");
    QCOMPARE(previewStatus, QStringLiteral("将修改 2 条笔记，共 2 处。"));
    QVERIFY2(applied, "apply stayed disabled for a matching preview");

    QString error;
    QCOMPARE(backend.searchNotes(QStringLiteral("E2EREPLACEME"), &error).size(), 0);
    const QVector<qint64> noteIds = backend.searchNotes(QStringLiteral("E2EREPLACED"), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(noteIds.size(), 2);
    for (qint64 noteId : noteIds) {
        const NoteData note = backend.note(noteId, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(note.fields.at(0), QStringLiteral("E2EREPLACED"));
    }
    QVERIFY2(table->item(0, 0)->text().contains(QStringLiteral("E2EREPLACED")),
             qPrintable(QStringLiteral("applied() did not refresh the table: %1")
                            .arg(table->item(0, 0)->text())));

    // Undo through the same backend entry the reviewer's Ctrl+Z uses.
    QVERIFY2(backend.undo(&error), qPrintable(error));
    QCOMPARE(backend.searchNotes(QStringLiteral("E2EREPLACEME"), &error).size(), 2);
    QCOMPARE(backend.searchNotes(QStringLiteral("E2EREPLACED"), &error).size(), 0);

    QVERIFY2(m_dialogs.isEmpty(), qPrintable(m_dialogs.join(QStringLiteral(" ; "))));
    backend.shutdown();
}

// B22 · Quick formatting, real dialog: the toolbar wraps the live selection,
// keeps it selected for the next wrap, cloze numbers climb per field, and the
// formatted text survives the save path into the collection.
void TestWindowE2E::editorToolbarWrapsSelectionAndSaves()
{
    AnkiBackend backend;
    Seeded seeded;
    QVERIFY2(seed(backend, QStringLiteral("format"), QStringLiteral("E2EDeckFormat"), &seeded),
             qPrintable(m_failure));

    AddNoteDialog dialog(&backend);
    dialog.resize(520, 420);
    dialog.show(); // non-modal on purpose: the watchdog closes modal dialogs
    QTest::qWait(200);
    QComboBox *notetypeCombo = nullptr;
    for (QComboBox *combo : dialog.findChildren<QComboBox *>()) {
        if (combo->findData(seeded.notetypeId) >= 0) {
            notetypeCombo = combo;
        }
    }
    QVERIFY2(notetypeCombo != nullptr, "no notetype combo holding the seeded notetype");
    notetypeCombo->setCurrentIndex(notetypeCombo->findData(seeded.notetypeId));
    QTest::qWait(100);

    const auto editors = dialog.findChildren<QPlainTextEdit *>();
    QVERIFY2(editors.size() >= 2, "need >=2 field editors");
    QPlainTextEdit *front = editors.at(0);
    front->setPlainText(QStringLiteral("hello world"));
    front->setFocus();
    QTest::qWait(100);
    QTextCursor cursor = front->textCursor();
    cursor.setPosition(6);
    cursor.setPosition(11, QTextCursor::KeepAnchor);
    front->setTextCursor(cursor);

    QPushButton *bold = buttonByObjectName(&dialog, QStringLiteral("fmtBold"));
    QPushButton *italic = buttonByObjectName(&dialog, QStringLiteral("fmtItalic"));
    QPushButton *highlight = buttonByObjectName(&dialog, QStringLiteral("fmtHighlight"));
    QPushButton *cloze = buttonByObjectName(&dialog, QStringLiteral("fmtCloze"));
    QVERIFY2(bold && italic && highlight && cloze, "formatting toolbar button missing");

    QTest::mouseClick(bold, Qt::LeftButton);
    QCOMPARE(front->toPlainText(), QStringLiteral("hello <b>world</b>"));
    QCOMPARE(front->textCursor().selectedText(), QStringLiteral("world"));
    QCOMPARE(front->textCursor().selectionStart(), 9);

    QTest::mouseClick(italic, Qt::LeftButton);
    QCOMPARE(front->toPlainText(), QStringLiteral("hello <b><i>world</i></b>"));
    QTest::mouseClick(highlight, Qt::LeftButton);
    QCOMPARE(front->toPlainText(), QStringLiteral("hello <b><i><mark>world</mark></i></b>"));
    QCOMPARE(front->textCursor().selectedText(), QStringLiteral("world"));

    QTest::mouseClick(cloze, Qt::LeftButton);
    QCOMPARE(front->toPlainText(),
             QStringLiteral("hello <b><i><mark>{{c1::world}}</mark></i></b>"));
    // selection survived the first cloze, so the second wraps it again at c2
    QTest::mouseClick(cloze, Qt::LeftButton);
    QCOMPARE(front->toPlainText(),
             QStringLiteral("hello <b><i><mark>{{c1::{{c2::world}}}}</mark></i></b>"));

    editors.at(1)->setPlainText(QStringLiteral("E2EFMTBACK"));
    QPushButton *save = visibleButtonWithText(&dialog, QStringLiteral("保存"));
    QVERIFY2(save != nullptr, "no save button");
    QTest::mouseClick(save, Qt::LeftButton);
    QTest::qWait(200);
    QVERIFY2(!dialog.isVisible(), "save did not close the dialog");

    QString error;
    const QVector<qint64> noteIds = backend.searchNotes(QStringLiteral("E2EFMTBACK"), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(noteIds.size(), 1);
    const NoteData note = backend.note(noteIds.first(), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(note.fields.at(0),
             QStringLiteral("hello <b><i><mark>{{c1::{{c2::world}}}}</mark></i></b>"));

    QVERIFY2(m_dialogs.isEmpty(), qPrintable(m_dialogs.join(QStringLiteral(" ; "))));
    backend.shutdown();
}

// B21 · Review ETA, real reviewer: a brand-new card has no timing history and
// must show no estimate; after the first answer the card returns through
// learn-ahead with a revlog sample, and the info line must carry 预计还需.
void TestWindowE2E::reviewerEtaAppearsAfterFirstAnswer()
{
    AnkiBackend backend;
    Seeded seeded;
    QVERIFY2(seed(backend, QStringLiteral("eta"), QStringLiteral("E2EDeckEta"), &seeded),
             qPrintable(m_failure));
    QVERIFY2(addCard(backend, seeded, QStringLiteral("E2EETAFRONT"),
                     QStringLiteral("E2EETABACK")), qPrintable(m_failure));

    ReviewerView reviewer(&backend);
    reviewer.setMediaDirectory(seeded.dir + QStringLiteral("/media"));
    reviewer.resize(900, 600);
    reviewer.show();
    QVERIFY2(reviewer.start(seeded.deckId), qPrintable(m_failure));
    CardHost *card = bringUpHost(&reviewer);
    QVERIFY2(card != nullptr, qPrintable(m_failure));
    QVERIFY2(waitQa(card, QStringLiteral("E2EETAFRONT"), QString(), 30000), qPrintable(m_failure));

    // Control: no revlog yet → no estimate on the new card's info line.
    QVERIFY2(labelWithText(&reviewer, QStringLiteral("新卡")) != nullptr,
             "no new-card info line before answering");
    QVERIFY2(labelWithText(&reviewer, QStringLiteral("预计还需")) == nullptr,
             "a new card with no history already shows an ETA");

    QPushButton *showAnswer = visibleButtonWithText(&reviewer, QStringLiteral("显示答案"));
    QVERIFY2(showAnswer != nullptr, "no show-answer button");
    QTest::mouseClick(showAnswer, Qt::LeftButton);
    QVERIFY2(waitQa(card, QStringLiteral("E2EETABACK"), QString(), 30000), qPrintable(m_failure));
    QPushButton *good = visibleButtonWithText(&reviewer, QStringLiteral("(3)"));
    QVERIFY2(good != nullptr, "no (3) ease button after the answer");
    QTest::mouseClick(good, Qt::LeftButton);

    // The 1-minute learning step comes back via learn-ahead; its info line
    // must now carry the estimate built from the answer just recorded.
    QElapsedTimer etaWait;
    etaWait.start();
    QLabel *eta = nullptr;
    while (!eta && etaWait.elapsed() < 30000) {
        eta = labelWithText(&reviewer, QStringLiteral("预计还需"));
        if (!eta) {
            QTest::qWait(100);
        }
    }
    QVERIFY2(eta != nullptr,
             qPrintable(QStringLiteral("no ETA after the first answer; dialogs: %1")
                            .arg(m_dialogs.join(QStringLiteral(" ; ")))));
    qDebug() << "eta info line:" << eta->text();
    QVERIFY2(eta->text().contains(QStringLiteral("最近")),
             qPrintable(QStringLiteral("ratings block missing: %1").arg(eta->text())));

    QVERIFY2(m_dialogs.isEmpty(), qPrintable(m_dialogs.join(QStringLiteral(" ; "))));
    backend.shutdown();
}

void TestWindowE2E::advancedColumnsAndTagChipsWireUp()
{
    // B27/B28: with the advanced-column switch on, the browser installs the
    // extra backend columns and grows its table; the reviewer emits tagClicked
    // with a quoted tag query. Restore the switches afterwards so the other
    // gates keep their default-4-column assumption.
    QSettings prefs(QStringLiteral("PT123123"), QStringLiteral("Anki Qt"));
    const bool oldColumns = prefs.value(QStringLiteral("addons/advancedBrowserColumns"), false).toBool();
    prefs.setValue(QStringLiteral("addons/advancedBrowserColumns"), true);

    // RAII: restore even on an early QVERIFY return, or later gates inherit the
    // 8-column setup and fail with a misleading column-count assertion.
    struct PrefGuard
    {
        QSettings &prefs;
        bool oldColumns;
        ~PrefGuard() { prefs.setValue(QStringLiteral("addons/advancedBrowserColumns"), oldColumns); }
    } guard{prefs, oldColumns};

    AnkiBackend backend;
    Seeded seeded;
    QVERIFY2(seed(backend, QStringLiteral("adv"), QStringLiteral("E2EDeckAdvanced"), &seeded),
             qPrintable(m_failure));
    QVERIFY2(addCard(backend, seeded, QStringLiteral("E2EADVFRONT"), QStringLiteral("E2EADVBACK")),
             qPrintable(m_failure));
    QString error;
    const QVector<qint64> cardIds = backend.searchCards(QStringLiteral("E2EADVFRONT"), &error);
    QVERIFY2(error.isEmpty() && cardIds.size() == 1, qPrintable(error));
    const qint64 noteId = backend.cardFull(cardIds.first(), &error).noteId;
    QVERIFY2(noteId > 0, qPrintable(error));
    QVERIFY2(backend.addNoteTags({noteId}, QStringLiteral("lang-en"), &error),
             qPrintable(error));

    BrowserView browser(&backend);
    browser.setMediaDirectory(seeded.dir + QStringLiteral("/media"));
    browser.resize(1100, 600);
    browser.show();
    browser.browse(QStringLiteral("deck:*"));
    auto *table = browser.findChild<QTableWidget *>();
    QVERIFY2(table != nullptr, "no QTableWidget in the browser view");
    QCOMPARE(table->columnCount(), 8); // 4 canonical + 4 advanced

    auto *maintenance = browser.findChild<QToolButton *>(QStringLiteral("browserMaintenance"));
    QVERIFY2(maintenance != nullptr, "no maintenance button");
    QVERIFY2(maintenance->menu() != nullptr, "the maintenance button has no menu");
    QVERIFY2(actionWithText(maintenance->menu(), QStringLiteral("检查媒体…")) != nullptr,
             "maintenance menu lost check-media");
    QVERIFY2(actionWithText(maintenance->menu(), QStringLiteral("立即备份…")) != nullptr,
             "maintenance menu lost create-backup");
    QVERIFY2(actionWithText(maintenance->menu(), QStringLiteral("清理未使用标签")) != nullptr,
             "maintenance menu lost clear-unused-tags");
    QVERIFY2(actionWithText(maintenance->menu(), QStringLiteral("查看标签树…")) != nullptr,
             "maintenance menu lost tag-tree");

    // The tag chip query is quoted so it stays literal data (spaces/regex safe).
    const QString query = addons::tagSearchQuery(QStringLiteral("lang-en"));
    QCOMPARE(query, QStringLiteral("tag:\"lang-en\""));
    QVERIFY2(backend.note(noteId, &error).tags.contains(QStringLiteral("lang-en")),
             qPrintable(error));
    backend.shutdown();
}

void TestWindowE2E::fsrsAndExamPlanBackendRoundTrip()
{
    // B24/B26: prove the newly wired backend calls really mutate a collection,
    // not just compile. rslib set_due_date takes an ABSOLUTE day spec; the deck
    // config round trips must preserve each other's fields.
    AnkiBackend backend;
    Seeded seeded;
    QVERIFY2(seed(backend, QStringLiteral("fsrs"), QStringLiteral("E2EDeckFsrs"), &seeded),
             qPrintable(m_failure));
    QVERIFY2(addCard(backend, seeded, QStringLiteral("E2EFSRSFRONT"), QStringLiteral("E2EFSRSBACK")),
             qPrintable(m_failure));
    QString error;
    const QVector<qint64> cardIds = backend.searchCards(QStringLiteral("E2EFSRSFRONT"), &error);
    QVERIFY2(error.isEmpty() && cardIds.size() == 1, qPrintable(error));
    const qint64 cardId = cardIds.first();

    // 13/19: an absolute "7" means day 7 from today.
    QVERIFY2(backend.setDueDate({cardId}, QStringLiteral("7"), &error), qPrintable(error));
    QCOMPARE(backend.cardFull(cardId, &error).due, 7);
    QVERIFY2(error.isEmpty(), qPrintable(error));

    const DeckConfigsForUpdateData before = backend.getDeckConfigsForUpdate(seeded.deckId, &error);
    QVERIFY2(error.isEmpty() && before.current() != nullptr, qPrintable(error));
    const DeckConfigEntry *config = before.current();

    // Config field 4: easy-day weights. Write and read back through 11/6+11/7.
    QVector<float> weights;
    for (double weight : addons::easyDayPercentages(2, 0.5)) {
        weights.append(static_cast<float>(weight));
    }
    QCOMPARE(weights.size(), 7);
    const QByteArray easyConfig = ankodec::encodeEditedEasyDays(config->configRaw, weights);
    QVERIFY2(!easyConfig.isEmpty(), "easy-day config encode failed");
    const QByteArray easyDeck = ankodec::wrapDeckConfig(config->raw, easyConfig);
    QVERIFY2(backend.updateDeckConfigs(seeded.deckId, easyDeck, &error), qPrintable(error));

    const DeckConfigsForUpdateData afterEasy = backend.getDeckConfigsForUpdate(seeded.deckId, &error);
    QVERIFY2(error.isEmpty() && afterEasy.current() != nullptr, qPrintable(error));
    QCOMPARE(afterEasy.current()->easyDaysPercentages.size(), 7);
    QCOMPARE(afterEasy.current()->easyDaysPercentages.at(0), 0.5f);
    QCOMPARE(afterEasy.current()->easyDaysPercentages.at(6), 1.0f);

    // Exam Planner writes new_per_day (field 9) on top; the easy-day weights
    // written above must survive the second round trip.
    const addons::ExamPlan plan = addons::examPlan(100, 14, 7);
    QVERIFY(plan.viable);
    const DeckConfigEntry *withEasy = afterEasy.current();
    const QByteArray examConfig = ankodec::encodeEditedConfig(
        withEasy->configRaw, static_cast<uint32_t>(plan.dailyNew), withEasy->reviewsPerDay,
        withEasy->learnSteps, withEasy->relearnSteps, withEasy->initialEase);
    const QByteArray examDeck = ankodec::wrapDeckConfig(withEasy->raw, examConfig);
    QVERIFY2(backend.updateDeckConfigs(seeded.deckId, examDeck, &error), qPrintable(error));

    const DeckConfigsForUpdateData afterExam = backend.getDeckConfigsForUpdate(seeded.deckId, &error);
    QVERIFY2(error.isEmpty() && afterExam.current() != nullptr, qPrintable(error));
    QCOMPARE(static_cast<int>(afterExam.current()->newPerDay), plan.dailyNew);
    QCOMPARE(afterExam.current()->easyDaysPercentages.size(), 7);
    QCOMPARE(afterExam.current()->easyDaysPercentages.at(0), 0.5f);

    backend.shutdown();
}

void TestWindowE2E::reviewerAutoAdvanceFollowsDeckConfig()
{
    AnkiBackend backend;
    Seeded seeded;
    QVERIFY2(seed(backend, QStringLiteral("autoadv"), QStringLiteral("E2EDeckAuto"), &seeded),
             qPrintable(m_failure));
    QVERIFY2(addCard(backend, seeded, QStringLiteral("E2EAUTOFRONT"),
                     QStringLiteral("E2EAUTOBACK")), qPrintable(m_failure));

    // B42: the presets carry seconds_to_show_question/answer (fields 41/42) and
    // answer_action (43). Append them to the config body; every other sub-field
    // is kept byte-for-byte by wrapDeckConfig.
    QString error;
    const DeckConfigsForUpdateData configs = backend.getDeckConfigsForUpdate(seeded.deckId, &error);
    QVERIFY2(error.isEmpty() && configs.current() != nullptr, qPrintable(error));
    QByteArray config = configs.current()->configRaw;
    ankiwire::appendFloat(config, 41, 1.0f);
    ankiwire::appendFloat(config, 42, 1.0f);
    ankiwire::appendInt64(config, 43, DeckAnswerAnswerGood);
    const QByteArray deckRaw = ankodec::wrapDeckConfig(configs.current()->raw, config);
    QVERIFY2(backend.updateDeckConfigs(seeded.deckId, deckRaw, &error), qPrintable(error));

    const DeckConfigsForUpdateData after = backend.getDeckConfigsForUpdate(seeded.deckId, &error);
    QVERIFY2(error.isEmpty() && after.current() != nullptr, qPrintable(error));
    QCOMPARE(after.current()->secondsToShowQuestion, 1.0f);
    QCOMPARE(after.current()->secondsToShowAnswer, 1.0f);
    QCOMPARE(after.current()->answerAction, static_cast<int>(DeckAnswerAnswerGood));

    ReviewerView reviewer(&backend);
    reviewer.setMediaDirectory(seeded.dir + QStringLiteral("/media"));
    reviewer.resize(900, 600);
    reviewer.show();
    QVERIFY2(reviewer.start(seeded.deckId), qPrintable(m_failure));
    CardHost *card = bringUpHost(&reviewer);
    QVERIFY2(card != nullptr, qPrintable(m_failure));
    QVERIFY2(waitQa(card, QStringLiteral("E2EAUTOFRONT"), QStringLiteral("E2EAUTOBACK"), 30000),
             qPrintable(m_failure));

    // Control: auto-advance is off until Shift+A, so the question face stays
    // up well past the configured one-second delay.
    QTest::qWait(1800);
    QVERIFY2(!visibleButtonWithText(&reviewer, QStringLiteral("(3)")),
             "auto-revealed before Shift+A was pressed");

    emit card->webMessageReceived(QStringLiteral(
        R"({"type":"anki-review-shortcut","action":"toggle-auto-advance"})"));
    // 1s reveal, then 1s Good: the only card is answered and the deck finishes.
    QVERIFY2(waitQa(card, QStringLiteral("本次复习完成"), QString(), 30000),
             qPrintable(QStringLiteral("auto-advance did not finish the card: %1").arg(m_failure)));
    backend.shutdown();
}

void TestWindowE2E::reviewerReplayVoiceWithoutRecordingShowsHint()
{
    AnkiBackend backend;
    Seeded seeded;
    QVERIFY2(seed(backend, QStringLiteral("voice"), QStringLiteral("E2EDeckVoice"), &seeded),
             qPrintable(m_failure));
    QVERIFY2(addCard(backend, seeded, QStringLiteral("E2EVOICEFRONT"),
                     QStringLiteral("E2EVOICEBACK")), qPrintable(m_failure));

    ReviewerView reviewer(&backend);
    reviewer.setMediaDirectory(seeded.dir + QStringLiteral("/media"));
    reviewer.resize(900, 600);
    reviewer.show();
    QVERIFY2(reviewer.start(seeded.deckId), qPrintable(m_failure));
    CardHost *card = bringUpHost(&reviewer);
    QVERIFY2(card != nullptr, qPrintable(m_failure));
    QVERIFY2(waitQa(card, QStringLiteral("E2EVOICEFRONT"), QStringLiteral("E2EVOICEBACK"), 30000),
             qPrintable(m_failure));

    // B43: `V` without a prior Shift+V capture must explain itself, not
    // silently start a player on an empty path.
    emit card->webMessageReceived(QStringLiteral(
        R"({"type":"anki-review-shortcut","action":"replay-voice"})"));
    QTRY_VERIFY_WITH_TIMEOUT(labelWithText(&reviewer, QStringLiteral("还没有录音")) != nullptr, 5000);
    backend.shutdown();
}

QTEST_MAIN(TestWindowE2E)
#include "tst_window_e2e.moc"
