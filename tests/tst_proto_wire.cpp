#include <QtTest>

#include "deck_codec.h"
#include "proto_wire.h"

// Expected bytes come from the official protobuf implementation, not from this
// encoder: generated with .venv-lansync's anki wheel via tests/proto_ground_truth.py
// (anki 26.9.3, same version as this checkout). Deck name is 探针牌组.
namespace {

const char *kProbeDeckName = "\xe6\x8e\xa2\xe9\x92\x88\xe7\x89\x8c\xe7\xbb\x84";

QByteArray hex(const char *ascii)
{
    return QByteArray::fromHex(ascii);
}

} // namespace

class TestProtoWire : public QObject
{
    Q_OBJECT

private slots:
    void encodesMatchOfficialProtobuf();
    void decodesOfficialPayload();
    void truncatedPayloadsAreRejected();
    void unknownFieldsAreSkipped();
};

void TestProtoWire::encodesMatchOfficialProtobuf()
{
    QCOMPARE(ankodec::encodeBackendInit({QStringLiteral("zh-CN"), QStringLiteral("en")}),
             hex("0a057a682d434e0a02656e"));
    QCOMPARE(ankodec::encodeOpenCollection(QStringLiteral("C:/x/collection.anki2"),
                                           QStringLiteral("C:/x/media"),
                                           QStringLiteral("C:/x/media.db")),
             hex("0a15433a2f782f636f6c6c656374696f6e2e616e6b6932120a433a2f782f6d656469611a0d433a2f782f6d656469612e6462"));
    QCOMPARE(ankodec::encodeGetDeckNames(true), hex("1001"));
    QCOMPARE(ankodec::encodeGetDeckNames(false), QByteArray());
    QCOMPARE(ankodec::encodeCloseCollection(false), QByteArray());
    QCOMPARE(ankodec::encodeAddDeck(QString::fromUtf8(kProbeDeckName)),
             // name + Normal{config_id: 1}; the deck must reference the
             // default config explicitly, an elided 0 breaks apkg import.
             hex("120ce68ea2e99288e7898ce7bb8432020801"));
}

void TestProtoWire::decodesOfficialPayload()
{
    QString error;
    const auto decks = ankodec::decodeDeckNames(
        hex("0a10088cd3c4cb9a34120744656661756c740a100802120ce68ea2e99288e7898ce7bb84"), &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(decks.size(), 2);
    QCOMPARE(decks.at(0).id, static_cast<qint64>(1793844128140LL));
    QCOMPARE(decks.at(0).name, QStringLiteral("Default"));
    QCOMPARE(decks.at(1).id, static_cast<qint64>(2));
    QCOMPARE(decks.at(1).name, QString::fromUtf8(kProbeDeckName));

    QCOMPARE(ankodec::decodeOpChangesWithId(hex("108cd3c4cb9a34"), &error), static_cast<qint64>(1793844128140LL));
    QVERIFY(error.isEmpty());
}

void TestProtoWire::truncatedPayloadsAreRejected()
{
    // control: a length prefix that overruns the buffer must surface an error,
    // otherwise an empty result would look like "no decks".
    QString error;
    QVERIFY(ankodec::decodeDeckNames(hex("0a10080212"), &error).isEmpty());
    QVERIFY2(!error.isEmpty(), "decoder accepted a truncated payload");

    error.clear();
    QCOMPARE(ankodec::decodeOpChangesWithId(QByteArray(), &error), static_cast<qint64>(-1));
    QVERIFY2(!error.isEmpty(), "a missing id must be reported, not -1 silently");

    error.clear();
    QVERIFY(ankodec::decodeDeckNames(hex("08"), &error).isEmpty());
    QVERIFY(!error.isEmpty());

    error.clear();
    QVERIFY(ankodec::decodeDeckNames(hex("0a031203"), &error).isEmpty());
    QVERIFY(!error.isEmpty());
}

void TestProtoWire::unknownFieldsAreSkipped()
{
    // One clean entry, plus unknown top-level and in-entry fields. If skipping
    // were broken the stream would desync and error instead of yielding "abc".
    QByteArray payload = hex("0a09080112036162631801"); // DeckNameId{id:1,name:"abc",<field 3 varint:1>}
    ankiwire::appendBool(payload, 3, true);             // DeckNames.<field 3 varint>
    payload.append(hex("2500000000"));                  // DeckNames.<field 4 fixed32>
    payload.append(hex("290000000000000000"));          // DeckNames.<field 5 fixed64>

    QString error;
    const auto decks = ankodec::decodeDeckNames(payload, &error);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(decks.size(), 1);
    QCOMPARE(decks.at(0).id, static_cast<qint64>(1));
    QCOMPARE(decks.at(0).name, QStringLiteral("abc"));
}

QTEST_APPLESS_MAIN(TestProtoWire)
#include "tst_proto_wire.moc"
