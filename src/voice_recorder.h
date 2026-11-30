#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>

class QAudioSource;
class QFile;

namespace voice {

/// Canonical 44-byte PCM WAV header. Exposed separately so the gate can pin
/// the container layout without needing a microphone.
QByteArray wavHeader(quint32 sampleRate, quint16 channels, quint16 bitsPerSample,
                     quint32 dataBytes);

} // namespace voice

/// B43: records the learner's own voice to a 16-bit mono PCM WAV while the
/// reviewer is open. Recording stops on demand and the file is handed back so
/// the caller can replay it through AudioPlayer.
class VoiceRecorder : public QObject
{
    Q_OBJECT
public:
    explicit VoiceRecorder(QObject *parent = nullptr);
    ~VoiceRecorder() override;

    bool isRecording() const { return m_recording; }

    /// Opens `path` and starts capture. False (with `error` set) when there is
    /// no default microphone or the device rejects the PCM format.
    bool start(const QString &path, QString *error);

    /// Flushes the capture and patches the WAV sizes. The `finished` signal
    /// fires with the path only when the file was finalised.
    void stop();

signals:
    void finished(const QString &path);

private:
    QAudioSource *m_source = nullptr;
    QFile *m_file = nullptr;
    QString m_path;
    quint32 m_sampleRate = 44100;
    quint16 m_channels = 1;
    quint16 m_bits = 16;
    bool m_recording = false;
};
