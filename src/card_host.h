#pragma once

#include <QString>
#include <QWidget>

#include <memory>

class QHideEvent;
class QResizeEvent;
class QShowEvent;

/// Virtual host the media folder is mapped to (see setMediaDirectory); card
/// documents carry a matching <base> so relative <img>/<audio> sources resolve.
inline QString mediaVirtualHost() { return QStringLiteral("anki-media.local"); }

/// Turns the [anki:play:q:N] / [anki:play:a:N] markers that extract_av_tags left
/// in the face HTML into replay buttons. A click posts {type:"anki-audio",
/// side:"q"|"a", index:N} to the host, which plays the tag natively — an
/// <audio> element cannot, because WebView2 blocks autoplay on a document the
/// user has not activated.
QString cardAudioMarkersScript();

/// Decodes that message. False for anything else the page may post.
bool decodeCardAudioMessage(const QString &json, bool *answerSide, int *index);

/// Maps an accelerator key-down to a card-flag shortcut: 0 clears the flag and
/// 1–7 set one. Returns -1 for any other chord. Kept free-standing so the
/// typeanswer gate can pin the numpad/main-row mapping without a live WebView2
/// controller (which offscreen sessions cannot create).
int flagShortcutForKey(int virtualKey, bool ctrl, bool alt, bool shift);

// Renders one card face. The shell stays Qt Widgets; only the card content area
// is a system WebView2, because user templates are arbitrary HTML/CSS/JS.
class CardHost : public QWidget
{
    Q_OBJECT
public:
    explicit CardHost(QWidget *parent = nullptr);
    ~CardHost() override;
    CardHost(const CardHost &) = delete;
    CardHost &operator=(const CardHost &) = delete;

    bool isReady() const { return m_ready; }

    /// Maps the collection's media folder to mediaVirtualHost(). Call before
    /// the host initializes (first setHtml/show); card HTML then uses it as
    /// its <base> href.
    void setMediaDirectory(const QString &dir) { m_mediaDir = dir; }

    /// When false the accelerator bridge stops claiming study keys, so the
    /// focused type-answer input receives digits, space and letters natively.
    void setStudyShortcutsEnabled(bool enabled) { m_studyShortcuts = enabled; }

    /// Shows a complete HTML document. Safe to call before initialization
    /// finished; the newest call wins once the page is up.
    void setHtml(const QString &html);

    /// Drives the event loop until initialization ends. Test/automation hook.
    bool waitUntilReady(int timeoutMs);

    /// Runs script in the live document. `result` is the JSON encoding of the
    /// value the script returned, as produced by WebView2 itself.
    bool evalJs(const QString &script, QString *result, QString *error, int timeoutMs = 5000);

signals:
    void ready();
    void failedToInitialize(const QString &message);
    /// Windows virtual-key code of a key down the shell claims (digits, space,
    /// return, escape, r, F5). Delivered before web content sees it.
    void acceleratorKeyPressed(int virtualKey);
    /// B55 · Ctrl+0…7 (0 clears) was pressed. Claimed here rather than in the
    /// page so it keeps working while the card document owns focus.
    void flagShortcutPressed(int flag);
    /// Raw JSON string the page posted through window.chrome.webview.
    void webMessageReceived(const QString &json);

protected:
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    struct Private;
    void initialize();
    void applyBounds();
    void flushPendingHtml();
    void mapMediaFolder();
    void registerAcceleratorBridge();
    void registerWebMessageBridge();

    std::unique_ptr<Private> d;
    bool m_ready = false;
    bool m_initializing = false;
    bool m_studyShortcuts = true;
    QString m_pendingHtml;
    QString m_mediaDir;
};
