#include "reviewer.h"

#include "anki_backend.h"
#include "audio_player.h"
#include "card_host.h"
#include "cardinfo.h"
#include "cardlink.h"
#include "notelink.h"
#include "reviewactions.h"
#include "flaglabels.h"
#include "reviewshortcut.h"
#include "settings.h"
#include "typeanswer.h"
#include "voice_recorder.h"

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFrame>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QIcon>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMetaObject>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPixmap>
#include <QPushButton>
#include <QResizeEvent>
#include <QSizePolicy>
#include <QVBoxLayout>

#include <algorithm>

namespace {

// Windows virtual-key codes the CardHost accelerator bridge forwards.
constexpr int VkSpace = 0x20;
constexpr int VkReturn = 0x0D;
constexpr int VkEscape = 0x1B;
constexpr int VkDigit1 = 0x31;
constexpr int VkNumpad1 = 0x61;
constexpr int VkControlZ = 0x5A; // bridge only forwards Z while Ctrl is held
constexpr int VkR = 0x52;
constexpr int VkF5 = 0x74;

const char *const kRatingNames[4] = {"忘记", "困难", "良好", "简单"};

bool nightModeActive()
{
    return QApplication::palette().color(QPalette::Window).lightness() < 128;
}

enum class Glyph { Back, Undo, More, Clock };

// Small line icons drawn at 2x so they stay crisp on scaled displays. Using
// QStyle's stock icons here would pull in the platform's dated bitmap set.
QPixmap glyphPixmap(Glyph glyph, const QColor &color, int size = 16)
{
    constexpr qreal scale = 2.0;
    QPixmap pixmap(QSize(size, size) * scale);
    pixmap.setDevicePixelRatio(scale);
    pixmap.fill(Qt::transparent);

    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    QPen pen(color, 1.7);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);

    const qreal s = size;
    switch (glyph) {
    case Glyph::Back:
        painter.drawLine(QPointF(s * 0.82, s * 0.50), QPointF(s * 0.20, s * 0.50));
        painter.drawLine(QPointF(s * 0.20, s * 0.50), QPointF(s * 0.45, s * 0.25));
        painter.drawLine(QPointF(s * 0.20, s * 0.50), QPointF(s * 0.45, s * 0.75));
        break;
    case Glyph::Undo: {
        QPainterPath tail;
        tail.moveTo(s * 0.42, s * 0.34);
        tail.lineTo(s * 0.62, s * 0.34);
        tail.cubicTo(s * 0.82, s * 0.34, s * 0.86, s * 0.58, s * 0.74, s * 0.70);
        tail.cubicTo(s * 0.68, s * 0.76, s * 0.58, s * 0.79, s * 0.50, s * 0.79);
        painter.drawPath(tail);

        QPainterPath head;
        head.moveTo(s * 0.16, s * 0.34);
        head.lineTo(s * 0.44, s * 0.17);
        head.lineTo(s * 0.44, s * 0.51);
        head.closeSubpath();
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        painter.fillPath(head, color);
        break;
    }
    case Glyph::More:
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        for (qreal x : {0.24, 0.50, 0.76}) {
            painter.drawEllipse(QPointF(s * x, s * 0.50), s * 0.075, s * 0.075);
        }
        break;
    case Glyph::Clock:
        painter.drawEllipse(QPointF(s * 0.50, s * 0.50), s * 0.34, s * 0.34);
        painter.drawLine(QPointF(s * 0.50, s * 0.50), QPointF(s * 0.50, s * 0.30));
        painter.drawLine(QPointF(s * 0.50, s * 0.50), QPointF(s * 0.65, s * 0.59));
        break;
    }
    return pixmap;
}

QIcon glyphIcon(Glyph glyph, const QColor &color, int size = 16)
{
    return QIcon(glyphPixmap(glyph, color, size));
}

// Same colour language as the deck browser, so the reviewer bar does not look
// like a default Qt widget strip glued under a dark page.
QString reviewerStyleSheet()
{
    const bool dark = nightModeActive();
    const QString bg = dark ? QStringLiteral("#1b1e23") : QStringLiteral("#f4f5f7");
    const QString surface = dark ? QStringLiteral("#24282f") : QStringLiteral("#ffffff");
    const QString border = dark ? QStringLiteral("#333941") : QStringLiteral("#e3e6ea");
    const QString text = dark ? QStringLiteral("#e7eaef") : QStringLiteral("#1f2933");
    const QString muted = dark ? QStringLiteral("#98a1ad") : QStringLiteral("#7b8794");
    const QString hover = dark ? QStringLiteral("#2e343c") : QStringLiteral("#eceff3");
    const QString accent = dark ? QStringLiteral("#6c97ff") : QStringLiteral("#2f6fed");
    const QString accentHover = dark ? QStringLiteral("#82a5ff") : QStringLiteral("#2560d8");
    const QString ease0 = dark ? QStringLiteral("#f08a82") : QStringLiteral("#c0392b");
    const QString ease1 = dark ? QStringLiteral("#e8ab5f") : QStringLiteral("#a8661c");
    const QString ease2 = dark ? QStringLiteral("#7fcf9f") : QStringLiteral("#2f7d4f");
    const QString ease3 = dark ? QStringLiteral("#8fb8f2") : QStringLiteral("#2f6fed");
    const QString ease0Border = dark ? QStringLiteral("#5a3533") : QStringLiteral("#e3c0bc");
    const QString ease1Border = dark ? QStringLiteral("#5b4630") : QStringLiteral("#e0cbaa");
    const QString ease2Border = dark ? QStringLiteral("#35533f") : QStringLiteral("#b9d9c5");
    const QString ease3Border = dark ? QStringLiteral("#2f4459") : QStringLiteral("#b9cbe2");
    const QString ease0Bg = dark ? QStringLiteral("#332528") : QStringLiteral("#fdf1ef");
    const QString ease1Bg = dark ? QStringLiteral("#332b22") : QStringLiteral("#fbf4e9");
    const QString ease2Bg = dark ? QStringLiteral("#223028") : QStringLiteral("#eef8f2");
    const QString ease3Bg = dark ? QStringLiteral("#222e3d") : QStringLiteral("#eef3fd");
    const QString ease0Hover = dark ? QStringLiteral("#3d2b2e") : QStringLiteral("#fbe3df");
    const QString ease1Hover = dark ? QStringLiteral("#3d3327") : QStringLiteral("#f7ead3");
    const QString ease2Hover = dark ? QStringLiteral("#293a30") : QStringLiteral("#ddf0e4");
    const QString ease3Hover = dark ? QStringLiteral("#293949") : QStringLiteral("#dde8fb");

    return QStringLiteral(R"(
#reviewPage { background: %1; }
QWidget#reviewTop { background: transparent; }
QFrame#reviewDock { background: %2; border: 1px solid %3; border-radius: 14px; }
QLabel#reviewTitle { color: %4; font-size: 14px; font-weight: 600; }
QLabel#reviewStatus, QLabel#reviewTimer, QLabel#reviewAudio, QLabel#reviewCardInfo { color: %5; font-size: 13px; }
QPushButton#reviewIcon { background: transparent; border: none; border-radius: 17px; padding: 0; }
QPushButton#reviewIcon:hover { background: %6; }
QPushButton#reviewIcon:pressed { background: %3; }
QPushButton#reviewUndo, QPushButton#reviewMore { background: transparent; border: none; border-radius: 15px; padding: 0; }
QPushButton#reviewUndo:hover, QPushButton#reviewMore:hover { background: %6; }
QPushButton#reviewUndo:pressed, QPushButton#reviewMore:pressed { background: %3; }
QPushButton#reviewUndo:disabled { background: transparent; }
QPushButton#reviewMore::menu-indicator { image: none; width: 0px; }
QPushButton#showAnswer { background: %7; color: #ffffff; border: none; border-radius: 10px; padding: 12px 48px; font-size: 15px; font-weight: 600; }
QPushButton#showAnswer:hover, QPushButton#showAnswer:pressed { background: %8; }
QPushButton#ease0, QPushButton#ease1, QPushButton#ease2, QPushButton#ease3 { border: 1px solid %3; border-radius: 10px; padding: 11px 16px; font-size: 13px; font-weight: 600; }
QPushButton#ease0 { color: %10; border-color: %11; background: %18; }
QPushButton#ease1 { color: %12; border-color: %13; background: %19; }
QPushButton#ease2 { color: %14; border-color: %15; background: %20; }
QPushButton#ease3 { color: %16; border-color: %17; background: %21; }
QPushButton#ease0:hover { background: %22; }
QPushButton#ease1:hover { background: %23; }
QPushButton#ease2:hover { background: %24; }
QPushButton#ease3:hover { background: %25; }
QPushButton#skipThisRound { color: %5; border: 1px solid %3; border-radius: 10px; padding: 11px 16px; font-size: 13px; font-weight: 600; background: %2; }
QPushButton#skipThisRound:hover { background: %6; }
)")
        .arg(bg)
        .arg(surface)
        .arg(border)
        .arg(text)
        .arg(muted)
        .arg(hover)
        .arg(accent)
        .arg(accentHover)
        .arg(ease0)
        .arg(ease0Border)
        .arg(ease1)
        .arg(ease1Border)
        .arg(ease2)
        .arg(ease2Border)
        .arg(ease3)
        .arg(ease3Border)
        .arg(ease0Bg)
        .arg(ease1Bg)
        .arg(ease2Bg)
        .arg(ease3Bg)
        .arg(ease0Hover)
        .arg(ease1Hover)
        .arg(ease2Hover)
        .arg(ease3Hover);
}

// Page chrome injected around the user's card. The app background fills the
// viewport, so a template that paints a white .card reads as a centred sheet
// instead of a full-window white flash.
QString cardPageStyle()
{
    const bool dark = nightModeActive();
    const QString bg = dark ? QStringLiteral("#1b1e23") : QStringLiteral("#f4f5f7");
    const QString border = dark ? QStringLiteral("#3d444d") : QStringLiteral("#cfd5dc");
    const QString buttonBg = dark ? QStringLiteral("#2a2f37") : QStringLiteral("#ffffff");
    const QString buttonHover = dark ? QStringLiteral("#343b44") : QStringLiteral("#e9edf2");
    const QString text = dark ? QStringLiteral("#e7eaef") : QStringLiteral("#1f2933");
    QString style = QStringLiteral(R"(
html { background: %1; color-scheme: %2; }
body { margin: 0; padding: 20px 24px; box-sizing: border-box; min-height: 100vh; }
/* Auto margins centre short cards and collapse to zero when the content is
   taller than the viewport, so long cards still start at the top and scroll. */
#qt-stage { min-height: calc(100vh - 40px); display: flex; flex-direction: column; }
#qa { margin-top: auto; margin-bottom: auto; width: 100%; }
.qt-audio { display: inline-flex; align-items: center; vertical-align: middle; margin: 0 4px; }
.qt-audio audio { display: none; }
.qt-audio-btn { width: 30px; height: 30px; padding: 0; border-radius: 15px; border: 1px solid %3; background: %4; color: %5; font: 600 13px/1 "Segoe UI", "Microsoft YaHei", sans-serif; cursor: pointer; }
.qt-audio-btn:hover { background: %6; }
/* B55: typing answer + click-to-reveal cloze, matching Anki's reviewer CSS. */
#typeans { width: 100%; box-sizing: border-box; line-height: 1.75; }
code#typeans { white-space: pre-wrap; font-variant-ligatures: none; }
.typeGood { background: #afa; color: #000; }
.typeBad { background: #faa; color: #000; }
.typeMissed { background: #ccc; color: #000; }
.cloze[data-cloze] { cursor: pointer; }
)")
                       .arg(bg)
                       .arg(dark ? QStringLiteral("dark") : QStringLiteral("light"))
                       .arg(border)
                       .arg(buttonBg)
                       .arg(text)
                       .arg(buttonHover);
    if (dark) {
        // Only applied by kForceDarkScript to templates with no night rules of
        // their own; night-aware templates keep the palette they shipped with.
        style += QStringLiteral(
            "body.qt-force-dark { background-color: %1 !important; color: %2 !important; }\n"
            "body.qt-force-dark a { color: #8ab4ff; }\n")
                     .arg(bg, text);
    }
    return style;
}

// Dark theme fallback: shared decks whose stylesheet never mentions a night
// class keep a white .card, which is what makes the reviewer glare. Detect that
// case and hand the body to the dark rule in cardPageStyle(). Runs at body
// start (the head stylesheets are already parsed) so there is no white flash.
const char *const kForceDarkScript = R"JS(
(function () {
  var supported = false;
  for (var i = 0; i < document.styleSheets.length && !supported; i++) {
    var rules;
    try { rules = document.styleSheets[i].cssRules; } catch (e) { continue; }
    if (!rules) continue;
    for (var j = 0; j < rules.length; j++) {
      if (rules[j].selectorText && /night/i.test(rules[j].selectorText)) {
        supported = true;
        break;
      }
    }
  }
  if (!supported) document.body.classList.add('qt-force-dark');
})();
)JS";

// Second half of the fallback, run once the card DOM exists: a body-level rule
// leaves light plates inside the template (e.g. a white .kanjipopup behind a
// sentence) glaring. Repaint those inline, and lift near-black text, but keep
// deliberate accent colours (anything with some luminance left).
const char *const kForceDarkElementsScript = R"JS(
(function () {
  if (!document.body.classList.contains('qt-force-dark')) return;
  var surface = '#2a2f37';
  var fg = '#e7eaef';
  function lum(rgb) {
    var m = /rgba?\(\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)/.exec(rgb);
    if (!m) return -1;
    return 0.299 * +m[1] + 0.587 * +m[2] + 0.114 * +m[3];
  }
  var els = document.body.querySelectorAll('*');
  for (var i = 0; i < els.length; i++) {
    var cs = getComputedStyle(els[i]);
    if (lum(cs.backgroundColor) > 170) {
      els[i].style.setProperty('background-color', surface, 'important');
    }
    if (lum(cs.color) >= 0 && lum(cs.color) < 80) {
      els[i].style.setProperty('color', fg, 'important');
    }
  }
})();
)JS";

// The replay buttons are drawn by cardAudioMarkersScript() (card_host.cpp) from
// the [anki:play:{q|a}:N] markers extract_av_tags leaves behind; the sound
// itself comes from AudioPlayer. WebView2 refuses to autoplay an <audio>
// element on a document the user has not activated.

} // namespace

ReviewerView::ReviewerView(AnkiBackend *backend, QWidget *parent)
    : QWidget(parent), m_backend(backend)
{
    setObjectName(QStringLiteral("reviewPage"));
    setStyleSheet(reviewerStyleSheet());

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    const QColor muted = nightModeActive() ? QColor(QStringLiteral("#98a1ad"))
                                           : QColor(QStringLiteral("#7b8794"));

    // Top: only two things, a back affordance and the deck name. Both sit on
    // the same centred column as the dock below, not against the window edges.
    m_topBar = new QWidget(this);
    m_topBar->setObjectName(QStringLiteral("reviewTop"));
    auto *topLayout = new QHBoxLayout(m_topBar);
    topLayout->setContentsMargins(16, 10, 16, 6);
    topLayout->setSpacing(10);

    m_back = new QPushButton(m_topBar);
    m_back->setObjectName(QStringLiteral("reviewIcon"));
    m_back->setCursor(Qt::PointingHandCursor);
    m_back->setFixedSize(34, 34);
    m_back->setIcon(glyphIcon(Glyph::Back, muted, 17));
    m_back->setIconSize(QSize(17, 17));
    m_back->setToolTip(QStringLiteral("返回牌组列表 (Esc)"));
    m_back->setAccessibleName(QStringLiteral("返回"));
    connect(m_back, &QPushButton::clicked, this, &ReviewerView::finished);
    topLayout->addWidget(m_back, 0, Qt::AlignLeft | Qt::AlignVCenter);

    m_deckTitle = new QLabel(m_topBar);
    m_deckTitle->setObjectName(QStringLiteral("reviewTitle"));
    m_deckTitle->setAlignment(Qt::AlignCenter);
    topLayout->addWidget(m_deckTitle, 1, Qt::AlignCenter);

    // Balances the back button so the title is centred on the column, not
    // offset by the width of the control on its left.
    auto *titleBalance = new QWidget(m_topBar);
    titleBalance->setFixedWidth(34);
    topLayout->addWidget(titleBalance);
    layout->addWidget(m_topBar);

    m_audio = new AudioPlayer(this);
    m_audio->setBackend(backend);
    connect(m_audio, &AudioPlayer::started, this, [this](const QString &label) {
        m_audioHint->setText(QStringLiteral("发音中：%1").arg(label));
    });
    connect(m_audio, &AudioPlayer::failed, this, [this](const QString &message) {
        m_audioError = message;
        m_audioHint->setText(message);
    });
    connect(m_audio, &AudioPlayer::finished, this, [this]() {
        m_audioHint->setText(m_audioError);
    });
    m_autoTimer.setSingleShot(true);
    connect(&m_autoTimer, &QTimer::timeout, this, &ReviewerView::onAutoAdvanceTimeout);

    m_voiceRecorder = new VoiceRecorder(this);
    connect(m_voiceRecorder, &VoiceRecorder::finished, this, [this](const QString &path) {
        m_lastVoicePath = path;
        m_audioHint->setText(QStringLiteral("录音已保存，正在回放…"));
        m_audio->playFile(path, QStringLiteral("录音回放"));
    });

    m_card = new CardHost(this);
    connect(m_card, &CardHost::acceleratorKeyPressed, this, &ReviewerView::onAccelerator);
    connect(m_card, &CardHost::flagShortcutPressed, this,
            [this](int flag) { setFlagOnCurrent(static_cast<uint32_t>(flag)); });
    connect(m_card, &CardHost::webMessageReceived, this, [this](const QString &json) {
        QString typeAnswerAction;
        QString typeAnswerValue;
        if (decodeTypeAnswerMessage(json, &typeAnswerAction, &typeAnswerValue)) {
            onTypeAnswerMessage(typeAnswerAction, typeAnswerValue);
            return;
        }
        QString shortcut;
        if (decodeReviewShortcutMessage(json, &shortcut)) {
            // anki-gpui 复习符号快捷键：- 埋卡、= 埋笔记、! 挂笔记、@ 挂卡、
            // * 标记笔记、M 打开更多菜单。页面只在非输入控件上拦截，所以
            // type-answer 之类仍然能正常打字。
            if (shortcut == QStringLiteral("bury-card")) {
                buryCurrent();
            } else if (shortcut == QStringLiteral("bury-note")) {
                buryCurrentNote();
            } else if (shortcut == QStringLiteral("suspend-card")) {
                toggleSuspend();
            } else if (shortcut == QStringLiteral("suspend-note")) {
                toggleSuspendCurrentNote();
            } else if (shortcut == QStringLiteral("mark-note")) {
                toggleMarkCurrentNote();
            } else if (shortcut == QStringLiteral("more")) {
                m_more->showMenu();
            } else if (shortcut == QStringLiteral("pause-audio")) {
                m_audio->togglePause();
            } else if (shortcut == QStringLiteral("seek-back")) {
                m_audio->seekRelative(-5000);
            } else if (shortcut == QStringLiteral("seek-forward")) {
                m_audio->seekRelative(5000);
            } else if (shortcut == QStringLiteral("card-info")) {
                showCardInfo();
            } else if (shortcut == QStringLiteral("deck-options")) {
                emit deckOptionsRequested(m_deckId);
            } else if (shortcut == QStringLiteral("forget-card")) {
                forgetCurrentCard();
            } else if (shortcut == QStringLiteral("copy-note")) {
                copyCurrentNoteToNewNote();
            } else if (shortcut == QStringLiteral("delete-note")) {
                deleteCurrentNote();
            } else if (shortcut == QStringLiteral("previous-card-info")) {
                showPreviousCardInfo();
            } else if (shortcut == QStringLiteral("edit-note")) {
                editCurrentNote();
            } else if (shortcut == QStringLiteral("toggle-auto-advance")) {
                toggleAutoAdvance();
            } else if (shortcut == QStringLiteral("record-voice")) {
                toggleVoiceRecording();
            } else if (shortcut == QStringLiteral("replay-voice")) {
                replayLastVoice();
            }
            return;
        }
        bool answerSide = false;
        int index = -1;
        if (decodeCardAudioMessage(json, &answerSide, &index)) {
            playMarkedTag(answerSide, index);
            return;
        }
        qint64 cardId = 0;
        if (decodeCardLinkMessage(json, &cardId)) {
            openCardLink(cardId);
            return;
        }
        QString title;
        if (decodeNoteLinkMessage(json, &title)) {
            openNoteLinkByTitle(title);
        }
    });
    connect(m_card, &CardHost::failedToInitialize, this, [this](const QString &message) {
        QMessageBox::warning(this, QStringLiteral("卡片区不可用"), message);
    });
    layout->addWidget(m_card, 1);

    // Floating control dock: one centred surface for everything that is not
    // the card. Meta line on top, the primary action (or the four ratings)
    // underneath, so no control lives alone in a window corner.
    m_dock = new QFrame(this);
    m_dock->setObjectName(QStringLiteral("reviewDock"));
    m_dock->setMaximumWidth(760);
    auto *dockLayout = new QVBoxLayout(m_dock);
    dockLayout->setContentsMargins(16, 10, 16, 12);
    dockLayout->setSpacing(10);

    auto *meta = new QWidget(m_dock);
    auto *metaLayout = new QHBoxLayout(meta);
    metaLayout->setContentsMargins(0, 0, 0, 0);
    metaLayout->setSpacing(10);

    m_status = new QLabel(meta);
    m_status->setObjectName(QStringLiteral("reviewStatus"));
    metaLayout->addWidget(m_status, 0, Qt::AlignLeft | Qt::AlignVCenter);

    // Advanced-Review-Bottom-Bar port: the current card's interval/ease/review
    // count, visible without opening the card info dialog (B13).
    m_cardInfo = new QLabel(meta);
    m_cardInfo->setObjectName(QStringLiteral("reviewCardInfo"));
    m_cardInfo->setVisible(false);
    metaLayout->addWidget(m_cardInfo, 0, Qt::AlignLeft | Qt::AlignVCenter);

    // B28 · clickable note tags. Flat chips in the same meta row; clicking one
    // asks the shell to open the browser filtered by that tag.
    m_tagRow = new QWidget(meta);
    auto *tagLayout = new QHBoxLayout(m_tagRow);
    tagLayout->setContentsMargins(0, 0, 0, 0);
    tagLayout->setSpacing(4);
    m_tagRow->setVisible(false);
    metaLayout->addWidget(m_tagRow, 0, Qt::AlignLeft | Qt::AlignVCenter);

    // Audio state lives on the same bottom line as the counts, so a missing
    // file or a missing speech voice is visible instead of silent.
    m_audioHint = new QLabel(meta);
    m_audioHint->setObjectName(QStringLiteral("reviewAudio"));
    metaLayout->addWidget(m_audioHint, 0, Qt::AlignLeft | Qt::AlignVCenter);

    metaLayout->addStretch(1);

    m_timerIcon = new QLabel(meta);
    m_timerIcon->setPixmap(glyphPixmap(Glyph::Clock, muted, 14));
    m_timerIcon->setFixedSize(14, 14);
    m_timerIcon->setVisible(false);
    m_timerLabel = new QLabel(meta);
    m_timerLabel->setObjectName(QStringLiteral("reviewTimer"));
    metaLayout->addWidget(m_timerIcon, 0, Qt::AlignVCenter);
    metaLayout->addWidget(m_timerLabel, 0, Qt::AlignVCenter);

    m_undo = new QPushButton(meta);
    m_undo->setObjectName(QStringLiteral("reviewUndo"));
    m_undo->setAccessibleName(QStringLiteral("撤销"));
    m_undo->setCursor(Qt::PointingHandCursor);
    m_undo->setFixedSize(30, 30);
    m_undo->setIcon(glyphIcon(Glyph::Undo, muted, 16));
    m_undo->setIconSize(QSize(16, 16));
    m_undo->setEnabled(false);
    m_undo->setToolTip(QStringLiteral("撤销上一步 (Ctrl+Z)"));
    connect(m_undo, &QPushButton::clicked, this, &ReviewerView::undoLastAnswer);
    metaLayout->addWidget(m_undo, 0, Qt::AlignVCenter);

    m_more = new QPushButton(meta);
    m_more->setObjectName(QStringLiteral("reviewMore"));
    m_more->setAccessibleName(QStringLiteral("更多"));
    m_more->setCursor(Qt::PointingHandCursor);
    m_more->setFixedSize(30, 30);
    m_more->setIcon(glyphIcon(Glyph::More, muted, 16));
    m_more->setIconSize(QSize(16, 16));
    m_more->setToolTip(QStringLiteral("更多操作"));
    auto *moreMenu = new QMenu(m_more);
    moreMenu->addAction(QStringLiteral("暂停/恢复当前卡"), this, &ReviewerView::toggleSuspend);
    moreMenu->addAction(QStringLiteral("埋卡（明天再见）"), this, &ReviewerView::buryCurrent);
    moreMenu->addSeparator();
    moreMenu->addAction(QStringLiteral("埋藏笔记（明天再见）"), this, &ReviewerView::buryCurrentNote);
    moreMenu->addAction(QStringLiteral("挂起/恢复笔记"), this, &ReviewerView::toggleSuspendCurrentNote);
    moreMenu->addAction(QStringLiteral("标记/取消标记笔记"), this, &ReviewerView::toggleMarkCurrentNote);
    moreMenu->addAction(QStringLiteral("设置到期日…"), this, &ReviewerView::setDueDateOnCurrent);
    moreMenu->addAction(QStringLiteral("忘记这张卡（重置为新卡）"), this,
                        &ReviewerView::forgetCurrentCard);
    moreMenu->addAction(QStringLiteral("复制到新笔记…"), this,
                        &ReviewerView::copyCurrentNoteToNewNote);
    moreMenu->addAction(QStringLiteral("删除笔记…"), this,
                        &ReviewerView::deleteCurrentNote);
    moreMenu->addAction(QStringLiteral("上一张卡信息…"), this,
                        &ReviewerView::showPreviousCardInfo);
    moreMenu->addAction(QStringLiteral("编辑笔记…"), this,
                        &ReviewerView::editCurrentNote);
    moreMenu->addSeparator();
    moreMenu->addAction(QStringLiteral("卡片信息…"), this, &ReviewerView::showCardInfo);
    moreMenu->addAction(QStringLiteral("双链关系…"), this, &ReviewerView::openNoteLinkForCurrentNote);
    moreMenu->addAction(QStringLiteral("复制卡片链接"), this, &ReviewerView::copyCardLink);
    moreMenu->addAction(QStringLiteral("牌组选项…"), this,
                        [this]() { emit deckOptionsRequested(m_deckId); });
    auto *flagMenu = moreMenu->addMenu(QStringLiteral("标记旗帜"));
    QString flagError;
    QStringList flagLabels = loadFlagLabels(m_backend, &flagError);
    if (flagLabels.size() != 7) {
        flagLabels = defaultFlagLabels();
    }
    m_flagActions.clear();
    m_flagActions.push_back(flagMenu->addAction(QStringLiteral("无旗帜"), this,
                                               [this]() { setFlagOnCurrent(0); }));
    for (int i = 1; i <= 7; ++i) {
        const uint32_t flag = static_cast<uint32_t>(i);
        m_flagActions.push_back(flagMenu->addAction(
            flagLabels.at(i - 1), this, [this, flag]() { setFlagOnCurrent(flag); }));
    }
    flagMenu->addSeparator();
    flagMenu->addAction(QStringLiteral("重命名旗帜…"), this, [this]() {
        FlagLabelDialog dialog(m_backend, this);
        if (dialog.exec() == QDialog::Accepted) {
            refreshFlagMenuLabels();
        }
    });
    m_more->setMenu(moreMenu);
    metaLayout->addWidget(m_more, 0, Qt::AlignVCenter);

    dockLayout->addWidget(meta);

    m_showAnswerRow = new QWidget(m_dock);
    auto *answerRow = new QHBoxLayout(m_showAnswerRow);
    answerRow->setContentsMargins(0, 0, 0, 0);
    answerRow->setSpacing(10);
    m_showAnswer = new QPushButton(QStringLiteral("显示答案 (空格)"), m_showAnswerRow);
    m_showAnswer->setObjectName(QStringLiteral("showAnswer"));
    m_showAnswer->setCursor(Qt::PointingHandCursor);
    m_showAnswer->setMinimumSize(320, 46);
    connect(m_showAnswer, &QPushButton::clicked, this, &ReviewerView::showAnswer);
    answerRow->addStretch(1);
    answerRow->addWidget(m_showAnswer);
    answerRow->addStretch(1);
    dockLayout->addWidget(m_showAnswerRow);

    m_ratingRow = new QWidget(m_dock);
    auto *ratingLayout = new QHBoxLayout(m_ratingRow);
    ratingLayout->setContentsMargins(0, 0, 0, 0);
    ratingLayout->setSpacing(10);
    for (int rating = 0; rating < 4; ++rating) {
        auto *button = new QPushButton(m_ratingRow);
        button->setObjectName(QStringLiteral("ease%1").arg(rating));
        button->setCursor(Qt::PointingHandCursor);
        button->setMinimumHeight(46);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        connect(button, &QPushButton::clicked, this, [this, rating]() { answer(rating); });
        m_ease[rating] = button;
        ratingLayout->addWidget(button, 1);
    }
    // 第五个按钮：跳过本轮（不评分、不改进度，仅把当前卡移出本轮队列）。
    m_skip = new QPushButton(QStringLiteral("跳过本轮"), m_ratingRow);
    m_skip->setObjectName(QStringLiteral("skipThisRound"));
    m_skip->setCursor(Qt::PointingHandCursor);
    m_skip->setMinimumHeight(46);
    m_skip->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_skip->setToolTip(QStringLiteral("本轮跳过这张卡：不评分、不改变到期日/间隔/难度，退出复习后仍会重新取到"));
    connect(m_skip, &QPushButton::clicked, this, &ReviewerView::skipCurrent);
    ratingLayout->addWidget(m_skip, 1);
    m_ratingRow->setVisible(false);
    dockLayout->addWidget(m_ratingRow);

    auto *dockRow = new QWidget(this);
    auto *dockRowLayout = new QHBoxLayout(dockRow);
    dockRowLayout->setContentsMargins(16, 8, 16, 16);
    dockRowLayout->setSpacing(0);
    dockRowLayout->addStretch(1);
    dockRowLayout->addWidget(m_dock);
    dockRowLayout->addStretch(1);
    layout->addWidget(dockRow);

    auto *shadow = new QGraphicsDropShadowEffect(m_dock);
    shadow->setBlurRadius(28);
    shadow->setOffset(0, 6);
    shadow->setColor(QColor(0, 0, 0, nightModeActive() ? 110 : 35));
    m_dock->setGraphicsEffect(shadow);

    m_timer.setInterval(1000);
    connect(&m_timer, &QTimer::timeout, this, &ReviewerView::updateTimerLabel);
}

void ReviewerView::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (!m_dock || !m_topBar || !m_topBar->layout()) {
        return;
    }
    // One centred column for the header and the dock. The card keeps its own
    // max width, the controls line up with the header's back button.
    const int dockWidth = std::max(320, std::min(760, width() - 32));
    m_dock->setFixedWidth(dockWidth);
    const int side = std::max(16, (width() - dockWidth) / 2);
    m_topBar->layout()->setContentsMargins(side, 10, side, 6);
}

void ReviewerView::setMediaDirectory(const QString &dir)
{
    m_card->setMediaDirectory(dir);
    m_audio->setMediaDirectory(dir);
}

bool ReviewerView::start(qint64 deckId)
{
    m_deckId = deckId;
    m_answeredCount = 0;
    m_skippedCardIds.clear(); // 新一轮复习重新取到上一轮跳过的卡
    m_pendingCards.clear();

    QString titleError;
    m_deckTitle->setText(QStringLiteral("复习"));
    const QVector<DeckEntry> decks = m_backend->deckNames(&titleError);
    for (const DeckEntry &deck : decks) {
        if (deck.id == deckId) {
            m_deckTitle->setText(deck.name);
            break;
        }
    }

    QString error;
    if (!m_backend->setCurrentDeck(deckId, &error)) {
        QMessageBox::warning(this, QStringLiteral("进入复习"),
                             error.isEmpty() ? QStringLiteral("切换牌组失败") : error);
        return false;
    }
    loadAudioPolicy();
    m_speedFocus = SettingsDialog::speedFocusPolicy();
    if (!fetchQueue()) {
        QMessageBox::information(this, QStringLiteral("复习"),
                                 QStringLiteral("该牌组当前没有到期卡片。"));
        return false;
    }
    return true;
}

bool ReviewerView::fetchQueue()
{
    // The previous card's sound must not bleed into the next one (answer, undo,
    // suspend and the initial load all come through here).
    m_audio->stop();
    m_audioError.clear();
    m_audioHint->clear();

    // 本轮跳过的卡仍在调度器队列里（不评分、不埋藏），单张拉取会一直取到
    // 同一张。和 gpui 一样一次取一批放到内存队列，跳过时直接从内存前移。
    if (!m_pendingCards.isEmpty()) {
        m_current = m_pendingCards.takeFirst();
        showQuestion();
        return true;
    }

    QString error;
    constexpr int kFetchLimit = 8;
    const QueuedCards queued = m_backend->getQueuedCards(kFetchLimit, false, &error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("获取复习队列"), error);
        return false;
    }
    m_todayString = m_backend->studiedToday(&error);
    m_lastQueued = queued;
    updateCounts(queued);
    refreshUndoAction();
    for (const QueuedCardEntry &candidate : queued.cards) {
        if (!m_skippedCardIds.contains(candidate.cardId)) {
            m_pendingCards.append(candidate);
        }
    }
    if (m_pendingCards.isEmpty()) {
        return false;
    }
    m_current = m_pendingCards.takeFirst();
    showQuestion();
    return true;
}

void ReviewerView::showQuestion()
{
    m_autoTimer.stop();
    resetTypeAnswer();
    m_questionAv = {};
    m_answerAv = {};

    // Splitting the face into text + tags has to happen on the backend, which
    // owns the [sound:] and [anki:tts] grammar. A failure degrades to the raw
    // HTML (tags visible as text) rather than a blank card, and says so.
    auto extract = [this](const QString &html, bool questionSide, ExtractedAvTags *out) {
        QString avError;
        *out = m_backend->extractAvTags(html, questionSide, &avError);
        if (avError.isEmpty()) {
            return out->text;
        }
        m_audioError = QStringLiteral("音频标签解析失败：%1").arg(avError);
        m_audioHint->setText(m_audioError);
        out->tags.clear();
        return html;
    };

    QString error;
    m_rendered = m_backend->renderExistingCard(m_current.cardId, false, &error);
    if (!error.isEmpty()) {
        m_questionText = QStringLiteral("<p>卡片渲染失败：%1</p>").arg(error.toHtmlEscaped());
        m_answerText = m_questionText;
        setCardDocument(m_questionText, QString(), 0);
    } else {
        m_questionText = extract(m_rendered.questionHtml, true, &m_questionAv);
        m_answerText = extract(m_rendered.answerHtml, false, &m_answerAv);
        prepareTypeAnswer();
        setCardDocument(m_questionText, m_rendered.css, m_current.templateOrd);
        if (m_autoplay) {
            m_audio->playTags(m_questionAv.tags);
        }
    }

    m_showingAnswer = false;
    m_showAnswerRow->setVisible(true);
    m_ratingRow->setVisible(false);
    for (auto *button : m_ease) {
        button->setVisible(false);
    }
    if (m_skip) m_skip->setVisible(false);
    updateCardInfoLine();
    m_questionTime.restart();
    m_answerTime.invalidate();
    m_timer.start();
    updateTimerLabel();
    scheduleAutoAdvance();
}

void ReviewerView::showAnswer()
{
    if (m_showingAnswer || !m_questionTime.isValid()) {
        return;
    }
    m_showingAnswer = true;
    m_answerTime.restart();
    m_showAnswerRow->setVisible(false);
    m_ratingRow->setVisible(true);
    QString answerHtml = m_answerText;
    if (m_typeAnswerActive) {
        QString compareError;
        const QString comparison = m_backend->compareAnswer(
            m_typeAnswerExpected, m_typeAnswerTyped, m_typeAnswerCombining, &compareError);
        const QString shown = compareError.isEmpty()
            ? comparison
            : QStringLiteral("<span class=\"typeBad\">答案比对失败：%1</span>")
                  .arg(compareError.toHtmlEscaped());
        answerHtml = typeAnswerAnswerHtml(m_answerText, shown, m_typeAnswerFont,
                                          m_typeAnswerSize);
        m_typeAnswerFocused = false;
        m_card->setStudyShortcutsEnabled(true);
    }
    setCardDocument(answerHtml, m_rendered.css, m_current.templateOrd);

    // Official behaviour: revealing the answer autoplays the answer-side tags
    // only. The question's sound is replayed on demand (r / F5), where the
    // deck config decides whether the question tags go first.
    m_audio->stop();
    m_audioError.clear();
    m_audioHint->clear();
    if (m_autoplay) {
        m_audio->playTags(m_answerAv.tags);
    }

    for (int rating = 0; rating < 4; ++rating) {
        const QByteArray state = ankodec::schedulingStateSlot(m_current.states, 2 + rating);
        const QString interval = ankodec::schedulingIntervalLabel(state);
        m_ease[rating]->setText(interval.isEmpty()
            ? QStringLiteral("%1 (%2)").arg(QString::fromUtf8(kRatingNames[rating])).arg(rating + 1)
            : QStringLiteral("%1 %2 (%3)")
                  .arg(QString::fromUtf8(kRatingNames[rating]), interval)
                  .arg(rating + 1));
        m_ease[rating]->setVisible(true);
    }
    if (m_skip) m_skip->setVisible(true);
    scheduleAutoAdvance();
}

void ReviewerView::resetTypeAnswer()
{
    m_typeAnswerActive = false;
    m_typeAnswerCloze = false;
    m_typeAnswerCombining = true;
    m_typeAnswerFocused = false;
    m_typeAnswerField.clear();
    m_typeAnswerExpected.clear();
    m_typeAnswerFont.clear();
    m_typeAnswerTyped.clear();
    m_typeAnswerSize = 0;
    if (m_card) {
        m_card->setStudyShortcutsEnabled(true);
    }
}

void ReviewerView::prepareTypeAnswer()
{
    const TypeAnswerSpec spec = parseTypeAnswerMarker(m_questionText);
    if (!spec.present) {
        return;
    }

    QString error;
    const CardFullData full = m_backend->cardFull(m_current.cardId, &error);
    NoteData note;
    if (error.isEmpty() && full.noteId > 0) {
        note = m_backend->note(full.noteId, &error);
    }
    NotetypeData notetype;
    if (error.isEmpty() && note.id > 0) {
        notetype = m_backend->notetype(note.notetypeId, &error);
    }
    if (!error.isEmpty()) {
        m_questionText = removeTypeAnswerMarker(m_questionText);
        m_audioHint->setText(QStringLiteral("输入答案解析失败：%1").arg(error));
        return;
    }

    int index = -1;
    for (int i = 0; i < notetype.fields.size(); ++i) {
        if (notetype.fields.at(i).name == spec.fieldName) {
            index = i;
            break;
        }
    }
    if (index < 0) {
        m_questionText = removeTypeAnswerMarker(m_questionText);
        m_audioHint->setText(
            QStringLiteral("输入答案的字段不存在：%1").arg(spec.fieldName));
        return;
    }

    QString expected = note.fields.value(index);
    if (spec.cloze) {
        // rslib renders cloze questions as `cloze:Field`; the expected text is
        // that one ordinal's content, not the whole field.
        expected = m_backend->extractClozeForTyping(
            expected, m_current.templateOrd + 1, &error);
        if (!error.isEmpty()) {
            m_questionText = removeTypeAnswerMarker(m_questionText);
            m_audioHint->setText(QStringLiteral("挖空答案提取失败：%1").arg(error));
            return;
        }
    }
    if (expected.isEmpty()) {
        // aqt removes the placeholder when the field is empty instead of
        // offering an input with no correct answer behind it.
        m_questionText = removeTypeAnswerMarker(m_questionText);
        return;
    }

    m_typeAnswerActive = true;
    m_typeAnswerCloze = spec.cloze;
    m_typeAnswerCombining = spec.combining;
    m_typeAnswerField = spec.fieldName;
    m_typeAnswerExpected = expected;
    m_typeAnswerFont = notetype.fields.at(index).fontName;
    m_typeAnswerSize = notetype.fields.at(index).fontSize;
    m_questionText = typeAnswerQuestionHtml(m_questionText, m_typeAnswerFont, m_typeAnswerSize);
}

void ReviewerView::onTypeAnswerMessage(const QString &action, const QString &value)
{
    if (!m_typeAnswerActive || m_showingAnswer) {
        return;
    }
    if (action == QStringLiteral("focus")) {
        m_typeAnswerFocused = true;
        // Never flip the card out from under someone who is typing: the
        // auto-advance countdown pauses until the input loses focus.
        m_autoTimer.stop();
        // Digits / space / r belong to the text field while it is focused.
        m_card->setStudyShortcutsEnabled(false);
    } else if (action == QStringLiteral("blur")) {
        m_typeAnswerFocused = false;
        m_card->setStudyShortcutsEnabled(true);
        if (!m_showingAnswer) {
            scheduleAutoAdvance();
        }
    } else if (action == QStringLiteral("input")) {
        m_typeAnswerTyped = value;
    } else if (action == QStringLiteral("submit")) {
        m_typeAnswerTyped = value;
        showAnswer();
    }
}

void ReviewerView::answer(int rating)
{
    if (!m_showingAnswer || rating < 0 || rating > 3) {
        return;
    }
    m_autoTimer.stop();
    m_showingAnswer = false;
    m_timer.stop();

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 elapsed = m_questionTime.isValid() ? m_questionTime.elapsed() : 0;
    const uint32_t taken = static_cast<uint32_t>(std::clamp<qint64>(elapsed, 0, 10 * 60 * 1000));

    QString error;
    if (!m_backend->answerCard(m_current.cardId, m_current.states, rating, now, taken, &error)) {
        QMessageBox::warning(this, QStringLiteral("评分"),
                             error.isEmpty() ? QStringLiteral("提交评分失败") : error);
        return;
    }
    ++m_answeredCount;
    m_lastAnsweredCardId = m_current.cardId;
    // 下一张卡可能来自内存队列（不会重新查后端计数），这里先把已答数刷进状态栏。
    updateCounts(m_lastQueued);

    if (!fetchQueue()) {
        showCongrats();
    }
}

void ReviewerView::skipCurrent()
{
    if (!m_showingAnswer || !m_questionTime.isValid()) {
        return;
    }
    // 只动本轮内存状态：绝不调用 backend->answerCard，因此 due / interval /
    // ease / 撤销历史全部不变。退出复习后下一次 reload 会重新取到这张卡。
    m_skippedCardIds.insert(m_current.cardId);
    m_autoTimer.stop();
    m_showingAnswer = false;
    m_timer.stop();
    m_audio->stop();
    if (!fetchQueue()) {
        showCongrats();
    }
}

void ReviewerView::showCongrats()
{
    m_autoTimer.stop();
    m_audio->stop();
    m_showAnswerRow->setVisible(false);
    m_ratingRow->setVisible(false);
    for (auto *button : m_ease) {
        button->setVisible(false);
    }
    if (m_skip) m_skip->setVisible(false);
    m_cardInfo->setVisible(false);
    if (m_tagRow) m_tagRow->setVisible(false);
    m_timer.stop();
    m_timerLabel->clear();
    m_timerIcon->setVisible(false);
    m_status->setText(QStringLiteral("全部完成：本次复习 %1 张").arg(m_answeredCount));
    setCardDocument(QStringLiteral(
                        "<div style=\"text-align:center;margin-top:48px;font-size:22px\">本次复习完成</div>"
                        "<div style=\"text-align:center;margin-top:12px;color:#888\">"
                        "已没有到期的卡片，按「返回」回到牌组列表。</div>"),
                    QString(), 0);
}

void ReviewerView::setCardDocument(const QString &bodyHtml, const QString &css, uint32_t ord)
{
    const bool dark = nightModeActive();
    const QString htmlClass = dark
        ? QStringLiteral(" class=\"night-mode nightMode\" data-bs-theme=\"dark\"")
        : QString();
    QString bodyClasses = QStringLiteral("card card%1").arg(ord + 1);
    if (dark) {
        // Both spellings are in the wild: current Anki uses nightMode on the
        // card/body, older templates and some shared decks use night_mode.
        bodyClasses += QStringLiteral(" nightMode night_mode");
    }

    QString html = QStringLiteral("<!doctype html><html%1><head><meta charset=\"utf-8\">"
                                  "<base href=\"http://%2/\">")
                       .arg(htmlClass, mediaVirtualHost());
    if (!css.isEmpty()) {
        html += QStringLiteral("<style>") + css + QStringLiteral("</style>");
    }
    html += QStringLiteral("<style>") + cardPageStyle() + QStringLiteral("</style>");
    html += QStringLiteral("</head><body class=\"%1\">").arg(bodyClasses);
    if (dark) {
        html += QStringLiteral("<script>") + QString::fromLatin1(kForceDarkScript)
                + QStringLiteral("</script>");
    }
    html += QStringLiteral("<div id=\"qt-stage\"><div id=\"qa\">");
    html += bodyHtml;
    html += QStringLiteral("</div></div>");
    if (dark) {
        html += QStringLiteral("<script>") + QString::fromLatin1(kForceDarkElementsScript)
                + QStringLiteral("</script>");
    }
    html += QStringLiteral("<script>") + cardAudioMarkersScript() + cardLinkMarkersScript()
        + noteLinkMarkersScript() + typeAnswerScript() + clozeRevealScript()
        + reviewShortcutScript()
        + QStringLiteral("</script></body></html>");
    m_card->setHtml(html);
}

void ReviewerView::updateCounts(const QueuedCards &queued)
{
    m_remainingCards = int(queued.newCount + queued.learningCount + queued.reviewCount);
    m_status->setText(QStringLiteral("新 %1 · 学习中 %2 · 待复习 %3 · 已答 %4")
                          .arg(queued.newCount)
                          .arg(queued.learningCount)
                          .arg(queued.reviewCount)
                          .arg(m_answeredCount));
    m_status->setToolTip(m_todayString);
}

void ReviewerView::updateCardInfoLine()
{
    // Advanced-Review-Bottom-Bar port: the current card's scheduling snapshot
    // in the meta row. A failure just hides the line — never blocks reviewing.
    QString error;
    const CardStatsData stats = m_backend->cardStats(m_current.cardId, &error);
    if (!error.isEmpty()) {
        m_cardInfo->setVisible(false);
        if (m_tagRow) m_tagRow->setVisible(false);
        return;
    }
    QString text;
    if (stats.reviews == 0) {
        text = QStringLiteral("新卡");
    } else {
        text = QStringLiteral("间隔 %1 · 难易度 %2 · 复习 %3 次")
                   .arg(ankodec::intervalLabel(stats.intervalDays * 86400),
                        stats.easePermill > 0
                            ? QStringLiteral("%1%").arg(QString::number(
                                  stats.easePermill / 10.0, 'f', 1))
                            : QStringLiteral("—"),
                        QString::number(stats.reviews));
    }
    // B19 · See Previous Card Ratings: the revlog already rides along with
    // cardStats, so this costs no extra backend round trip.
    const QString ratings = addons::recentRatingsLabel(stats.revlog);
    if (!ratings.isEmpty()) {
        text += QStringLiteral(" · 最近 %1").arg(ratings);
    }
    // B21 · Review ETA: average answered time from this card's own revlog
    // times the cards still queued. No extra backend call.
    const QString eta = addons::etaLabel(m_remainingCards, addons::averageTakenSecs(stats.revlog));
    if (!eta.isEmpty()) {
        text += QStringLiteral(" · %1").arg(eta);
    }
    m_cardInfo->setText(text);
    m_cardInfo->setVisible(true);

    // B28 · note tags as clickable chips. The note is already fetched by
    // showCardInfo/copyCardLink paths; here we do one cheap note() call only
    // when the switch is on. Failures just hide the chips.
    if (!SettingsDialog::clickableTags()) {
        m_tagRow->setVisible(false);
        return;
    }
    while (QLayoutItem *item = m_tagRow->layout()->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    int chipCount = 0;
    const CardFullData full = m_backend->cardFull(m_current.cardId, &error);
    if (error.isEmpty() && full.noteId > 0) {
        const NoteData note = m_backend->note(full.noteId, &error);
        if (error.isEmpty()) {
            for (const addons::TagLink &link : addons::tagLinks(note.tags)) {
                auto *chip = new QPushButton(link.label, m_tagRow);
                chip->setFlat(true);
                chip->setCursor(Qt::PointingHandCursor);
                chip->setStyleSheet(QStringLiteral(
                    "QPushButton{color:#4A90D9;text-decoration:underline;border:0;padding:0 2px;}"
                    "QPushButton:hover{color:#2A6DB5;}"));
                connect(chip, &QPushButton::clicked, this,
                        [this, query = link.search]() { emit tagClicked(query); });
                m_tagRow->layout()->addWidget(chip);
                ++chipCount;
            }
        }
    }
    m_tagRow->setVisible(chipCount > 0);
}

void ReviewerView::updateTimerLabel()
{
    if (!m_questionTime.isValid()) {
        m_timerLabel->clear();
        m_timerIcon->setVisible(false);
        return;
    }
    m_timerIcon->setVisible(true);
    if (!m_speedFocus.enabled) {
        m_timerLabel->setStyleSheet(QString());
        m_timerLabel->setText(QStringLiteral("耗时 %1 秒").arg(m_questionTime.elapsed() / 1000));
        return;
    }

    // B17 · Speed Focus: dispatch first (a reveal/answer changes which face
    // is running), then label the face that is actually up.
    const auto action = addons::speedFocusAction(m_speedFocus, m_showingAnswer,
                                                 m_questionTime.elapsed(),
                                                 m_answerTime.isValid() ? m_answerTime.elapsed() : 0);
    switch (action) {
    case addons::SpeedFocusAction::RevealAnswer:
        showAnswer();
        break;
    case addons::SpeedFocusAction::AutoAnswer:
        answer(m_speedFocus.autoRating - 1);
        return; // answer() fetched the next card or shows congrats
    default:
        break;
    }
    const bool timeout = action == addons::SpeedFocusAction::AnswerTimeout
        || action == addons::SpeedFocusAction::RevealAnswer;
    m_timerLabel->setStyleSheet(timeout ? QStringLiteral("color:#d64545;") : QString());
    m_timerLabel->setText(addons::speedFocusCountdownLabel(
        m_speedFocus, m_showingAnswer, m_questionTime.elapsed(),
        m_answerTime.isValid() ? m_answerTime.elapsed() : 0));
}

void ReviewerView::applySpeedFocusPolicy(const addons::SpeedFocusPolicy &policy)
{
    m_speedFocus = policy;
    updateTimerLabel();
}

void ReviewerView::loadAudioPolicy()
{
    QString error;
    const DeckConfigsForUpdateData configs = m_backend->getDeckConfigsForUpdate(m_deckId, &error);
    if (!error.isEmpty()) {
        return; // proto3 defaults: autoplay on, replay question on
    }
    if (const DeckConfigEntry *current = configs.current()) {
        m_autoplay = !current->disableAutoplay;
        m_replayQuestionOnAnswer = !current->skipQuestionWhenReplayingAnswer;
        m_autoQuestionSeconds = current->secondsToShowQuestion;
        m_autoAnswerSeconds = current->secondsToShowAnswer;
        m_autoQuestionAction = current->questionAction;
        m_autoAnswerAction = current->answerAction;
    }
}

void ReviewerView::toggleAutoAdvance()
{
    m_autoAdvance = !m_autoAdvance;
    if (!m_autoAdvance) {
        m_autoTimer.stop();
        m_audioHint->setText(QStringLiteral("自动前进：已关闭"));
        return;
    }
    const float seconds = m_showingAnswer ? m_autoAnswerSeconds : m_autoQuestionSeconds;
    m_audioHint->setText(seconds > 0
        ? QStringLiteral("自动前进：已开启")
        : QStringLiteral("自动前进：已开启（当前预设未设置延迟）"));
    scheduleAutoAdvance();
}

void ReviewerView::scheduleAutoAdvance()
{
    m_autoTimer.stop();
    if (!m_autoAdvance || !m_questionTime.isValid()) {
        return;
    }
    const float seconds = m_showingAnswer ? m_autoAnswerSeconds : m_autoQuestionSeconds;
    if (seconds <= 0) {
        return;
    }
    m_autoTimer.start(static_cast<int>(seconds * 1000.0f));
}

void ReviewerView::onAutoAdvanceTimeout()
{
    if (!m_autoAdvance) {
        return;
    }
    if (!m_showingAnswer) {
        if (m_autoQuestionAction == DeckQuestionShowReminder) {
            m_audioHint->setText(QStringLiteral("自动前进：提醒动作，保留当前卡片"));
            return;
        }
        showAnswer();
        return;
    }
    switch (m_autoAnswerAction) {
    case DeckAnswerAnswerAgain:
        answer(0);
        break;
    case DeckAnswerAnswerGood:
        answer(2);
        break;
    case DeckAnswerAnswerHard:
        answer(1);
        break;
    case DeckAnswerBuryCard:
        buryCurrent();
        break;
    case DeckAnswerShowReminder:
    default:
        m_audioHint->setText(QStringLiteral("自动前进：提醒动作，保留当前卡片"));
        break;
    }
}

void ReviewerView::toggleVoiceRecording()
{
    if (m_voiceRecorder->isRecording()) {
        m_audioHint->setText(QStringLiteral("录音已停止，正在回放…"));
        m_voiceRecorder->stop();
        return;
    }

    if (!m_lastVoicePath.isEmpty()) {
        QFile::remove(m_lastVoicePath);
        m_lastVoicePath.clear();
    }
    const QString path = QDir::tempPath()
        + QStringLiteral("/anki-qt-voice-%1.wav")
              .arg(QDateTime::currentMSecsSinceEpoch());
    QString error;
    if (!m_voiceRecorder->start(path, &error)) {
        m_audioHint->setText(error);
        return;
    }
    m_audioHint->setText(QStringLiteral("录音中…再次 Shift+V 停止"));
}

void ReviewerView::replayLastVoice()
{
    if (m_lastVoicePath.isEmpty() || !QFileInfo::exists(m_lastVoicePath)) {
        m_audioHint->setText(QStringLiteral("还没有录音"));
        return;
    }
    m_audioHint->setText(QStringLiteral("正在回放录音…"));
    m_audio->playFile(m_lastVoicePath, QStringLiteral("录音回放"));
}

void ReviewerView::replayAudio()
{
    m_audioError.clear();
    QVector<AvTag> tags;
    if (!m_showingAnswer) {
        tags = m_questionAv.tags;
    } else {
        if (m_replayQuestionOnAnswer) {
            tags += m_questionAv.tags;
        }
        tags += m_answerAv.tags;
    }
    if (tags.isEmpty()) {
        m_audioHint->setText(QStringLiteral("本面没有可播放的发音"));
        return;
    }
    m_audio->playTags(tags);
}

void ReviewerView::playMarkedTag(bool answerSide, int index)
{
    const ExtractedAvTags &face = answerSide ? m_answerAv : m_questionAv;
    if (index < 0 || index >= face.tags.size()) {
        return;
    }
    m_audioError.clear();
    m_audio->playTag(face.tags.at(index));
}

void ReviewerView::onAccelerator(int key)
{
    // Called from inside the WebView2 accelerator callback; hop back onto the
    // event loop so the backend round trip never runs inside that callback.
    QMetaObject::invokeMethod(this, [this, key]() { handleAccelerator(key); },
                              Qt::QueuedConnection);
}

void ReviewerView::handleAccelerator(int key)
{
    // B55: while the type-answer input owns focus, every shell shortcut would
    // steal a keystroke from the text field. The page submits on Enter itself.
    if (m_typeAnswerActive && !m_showingAnswer && m_typeAnswerFocused) {
        return;
    }
    if (key >= VkDigit1 && key <= VkDigit1 + 3) {
        answer(key - VkDigit1);
    } else if (key >= VkNumpad1 && key <= VkNumpad1 + 3) {
        answer(key - VkNumpad1);
    } else if (key == VkSpace || key == VkReturn) {
        if (!m_showingAnswer) {
            showAnswer();
        }
    } else if (key == VkR || key == VkF5) {
        replayAudio();
    } else if (key == VkControlZ) {
        undoLastAnswer();
    } else if (key == VkEscape) {
        emit finished();
    }
}

void ReviewerView::undoLastAnswer()
{
    QString error;
    if (!m_backend->undo(&error)) {
        QMessageBox::warning(this, QStringLiteral("撤销"),
                             error.isEmpty() ? QStringLiteral("撤销失败") : error);
        return;
    }
    m_pendingCards.clear(); // 撤销会改变到期队列，缓存的调度状态已过期
    if (!fetchQueue()) {
        showCongrats();
    }
}

void ReviewerView::refreshUndoAction()
{
    QString error;
    const QString name = m_backend->undoStatus(&error);
    m_undo->setEnabled(!name.isEmpty());
    m_undo->setToolTip(name.isEmpty()
        ? QStringLiteral("没有可撤销的操作")
        : QStringLiteral("撤销：%1 (Ctrl+Z)").arg(name));
}

void ReviewerView::toggleSuspend()
{
    if (m_current.cardId <= 0) {
        return;
    }
    QString error;
    const CardState state = m_backend->cardState(m_current.cardId, &error);
    const bool suspended = error.isEmpty() && state.queue == -1;
    const bool ok = suspended
        ? m_backend->unsuspendCard(m_current.cardId, &error)
        : m_backend->suspendCard(m_current.cardId, &error);
    if (!ok) {
        QMessageBox::warning(this, QStringLiteral("暂停/恢复"),
                             error.isEmpty() ? QStringLiteral("操作失败") : error);
        return;
    }
    m_pendingCards.clear(); // 暂停会改变队列，缓存的调度状态已过期
    if (!fetchQueue()) {
        showCongrats();
    }
}

void ReviewerView::buryCurrent()
{
    if (m_current.cardId <= 0) {
        return;
    }
    QString error;
    if (!m_backend->buryCard(m_current.cardId, &error)) {
        QMessageBox::warning(this, QStringLiteral("埋卡"),
                             error.isEmpty() ? QStringLiteral("操作失败") : error);
        return;
    }
    // the buried card leaves today's queue
    m_pendingCards.clear(); // 埋卡会改变队列，缓存的调度状态已过期
    if (!fetchQueue()) {
        showCongrats();
    }
}

void ReviewerView::showCardInfo()
{
    if (m_current.cardId <= 0) {
        return;
    }
    CardInfoDialog dialog(m_backend, m_current.cardId, this);
    dialog.exec();
}

void ReviewerView::copyCardLink()
{
    if (m_current.cardId <= 0) {
        return;
    }
    QApplication::clipboard()->setText(cardLinkText(m_current.cardId));
}

void ReviewerView::openCardLink(qint64 cardId)
{
    CardInfoDialog dialog(m_backend, cardId, this);
    dialog.exec();
}

void ReviewerView::openNoteLinkForCurrentNote()
{
    if (m_current.cardId <= 0) {
        return;
    }
    QString error;
    const CardFullData full = m_backend->cardFull(m_current.cardId, &error);
    if (!error.isEmpty() || full.noteId <= 0) {
        QMessageBox::warning(this, QStringLiteral("双链关系"),
                             error.isEmpty() ? QStringLiteral("读取当前笔记失败") : error);
        return;
    }
    NoteLinkDialog dialog(m_backend, full.noteId, this);
    dialog.exec();
}

void ReviewerView::openNoteLinkByTitle(const QString &title)
{
    QString error;
    const qint64 noteId = noteIdByTitle(m_backend, title, &error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("双链关系"), error);
        return;
    }
    if (noteId <= 0) {
        QMessageBox::information(this, QStringLiteral("双链关系"),
                                 QStringLiteral("没有找到首字段为「%1」的笔记。").arg(title));
        return;
    }
    NoteLinkDialog dialog(m_backend, noteId, this);
    dialog.exec();
}

void ReviewerView::setFlagOnCurrent(uint32_t flag)
{
    if (m_current.cardId <= 0) {
        return;
    }
    QString error;
    if (!m_backend->setFlag(m_current.cardId, flag, &error)) {
        QMessageBox::warning(this, QStringLiteral("标记旗帜"),
                             error.isEmpty() ? QStringLiteral("操作失败") : error);
    }
}

void ReviewerView::refreshFlagMenuLabels()
{
    QString error;
    QStringList labels = loadFlagLabels(m_backend, &error);
    if (labels.size() != 7) {
        labels = defaultFlagLabels();
    }
    for (int i = 1; i <= 7 && i < m_flagActions.size(); ++i) {
        m_flagActions.at(i)->setText(labels.at(i - 1));
    }
}

// B32 · 笔记级动作。作用域是「整条笔记」，语义对齐 anki-gpui：标记走官方
// marked 标签，埋藏/挂起/恢复走 bury_or_suspend_cards 的 note_ids 臂。
qint64 ReviewerView::currentNoteId(QString *error)
{
    if (m_current.cardId <= 0) {
        if (error) {
            *error = QStringLiteral("当前没有正在复习的卡片");
        }
        return 0;
    }
    const CardFullData full = m_backend->cardFull(m_current.cardId, error);
    return full.noteId;
}

void ReviewerView::buryCurrentNote()
{
    QString error;
    const qint64 noteId = currentNoteId(&error);
    if (noteId <= 0) {
        QMessageBox::warning(this, QStringLiteral("埋藏笔记"),
                             error.isEmpty() ? QStringLiteral("读取当前笔记失败") : error);
        return;
    }
    if (!reviewactions::buryNote(m_backend, noteId, &error)) {
        QMessageBox::warning(this, QStringLiteral("埋藏笔记"),
                             error.isEmpty() ? QStringLiteral("操作失败") : error);
        return;
    }
    m_pendingCards.clear();
    if (!fetchQueue()) {
        showCongrats();
    }
}

void ReviewerView::toggleSuspendCurrentNote()
{
    QString error;
    const qint64 noteId = currentNoteId(&error);
    if (noteId <= 0) {
        QMessageBox::warning(this, QStringLiteral("暂停/恢复笔记"),
                             error.isEmpty() ? QStringLiteral("读取当前笔记失败") : error);
        return;
    }

    bool suspended = false;
    if (!reviewactions::noteIsSuspended(m_backend, noteId, &suspended, &error)) {
        QMessageBox::warning(this, QStringLiteral("暂停/恢复笔记"),
                             error.isEmpty() ? QStringLiteral("操作失败") : error);
        return;
    }

    const bool ok = suspended
        ? reviewactions::unsuspendNote(m_backend, noteId, &error)
        : reviewactions::suspendNote(m_backend, noteId, &error);
    if (!ok) {
        QMessageBox::warning(this, QStringLiteral("暂停/恢复笔记"),
                             error.isEmpty() ? QStringLiteral("操作失败") : error);
        return;
    }
    m_pendingCards.clear();
    if (!fetchQueue()) {
        showCongrats();
    }
}

void ReviewerView::toggleMarkCurrentNote()
{
    QString error;
    const qint64 noteId = currentNoteId(&error);
    if (noteId <= 0) {
        QMessageBox::warning(this, QStringLiteral("标记笔记"),
                             error.isEmpty() ? QStringLiteral("读取当前笔记失败") : error);
        return;
    }

    bool nowMarked = false;
    if (!reviewactions::toggleNoteMarked(m_backend, noteId, &nowMarked, &error)) {
        QMessageBox::warning(this, QStringLiteral("标记笔记"),
                             error.isEmpty() ? QStringLiteral("操作失败") : error);
        return;
    }
    if (m_audioHint) {
        m_audioHint->setText(nowMarked ? QStringLiteral("已标记笔记")
                                       : QStringLiteral("已取消标记"));
    }
    refreshUndoAction();
}

void ReviewerView::setDueDateOnCurrent()
{
    if (m_current.cardId <= 0) {
        return;
    }
    bool accepted = false;
    const QString spec = QInputDialog::getText(
                             this, QStringLiteral("设置到期日"),
                             QStringLiteral("到期日/间隔（Anki 语法：3、3-7、+2d、1w）："),
                             QLineEdit::Normal, QString(), &accepted)
                             .trimmed();
    if (!accepted || spec.isEmpty()) {
        return;
    }

    QString error;
    if (!m_backend->setDueDate(QVector<qint64>{m_current.cardId}, spec, &error)) {
        QMessageBox::warning(this, QStringLiteral("设置到期日"),
                             error.isEmpty() ? QStringLiteral("操作失败") : error);
        return;
    }
    m_pendingCards.clear();
    if (!fetchQueue()) {
        showCongrats();
    }
}

void ReviewerView::forgetCurrentCard()
{
    if (m_current.cardId <= 0) {
        return;
    }
    QString error;
    if (!m_backend->scheduleCardsAsNew(QVector<qint64>{m_current.cardId}, &error)) {
        QMessageBox::warning(this, QStringLiteral("忘记这张卡"),
                             error.isEmpty() ? QStringLiteral("操作失败") : error);
        return;
    }
    // 重置会改动到期队列与撤销栈，缓存和撤销按钮都要刷新。
    refreshUndoAction();
    m_pendingCards.clear();
    if (!fetchQueue()) {
        showCongrats();
    }
}

void ReviewerView::copyCurrentNoteToNewNote()
{
    QString error;
    const qint64 noteId = currentNoteId(&error);
    if (noteId <= 0) {
        QMessageBox::warning(this, QStringLiteral("复制到新笔记"),
                             error.isEmpty() ? QStringLiteral("当前没有笔记") : error);
        return;
    }
    const NoteData note = m_backend->note(noteId, &error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("复制到新笔记"), error);
        return;
    }
    emit copyNoteRequested(note.notetypeId, note.fields);
}

void ReviewerView::deleteCurrentNote()
{
    QString error;
    const qint64 noteId = currentNoteId(&error);
    if (noteId <= 0) {
        QMessageBox::warning(this, QStringLiteral("删除笔记"),
                             error.isEmpty() ? QStringLiteral("当前没有笔记") : error);
        return;
    }
    if (!m_backend->removeNotes(QVector<qint64>{noteId}, &error)) {
        QMessageBox::warning(this, QStringLiteral("删除笔记"),
                             error.isEmpty() ? QStringLiteral("操作失败") : error);
        return;
    }
    // 删除会改动队列与撤销栈；能撤销是官方行为，刷新按钮让用户看得见。
    refreshUndoAction();
    m_pendingCards.clear();
    if (!fetchQueue()) {
        showCongrats();
    }
}

void ReviewerView::showPreviousCardInfo()
{
    if (m_lastAnsweredCardId <= 0) {
        QMessageBox::information(this, QStringLiteral("上一张卡信息"),
                                 QStringLiteral("本轮还没有已评分的卡片。"));
        return;
    }
    CardInfoDialog dialog(m_backend, m_lastAnsweredCardId, this);
    dialog.exec();
}

void ReviewerView::editCurrentNote()
{
    QString error;
    const qint64 noteId = currentNoteId(&error);
    if (noteId <= 0) {
        QMessageBox::warning(this, QStringLiteral("编辑笔记"),
                             error.isEmpty() ? QStringLiteral("当前没有笔记") : error);
        return;
    }
    emit editNoteRequested(noteId);
}
