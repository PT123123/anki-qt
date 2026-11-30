#pragma once

#include <QDialog>
#include <QJsonObject>
#include <QString>
#include <QVector>

class AnkiBackend;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;
class QStackedWidget;

/// 一条搜索条件。
///
/// 条件本身不生成搜索串：它只描述「要什么」，再由 `toJson()` 编成 JSON 树，
/// 交给 Rust 侧转成官方 SearchNode，最后由 rslib 的 build_search_string
/// 生成真正的搜索串。这样字段搜索的通配符转义、旗标「任意 = NOT flag:0」
/// 这些规则只有一处实现。
struct SearchCondition
{
    enum class Kind
    {
        Text,       ///< 任意搜索串（is:due、prop:ivl>21 …）
        Tag,        ///< 标签
        Deck,       ///< 牌组
        Notetype,   ///< 笔记类型
        State,      ///< 卡片状态
        Flag,       ///< 旗标
        Rated,      ///< 作答记录
        Added,      ///< 最近 N 天新增
        Edited,     ///< 最近 N 天编辑
        Introduced, ///< 最近 N 天引入
        DueOnDay,   ///< 指定到期日的偏移（0 = 今天，负数 = 过去）
        DueInDays,  ///< 到期日在未来 N 天之内
        Field,      ///< 字段搜索
    };

    Kind kind = Kind::Text;
    QString text;      ///< 主值：搜索串 / 名称 / 字段内容
    QString secondary; ///< 字段名（只有 Kind::Field 用）
    int number = 0;    ///< 天数 / 旗标 / 评分 / 状态
    int mode = 0;      ///< 字段搜索模式：0 普通、1 正则、2 忽略组合音标
    bool negate = false;   ///< NOT 这个条件
    bool orJoin = false;   ///< 与上一条用「或者」连接（否则是「并且」）

    /// 编成 JSON 搜索树的一个节点（还没包 group / negated）。
    QJsonObject toJson() const;

    /// 列表里显示的人话描述。
    QString describe() const;

    /// 这个条件还需要填值吗（有些条件不需要额外输入）。
    bool needsValue() const { return kind != Kind::State && kind != Kind::Flag; }
};

/// 把一组条件编成搜索树。
///
/// 条件之间只有「并且 / 或者」两种连接，所以按 orJoin 切分成若干段：
/// 段内是 AND，段之间是 OR —— `(A AND B) OR (C AND D)`。
/// NOT 的条件包一层 negated。空列表返回空对象（表示没有条件）。
QJsonObject searchTreeFromConditions(const QVector<SearchCondition> &conditions);

/// 搜索构造器（B31）：挑条件、挑连接方式，实时看到 rslib 生成的搜索串。
class SearchBuilderDialog : public QDialog
{
    Q_OBJECT

public:
    explicit SearchBuilderDialog(AnkiBackend *backend, QWidget *parent = nullptr);

    /// 用户点「搜索」后要用的搜索串。
    QString searchQuery() const { return m_query; }

    /// 当前条件（给测试和将来的「保存条件」用）。
    QVector<SearchCondition> conditions() const { return m_conditions; }

private slots:
    void addCondition();
    void removeSelected();
    void clearConditions();
    void refreshPreview();

private:
    void rebuildList();
    SearchCondition currentCondition() const;
    void applyKindToInputs();

    AnkiBackend *m_backend = nullptr;
    QVector<SearchCondition> m_conditions;
    QString m_query;

    QListWidget *m_list = nullptr;
    QComboBox *m_kind = nullptr;
    QStackedWidget *m_inputs = nullptr;
    QComboBox *m_join = nullptr;
    QCheckBox *m_negate = nullptr;
    QPushButton *m_add = nullptr;
    QPushButton *m_remove = nullptr;
    QPushButton *m_clear = nullptr;
    QLabel *m_preview = nullptr;
    QLabel *m_status = nullptr;

    // 每种条件一行输入页
    QLineEdit *m_textInput = nullptr;
    QLineEdit *m_nameInput = nullptr;
    QComboBox *m_stateInput = nullptr;
    QComboBox *m_flagInput = nullptr;
    QSpinBox *m_daysInput = nullptr;
    QSpinBox *m_ratedDaysInput = nullptr;
    QSpinBox *m_signedDaysInput = nullptr;
    QComboBox *m_ratingInput = nullptr;
    QLineEdit *m_fieldNameInput = nullptr;
    QLineEdit *m_fieldTextInput = nullptr;
    QComboBox *m_fieldModeInput = nullptr;
};
