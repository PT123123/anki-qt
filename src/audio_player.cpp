#include "audio_player.h"

#include "anki_backend.h"

#include <QAudioOutput>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QMediaPlayer>
#include <QStandardPaths>
#include <QUrl>
#include <QtConcurrent>

#include <algorithm>

namespace {

QString ttsCacheDir()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation)
        + QStringLiteral("/anki-qt-tts");
    QDir().mkpath(dir);
    return dir;
}

/// aqt compares underscored codes on both sides: the template says ja_JP,
/// WinRT reports ja-JP, and voice names carry spaces the template writes as _.
QString normalizedLanguage(const QString &language)
{
    return QString(language).replace(QLatin1Char('-'), QLatin1Char('_'));
}

QString normalizedName(const QString &name)
{
    return QString(name).replace(QLatin1Char(' '), QLatin1Char('_'));
}

const TtsVoice *matchVoice(const QVector<TtsVoice> &voices, const AvTag &tag)
{
    const QString lang = normalizedLanguage(tag.lang);
    for (const QString &requested : tag.voices) {
        for (const TtsVoice &voice : voices) {
            if (voice.available && normalizedName(voice.name) == requested
                && normalizedLanguage(voice.language) == lang) {
                return &voice;
            }
        }
    }
    for (const TtsVoice &voice : voices) {
        if (voice.available && normalizedLanguage(voice.language) == lang) {
            return &voice;
        }
    }
    return nullptr;
}

QString tagLabel(const AvTag &tag)
{
    if (tag.kind == AvTag::Sound) {
        return tag.filename;
    }
    const QString text = tag.text.simplified();
    return text.length() > 24 ? text.left(24) + QStringLiteral("…") : text;
}

QString ttsCachePath(const QString &cacheDir, const AvTag &tag, const TtsVoice &voice)
{
    const QChar sep(u'\x1f'); // unit separator: cannot occur in card text
    const QByteArray key = (voice.id + sep + normalizedLanguage(tag.lang) + sep + tag.text + sep
                            + QString::number(tag.speed))
                               .toUtf8();
    return cacheDir + QStringLiteral("/tts-")
        + QString::fromLatin1(QCryptographicHash::hash(key, QCryptographicHash::Sha1).toHex())
        + QStringLiteral(".wav");
}

} // namespace

AudioPlayer::AudioPlayer(QObject *parent)
    : QObject(parent), m_player(new QMediaPlayer(this)), m_output(new QAudioOutput(this))
{
    m_player->setAudioOutput(m_output);
    connect(m_player, &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus status) {
        if (status == QMediaPlayer::EndOfMedia) {
            advance();
        }
    });
    connect(m_player, &QMediaPlayer::errorOccurred, this,
            [this](QMediaPlayer::Error error, const QString &message) {
                if (error == QMediaPlayer::NoError || m_itemDone) {
                    return;
                }
                emit failed(message.isEmpty() ? QStringLiteral("音频播放失败") : message);
                advance();
            });
}

AudioPlayer::~AudioPlayer() = default;

void AudioPlayer::playTags(const QVector<AvTag> &tags)
{
    ++m_generation;
    m_player->stop();
    m_queue = tags;
    m_index = 0;
    m_playing = !tags.isEmpty();
    m_itemDone = true;
    if (m_playing) {
        playNext();
    }
}

void AudioPlayer::playTag(const AvTag &tag)
{
    playTags({tag});
}

void AudioPlayer::playFile(const QString &path, const QString &label)
{
    const QFileInfo info(path);
    if (!info.isFile() || info.size() == 0) {
        emit failed(QStringLiteral("录音文件缺失：%1").arg(path));
        return;
    }
    ++m_generation;
    m_player->stop();
    m_queue.clear();
    m_index = 0;
    m_playing = true;
    m_itemDone = false;
    startFile(path, label);
}

void AudioPlayer::stop()
{
    ++m_generation;
    m_player->stop();
    m_queue.clear();
    m_index = 0;
    m_playing = false;
    m_itemDone = true;
}

void AudioPlayer::togglePause()
{
    switch (m_player->playbackState()) {
    case QMediaPlayer::PlayingState:
        m_player->pause();
        break;
    case QMediaPlayer::PausedState:
        m_player->play();
        break;
    default:
        break;
    }
}

void AudioPlayer::seekRelative(int milliseconds)
{
    if (m_player->playbackState() == QMediaPlayer::StoppedState) {
        return;
    }
    const qint64 duration = m_player->duration();
    if (duration <= 0) {
        return;
    }
    const qint64 target = std::clamp<qint64>(m_player->position() + milliseconds,
                                            0, duration - 1);
    m_player->setPosition(target);
}

bool AudioPlayer::isPaused() const
{
    return m_player->playbackState() == QMediaPlayer::PausedState;
}

void AudioPlayer::advance()
{
    if (m_itemDone) {
        return;
    }
    m_itemDone = true;
    playNext();
}

void AudioPlayer::playNext()
{
    if (m_index >= m_queue.size()) {
        m_playing = false;
        emit finished();
        return;
    }
    const AvTag tag = m_queue.at(m_index++);
    m_itemDone = false;
    if (tag.kind == AvTag::Sound) {
        const QString path = m_mediaDir + QStringLiteral("/") + tag.filename;
        const QFileInfo info(path);
        if (!info.isFile() || info.size() == 0) {
            emit failed(QStringLiteral("音频文件缺失：%1").arg(tag.filename));
            advance();
            return;
        }
        startFile(path, tagLabel(tag));
        return;
    }
    startTts(tag, m_generation);
}

void AudioPlayer::startFile(const QString &path, const QString &label)
{
    emit started(label);
    m_player->setSource(QUrl::fromLocalFile(QFileInfo(path).absoluteFilePath()));
    m_player->play();
}

void AudioPlayer::startTts(const AvTag &tag, quint64 generation)
{
    if (m_backend == nullptr) {
        emit failed(QStringLiteral("朗读不可用：后端未连接"));
        advance();
        return;
    }

    // Synthesis blocks on the OS speech engine, so it runs off the GUI thread.
    // The watcher is a child of this player: destroying the player disconnects
    // it, and the worker only ever touches the backend and value copies.
    AnkiBackend *backend = m_backend;
    const QString cacheDir = ttsCacheDir();
    const QVector<TtsVoice> known = m_voices;
    const bool knownLoaded = m_voicesLoaded;
    auto *watcher = new QFutureWatcher<TtsResult>(this);
    connect(watcher, &QFutureWatcher<TtsResult>::finished, this, [this, watcher, generation]() {
        const TtsResult result = watcher->future().result();
        watcher->deleteLater();
        onTtsReady(generation, result);
    });
    watcher->setFuture(QtConcurrent::run(
        [backend, cacheDir, tag, known, knownLoaded]() -> TtsResult {
            TtsResult result;
            result.label = tagLabel(tag);
            QVector<TtsVoice> voices = known;
            result.voicesLoaded = knownLoaded;
            if (!knownLoaded) {
                QString error;
                voices = backend->allTtsVoices(false, &error);
                if (!error.isEmpty()) {
                    result.error = QStringLiteral("读取语音列表失败：%1").arg(error);
                    return result;
                }
                result.voices = voices;
                result.voicesLoaded = true;
            }
            const TtsVoice *voice = matchVoice(voices, tag);
            if (voice == nullptr) {
                result.error = QStringLiteral("没有 %1 的语音，无法朗读。请在 Windows 设置里安装该语言的语音包。")
                                   .arg(tag.lang);
                return result;
            }
            const QString path = ttsCachePath(cacheDir, tag, *voice);
            result.path = path;
            const QFileInfo cached(path);
            if (cached.isFile() && cached.size() > 0) {
                return result;
            }
            // WinRT rejects a speaking rate outside 0.5–6.0; a template can ask
            // for anything, and proto3 elides a zero speed.
            const float speed = std::clamp(tag.speed <= 0.0f ? 1.0f : tag.speed, 0.5f, 6.0f);
            QString error;
            if (!backend->writeTtsStream(path, voice->id, speed, tag.text, &error)) {
                result.error = error.isEmpty() ? QStringLiteral("朗读合成失败") : error;
                result.path.clear();
                return result;
            }
            return result;
        }));
}

void AudioPlayer::onTtsReady(quint64 generation, const TtsResult &result)
{
    if (generation != m_generation) {
        return;
    }
    if (result.voicesLoaded) {
        m_voices = result.voices;
        m_voicesLoaded = true;
    }
    if (!result.error.isEmpty()) {
        emit failed(result.error);
        advance();
        return;
    }
    startFile(result.path, result.label);
}