#include "settings.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QPalette>
#include <QSettings>
#include <QVBoxLayout>

namespace {
QSettings preferences()
{
    return QSettings(QStringLiteral("PT123123"), QStringLiteral("Anki Qt"));
}
}

SettingsDialog::SettingsDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("设置"));
    auto *layout = new QVBoxLayout(this);
    auto *form = new QFormLayout;
    m_theme = new QComboBox(this);
    m_theme->addItem(QStringLiteral("跟随系统"), QStringLiteral("system"));
    m_theme->addItem(QStringLiteral("浅色"), QStringLiteral("light"));
    m_theme->addItem(QStringLiteral("深色"), QStringLiteral("dark"));
    const QString savedTheme = preferences().value(QStringLiteral("appearance/theme"),
                                                     QStringLiteral("system")).toString();
    m_theme->setCurrentIndex(qMax(0, m_theme->findData(savedTheme)));
    form->addRow(QStringLiteral("外观"), m_theme);

    m_confirmDelete = new QCheckBox(QStringLiteral("删除牌组前显示确认"), this);
    m_confirmDelete->setChecked(preferences().value(QStringLiteral("general/confirmDeckDeletion"), true).toBool());
    form->addRow(QString(), m_confirmDelete);
    layout->addLayout(form);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_theme, &QComboBox::currentIndexChanged, this, [this]() {
        preferences().setValue(QStringLiteral("appearance/theme"), m_theme->currentData());
        applyTheme();
    });
    connect(this, &QDialog::accepted, this, [this]() {
        preferences().setValue(QStringLiteral("appearance/theme"), m_theme->currentData());
        preferences().setValue(QStringLiteral("general/confirmDeckDeletion"), m_confirmDelete->isChecked());
    });
}

void SettingsDialog::applyTheme()
{
    const QString theme = preferences().value(QStringLiteral("appearance/theme"),
                                                QStringLiteral("system")).toString();
    if (theme == QLatin1String("system")) {
        QApplication::setPalette(QApplication::style()->standardPalette());
        return;
    }
    QPalette palette;
    if (theme == QLatin1String("dark")) {
        palette.setColor(QPalette::Window, QColor(40, 40, 40));
        palette.setColor(QPalette::WindowText, Qt::white);
        palette.setColor(QPalette::Base, QColor(30, 30, 30));
        palette.setColor(QPalette::AlternateBase, QColor(50, 50, 50));
        palette.setColor(QPalette::Text, Qt::white);
        palette.setColor(QPalette::Button, QColor(50, 50, 50));
        palette.setColor(QPalette::ButtonText, Qt::white);
        palette.setColor(QPalette::Highlight, QColor(42, 130, 218));
        palette.setColor(QPalette::HighlightedText, Qt::white);
    } else {
        palette = QApplication::style()->standardPalette();
    }
    QApplication::setPalette(palette);
}

bool SettingsDialog::confirmDeckDeletion()
{
    return preferences().value(QStringLiteral("general/confirmDeckDeletion"), true).toBool();
}
