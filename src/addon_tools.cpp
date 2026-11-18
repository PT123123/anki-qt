#include "addon_tools.h"

#include <QComboBox>
#include <QDateTime>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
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
#include "deck_codec.h"
#include "deckoptions.h"

AddonToolsDialog::AddonToolsDialog(AnkiBackend *backend, QWidget *parent)
    : QDialog(parent), m_backend(backend)
{
    setWindowTitle(QStringLiteral("插件工具箱"));
    resize(680, 660);
    auto *layout = new QVBoxLayout(this);

    auto *note = new QLabel(QStringLiteral(
        "批量生成语音 / 考试计划 / FSRS 调度。集合改动均可通过「撤销」恢复。"), this);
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

    // ---- B24 · FSRS Helper ----
    auto *fsrsBox = new QGroupBox(QStringLiteral("FSRS 调度工具"), this);
    auto *fsrsForm = new QFormLayout(fsrsBox);
    m_fsrsSearch = new QLineEdit(this);
    m_fsrsSearch->setPlaceholderText(QStringLiteral("卡片搜索，如 deck:英语"));
    fsrsForm->addRow(QStringLiteral("目标卡片"), m_fsrsSearch);
    m_offsetDays = new QSpinBox(this);
    m_offsetDays->setRange(-365, 365);
    m_offsetDays->setValue(3);
    fsrsForm->addRow(QStringLiteral("偏移天数（负数为提前）"), m_offsetDays);
    auto *shiftRow = new QWidget(fsrsBox);
    auto *shiftLayout = new QHBoxLayout(shiftRow);
    auto *postpone = new QPushButton(QStringLiteral("延后"), shiftRow);
    auto *advance = new QPushButton(QStringLiteral("提前"), shiftRow);
    shiftLayout->addWidget(postpone);
    shiftLayout->addWidget(advance);
    fsrsForm->addRow(QString(), shiftRow);
    connect(postpone, &QPushButton::clicked, this, [this]() { runFsrsShift(true); });
    connect(advance, &QPushButton::clicked, this, [this]() { runFsrsShift(false); });

    m_balanceDays = new QSpinBox(this);
    m_balanceDays->setRange(1, 90);
    m_balanceDays->setValue(7);
    fsrsForm->addRow(QStringLiteral("分摊到未来天数"), m_balanceDays);
    m_balanceButton = new QPushButton(QStringLiteral("负载均衡（重排到期日）"), this);
    fsrsForm->addRow(QString(), m_balanceButton);
    connect(m_balanceButton, &QPushButton::clicked, this, &AddonToolsDialog::runLoadBalance);

    m_easyWeekdaysOff = new QSpinBox(this);
    m_easyWeekdaysOff->setRange(0, 6);
    m_easyWeekdaysOff->setValue(2);
    fsrsForm->addRow(QStringLiteral("轻松日数量（0=周六起两天）"), m_easyWeekdaysOff);
    m_easyReduction = new QDoubleSpinBox(this);
    m_easyReduction->setRange(0.0, 0.9);
    m_easyReduction->setSingleStep(0.05);
    m_easyReduction->setValue(0.5);
    fsrsForm->addRow(QStringLiteral("轻松日减量比例"), m_easyReduction);
    m_easyApply = new QPushButton(QStringLiteral("应用轻松日并开启负载均衡"), this);
    fsrsForm->addRow(QString(), m_easyApply);
    connect(m_easyApply, &QPushButton::clicked, this, &AddonToolsDialog::runEasyDays);
    layout->addWidget(fsrsBox);

    // ---- B26 · Exam Planner ----
    auto *examBox = new QGroupBox(QStringLiteral("考试计划"), this);
    auto *examForm = new QFormLayout(examBox);
    m_examDeck = new QComboBox(this);
    examForm->addRow(QStringLiteral("目标牌组"), m_examDeck);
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
    m_applyPlanButton = new QPushButton(QStringLiteral("写入牌组每日新卡上限"), this);
    examForm->addRow(QString(), m_applyPlanButton);
    connect(m_applyPlanButton, &QPushButton::clicked, this, &AddonToolsDialog::applyExamPlan);
    layout->addWidget(examBox);

    m_progress = new QProgressBar(this);
    m_progress->setVisible(false);
    layout->addWidget(m_progress);
    m_log = new QPlainTextEdit(this);
    m_log->setReadOnly(true);
    m_log->setPlaceholderText(QStringLiteral("执行日志"));
    layout->addWidget(m_log, 1);

    refreshDecks();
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

void AddonToolsDialog::refreshDecks()
{
    m_examDeck->clear();
    QString error;
    const QVector<DeckEntry> decks = m_backend->deckNames(&error);
    if (!error.isEmpty()) {
        m_log->appendPlainText(QStringLiteral("牌组列表加载失败：%1").arg(error));
        return;
    }
    for (const DeckEntry &deck : decks) {
        m_examDeck->addItem(deck.name, deck.id);
    }
}

void AddonToolsDialog::runFsrsShift(bool postpone)
{
    const QString query = m_fsrsSearch->text().trimmed();
    if (query.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("FSRS 调度"), QStringLiteral("请先填写卡片搜索条件。"));
        return;
    }
    QString error;
    const QVector<qint64> cardIds = m_backend->searchCards(query, &error);
    if (!error.isEmpty() || cardIds.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("FSRS 调度"),
                             error.isEmpty() ? QStringLiteral("没有匹配的卡片。") : error);
        return;
    }

    // rslib set_due_date takes an ABSOLUTE day spec, so group cards by the
    // resulting due and issue one undoable call per bucket. New-card ordering
    // (queue 0) is not a due date and must never be rewritten this way.
    const int delta = postpone ? m_offsetDays->value() : -m_offsetDays->value();
    QMap<int, QVector<qint64>> byDue;
    int skipped = 0;
    for (qint64 cardId : cardIds) {
        const CardFullData full = m_backend->cardFull(cardId, &error);
        if (!error.isEmpty() || (full.queue != 2 && full.queue != 3)) {
            ++skipped;
            continue;
        }
        byDue[qMax(1, full.due + delta)].append(cardId);
    }
    int written = 0;
    for (auto it = byDue.constBegin(); it != byDue.constEnd(); ++it) {
        if (m_backend->setDueDate(it.value(), QString::number(it.key()), &error)) {
            written += it.value().size();
        } else {
            m_log->appendPlainText(QStringLiteral("改期到第 %1 天失败：%2").arg(it.key()).arg(error));
        }
    }
    m_log->appendPlainText(QStringLiteral("改期完成：%1 张，跳过（新卡/学习卡）%2 张。").arg(written).arg(skipped));
    if (written > 0) emit changed();
}

void AddonToolsDialog::runLoadBalance()
{
    const QString query = m_fsrsSearch->text().trimmed();
    if (query.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("负载均衡"), QStringLiteral("请先填写卡片搜索条件。"));
        return;
    }
    QString error;
    const QVector<qint64> cardIds = m_backend->searchCards(query, &error);
    if (!error.isEmpty() || cardIds.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("负载均衡"),
                             error.isEmpty() ? QStringLiteral("没有匹配的卡片。") : error);
        return;
    }
    QVector<qint64> dueCards;
    for (qint64 cardId : cardIds) {
        const CardFullData full = m_backend->cardFull(cardId, &error);
        if (error.isEmpty() && (full.queue == 2 || full.queue == 3)) dueCards.append(cardId);
    }
    const QVector<int> plan = addons::loadBalancePlan(dueCards.size(), m_balanceDays->value());
    if (plan.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("负载均衡"), QStringLiteral("没有可分配的到期卡片。"));
        return;
    }
    int cursor = 0;
    int written = 0;
    for (int bucket = 0; bucket < plan.size(); ++bucket) {
        const int count = plan.at(bucket);
        if (count == 0) continue;
        const QVector<qint64> slice = dueCards.mid(cursor, count);
        cursor += count;
        // Bucket 0 would be today; start the spread tomorrow so nothing lands
        // retroactively and the whole plan stays inside the coming N days.
        if (m_backend->setDueDate(slice, QString::number(bucket + 1), &error)) {
            written += slice.size();
        } else {
            m_log->appendPlainText(QStringLiteral("分配到第 %1 天失败：%2").arg(bucket + 1).arg(error));
        }
    }
    m_log->appendPlainText(QStringLiteral("负载均衡完成：%1 张分配到未来 %2 天。").arg(written).arg(plan.size()));
    if (written > 0) emit changed();
}

void AddonToolsDialog::runEasyDays()
{
    const qint64 deckId = m_examDeck->currentData().toLongLong();
    if (deckId <= 0) {
        QMessageBox::warning(this, QStringLiteral("轻松日"), QStringLiteral("请先选择牌组。"));
        return;
    }
    QString error;
    const DeckConfigsForUpdateData data = m_backend->getDeckConfigsForUpdate(deckId, &error);
    const DeckConfigEntry *config = data.current();
    if (!error.isEmpty() || !config) {
        QMessageBox::warning(this, QStringLiteral("轻松日"),
                             error.isEmpty() ? QStringLiteral("牌组没有可用配置。") : error);
        return;
    }
    QVector<float> percentages;
    const QVector<double> weights =
        addons::easyDayPercentages(m_easyWeekdaysOff->value(), m_easyReduction->value());
    for (double weight : weights) percentages.append(static_cast<float>(weight));
    const QByteArray newConfig = ankodec::encodeEditedEasyDays(config->configRaw, percentages);
    const QByteArray newDeckConfig = ankodec::wrapDeckConfig(config->raw, newConfig);
    if (newDeckConfig.isEmpty() || !m_backend->updateDeckConfigs(deckId, newDeckConfig, &error)) {
        QMessageBox::warning(this, QStringLiteral("轻松日"),
                             error.isEmpty() ? QStringLiteral("配置写入失败。") : error);
        return;
    }
    // Easy-day weights only take effect with the global load balancer on.
    if (!m_backend->setLoadBalancerEnabled(true, &error)) {
        QMessageBox::warning(this, QStringLiteral("轻松日"),
                             QStringLiteral("权重已保存，但开启负载均衡失败：%1").arg(error));
        return;
    }
    m_log->appendPlainText(QStringLiteral("轻松日已写入「%1」，并开启负载均衡。").arg(data.deckName));
    emit changed();
}

void AddonToolsDialog::applyExamPlan()
{
    const qint64 deckId = m_examDeck->currentData().toLongLong();
    if (deckId <= 0) {
        QMessageBox::warning(this, QStringLiteral("考试计划"), QStringLiteral("请先选择牌组。"));
        return;
    }
    const addons::ExamPlan plan =
        addons::examPlan(m_pending->value(), m_days->value(), m_weeklyDays->value());
    if (!plan.viable) {
        QMessageBox::warning(this, QStringLiteral("考试计划"),
                             QStringLiteral("该计划不可行，无法写入。"));
        return;
    }
    QString error;
    const DeckConfigsForUpdateData data = m_backend->getDeckConfigsForUpdate(deckId, &error);
    const DeckConfigEntry *config = data.current();
    if (!error.isEmpty() || !config) {
        QMessageBox::warning(this, QStringLiteral("考试计划"),
                             error.isEmpty() ? QStringLiteral("牌组没有可用配置。") : error);
        return;
    }
    const QByteArray newConfig = ankodec::encodeEditedConfig(
        config->configRaw, static_cast<uint32_t>(plan.dailyNew), config->reviewsPerDay,
        config->learnSteps, config->relearnSteps, config->initialEase);
    const QByteArray newDeckConfig = ankodec::wrapDeckConfig(config->raw, newConfig);
    if (newDeckConfig.isEmpty() || !m_backend->updateDeckConfigs(deckId, newDeckConfig, &error)) {
        QMessageBox::warning(this, QStringLiteral("考试计划"),
                             error.isEmpty() ? QStringLiteral("配置写入失败。") : error);
        return;
    }
    m_plan->setText(addons::examPlanLabel(plan) + QStringLiteral("（已写入牌组）"));
    m_log->appendPlainText(
        QStringLiteral("「%1」每日新卡上限已设为 %2。").arg(data.deckName).arg(plan.dailyNew));
    emit changed();
}
