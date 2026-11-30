#include <QtTest>

#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>

#include <cstring>

#include "audio_player.h"
#include "card_host.h"
#include "proto_wire.h"
#include "sched_codec.h"
#include "voice_recorder.h"

namespace {

QByteArray silentWav(int millis)
{
    const quint32 rate = 8000;
    const quint16 channels = 1;
    const quint16 bits = 16;
    const quint32 frames = rate * static_cast<quint32>(millis) / 1000;
    const quint32 dataBytes = frames * channels * bits / 8;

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
    out.append("RIFF");
    put32(36 + dataBytes);
    out.append("WAVE");
    out.append("fmt ");
    put32(16);
    put16(1); // PCM
    put16(channels);
    put32(rate);
    put32(rate * channels * bits / 8);
    put16(channels * bits / 8);
    put16(bits);
    out.append("data");
    put32(dataBytes);
    out.append(QByteArray(static_cast<int>(dataBytes), '\0'));
    return out;
}

/// The reply the backend sends for
/// "[anki:play:q:0] x [anki:play:q:1]" with one sound and one TTS tag.
QByteArray sampleAvReply()
{
    QByteArray tts;
    ankiwire::appendString(tts, 1, QStringLiteral("こんにちは"));
    ankiwire::appendString(tts, 2, QStringLiteral("ja_JP"));
    ankiwire::appendString(tts, 3, QStringLiteral("VoiceA"));
    ankiwire::appendString(tts, 3, QStringLiteral("VoiceB"));
    ankiwire::appendFloat(tts, 4, 1.5f);

    QByteArray sound;
    ankiwire::appendString(sound, 1, QStringLiteral("pronunciation_ja_それ.mp3"));

    QByteArray ttsTag;
    ankiwire::appendMessage(ttsTag, 2, tts);

    QByteArray reply;
    ankiwire::appendString(reply, 1, QStringLiteral("[anki:play:q:0] x [anki:play:q:1]"));
    ankiwire::appendMessage(reply, 2, sound);
    ankiwire::appendMessage(reply, 2, ttsTag);
    return reply;
}

} // namespace

class TestAudio : public QObject
{
    Q_OBJECT

private slots:
    void extractAvTagsDecodesSoundAndTts();
    void extractAvTagsFailsOnTruncation();
    void ttsVoicesKeepOptionalAvailability();
    void writeTtsStreamPutsSpeedOnFixed32();
    void markerScriptReplacesMarkersWithoutAudioElement();
    void messageContractAcceptsOnlyAudioMessages();
    void playerRunsSoundTagsInOrder();
    void playerReportsMissingFileAndStillFinishes();
    void playerPausesAndResumesWhilePlaying();
    void playerPlaysAbsoluteFileAndReportsMissing();
    void voiceWavHeaderHasCanonicalLayout();
};

void TestAudio::extractAvTagsDecodesSoundAndTts()
{
    QString error;
    const ExtractedAvTags parsed = ankodec::decodeExtractAvTags(sampleAvReply(), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(parsed.text, QStringLiteral("[anki:play:q:0] x [anki:play:q:1]"));
    QVERIFY2(parsed.tags.size() == 2, qPrintable(QStringLiteral("tags=%1").arg(parsed.tags.size())));

    QCOMPARE(parsed.tags.at(0).kind, AvTag::Sound);
    QCOMPARE(parsed.tags.at(0).filename, QStringLiteral("pronunciation_ja_それ.mp3"));

    QCOMPARE(parsed.tags.at(1).kind, AvTag::Tts);
    QCOMPARE(parsed.tags.at(1).text, QStringLiteral("こんにちは"));
    QCOMPARE(parsed.tags.at(1).lang, QStringLiteral("ja_JP"));
    QCOMPARE(parsed.tags.at(1).voices, QStringList({QStringLiteral("VoiceA"), QStringLiteral("VoiceB")}));
    QCOMPARE(parsed.tags.at(1).speed, 1.5f);

    // Control: an unknown field must be skipped, not rejected — the backend will
    // grow AVTag variants, and a strict decoder would blank the whole card.
    QByteArray withUnknown = sampleAvReply();
    ankiwire::appendInt64(withUnknown, 9, 12345);
    QString controlError;
    const ExtractedAvTags control = ankodec::decodeExtractAvTags(withUnknown, &controlError);
    QVERIFY2(controlError.isEmpty(), qPrintable(controlError));
    QCOMPARE(control.tags.size(), 2);

    // Encoding: question_side must be present for the question face and elided
    // (proto3 default) for the answer face.
    const QByteArray question = ankodec::encodeExtractAvTags(QStringLiteral("hi"), true);
    const QByteArray answer = ankodec::encodeExtractAvTags(QStringLiteral("hi"), false);
    QVERIFY(question.size() == answer.size() + 2);
}

void TestAudio::extractAvTagsFailsOnTruncation()
{
    const QByteArray full = sampleAvReply();
    QString error;
    const ExtractedAvTags parsed = ankodec::decodeExtractAvTags(full.left(full.size() - 3), &error);
    QVERIFY2(!error.isEmpty(), "a truncated reply decoded as if it were complete");
    QVERIFY(parsed.tags.isEmpty());
}

void TestAudio::ttsVoicesKeepOptionalAvailability()
{
    // TtsVoice { id=1 name=2 language=3 optional bool available=4 }
    QByteArray absent;
    ankiwire::appendString(absent, 1, QStringLiteral("id-a"));
    ankiwire::appendString(absent, 2, QStringLiteral("Huihui M"));
    ankiwire::appendString(absent, 3, QStringLiteral("zh-CN"));

    QByteArray present;
    ankiwire::appendString(present, 1, QStringLiteral("id-b"));
    ankiwire::appendString(present, 2, QStringLiteral("Broken"));
    ankiwire::appendString(present, 3, QStringLiteral("ja-JP"));
    ankiwire::appendBool(present, 4, true);

    QByteArray unavailable;
    ankiwire::appendString(unavailable, 1, QStringLiteral("id-c"));
    ankiwire::appendString(unavailable, 2, QStringLiteral("Missing"));
    ankiwire::appendString(unavailable, 3, QStringLiteral("ja-JP"));
    ankiwire::appendTag(unavailable, 4, 0);
    ankiwire::appendVarint(unavailable, 0); // an explicit false, which proto3 also elides

    QByteArray reply;
    ankiwire::appendMessage(reply, 1, absent);
    ankiwire::appendMessage(reply, 1, present);
    ankiwire::appendMessage(reply, 1, unavailable);

    QString error;
    const QVector<TtsVoice> voices = ankodec::decodeAllTtsVoices(reply, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY2(voices.size() == 3, qPrintable(QStringLiteral("voices=%1").arg(voices.size())));
    QCOMPARE(voices.at(0).name, QStringLiteral("Huihui M"));
    QVERIFY2(voices.at(0).available, "an absent optional bool must stay available");
    QVERIFY2(voices.at(1).available, "an explicit true must stay available");
    QVERIFY2(!voices.at(2).available, "an explicit false must decode as unavailable");
}

void TestAudio::writeTtsStreamPutsSpeedOnFixed32()
{
    const QByteArray request = ankodec::encodeWriteTtsStream(
        QStringLiteral("C:/tmp/tts.wav"), QStringLiteral("voice-id"), 1.25f,
        QStringLiteral("こんにちは"));

    ankiwire::Reader reader(request);
    bool sawPath = false;
    bool sawVoice = false;
    bool sawText = false;
    bool sawSpeed = false;
    while (!reader.atEnd()) {
        const auto tag = reader.nextTag();
        QVERIFY(tag.has_value());
        if (tag->second == 5) {
            QCOMPARE(tag->first, 3);
            const auto bytes = reader.readFixedBytes(4);
            QVERIFY(bytes.has_value());
            float speed = 0;
            memcpy(&speed, bytes->constData(), 4);
            QCOMPARE(speed, 1.25f);
            sawSpeed = true;
        } else {
            const auto value = reader.readLengthDelimited();
            QVERIFY(value.has_value());
            if (tag->first == 1) {
                sawPath = *value == QStringLiteral("C:/tmp/tts.wav").toUtf8();
            } else if (tag->first == 2) {
                sawVoice = *value == QByteArray("voice-id");
            } else if (tag->first == 4) {
                sawText = *value == QStringLiteral("こんにちは").toUtf8();
            }
        }
    }
    QVERIFY(sawSpeed);
    QVERIFY(sawPath);
    QVERIFY(sawVoice);
    QVERIFY(sawText);
}

void TestAudio::markerScriptReplacesMarkersWithoutAudioElement()
{
    const QString script = cardAudioMarkersScript();
    QVERIFY2(script.contains(QStringLiteral("anki:play:([qa]):(\\d+)")),
             "the marker grammar is not in the injected script");
    QVERIFY2(script.contains(QStringLiteral("postMessage")), "buttons do not reach the host");
    // The autoplay path that WebView2 silently rejected must be gone.
    QVERIFY2(!script.contains(QStringLiteral("createElement('audio')")),
             "the script still builds an <audio> element");
    QVERIFY2(!script.contains(QStringLiteral(".play()")),
             "the script still calls play() in the page");
    // Bare .qt-audio-btn rules exist as zero-specificity defaults so a themed
    // page can override them; a plain class selector would win over the theme.
    QVERIFY(script.contains(QStringLiteral(":where(.qt-audio-btn)")));
}

void TestAudio::messageContractAcceptsOnlyAudioMessages()
{
    bool answerSide = false;
    int index = -1;

    QVERIFY(decodeCardAudioMessage(QStringLiteral("{\"type\":\"anki-audio\",\"side\":\"q\",\"index\":0}"),
                                   &answerSide, &index));
    QVERIFY(!answerSide);
    QCOMPARE(index, 0);

    QVERIFY(decodeCardAudioMessage(QStringLiteral("{\"type\":\"anki-audio\",\"side\":\"a\",\"index\":12}"),
                                   &answerSide, &index));
    QVERIFY(answerSide);
    QCOMPARE(index, 12);

    // Controls: every one of these must be rejected, or a template's own
    // postMessage could drive the player.
    QVERIFY(!decodeCardAudioMessage(QStringLiteral("{\"type\":\"other\",\"side\":\"q\",\"index\":0}"),
                                    &answerSide, &index));
    QVERIFY(!decodeCardAudioMessage(QStringLiteral("{\"type\":\"anki-audio\",\"side\":\"x\",\"index\":0}"),
                                    &answerSide, &index));
    QVERIFY(!decodeCardAudioMessage(QStringLiteral("{\"type\":\"anki-audio\",\"side\":\"q\",\"index\":-1}"),
                                    &answerSide, &index));
    QVERIFY(!decodeCardAudioMessage(QStringLiteral("not json"), &answerSide, &index));
    QVERIFY(!decodeCardAudioMessage(QStringLiteral("[1,2,3]"), &answerSide, &index));
}

void TestAudio::playerRunsSoundTagsInOrder()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    for (const QString &name : {QStringLiteral("a.wav"), QStringLiteral("b.wav")}) {
        QFile file(dir.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(silentWav(120));
    }

    AudioPlayer player;
    player.setMediaDirectory(dir.path());
    QSignalSpy started(&player, &AudioPlayer::started);
    QSignalSpy finished(&player, &AudioPlayer::finished);
    QSignalSpy failed(&player, &AudioPlayer::failed);

    AvTag first;
    first.filename = QStringLiteral("a.wav");
    AvTag second;
    second.filename = QStringLiteral("b.wav");
    player.playTags({first, second});
    QVERIFY(player.isPlaying());

    // Two tags always produce two starts: on real playback the first ends, and
    // on an audio-device error the player reports it and moves on. Either way
    // the queue is walked in order, which is the contract under test.
    QTRY_COMPARE_WITH_TIMEOUT(started.count(), 2, 15000);
    QCOMPARE(started.at(0).at(0).toString(), QStringLiteral("a.wav"));
    QCOMPARE(started.at(1).at(0).toString(), QStringLiteral("b.wav"));
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 15000);
    QVERIFY(!player.isPlaying());

    // A stop in the middle must not report a finished playback.
    player.playTags({first, second});
    QTRY_COMPARE_WITH_TIMEOUT(started.count(), 3, 15000);
    player.stop();
    QVERIFY(!player.isPlaying());
    QCOMPARE(finished.count(), 1);
}

void TestAudio::playerReportsMissingFileAndStillFinishes()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());

    AudioPlayer player;
    player.setMediaDirectory(dir.path());
    QSignalSpy started(&player, &AudioPlayer::started);
    QSignalSpy finished(&player, &AudioPlayer::finished);
    QSignalSpy failed(&player, &AudioPlayer::failed);

    AvTag missing;
    missing.filename = QStringLiteral("absent.mp3");
    player.playTags({missing});

    QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 1, 5000);
    const QString message = failed.at(0).at(0).toString();
    QVERIFY2(message.contains(QStringLiteral("音频文件缺失")), qPrintable(message));
    QVERIFY2(message.contains(QStringLiteral("absent.mp3")), qPrintable(message));
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
    QCOMPARE(started.count(), 0);
    QVERIFY(!player.isPlaying());
}

void TestAudio::playerPausesAndResumesWhilePlaying()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    {
        QFile file(dir.filePath(QStringLiteral("long.wav")));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(silentWav(30000));
    }

    AudioPlayer player;
    player.setMediaDirectory(dir.path());
    QSignalSpy started(&player, &AudioPlayer::started);
    QSignalSpy failed(&player, &AudioPlayer::failed);

    AvTag tag;
    tag.filename = QStringLiteral("long.wav");
    player.playTags({tag});
    QTRY_COMPARE_WITH_TIMEOUT(started.count(), 1, 5000);
    QTest::qWait(300);
    if (failed.count() > 0) {
        QSKIP("no audio device available in this environment");
    }

    player.togglePause();
    QTRY_VERIFY_WITH_TIMEOUT(player.isPaused(), 5000);
    player.togglePause();
    QTRY_VERIFY_WITH_TIMEOUT(!player.isPaused(), 5000);
    QVERIFY(player.isPlaying());

    // 6/7 走 seekRelative：短跳不应打断播放。
    player.seekRelative(-1000);
    player.seekRelative(5000);
    QVERIFY(player.isPlaying());
    player.stop();
}

void TestAudio::playerPlaysAbsoluteFileAndReportsMissing()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("voice.wav"));
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(silentWav(200));
    }

    AudioPlayer player;
    QSignalSpy started(&player, &AudioPlayer::started);
    QSignalSpy finished(&player, &AudioPlayer::finished);
    QSignalSpy failed(&player, &AudioPlayer::failed);

    // B43: `V` 回放最近录音走绝对路径，不走媒体目录。
    player.playFile(path, QStringLiteral("录音回放"));
    QCOMPARE(started.count(), 1);
    QCOMPARE(player.isPlaying(), true);
    QTRY_VERIFY_WITH_TIMEOUT(finished.count() == 1 || failed.count() > 0, 10000);
    if (failed.count() > 0) {
        QSKIP("no audio device available in this environment");
    }

    player.playFile(dir.filePath(QStringLiteral("missing.wav")), QStringLiteral("录音回放"));
    QCOMPARE(failed.count(), 1);
    QCOMPARE(player.isPlaying(), false);
}

void TestAudio::voiceWavHeaderHasCanonicalLayout()
{
    const QByteArray wav = voice::wavHeader(44100, 1, 16, 882);
    QCOMPARE(wav.size(), 44);
    QCOMPARE(wav.mid(0, 4), QByteArray("RIFF"));
    QCOMPARE(wav.mid(8, 4), QByteArray("WAVE"));
    QCOMPARE(wav.mid(12, 4), QByteArray("fmt "));
    QCOMPARE(wav.mid(36, 4), QByteArray("data"));
    auto le32 = [&wav](int offset) {
        quint32 value = 0;
        memcpy(&value, wav.constData() + offset, 4);
        return value;
    };
    QCOMPARE(le32(4), 36u + 882u);
    QCOMPARE(le32(24), 44100u);
    QCOMPARE(le32(40), 882u);
}

QTEST_MAIN(TestAudio)
#include "tst_audio.moc"
