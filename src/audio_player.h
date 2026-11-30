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
    /// Plays an absolute file path (not a media-folder tag), replacing the
    /// current queue. B43 uses it to replay the learner's own voice capture.
    void playFile(const QString &path, const QString &label);
    void stop();
    bool isPlaying() const { return m_playing; }

    /// 暂停/继续当前正在播放的音轨（复习器 `5` 快捷键）。
    void togglePause();
    /// 相对当前播放位置跳转（负数为后退），越界会夹到 0..duration-1
    /// （复习器 `6`/`7` 快捷键，±5s）。没有在播时是空操作。
    void seekRelative(int milliseconds);
    bool isPaused() const;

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