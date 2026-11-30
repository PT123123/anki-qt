#include "voice_recorder.h"

#include <QAudioDevice>
#include <QAudioFormat>
#include <QAudioSource>
#include <QFile>
#include <QMediaDevices>

namespace voice {

QByteArray wavHeader(quint32 sampleRate, quint16 channels, quint16 bitsPerSample,
                     quint32 dataBytes)
{
    QByteArray out;
    auto put32 = [&out](quint32 value) {
        out.append(static_cast<char>(value & 0xFF));
        out.append(static_cast<char>((value >> 8) & 0xFF));
        out.append(static_cast<char>((value >> 16) & 0xFF));
        out.append(static_cast<char>((value >> 24) & 0xFF));
    };
    auto put16 = [&out](quint16 value) {
        out.append(static_cast<char>(value & 0xFF));
        out.append(static_cast<char>((value >> 8) & 0xFF));
    };
    const quint32 blockAlign = static_cast<quint32>(channels) * bitsPerSample / 8;
    out.append("RIFF");
    put32(36 + dataBytes);
    out.append("WAVE");
    out.append("fmt ");
    put32(16);
    put16(1); // PCM
    put16(channels);
    put32(sampleRate);
    put32(sampleRate * blockAlign);
    put16(blockAlign);
    put16(bitsPerSample);
    out.append("data");
    put32(dataBytes);
    return out;
}

} // namespace voice

VoiceRecorder::VoiceRecorder(QObject *parent)
    : QObject(parent)
{
}

VoiceRecorder::~VoiceRecorder()
{
    stop();
}

bool VoiceRecorder::start(const QString &path, QString *error)
{
    stop();

    const QAudioDevice device = QMediaDevices::defaultAudioInput();
    if (device.isNull()) {
        if (error) {
            *error = QStringLiteral("未找到麦克风");
        }
        return false;
    }

    QAudioFormat format;
    format.setSampleRate(m_sampleRate);
    format.setChannelCount(m_channels);
    format.setSampleFormat(QAudioFormat::Int16);
    if (!device.isFormatSupported(format)) {
        if (error) {
            *error = QStringLiteral("麦克风不支持 44.1kHz 单声道 16 位录音");
        }
        return false;
    }

    m_file = new QFile(path, this);
    if (!m_file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error) {
            *error = QStringLiteral("无法写入录音文件：%1").arg(m_file->errorString());
        }
        delete m_file;
        m_file = nullptr;
        return false;
    }
    m_file->write(voice::wavHeader(m_sampleRate, m_channels, m_bits,
                                  static_cast<quint32>(qMax<qint64>(0, m_file->size() - 44))));

    m_source = new QAudioSource(device, format, this);
    m_source->start(m_file);
    if (m_source->error() != QAudio::NoError) {
        if (error) {
            *error = QStringLiteral("录音启动失败");
        }
        m_source->stop();
        m_file->close();
        delete m_source;
        m_source = nullptr;
        delete m_file;
        m_file = nullptr;
        return false;
    }

    m_path = path;
    m_recording = true;
    return true;
}

void VoiceRecorder::stop()
{
    if (!m_recording) {
        if (m_file) {
            delete m_file;
            m_file = nullptr;
        }
        return;
    }
    m_recording = false;

    if (m_source) {
        m_source->stop();
        delete m_source;
        m_source = nullptr;
    }
    if (!m_file) {
        return;
    }

    m_file->close();
    const quint32 dataBytes = static_cast<quint32>(qMax<qint64>(0, m_file->size() - 44));
    if (m_file->open(QIODevice::ReadWrite)) {
        m_file->seek(0);
        m_file->write(voice::wavHeader(m_sampleRate, m_channels, m_bits, dataBytes));
        m_file->close();
    }
    delete m_file;
    m_file = nullptr;

    if (dataBytes == 0) {
        return;
    }
    emit finished(m_path);
}
