#pragma once

#include <QByteArray>
#include <QDialog>
#include <QString>
#include <QVector>

#include <cstdint>

class AnkiBackend;
class QCheckBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

/// One DeckConfig entry from deck_config get_deck_configs_for_update. The raw
/// bytes are kept verbatim; editing rewrites only the Config sub-fields the
/// options dialog touches, so FSRS parameters and everything else survive
/// bit-for-bit.
struct DeckConfigEntry
{
    qint64 id = 0;
    QString name;
    QByteArray raw;       // whole DeckConfig message body
    QByteArray configRaw; // Config submessage body (DeckConfig field 5)
    uint32_t newPerDay = 0;
    uint32_t reviewsPerDay = 0;
    float initialEase = 0;
    QVector<float> learnSteps;   // minutes
    QVector<float> relearnSteps; // minutes
    QVector<float> easyDaysPercentages; // Config field 4: 7 weekday weights
    // B57 · FSRS simulator inputs. fsrsParams6/5/4 (fields 6/5/3) are the
    // preset's saved weights; the shell hands them to the backend untouched.
    QVector<float> fsrsParams6;
    QVector<float> fsrsParams5;
    QVector<float> fsrsParams4;
    float desiredRetention = 0;        // field 37
    float historicalRetention = 0;     // field 40
    uint32_t maximumReviewInterval = 0; // field 16
    int reviewOrder = 0;               // field 33
    int leechAction = 0;               // field 21
    uint32_t leechThreshold = 0;       // field 22
    QString paramSearch;               // field 45, optimizer search override
    QString ignoreRevlogsBeforeDate;   // field 46, "YYYY-MM-DD" or empty
    // Reviewer audio policy. Both are stored inverted in the proto, so the
    // proto3 defaults (false) mean autoplay on and replay-question on.
    bool disableAutoplay = false;
    bool skipQuestionWhenReplayingAnswer = false;
    // Auto-advance / secondary timer. Seconds 0 (proto3 default) means the
    // face is never advanced automatically. questionAction: 0=show answer,
    // 1=show reminder. answerAction: 0=bury, 1=again, 2=good, 3=hard,
    // 4=show reminder.
    float secondsToShowQuestion = 0;
    float secondsToShowAnswer = 0;
    int questionAction = 0;
    int answerAction = 0;
};

/// Config.QuestionAction / Config.AnswerAction enum values, mirrored so the
/// reviewer can switch on names instead of magic numbers.
enum DeckQuestionAction {
    DeckQuestionShowAnswer = 0,
    DeckQuestionShowReminder = 1,
};
enum DeckAnswerAction {
    DeckAnswerBuryCard = 0,
    DeckAnswerAnswerAgain = 1,
    DeckAnswerAnswerGood = 2,
    DeckAnswerAnswerHard = 3,
    DeckAnswerShowReminder = 4,
};

struct DeckConfigsForUpdateData
{
    QVector<DeckConfigEntry> configs;
    /// DeckConfigsForUpdate.defaults: Anki's fallback preset. Its
    /// fsrs_params_6 holds the FSRS-6 defaults for a preset that has not been
    /// saved yet, so the simulator can still run.
    DeckConfigEntry defaults;
    qint64 currentConfigId = 0;
    QString deckName;
    bool fsrs = false;                     // collection-level FSRS switch
    bool newCardsIgnoreReviewLimit = false;
    bool applyAllParentLimits = false;
    bool fsrsHealthCheck = false;
    QString cardStateCustomizer;
    /// Raw CurrentDeck.Limits body; echoed back so per-deck overrides survive.
    QByteArray currentDeckLimitsRaw;
    // Decoded CurrentDeck.Limits overrides (optional proto fields).
    bool hasNewLimit = false;
    uint32_t newLimit = 0;
    bool hasReviewLimit = false;
    uint32_t reviewLimit = 0;
    bool hasRetentionOverride = false;
    float retentionOverride = 0;

    const DeckConfigEntry *current() const
    {
        for (const auto &config : configs) {
            if (config.id == currentConfigId) {
                return &config;
            }
        }
        return nullptr;
    }
};

/// Collection-level switches carried by UpdateDeckConfigsRequest. A plain
/// options save must send the user's choices; the backend's two-argument
/// overload preserves the stored values for callers that don't edit them.
struct DeckConfigSwitches
{
    QString cardStateCustomizer;
    bool newCardsIgnoreReviewLimit = false;
    bool fsrs = false;
    bool applyAllParentLimits = false;
    bool fsrsHealthCheck = false;
    QByteArray currentDeckLimitsRaw;
};

/// B62 · per-deck overrides in CurrentDeck.Limits. Absent means inherit the
/// preset (proto3 optional fields, so an explicit 0 differs from absent).
struct DeckLimitOverrides
{
    bool hasNewLimit = false;
    uint32_t newLimit = 0;
    bool hasReviewLimit = false;
    uint32_t reviewLimit = 0;
    bool hasRetentionOverride = false;
    float retentionOverride = 0;
};

/// B61 · full UpdateDeckConfigsRequest payload. Preset rename/duplicate/remove
/// reuse it with several configs or removed_config_ids.
struct DeckConfigUpdateRequest
{
    QVector<QByteArray> configs;
    QVector<qint64> removedConfigIds;
    QByteArray currentDeckLimitsRaw;
    QString cardStateCustomizer;
    bool newCardsIgnoreReviewLimit = false;
    bool fsrs = false;
    bool applyAllParentLimits = false;
    bool fsrsHealthCheck = false;
    int mode = 0; // 0 NORMAL, 1 APPLY_TO_CHILDREN
};

namespace ankodec {

DeckConfigsForUpdateData decodeDeckConfigsForUpdate(const QByteArray &reply, QString *error);

/// Rewrites Limits.new(2) / review(1) / desired_retention(7), preserving
/// review_today/new_today and their active flags (3–6).
QByteArray encodeConfigLimits(const QByteArray &templateRaw, const DeckLimitOverrides &overrides);

/// Rebuilds the Config body: all original fields except
/// {learn_steps=1, relearn_steps=2, new_per_day=9, reviews_per_day=10,
/// initial_ease=11} are copied verbatim, those five are re-emitted.
QByteArray encodeEditedConfig(const QByteArray &originalConfigRaw, uint32_t newPerDay,
                              uint32_t reviewsPerDay, const QVector<float> &learnSteps,
                              const QVector<float> &relearnSteps, float initialEase);

/// Wraps a new Config body into the original DeckConfig frame (id/name/mtime/
/// usn preserved), producing the payload for update_deck_configs.
QByteArray wrapDeckConfig(const QByteArray &originalDeckConfigRaw, const QByteArray &newConfigBody);

/// Rewrites only Config.easy_days_percentages (field 4, packed float),
/// preserving FSRS weights and every other sub-field byte-for-byte.
QByteArray encodeEditedEasyDays(const QByteArray &originalConfigRaw, const QVector<float> &percentages);

/// Rewrites Config.fsrs_params_6 (field 6, packed float), preserving every
/// other sub-field (including unknown `other` bytes) byte-for-byte.
QByteArray encodeConfigWithFsrsParams(const QByteArray &originalConfigRaw,
                                      const QVector<float> &params);

/// Rewrites the FSRS block of a Config body: easy_days_percentages (4),
/// maximum_review_interval (16) and desired_retention (37).
QByteArray encodeConfigWithFsrsEdits(const QByteArray &originalConfigRaw,
                                     const QVector<float> &easyDaysPercentages,
                                     uint32_t maximumReviewInterval, float desiredRetention);

// anki.deck_config.UpdateDeckConfigsRequest { int64 target_deck_id = 1;
//   repeated DeckConfig configs = 2; repeated int64 removed_config_ids = 3;
//   mode = 4; string card_state_customizer = 5; Limits limits = 6;
//   bool new_cards_ignore_review_limit = 7; bool fsrs = 8;
//   bool apply_all_parent_limits = 9; bool fsrs_health_check = 11; } — every
//   field must round-trip, or a plain options save would silently disable FSRS,
//   wipe the customizer and drop per-deck limits.
QByteArray encodeUpdateDeckConfigs(qint64 deckId, const DeckConfigUpdateRequest &request);

/// Rewrites DeckConfig.id/name (fields 1/2), keeping mtime/usn/Config verbatim.
/// id 0 is elided, which tells update_deck_configs to create a new preset.
QByteArray encodeDeckConfigIdentity(const QByteArray &raw, qint64 id, const QString &name);

} // namespace ankodec

/// Modal options dialog for one deck: daily limits, learning steps, initial
/// ease. Everything else in the config passes through untouched.
class DeckOptionsDialog : public QDialog
{
    Q_OBJECT
public:
    /// Loads the deck's current config; a failed load disables the dialog.
    DeckOptionsDialog(AnkiBackend *backend, qint64 deckId, QWidget *parent = nullptr);

private slots:
    void save();
    void optimizeFsrs();
    void duplicatePreset();
    void renamePreset();
    void removePreset();

private:
    void reloadConfig();
    void updatePresetUi();
    void updateEasyDayChip(int index);
    void cycleEasyDay(int index);

    AnkiBackend *m_backend = nullptr;
    qint64 m_deckId = 0;
    DeckConfigsForUpdateData m_data;
    DeckConfigEntry m_config;
    bool m_haveConfig = false;
    QByteArray m_originalRaw;
    QByteArray m_originalConfigRaw;
    QLineEdit *m_newPerDay = nullptr;
    QLineEdit *m_reviewsPerDay = nullptr;
    QLineEdit *m_learnSteps = nullptr;
    QLineEdit *m_relearnSteps = nullptr;
    QDoubleSpinBox *m_initialEase = nullptr;
    QCheckBox *m_fsrsEnabled = nullptr;
    QDoubleSpinBox *m_desiredRetention = nullptr;
    QSpinBox *m_maximumInterval = nullptr;
    QCheckBox *m_newCardsIgnoreReviewLimit = nullptr;
    QVector<QPushButton *> m_easyDayChips;
    QVector<float> m_easyDays;
    QPushButton *m_optimizeButton = nullptr;
    QLabel *m_fsrsStatus = nullptr;
    QLabel *m_presetLabel = nullptr;
    QPushButton *m_deletePreset = nullptr;
    QLineEdit *m_newLimitOverride = nullptr;
    QLineEdit *m_reviewLimitOverride = nullptr;
    QLineEdit *m_retentionOverride = nullptr;
};
