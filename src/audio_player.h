#pragma once

#include <QObject>
#include <QString>
#include <QVector>

#include "sched_codec.h"

class AnkiBackend;
class QAudioOutput;
class QMediaPlayer;

/// Plays a card face's AV tags through Qt Multimedia. The browser only draws
/// the replay buttons: WebView2 rejects play() on a document the user has not
/// activated, so an <audio> element cannot be the player. This is the same
/// split the official client uses with mpv.
class AudioPlayer : public QObject
{
    Q_OBJECT
public:
    explicit AudioPlayer(QObject *parent = nullptr);
    ~AudioPlayer() override;

    /// Needed only for TTS tags; sound files play without a backend.
    void setBackend(AnkiBackend *backend) { m_backend = backend; }
    void setMediaDirectory(const QString &dir) { m_mediaDir = dir; }

    /// Interrupts whatever is playing, then runs the tags in order. An empty
    /// list just stops. A tag that cannot play is reported and skipped.
    void playTags(const QVector<AvTag> &tags);
    void playTag(const AvTag &tag);
    void stop();
    bool isPlaying() const { return m_playing; }

signals:
    void started(const QString &label);
    void finished();
    void failed(const QString &message);

private:
    struct TtsResult
    {
        QString path;
        QString label;
        QString error;
        QVector<TtsVoice> voices;
        bool voicesLoaded = false;
    };

    void playNext();
    void advance();
    void startFile(const QString &path, const QString &label);
    void startTts(const AvTag &tag, quint64 generation);
    void onTtsReady(quint64 generation, const TtsResult &result);

    AnkiBackend *m_backend = nullptr;
    QString m_mediaDir;
    QMediaPlayer *m_player = nullptr;
    QAudioOutput *m_output = nullptr;
    QVector<AvTag> m_queue;
    int m_index = 0;
    quint64 m_generation = 0;
    bool m_playing = false;
    bool m_itemDone = true;
    bool m_voicesLoaded = false;
    QVector<TtsVoice> m_voices;
};