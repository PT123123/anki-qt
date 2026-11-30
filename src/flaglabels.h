#pragma once

#include <QDialog>
#include <QString>
#include <QStringList>
#include <QVector>

class AnkiBackend;
class QLabel;
class QLineEdit;

/// 七种卡片旗帜的默认中文名（与 gpui / Anki 原生 `flagLabels` 缺省一致）。
QStringList defaultFlagLabels();

/// 从集合配置读 `flagLabels`（CONFIG_SERVICE 0）。该值是一个
/// {"1":"红旗",…,"7":"紫旗"} 的 JSON 对象；缺失或空串回退到默认名。
/// 读取失败时 error 非空，返回默认名。
QStringList loadFlagLabels(AnkiBackend *backend, QString *error);

/// 写回 `flagLabels`（CONFIG_SERVICE 1，undoable=false）。labels 必须是 7 项；
/// 空白项不写入（让 Anki 回退到默认名）。
bool saveFlagLabels(AnkiBackend *backend, const QStringList &labels, QString *error);

/// 旗帜改名对话框（B34）。读取当前配置名；OK 时写回集合配置。
class FlagLabelDialog : public QDialog
{
    Q_OBJECT
public:
    explicit FlagLabelDialog(AnkiBackend *backend, QWidget *parent = nullptr);

    QStringList labels() const;

protected:
    void accept() override;

private:
    AnkiBackend *m_backend = nullptr;
    QVector<QLineEdit *> m_edits;
    QLabel *m_status = nullptr;
};
