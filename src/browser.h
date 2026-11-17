#pragma once

#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

#include "sched_codec.h"

class AnkiBackend;
class AudioPlayer;
class CardHost;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;

/// Card browser (B6): search box -> native QTableWidget whose rows come from
/// the backend's browser_row_for_id (preformatted cells + row tint), with a
/// WebView2 preview pane below. The shell stays Qt Widgets; only the preview
/// is a webview.
class BrowserView : public QWidget
{
    Q_OBJECT
public:
    explicit BrowserView(AnkiBackend *backend, QWidget *parent = nullptr);

    /// Media folder exposed to the preview under mediaVirtualHost().
    void setMediaDirectory(const QString &dir);

    /// Installs the default column set and runs the current search. Safe to
    /// call again after the collection changed.
    void browse(const QString &query);

signals:
    void finished();

private:
    void runSearch();
    void showPreview(bool showAnswer);
    void onRowSelected();
    void applyRowTint(int row, int color);
    void openFindReplace();

    AnkiBackend *m_backend;
    AudioPlayer *m_audio = nullptr;
    QLineEdit *m_search = nullptr;
    QPushButton *m_back = nullptr;
    QPushButton *m_searchButton = nullptr;
    QPushButton *m_replace = nullptr;
    QPushButton *m_flip = nullptr;
    QPushButton *m_info = nullptr;
    QPushButton *m_copyLink = nullptr;
    QLabel *m_status = nullptr;
    QTableWidget *m_table = nullptr;
    CardHost *m_card = nullptr;

    QVector<qint64> m_ids;
    RenderedCard m_rendered;
    ExtractedAvTags m_questionAv;
    ExtractedAvTags m_answerAv;
    QString m_questionText;
    QString m_answerText;
    qint64 m_currentCardId = 0;
    bool m_showingAnswer = false;
};
