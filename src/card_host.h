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
    /// return, escape). Delivered before web content sees it.
    void acceleratorKeyPressed(int virtualKey);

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

    std::unique_ptr<Private> d;
    bool m_ready = false;
    bool m_initializing = false;
    QString m_pendingHtml;
    QString m_mediaDir;
};
