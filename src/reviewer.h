#pragma once

#include <QElapsedTimer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVector>
#include <QWidget>

#include "addons.h"
#include "sched_codec.h"

class AnkiBackend;
class AudioPlayer;
class CardHost;
class QAction;
class QLabel;
class QPushButton;
class QResizeEvent;
class VoiceRecorder;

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
    /// B36: 用户按 `O` 或点了「牌组选项…」；壳层据此打开当前牌组的
    /// DeckOptionsDialog。复习器自己不弹窗，保持与主窗口一致的入口。
    void deckOptionsRequested(qint64 deckId);
    /// B38: Ctrl+Alt+E / 菜单「复制到新笔记…」；壳层用字段内容打开
    /// 预填好的 AddNoteDialog。
    void copyNoteRequested(qint64 notetypeId, const QStringList &fields);
    /// B41: `E` / 菜单「编辑笔记…」；壳层打开 EditNoteDialog 编辑当前笔记。
    void editNoteRequested(qint64 noteId);

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    bool fetchQueue();
    void showQuestion();
    void showAnswer();
    void answer(int rating);
    /// 跳过本轮：只把当前卡记入本轮内存跳过表，不调用 answerCard、不改进度。
    void skipCurrent();
    void showCongrats();
    void setCardDocument(const QString &bodyHtml, const QString &css, uint32_t ord);
    void updateCounts(const QueuedCards &queued);
    void updateTimerLabel();
    void loadAudioPolicy();
    /// B42: Shift+A 切换“自动前进”。开启后按当前牌组预设的
    /// seconds_to_show_question/answer 与问题/答案动作自动翻面或评分。
    void toggleAutoAdvance();
    void scheduleAutoAdvance();
    void onAutoAdvanceTimeout();
    /// B43: Shift+V 开始/停止录制本人口述，停止后立即回放；V 重播最近录音。
    void toggleVoiceRecording();
    void replayLastVoice();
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
    /// 双链：当前笔记的链路面板；按标题打开（卡面里的 [[笔记名]] 被点击时走这条）。
    void openNoteLinkForCurrentNote();
    void openNoteLinkByTitle(const QString &title);
    void setFlagOnCurrent(uint32_t flag);
    /// B34：按集合配置的 `flagLabels` 刷新「标记旗帜」里的 7 个名字。
    void refreshFlagMenuLabels();
    // B32 · 笔记级动作（对齐 gpui 的 `*` / `=` / `!` 与设置到期日）。作用域是
    // 当前笔记而不是当前卡：标记走官方 marked 标签，埋藏/挂起/恢复走 note_ids。
    qint64 currentNoteId(QString *error);
    void buryCurrentNote();
    void toggleSuspendCurrentNote();
    void toggleMarkCurrentNote();
    void setDueDateOnCurrent();
    /// B37 · Ctrl+Alt+N / 菜单：把当前卡重置为新卡（scheduler 17/18）。
    void forgetCurrentCard();
    /// B38 · Ctrl+Alt+E / 菜单：把当前笔记字段带进新增笔记对话框。
    void copyCurrentNoteToNewNote();
    /// B39 · Ctrl+Delete / 菜单：删除当前笔记（连带卡片），保留撤销记录。
    void deleteCurrentNote();
    /// B40 · Ctrl+Alt+I / 菜单：查看本轮上一张已答卡片的信息。
    void showPreviousCardInfo();
    /// B41 · `E` / 菜单：发信号让壳层编辑当前笔记字段。
    void editCurrentNote();
    void updateTodayString();
    void updateCardInfoLine();
    /// B55 · typing answer. prepareTypeAnswer resolves `[[type:…]]` against the
    /// current card's note/notetype, swaps in the input on the question face
    /// and remembers the expected text; showAnswer then asks rslib to compare.
    void prepareTypeAnswer();
    void resetTypeAnswer();
    void onTypeAnswerMessage(const QString &action, const QString &value);

    AnkiBackend *m_backend;
    AudioPlayer *m_audio = nullptr;
    VoiceRecorder *m_voiceRecorder = nullptr;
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
    /// B34：8 个条目（0=无旗帜，1..7=七种颜色），改名后只换文字不改动作。
    QVector<QAction *> m_flagActions;
    QPushButton *m_ease[4] = {};
    QPushButton *m_skip = nullptr;
    /// cardId → 本轮已跳过。退出复习（start()）即清空，下一次复习会重新取到它们。
    QSet<qint64> m_skippedCardIds;
    /// 一次取多张卡做本轮内存队列（与 gpui 的跳过语义一致）；调度状态改变时清空。
    QVector<QueuedCardEntry> m_pendingCards;
    QueuedCards m_lastQueued; // 计数快照：从内存队列取卡时状态栏也要跟着已答数刷新
    QString m_todayString;

    QTimer m_timer;
    QTimer m_autoTimer;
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
    /// B43: path of the most recent voice capture, replayed by `V`.
    QString m_lastVoicePath;
    qint64 m_deckId = 0;
    /// B40：本轮最后一张已评分卡；Ctrl+Alt+I 用它打开「上一张卡信息」。
    qint64 m_lastAnsweredCardId = 0;
    int m_answeredCount = 0;
    int m_remainingCards = 0;
    bool m_showingAnswer = false;
    bool m_autoplay = true;
    bool m_replayQuestionOnAnswer = true;
    /// B42: auto-advance is off by default and only lives for this session.
    bool m_autoAdvance = false;
    float m_autoQuestionSeconds = 0;
    float m_autoAnswerSeconds = 0;
    int m_autoQuestionAction = 0; // deck_config QuestionAction, 0=show answer
    int m_autoAnswerAction = 0;   // deck_config AnswerAction, 0=bury
    /// B55: type-answer state for the current question.
    bool m_typeAnswerActive = false;
    bool m_typeAnswerCloze = false;
    bool m_typeAnswerCombining = true;
    bool m_typeAnswerFocused = false;
    QString m_typeAnswerField;
    QString m_typeAnswerExpected;
    QString m_typeAnswerFont;
    QString m_typeAnswerTyped;
    uint32_t m_typeAnswerSize = 0;
};
