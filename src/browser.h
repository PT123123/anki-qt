#pragma once

#include <cstdint>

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
class QMenu;
class QPushButton;
class QTableWidget;
class QToolButton;
class SavedSearchStore;
class SearchHistory;
class SearchBuilderDialog;

/// Card browser (B6): search box -> native QTableWidget whose rows come from
/// the backend's browser_row_for_id (preformatted cells + row tint), with a
/// WebView2 preview pane below. The shell stays Qt Widgets; only the preview
/// is a webview.
///
/// B30 adds the two search conveniences the gpui client has: saved searches
/// (stored in the collection's config table, same key as official Anki) and a
/// local search history.
class BrowserView : public QWidget
{
    Q_OBJECT
public:
    explicit BrowserView(AnkiBackend *backend, QWidget *parent = nullptr);

    /// Media folder exposed to the preview under mediaVirtualHost().
    void setMediaDirectory(const QString &dir);

    /// Installs the default column set and runs the current search. Safe to
    /// call again after the collection changed. Does NOT touch the search
    /// history — use search() for a search the user asked for.
    void browse(const QString &query);

    /// A search the user asked for: it also lands in the search history.
    void search(const QString &query);

    /// Where the search history is kept. Default: the application preferences
    /// in the user's config directory. Tests point this at a temporary file so
    /// they never touch the real history.
    void setSearchHistoryFile(const QString &iniPath);

signals:
    void finished();

private:
    void runSearch();
    void showPreview(bool showAnswer);
    void onRowSelected();
    void applyRowTint(int row, int color);
    void openFindReplace();
    void refreshSavedSearchMenu();
    void refreshHistoryMenu();
    void openSearchBuilder();
    void saveCurrentSearch();
    void deleteSavedSearch(const QString &name);
    void applySavedSearch(const QString &name);
    void applyHistorySearch(const QString &query);
    QVector<qint64> selectedCardIds();
    QVector<qint64> selectedNoteIds();
    void bulkTag(bool add);
    void bulkSetFlag(uint32_t flag);
    void bulkSetDue();
    void bulkForget();
    void bulkMoveToDeck();
    void bulkReposition();
    void bulkGradeNow(int rating);
    void bulkChangeNotetype();
    void editImageOcclusion();
    void importCsvFile();
    void importJsonFile();
    void browseMissingMedia(const QVector<qint64> &noteIds);
    void tagMissingMedia(const QVector<qint64> &noteIds);
    void exportNoteCsvFile();
    void exportCardCsvFile();
    void openSelectedNoteLinks();
    void checkMedia();
    void trashUnusedMedia(const QStringList &unused);
    void emptyMediaTrash();
    void restoreMediaTrash();
    void checkDatabase();
    void findEmptyCards();
    void createCollectionBackup();
    void openMediaFolder();
    void clearUnusedTags();
    void renameTagPrefix();
    void reparentTag();
    void showTagTree();
    void findReplaceTags();

    AnkiBackend *m_backend;
    AudioPlayer *m_audio = nullptr;
    SavedSearchStore *m_savedStore = nullptr;
    SearchHistory *m_history = nullptr;
    QLineEdit *m_search = nullptr;
    QPushButton *m_back = nullptr;
    QPushButton *m_searchButton = nullptr;
    QPushButton *m_replace = nullptr;
    QPushButton *m_builder = nullptr;
    QPushButton *m_flip = nullptr;
    QPushButton *m_info = nullptr;
    QPushButton *m_copyLink = nullptr;
    QToolButton *m_bulk = nullptr;
    QToolButton *m_savedButton = nullptr;
    QMenu *m_savedMenu = nullptr;
    QToolButton *m_historyButton = nullptr;
    QMenu *m_historyMenu = nullptr;
    QLabel *m_status = nullptr;
    QTableWidget *m_table = nullptr;
    CardHost *m_card = nullptr;

    QVector<qint64> m_ids;
    QString m_mediaDir;
    RenderedCard m_rendered;
    ExtractedAvTags m_questionAv;
    ExtractedAvTags m_answerAv;
    QString m_questionText;
    QString m_answerText;
    qint64 m_currentCardId = 0;
    bool m_showingAnswer = false;
};
