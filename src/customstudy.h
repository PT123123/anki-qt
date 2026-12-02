#pragma once

#include <QDialog>
#include <QSet>
#include <QStringList>

class AnkiBackend;
class QLabel;
class QComboBox;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;
class QStackedWidget;

/// B56 · 自定义学习。左侧选一种临时学习方式，右侧填数量/标签：
/// 增加今日新卡或复习额度（只延长当前牌组），或创建/复用「自定义学习进程」
/// 筛选牌组（遗忘卡、提前复习、预览新卡、按标签突击）。
class CustomStudyDialog : public QDialog
{
    Q_OBJECT
public:
    explicit CustomStudyDialog(AnkiBackend *backend, qint64 deckId, const QString &deckName,
                               QWidget *parent = nullptr);

    /// 成功创建/更新筛选牌组后它的 id；额度模式（只延长今日上限）为 0。
    qint64 createdDeckId() const { return m_createdDeckId; }

private:
    void buildUi(const QString &deckName);
    void refreshDefaults();
    void createSession();
    void updateDefaultsText();
    QSet<qint64> filteredDeckIds();

    AnkiBackend *m_backend;
    qint64 m_deckId;
    qint64 m_createdDeckId = 0;

    QListWidget *m_nav = nullptr;
    QStackedWidget *m_pages = nullptr;
    QLabel *m_pageTitle = nullptr;
    QLabel *m_pageHint = nullptr;
    QLabel *m_defaultsLabel = nullptr;
    QLabel *m_status = nullptr;
    QPushButton *m_create = nullptr;
    QSpinBox *m_amount[5] = {};
    QComboBox *m_cramKind = nullptr;
    QSpinBox *m_cramLimit = nullptr;
    QLineEdit *m_includeTags = nullptr;
    QLineEdit *m_excludeTags = nullptr;
    QStringList m_knownTags;

    QSet<qint64> m_filteredBefore;
};
