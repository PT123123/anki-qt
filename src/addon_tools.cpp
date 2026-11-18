#include "addon_tools.h"

#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSet>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QFutureWatcher>
#include <QtConcurrent>

#include <functional>

#include "addons.h"
#include "anki_backend.h"

AddonToolsDialog::AddonToolsDialog(AnkiBackend *backend, QWidget *parent)
    : QDialog(parent), m_backend(backend)
{
    setWindowTitle(QStringLiteral("插件工具箱"));
    resize(620, 520);
    auto *layout = new QVBoxLayout(this);

    auto *note = new QLabel(QStringLiteral(
        "批量生成语音 / 考试计划 / 调度工具。所有改动都可通过「撤销」恢复。"), this);
    note->setWordWrap(true);
    layout->addWidget(note);

    // ---- B23 · TTS batch generation ----
    auto *ttsBox = new QGroupBox(QStringLiteral("批量生成语音（TTS）"), this);
    auto *ttsForm = new QFormLayout(ttsBox);
    m_search = new QLineEdit(this);
    m_search->setPlaceholderText(QStringLiteral("卡片搜索，如 deck:英语 或 tag:听力"));
    ttsForm->addRow(QStringLiteral("目标卡片"), m_search);

    m_voice = new QComboBox(this);
    ttsForm->addRow(QStringLiteral("语音"), m_voice);
    refreshVoices();

    m_fieldIndex = new QSpinBox(this);
    m_fieldIndex->setRange(0, 9);
    m_fieldIndex->setValue(0);
    ttsForm->addRow(QStringLiteral("字段序号（从 0 起）"), m_fieldIndex);

    m_ttsButton = new QPushButton(QStringLiteral("合成并写入 [sound:]"), this);
    ttsForm->addRow(QString(), m_ttsButton);
    connect(m_ttsButton, &QPushButton::clicked, this, &AddonToolsDialog::runTtsBatch);
    layout->addWidget(ttsBox);

    // ---- B26 · Exam Planner ----
    auto *examBox = new QGroupBox(QStringLiteral("考试计划"), this);
    auto *examForm = new QFormLayout(examBox);
    m_pending = new QSpinBox(this);
    m_pending->setRange(1, 100000);
    m_pending->setValue(100);
    examForm->addRow(QStringLiteral("待学新卡"), m_pending);
    m_days = new QSpinBox(this);
    m_days->setRange(1, 365);
    m_days->setValue(14);
    examForm->addRow(QStringLiteral("距考试天数"), m_days);
    m_weeklyDays = new QSpinBox(this);
    m_weeklyDays->setRange(1, 7);
    m_weeklyDays->setValue(7);
    examForm->addRow(QStringLiteral("每周学习天数"), m_weeklyDays);
    m_planButton = new QPushButton(QStringLiteral("计算计划"), this);
    examForm->addRow(QString(), m_planButton);
    connect(m_planButton, &QPushButton::clicked, this, &AddonToolsDialog::runExamPlan);
    m_plan = new QLabel(this);
    m_plan->setWordWrap(true);
    examForm->addRow(QStringLiteral("结果"), m_plan);
    layout->addWidget(examBox);

    m_progress = new QProgressBar(this);
    m_progress->setVisible(false);
    layout->addWidget(m_progress);
    m_log = new QPlainTextEdit(this);
    m_log->setReadOnly(true);
    m_log->setPlaceholderText(QStringLiteral("执行日志"));
    layout->addWidget(m_log, 1);
}

void AddonToolsDialog::refreshVoices()
{
    m_voice->clear();
    QString error;
    const QVector<TtsVoice> voices = m_backend->allTtsVoices(true, &error);
    if (!error.isEmpty()) {
        m_log->appendPlainText(QStringLiteral("语音列表加载失败：%1").arg(error));
        return;
    }
    for (const TtsVoice &voice : voices) {
        m_voice->addItem(voice.name, voice.id);
    }
}

void AddonToolsDialog::runExamPlan()
{
    const addons::ExamPlan plan =
        addons::examPlan(m_pending->value(), m_days->value(), m_weeklyDays->value());
    m_plan->setText(addons::examPlanLabel(plan));
}

void AddonToolsDialog::runTtsBatch()
{
    if (!m_backend || m_voice->count() == 0) {
        QMessageBox::warning(this, QStringLiteral("批量语音"), QStringLiteral("没有可用语音。"));
        return;
    }
    const QString query = m_search->text().trimmed();
    if (query.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("批量语音"), QStringLiteral("请先填写卡片搜索条件。"));
        return;
    }
    QString error;
    const QVector<qint64> cardIds = m_backend->searchCards(query, &error);
    if (!error.isEmpty() || cardIds.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("批量语音"),
                             error.isEmpty() ? QStringLiteral("没有匹配的卡片。") : error);
        return;
    }

    // Collect the note/field work up front on the GUI thread (backend note()
    // is a quick local read); the blocking synthesis runs off-thread.
    struct Job
    {
        qint64 noteId;
        QString fieldText;
        QString mediaName;
    };
    QVector<Job> jobs;
    QSet<qint64> seen;
    const int fieldIndex = m_fieldIndex->value();
    for (qint64 cardId : cardIds) {
        const CardFullData full = m_backend->cardFull(cardId, &error);
        if (!error.isEmpty() || full.noteId <= 0 || seen.contains(full.noteId)) continue;
        seen.insert(full.noteId);
        const NoteData note = m_backend->note(full.noteId, &error);
        if (!error.isEmpty() || fieldIndex < 0 || fieldIndex >= note.fields.size()) continue;
        const QString plain = addons::ttsPlainText(note.fields.at(fieldIndex));
        if (plain.isEmpty()) continue;
        jobs.append({full.noteId, plain, addons::ttsMediaName(plain, full.noteId, 40)});
    }
    if (jobs.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("批量语音"), QStringLiteral("没有需要合成的字段。"));
        return;
    }

    const QString voiceId = m_voice->currentData().toString();
    m_ttsButton->setEnabled(false);
    m_progress->setVisible(true);
    m_progress->setRange(0, 0); // busy: synthesis duration is voice/text dependent

    auto *watcher = new QFutureWatcher<int>(this);
    connect(watcher, &QFutureWatcher<int>::finished, this, [this, watcher, jobs]() {
        const int written = watcher->result();
        m_progress->setVisible(false);
        m_ttsButton->setEnabled(true);
        m_log->appendPlainText(QStringLiteral("已写入 %1 / %2 个语音文件。").arg(written).arg(jobs.size()));
        if (written > 0) emit changed();
        watcher->deleteLater();
    });

    // Snapshot everything the worker needs. The worker never touches widgets;
    // it reports progress/failures through the watcher on the GUI thread.
    const int fieldIdx = m_fieldIndex->value();
    auto task = [this, jobs, voiceId, fieldIdx]() -> int {
        int written = 0;
        QString error;
        for (const Job &job : jobs) {
            const QString temp = QDir::temp().filePath(
                QStringLiteral("anki-qt-tts-%1-%2.mp3").arg(job.noteId).arg(QDateTime::currentMSecsSinceEpoch()));
            if (!m_backend->writeTtsStream(temp, voiceId, 1.0f, job.fieldText, &error)) {
                continue;
            }
            QFile file(temp);
            if (!file.open(QIODevice::ReadOnly)) {
                QFile::remove(temp);
                continue;
            }
            const QString stored = m_backend->storeMediaFile(job.mediaName, file.readAll(), &error);
            file.close();
            QFile::remove(temp);
            if (!error.isEmpty() || stored.isEmpty()) continue;
            // Append the sound tag to the note's field via a full note update.
            const NoteData note = m_backend->note(job.noteId, &error);
            if (error.isEmpty() && fieldIdx >= 0 && fieldIdx < note.fields.size()) {
                NoteData updated = note;
                const QString tag = addons::ttsSoundTag(stored);
                if (!updated.fields.at(fieldIdx).contains(tag)) {
                    updated.fields[fieldIdx] += tag;
                    if (m_backend->updateNotes({updated}, &error)) ++written;
                }
            }
        }
        return written;
    };
    watcher->setFuture(QtConcurrent::run(task));
}
