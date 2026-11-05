#pragma once

#include <QWidget>

#include <memory>

#include "ir_card.h"

class QPainter;

/// Draws one compiled card face with QPainter. No WebView, no HTML, no CSS
/// engine: the IR already carries resolved styles and absolute rects.
///
/// The widget owns no behavior: it reports requests (play audio, reveal a
/// cloze, toggle a panel, open a link, run a host command) through signals and
/// lets the host decide what to do with them.
class IrCardWidget : public QWidget
{
    Q_OBJECT
public:
    explicit IrCardWidget(QWidget *parent = nullptr);
    ~IrCardWidget() override;

    /// Loads an IR document. Returns false and fills `error` on failure.
    bool loadIr(const QString &path, QString *error);
    bool loadIrFromData(const QByteArray &data, QString *error);

    /// Directory holding the referenced media (fonts, images, audio). Optional:
    /// without it, images and audio are skipped but the layout still renders.
    void setMediaDirectory(const QString &dir);

    /// Directory holding the derived assets the compiler hoisted out of the
    /// card (inline SVG artwork, converted fonts). These live next to the IR
    /// in the sidecar store, not in the collection media folder, so they are
    /// resolved separately.
    void setAssetsDirectory(const QString &dir);

    /// Selects the face ("question" / "answer") and the theme.
    void setSide(const QString &side);
    void setTheme(const QString &theme);

    QString side() const { return m_side; }
    QString theme() const { return m_theme; }

    /// Variant actually in use, e.g. "light@800x1".
    QString variantInUse() const { return m_usedVariant; }

    /// Content size of the selected frame, in card pixels.
    QSize cardSize() const;

    /// Node count of the selected frame, for tests and diagnostics.
    int nodeCount() const;

    /// Renders the current face into an image. Used by the screenshot demo and
    /// by the QA comparison gate.
    QImage renderToImage(const QSize &size, QColor *background = nullptr) const;

signals:
    /// The user asked to play an audio file (media file name in `src`).
    void playAudioRequested(const QString &src);
    /// The user asked to reveal a cloze (node id in `nodeId`).
    void revealClozeRequested(int nodeId);
    /// The user toggled an element (node id in `nodeId`).
    void toggleRequested(int nodeId);
    /// The user asked to show a panel (hover group / node id).
    void showPanelRequested(const QString &group, int nodeId);
    /// The user followed a link.
    void openLinkRequested(const QString &url);
    /// The template asked the host to run a command (e.g. "feedback").
    void hostCommandRequested(const QString &command);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;

private:
    struct Private;
    std::unique_ptr<Private> d;

    QString m_side;
    QString m_theme;
    QString m_usedVariant;
};
