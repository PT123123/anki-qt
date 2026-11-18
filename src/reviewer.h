#pragma once

#include <QElapsedTimer>
#include <QString>
#include <QTimer>
#include <QWidget>

#include "addons.h"
#include "sched_codec.h"

class AnkiBackend;
class AudioPlayer;
class CardHost;
class QLabel;
class QPushButton;
class QResizeEvent;

/// Study surface: fetch the deck's due card, show it in the CardHost WebView2,
/// reveal the answer, rate 1–4, move on. Mirrors the official reviewer loop:
/// one card fetched at a time (fetch_limit = 1), queue refreshed after every
/// answer, SchedulingStates echoed back verbatim in the CardAnswer.
class ReviewerView : public QWidget
{
    Q_OBJECT
public:
    explicit ReviewerView(AnkiBackend *backend, QWidget *parent = nullptr);

    /// Switches the collection's current deck to deckId and renders the first
    /// due card. False means nothing is due (a message was shown).
    bool start(qint64 deckId);

    /// Media folder exposed to card HTML under mediaVirtualHost().
    void setMediaDirectory(const QString &dir);

    /// B17: overrides the policy loaded from settings at start(); the e2e
    /// gate uses it to drive a 1-second countdown without touching settings.
    void applySpeedFocusPolicy(const addons::SpeedFocusPolicy &policy);

signals:
    /// User pressed 返回 / escape. The deck browser re-selects afterwards.
    void finished();
    /// B28: a tag chip in the meta row was clicked; the shell opens the
    /// browser with this search query.
    void tagClicked(const QString &searchQuery);

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    bool fetchQueue();
    void showQuestion();
    void showAnswer();
    void answer(int rating);
    void showCongrats();
    void setCardDocument(const QString &bodyHtml, const QString &css, uint32_t ord);
    void updateCounts(const QueuedCards &queued);
    void updateTimerLabel();
    void loadAudioPolicy();
    void replayAudio();
    void playMarkedTag(bool answerSide, int index);
    void onAccelerator(int key);
    void handleAccelerator(int key);
    void undoLastAnswer();
    void refreshUndoAction();
    void toggleSuspend();
    void buryCurrent();
    void showCardInfo();
    void copyCardLink();
    void openCardLink(qint64 cardId);
    void setFlagOnCurrent(uint32_t flag);
    void updateTodayString();
    void updateCardInfoLine();

    AnkiBackend *m_backend;
    AudioPlayer *m_audio = nullptr;
    CardHost *m_card = nullptr;
    QLabel *m_status = nullptr;
    QLabel *m_cardInfo = nullptr;
    QWidget *m_tagRow = nullptr;
    QLabel *m_audioHint = nullptr;
    QLabel *m_timerLabel = nullptr;
    QLabel *m_timerIcon = nullptr;
    QLabel *m_deckTitle = nullptr;
    QWidget *m_topBar = nullptr;
    QWidget *m_dock = nullptr;
    QWidget *m_showAnswerRow = nullptr;
    QWidget *m_ratingRow = nullptr;
    QPushButton *m_back = nullptr;
    QPushButton *m_showAnswer = nullptr;
    QPushButton *m_undo = nullptr;
    QPushButton *m_more = nullptr;
    QPushButton *m_ease[4] = {};
    QString m_todayString;

    QTimer m_timer;
    QElapsedTimer m_questionTime;
    QElapsedTimer m_answerTime;
    addons::SpeedFocusPolicy m_speedFocus;
    QueuedCardEntry m_current;
    RenderedCard m_rendered;
    ExtractedAvTags m_questionAv;
    ExtractedAvTags m_answerAv;
    QString m_questionText;
    QString m_answerText;
    QString m_audioError;
    qint64 m_deckId = 0;
    int m_answeredCount = 0;
    int m_remainingCards = 0;
    bool m_showingAnswer = false;
    bool m_autoplay = true;
    bool m_replayQuestionOnAnswer = true;
};
