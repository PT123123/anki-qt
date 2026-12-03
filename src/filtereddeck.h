#pragma once

#include <QDialog>
#include <QString>
#include <QVector>

#include "deck_codec.h"

class AnkiBackend;
class QCheckBox;
class QLabel;
class QLineEdit;
class QSpinBox;
class QComboBox;
class QWidget;

/// B59 · 新建筛选牌组（decks 19 → 20）。名称、最多两条搜索条件、各自的卡片
/// 上限与排序，以及是否重排调度；模板配置里的预览延迟等字段原样保留。
class FilteredDeckDialog : public QDialog
{
    Q_OBJECT
public:
    explicit FilteredDeckDialog(AnkiBackend *backend, QWidget *parent = nullptr);

    qint64 createdDeckId() const { return m_createdDeckId; }

private:
    void buildUi();
    void submit();
    void setError(const QString &message);
    void updateSecondRow();

    AnkiBackend *m_backend = nullptr;
    qint64 m_createdDeckId = 0;

    QLineEdit *m_name = nullptr;
    QLineEdit *m_search = nullptr;
    QSpinBox *m_limit = nullptr;
    QComboBox *m_order = nullptr;
    QCheckBox *m_secondEnabled = nullptr;
    QWidget *m_secondRow = nullptr;
    QLineEdit *m_search2 = nullptr;
    QSpinBox *m_limit2 = nullptr;
    QComboBox *m_order2 = nullptr;
    QCheckBox *m_reschedule = nullptr;
    QLabel *m_error = nullptr;
};
