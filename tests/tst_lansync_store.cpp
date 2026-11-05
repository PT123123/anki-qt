// 本机私有状态的两份门：互信表（SPEC-v2 §4.5）与配对码本（§4.1 的服务端半边）。
// 全部跑在 QTemporaryDir 上，一次都不碰真库、真收集目录。
//
// 这些存储**不参与跨端字节对齐**（字节对齐由 tst_lansync 的 vectors.json 管），所以断言围绕
// 规格写的行为规矩：换 IP 不重置 paired/first_seen、endpoints 新地址在前且封顶 8、manual 来历粘住、
// 重装只贴 superseded_by 不自动折叠、损坏绝不报成「没配对过」；配对码 TTL 300s、一次性消费、
// 已消费先于过期答复、过期行被删、清扫只删真正过了期的行。
// 每条规矩都配一条 control，证明它红得下来。

#include <QtTest>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QTemporaryDir>

#include "lansync_paircodes.h"
#include "lansync_store.h"

using lansync::Device;
using lansync::PairCodeBook;
using lansync::TrustStore;

class TestLanSyncStore : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_dir;
    QString m_path;
    QString m_pairPath;

    Device makeDevice(const QString &peerId, const QString &endpoint) const
    {
        Device d;
        d.peerId = peerId;
        d.name = QStringLiteral("手机-π");
        d.kind = QStringLiteral("android");
        d.protocol = 2;
        d.endpoints = {endpoint};
        d.kid = QStringLiteral("6d77a43d");
        d.securityCode = QStringLiteral("ca92");
        d.paired = true;
        d.addedVia = QStringLiteral("pair_qr");
        d.firstSeen = 1'700'000'000;
        d.lastSeen = 1'700'000'000;
        d.machineUid = QStringLiteral("uid-1");
        d.secretHex = QStringLiteral("692efee3eaceb67570d9d4df80a00339bc8c6fcb2cfb986d9aef920b56352f64");
        return d;
    }

    bool writeRaw(const QString &text) const
    {
        QFile file(m_path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            return false;
        }
        return file.write(text.toUtf8()) == text.toUtf8().size();
    }

    QVector<Device> readAll() const
    {
        TrustStore store(m_path);
        QVector<Device> out;
        QString error;
        if (!store.load(&out, &error)) {
            qWarning() << "load failed:" << error;
            return {};
        }
        return out;
    }

    // 表里可能同时躺着好几台设备，按 peer_id 取，别拿 first() 赌插入顺序。
    Device deviceAt(const QString &peerId) const
    {
        TrustStore store(m_path);
        Device row;
        if (!store.find(peerId, &row)) {
            qWarning() << "peer not found:" << peerId;
            return {};
        }
        return row;
    }

private slots:
    void initTestCase()
    {
        QVERIFY2(m_dir.isValid(), qPrintable(m_dir.errorString()));
        m_path = m_dir.filePath(QStringLiteral("trust.json"));
        m_pairPath = m_dir.filePath(QStringLiteral("pair_codes.json"));
    }

    void cleanup()
    {
        QFile::remove(m_path);
        QFile::remove(m_pairPath);
    }

    // ---- 读盘四态 ----

    void missingFileIsAnEmptyTable()
    {
        TrustStore store(m_path);
        QVector<Device> devices;
        QString error;
        QVERIFY2(store.load(&devices, &error), qPrintable(error));
        QVERIFY(devices.isEmpty());
        QVERIFY(error.isEmpty());
        QVERIFY(!QFile::exists(m_path));
    }

    // control：损坏 / 空文件 / 版本不认识都必须**报错**，绝不能报成「空表」。
    // 这是这张表最危险的一条混淆：报成空表 = 静默清空用户的配对历史。
    void controlDamageIsNeverReportedAsEmpty()
    {
        struct Case
        {
            const char *name;
            const char *payload;
            const char *expect;
        };
        const Case cases[] = {
            {"garbage", "这不是 JSON", "corrupt"},
            {"empty", "", "corrupt"},
            {"no version", R"({"devices":[]})", "bad_version"},
            {"future version", R"({"v":2,"devices":[]})", "bad_version"},
            {"version as string", R"({"v":"1","devices":[]})", "bad_version"},
            {"devices not array", R"({"v":1,"devices":{}})", "corrupt"},
            {"row not object", R"({"v":1,"devices":[7]})", "corrupt"},
            {"row without peer id", R"({"v":1,"devices":[{"kid":"x"}]})", "bad_peer_id"},
        };
        for (const Case &c : cases) {
            QVERIFY2(writeRaw(QString::fromUtf8(c.payload)), c.name);
            TrustStore store(m_path);
            QVector<Device> devices;
            devices << makeDevice(QStringLiteral("peer"), QStringLiteral("10.0.0.9:5600"));
            QString error;
            const bool ok = store.load(&devices, &error);
            QVERIFY2(!ok, QStringLiteral("%1：损坏内容被当成合法读入了").arg(c.name).toUtf8().constData());
            QCOMPARE(error, QString::fromLatin1(c.expect));
            // 出参被清空：调用方拿着 devices 也看不到半张表。
            QVERIFY2(devices.isEmpty(), QStringLiteral("%1：判坏了还留了旧数据").arg(c.name).toUtf8().constData());
        }
    }

    void roundTripKeepsEveryField()
    {
        TrustStore store(m_path);
        const Device input = makeDevice(QStringLiteral("22222222-2222-4222-8222-222222222222"),
                                        QStringLiteral("10.0.0.7:5611"));
        Device merged;
        QString error;
        QVERIFY2(store.upsert(input, 1'700'000'600, &merged, &error), qPrintable(error));

        const QVector<Device> loaded = readAll();
        QCOMPARE(loaded.size(), 1);
        const Device &got = loaded.first();
        QCOMPARE(got.peerId, input.peerId);
        QCOMPARE(got.name, input.name);           // 非 ASCII 名字必须原样回来
        QCOMPARE(got.kind, input.kind);
        QCOMPARE(got.protocol, input.protocol);
        QCOMPARE(got.endpoints, input.endpoints);
        QCOMPARE(got.kid, input.kid);
        QCOMPARE(got.securityCode, input.securityCode);
        QVERIFY(got.paired);
        QCOMPARE(got.addedVia, input.addedVia);
        QCOMPARE(got.firstSeen, input.firstSeen);
        QCOMPARE(got.lastSeen, static_cast<qint64>(1'700'000'600));
        QCOMPARE(got.mdnsSeenAt, static_cast<qint64>(0));
        QVERIFY(got.supersededBy.isEmpty());
        QCOMPARE(got.machineUid, input.machineUid);
        QCOMPARE(got.secretHex, input.secretHex);  // 密钥不能在往返里被裁断
    }

    // 密钥的**存放位置**也是一条规矩：桌面 `store.py` 把它单独放进 `device_secrets`，理由写在文件头
    // 里——「任何 `/devices` 响应都不带它」。这边同理：设备行里不许出现 secret，界面上列设备的那条路
    // 本不该碰得到密钥。这条断言读的是**文件字节**，不是解析后的结构，所以它盯的是磁盘上真实躺着什么。
    void secretIsNotStoredInADeviceRow()
    {
        TrustStore store(m_path);
        QString error;
        const Device d = makeDevice(QStringLiteral("peer-s"), QStringLiteral("10.0.0.1:5600"));
        QVERIFY2(store.upsert(d, 1'700'000'000, nullptr, &error), qPrintable(error));

        const QByteArray raw = readFileBytes(m_path);
        const QJsonObject root = QJsonDocument::fromJson(raw).object();
        const QJsonObject row = root.value(QStringLiteral("devices")).toArray().first().toObject();
        QVERIFY2(!rowMentionsSecret(row), "设备行里出现了密钥字段");
        QCOMPARE(root.value(QStringLiteral("secrets")).toObject()
                     .value(QStringLiteral("peer-s")).toString(),
                 d.secretHex);
        // 那串十六进制在整个文件里只许出现一次：只有 `secrets` 段那一份。落到设备行里就是第二份。
        QCOMPARE(countOccurrences(raw, d.secretHex.toUtf8()), 1);

        // 正腿（control）：这个检查本身认得出「密钥混进设备行」的写法。
        // 少了这一腿，上面那句 `!rowMentionsSecret` 可能只是我的字段名筛得不对，什么都没盯住。
        QJsonObject bad = row;
        bad.insert(QStringLiteral("secret_hex"), d.secretHex);
        QVERIFY2(rowMentionsSecret(bad), "检查器认不出把密钥塞进设备行的写法");
        QJsonObject badRoot = root;
        QJsonArray badRows;
        badRows.append(bad);
        badRoot.insert(QStringLiteral("devices"), badRows);
        QCOMPARE(countOccurrences(QJsonDocument(badRoot).toJson(QJsonDocument::Indented), d.secretHex.toUtf8()), 2);
    }

    // control：删设备必须把密钥一起删掉。孤儿密钥留在文件里 = 「取消配对」其实没取消。
    // 反过来也要能红：故意留一份密钥在 secrets 段里（peer 不存在），下一次 save 要把它清掉。
    void removePeerTakesTheSecretWithIt()
    {
        TrustStore store(m_path);
        QString error;
        Device a = makeDevice(QStringLiteral("peer-keep"), QStringLiteral("10.0.0.1:5600"));
        Device b = makeDevice(QStringLiteral("peer-drop"), QStringLiteral("10.0.0.2:5600"));
        b.secretHex = QStringLiteral("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");
        QVERIFY2(store.upsert(a, 1'700'000'000, nullptr, &error), qPrintable(error));
        QVERIFY2(store.upsert(b, 1'700'000'000, nullptr, &error), qPrintable(error));
        QVERIFY(readFileBytes(m_path).contains(b.secretHex.toUtf8()));

        QVERIFY2(store.removePeer(QStringLiteral("peer-drop"), &error), qPrintable(error));
        const QByteArray raw = readFileBytes(m_path);
        QVERIFY2(!raw.contains(b.secretHex.toUtf8()), "删掉设备后密钥还留在文件里");
        QVERIFY(raw.contains(a.secretHex.toUtf8())); // 别人的密钥不许被连坐
        QCOMPARE(readAll().size(), 1);
    }

    // ---- §4.5 的合并规矩 ----

    void changeOfIpKeepsPairedAndFirstSeen()
    {
        TrustStore store(m_path);
        Device first = makeDevice(QStringLiteral("peer-a"), QStringLiteral("192.168.1.20:5600"));
        first.firstSeen = 1'600'000'000;
        QString error;
        QVERIFY2(store.upsert(first, 1'600'000'000, nullptr, &error), qPrintable(error));

        // 同一台设备换了地址再来一次，且这次没带 paired。
        Device again = makeDevice(QStringLiteral("peer-a"), QStringLiteral("192.168.9.99:5600"));
        again.paired = false;
        again.firstSeen = 0;
        again.secretHex.clear();
        QVERIFY2(store.upsert(again, 1'700'000'100, nullptr, &error), qPrintable(error));

        const QVector<Device> loaded = readAll();
        QCOMPARE(loaded.size(), 1);
        QVERIFY2(loaded.first().paired, "换 IP 把已配对退回未配对了");
        QCOMPARE(loaded.first().firstSeen, static_cast<qint64>(1'600'000'000));
        QCOMPARE(loaded.first().secretHex, first.secretHex);
        QCOMPARE(loaded.first().endpoints.first(), QStringLiteral("192.168.9.99:5600"));
        QCOMPARE(loaded.first().lastSeen, static_cast<qint64>(1'700'000'100));
    }

    // control：paired / first_seen 的保住是**合并**给的，不是输入本身带的。
    // 换一个全新的 peer_id 走同一条 upsert，两条都必须落到输入值上。
    void controlStickinessComesFromTheMerge()
    {
        TrustStore store(m_path);
        Device fresh = makeDevice(QStringLiteral("brand-new"), QStringLiteral("10.0.0.1:5600"));
        fresh.paired = false;
        fresh.firstSeen = 0;
        QString error;
        QVERIFY2(store.upsert(fresh, 1'700'000'200, nullptr, &error), qPrintable(error));
        const Device got = readAll().first();
        QVERIFY2(!got.paired, "未配对的新行被写成已配对");
        QCOMPARE(got.firstSeen, static_cast<qint64>(1'700'000'200));
    }

    void manualSourceIsNotOverwrittenByDiscovery()
    {
        TrustStore store(m_path);
        Device manual = makeDevice(QStringLiteral("peer-m"), QStringLiteral("10.0.0.5:5600"));
        manual.addedVia = QStringLiteral("manual");
        QString error;
        QVERIFY2(store.upsert(manual, 1'700'000'000, nullptr, &error), qPrintable(error));

        Device discovered = makeDevice(QStringLiteral("peer-m"), QStringLiteral("10.0.0.6:5600"));
        discovered.addedVia = QStringLiteral("mdns");
        QVERIFY2(store.upsert(discovered, 1'700'000'300, nullptr, &error), qPrintable(error));
        QCOMPARE(deviceAt(QStringLiteral("peer-m")).addedVia, QStringLiteral("manual"));

        // 非 manual 的行：来历留空要被保住，带新值才覆盖。
        Device plain = makeDevice(QStringLiteral("peer-p"), QStringLiteral("10.0.0.7:5600"));
        plain.addedVia = QStringLiteral("pair_qr");
        QVERIFY2(store.upsert(plain, 1'700'000'000, nullptr, &error), qPrintable(error));
        Device blank = makeDevice(QStringLiteral("peer-p"), QStringLiteral("10.0.0.8:5600"));
        blank.addedVia.clear();
        QVERIFY2(store.upsert(blank, 1'700'000'400, nullptr, &error), qPrintable(error));
        QCOMPARE(deviceAt(QStringLiteral("peer-p")).addedVia, QStringLiteral("pair_qr"));
        Device announce = makeDevice(QStringLiteral("peer-p"), QStringLiteral("10.0.0.9:5600"));
        announce.addedVia = QStringLiteral("announce");
        QVERIFY2(store.upsert(announce, 1'700'000'500, nullptr, &error), qPrintable(error));
        QCOMPARE(deviceAt(QStringLiteral("peer-p")).addedVia, QStringLiteral("announce"));
    }

    void endpointsKeepNewestFirstAndCapAtEight()
    {
        TrustStore store(m_path);
        QString error;
        Device seed = makeDevice(QStringLiteral("peer-e"), QStringLiteral("10.0.0.0:5600"));
        QVERIFY2(store.upsert(seed, 1'700'000'000, nullptr, &error), qPrintable(error));
        for (int i = 1; i <= 10; ++i) {
            QVERIFY2(store.touch(QStringLiteral("peer-e"),
                                 QStringLiteral("10.0.0.%1:5600").arg(i),
                                 1'700'000'000 + i, false, &error),
                     qPrintable(error));
        }

        const QStringList endpoints = readAll().first().endpoints;
        QCOMPARE(endpoints.size(), TrustStore::kMaxEndpoints);
        QCOMPARE(endpoints.first(), QStringLiteral("10.0.0.10:5600"));
        // control 的另一半：被挤出去的必须真是最旧的那三个，而不是随便谁。
        QVERIFY(!endpoints.contains(QStringLiteral("10.0.0.0:5600")));
        QVERIFY(!endpoints.contains(QStringLiteral("10.0.0.1:5600")));
        QVERIFY(!endpoints.contains(QStringLiteral("10.0.0.2:5600")));
        QCOMPARE(endpoints, QStringList({QStringLiteral("10.0.0.10:5600"), QStringLiteral("10.0.0.9:5600"),
                                         QStringLiteral("10.0.0.8:5600"), QStringLiteral("10.0.0.7:5600"),
                                         QStringLiteral("10.0.0.6:5600"), QStringLiteral("10.0.0.5:5600"),
                                         QStringLiteral("10.0.0.4:5600"), QStringLiteral("10.0.0.3:5600")}));
    }

    // §4.5 只钉了两条：新地址在前、最多留 8 个。重复报告同一个地址怎么排**规格没写**，
    // 这里把它钉成「按最近可见排序」（LRU）：touch 的语义就是「我刚在这个地址见过你」，
    // 所以它排到队首，其余保持相对顺序，且绝不出现第二条同样的地址。
    void repeatEndpointIsNotDuplicatedAndMovesToTheFront()
    {
        TrustStore store(m_path);
        QString error;
        Device d = makeDevice(QStringLiteral("peer-d"), QStringLiteral("10.0.0.1:5600"));
        d.endpoints = {QStringLiteral("10.0.0.1:5600"), QStringLiteral("10.0.0.2:5600"),
                       QStringLiteral("10.0.0.3:5600")};
        QVERIFY2(store.upsert(d, 1'700'000'000, nullptr, &error), qPrintable(error));
        QVERIFY2(store.touch(QStringLiteral("peer-d"), QStringLiteral("10.0.0.2:5600"),
                             1'700'000'100, false, &error), qPrintable(error));
        const QStringList endpoints = readAll().first().endpoints;
        QCOMPARE(endpoints, QStringList({QStringLiteral("10.0.0.2:5600"), QStringLiteral("10.0.0.1:5600"),
                                        QStringLiteral("10.0.0.3:5600")}));
        // 一个地址记两条 = 连接时会在同一个候选上试两次，这里数一遍它确实只有一条。
        QSet<QString> unique{endpoints.cbegin(), endpoints.cend()};
        QCOMPARE(unique.size(), endpoints.size());
    }

    void touchLeavesTrustFieldsAlone()
    {
        TrustStore store(m_path);
        QString error;
        Device d = makeDevice(QStringLiteral("peer-t"), QStringLiteral("10.0.0.1:5600"));
        d.addedVia = QStringLiteral("manual");
        QVERIFY2(store.upsert(d, 1'700'000'000, nullptr, &error), qPrintable(error));

        QVERIFY2(store.touch(QStringLiteral("peer-t"), QStringLiteral("10.0.0.2:5600"),
                             1'700'000'500, false, &error), qPrintable(error));
        const Device got = readAll().first();
        QCOMPARE(got.lastSeen, static_cast<qint64>(1'700'000'500));
        QCOMPARE(got.firstSeen, static_cast<qint64>(1'700'000'000));
        QVERIFY(got.paired);
        QCOMPARE(got.addedVia, QStringLiteral("manual"));
        QCOMPARE(got.secretHex, d.secretHex);
        QCOMPARE(got.mdnsSeenAt, static_cast<qint64>(0)); // 不是 mDNS 来的就不盖章
        QVERIFY2(store.touch(QStringLiteral("peer-t"), QStringLiteral("10.0.0.3:5600"),
                             1'700'000'600, true, &error), qPrintable(error));
        QCOMPARE(readAll().first().mdnsSeenAt, static_cast<qint64>(1'700'000'600));
    }

    // control：touch 只认表里已有的行。写错 peer_id 必须 not_found，不许悄悄新建一条。
    void controlTouchNeedsAnExistingRow()
    {
        TrustStore store(m_path);
        QString error;
        QVERIFY(!store.touch(QStringLiteral("nope"), QStringLiteral("10.0.0.1:5600"),
                             1'700'000'000, false, &error));
        QCOMPARE(error, QStringLiteral("not_found"));
        QVERIFY(!QFile::exists(m_path)); // 失败不落盘

        Device d = makeDevice(QStringLiteral("yes"), QStringLiteral("10.0.0.1:5600"));
        QVERIFY2(store.upsert(d, 1'700'000'000, nullptr, &error), qPrintable(error));
        error.clear();
        QVERIFY2(store.touch(QStringLiteral("yes"), QStringLiteral("10.0.0.2:5600"),
                             1'700'000'100, false, &error), qPrintable(error));
        QCOMPARE(readAll().first().lastSeen, static_cast<qint64>(1'700'000'100));
    }

    void supersedePointsButDoesNotFold()
    {
        TrustStore store(m_path);
        QString error;
        Device oldDevice = makeDevice(QStringLiteral("old-id"), QStringLiteral("10.0.0.1:5600"));
        QVERIFY2(store.upsert(oldDevice, 1'700'000'000, nullptr, &error), qPrintable(error));

        // 重装换了 device_id：新行自己进来，旧行只被贴一个指针。
        Device newDevice = makeDevice(QStringLiteral("new-id"), QStringLiteral("10.0.0.1:5600"));
        newDevice.secretHex = QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
        QVERIFY2(store.upsert(newDevice, 1'700'000'200, nullptr, &error), qPrintable(error));
        QVERIFY2(store.markSuperseded(QStringLiteral("old-id"), QStringLiteral("new-id"), &error),
                 qPrintable(error));

        const QVector<Device> loaded = readAll();
        QCOMPARE(loaded.size(), 2);            // 不折叠
        const Device &oldRow = loaded.at(0);
        QCOMPARE(oldRow.peerId, QStringLiteral("old-id"));
        QCOMPARE(oldRow.supersededBy, QStringLiteral("new-id"));
        QVERIFY2(oldRow.paired, "被取代的旧行丢了配对状态");
        QCOMPARE(oldRow.secretHex, oldDevice.secretHex); // 旧密钥不能被新行的顶掉
        QCOMPARE(loaded.at(1).supersededBy, QString());
        Device again;
        QVERIFY2(store.find(QStringLiteral("old-id"), &again),
                 "贴了指针以后旧行就不见了——折叠发生了");
        QCOMPARE(again.supersededBy, QStringLiteral("new-id"));
    }

    // control：markSuperseded 认不出来的 peer_id 要报 not_found 且不写文件。
    void controlSupersedeNeedsTheOldRow()
    {
        TrustStore store(m_path);
        QString error;
        QVERIFY(!store.markSuperseded(QStringLiteral("ghost"), QStringLiteral("new-id"), &error));
        QCOMPARE(error, QStringLiteral("not_found"));
        QVERIFY(!QFile::exists(m_path));

        QVERIFY(!store.markSuperseded(QStringLiteral("any"), QString(), &error));
        QCOMPARE(error, QStringLiteral("bad_peer_id"));
    }

    void pairedDevicesFiltersUnpairedRows()
    {
        TrustStore store(m_path);
        QString error;
        Device paired = makeDevice(QStringLiteral("p1"), QStringLiteral("10.0.0.1:5600"));
        Device candidate = makeDevice(QStringLiteral("p2"), QStringLiteral("10.0.0.2:5600"));
        candidate.paired = false;
        QVERIFY2(store.upsert(paired, 1'700'000'000, nullptr, &error), qPrintable(error));
        QVERIFY2(store.upsert(candidate, 1'700'000'000, nullptr, &error), qPrintable(error));

        QVector<Device> out;
        QVERIFY(store.pairedDevices(&out));
        QCOMPARE(out.size(), 1);
        QCOMPARE(out.first().peerId, paired.peerId);
    }

    void removePeerIsIdempotent()
    {
        TrustStore store(m_path);
        QString error;
        Device d = makeDevice(QStringLiteral("gone"), QStringLiteral("10.0.0.1:5600"));
        QVERIFY2(store.upsert(d, 1'700'000'000, nullptr, &error), qPrintable(error));

        QVERIFY2(store.removePeer(QStringLiteral("never-existed"), &error), qPrintable(error));
        QCOMPARE(readAll().size(), 1); // 删不存在的不许改坏表
        QVERIFY2(store.removePeer(QStringLiteral("gone"), &error), qPrintable(error));
        QCOMPARE(readAll().size(), 0);
        QVERIFY2(store.removePeer(QStringLiteral("gone"), &error), qPrintable(error));
    }

    // ---- 写入纪律 ----

    // control：读坏的表**不许**被下一次 upsert 顺手盖掉——那等于用户没点任何「重置」就没了历史。
    // 恢复只走 save() 这一条显式的路；同时验原子替换不留临时文件壳，否则真机上会出现
    // 「下一次读到上一轮的半截」这种假象。
    void corruptTableIsNotOverwrittenByUpsert()
    {
        TrustStore store(m_path);
        QString error;
        Device d = makeDevice(QStringLiteral("a"), QStringLiteral("10.0.0.1:5600"));
        QVERIFY2(store.upsert(d, 1'700'000'000, nullptr, &error), qPrintable(error));
        QVERIFY(writeRaw("半截 JSON"));
        const QByteArray broken = readFileBytes(m_path);

        QVector<Device> devices;
        QVERIFY(!store.load(&devices, &error));
        QCOMPARE(error, QStringLiteral("corrupt"));

        error.clear();
        QVERIFY(!store.upsert(d, 1'700'000'100, nullptr, &error));
        QCOMPARE(error, QStringLiteral("corrupt"));
        QCOMPARE(readFileBytes(m_path), broken); // 拒绝得干净：半截文件原样躺着，等人来救

        // 显式重建：save() 是「我知道整张表该长什么样」的那个操作。
        QVERIFY2(store.save({d}, &error), qPrintable(error));
        devices.clear();
        error.clear();
        QVERIFY2(store.load(&devices, &error), qPrintable(error));
        QCOMPARE(devices.size(), 1);
        QCOMPARE(devices.first().lastSeen, static_cast<qint64>(1'700'000'000));

        const QStringList siblings = QFileInfo(m_path).dir().entryList(
            {QStringLiteral("trust.json*")}, QDir::Files);
        for (const QString &sibling : siblings) {
            QVERIFY2(sibling == QLatin1String("trust.json"),
                     QStringLiteral("残留的临时文件：%1").arg(sibling).toUtf8().constData());
        }
    }

    void badPeerIdIsRejectedWithoutWriting()
    {
        TrustStore store(m_path);
        QString error;
        Device good = makeDevice(QStringLiteral("keep"), QStringLiteral("10.0.0.1:5600"));
        QVERIFY2(store.upsert(good, 1'700'000'000, nullptr, &error), qPrintable(error));
        const QByteArray before = readFileBytes(m_path);

        Device bad = makeDevice(QString(), QStringLiteral("10.0.0.2:5600"));
        QVERIFY(!store.upsert(bad, 1'700'000'500, nullptr, &error));
        QCOMPARE(error, QStringLiteral("bad_peer_id"));
        QCOMPARE(readFileBytes(m_path), before); // 拒绝得干净：文件一字未动
    }

    void storeCreatesMissingDirectory()
    {
        const QString nested = m_dir.filePath(QStringLiteral("deep/deeper/trust.json"));
        TrustStore store(nested);
        QString error;
        Device d = makeDevice(QStringLiteral("n"), QStringLiteral("10.0.0.1:5600"));
        QVERIFY2(store.upsert(d, 1'700'000'000, nullptr, &error), qPrintable(error));
        QVector<Device> devices;
        QVERIFY2(store.load(&devices, &error), qPrintable(error));
        QCOMPARE(devices.size(), 1);
        QFile::remove(nested);
    }

    // ---- 配对码本（§4.1 服务端半边） ----

    void pairIssuePersistsEveryField()
    {
        PairCodeBook book(m_pairPath);
        QString error;
        qint64 expiresAt = 0;
        const QByteArray mine = contribution(0x11);
        // SPEC §4.1：TTL 5 分钟。
        QVERIFY2(book.issue(QStringLiteral("123456"), mine, 1000, &expiresAt, &error),
                 qPrintable(error));
        QCOMPARE(expiresAt, static_cast<qint64>(1300));

        const QJsonObject root = readPairDoc();
        QCOMPARE(root.value(QStringLiteral("v")).toInt(), 1);
        const QJsonArray codes = root.value(QStringLiteral("codes")).toArray();
        QCOMPARE(codes.size(), 1);
        const QJsonObject row = codes.first().toObject();
        QCOMPARE(row.value(QStringLiteral("code")).toString(), QStringLiteral("123456"));
        QCOMPARE(row.value(QStringLiteral("created_at")).toInt(), 1000);
        QCOMPARE(row.value(QStringLiteral("expires_at")).toInt(), 1300);
        QCOMPARE(row.value(QStringLiteral("consumed")).toBool(), false);
        QCOMPARE(QByteArray::fromBase64(row.value(QStringLiteral("contribution")).toString().toLatin1()),
                 mine);

        QByteArray got;
        QVERIFY2(book.take(QStringLiteral("123456"), 1000, &got, &error), qPrintable(error));
        QCOMPARE(got, mine);
        // 「一次性」不是内存里记的一笔：消费标记必须已经落盘。
        QCOMPARE(readPairDoc().value(QStringLiteral("codes")).toArray().first().toObject()
                     .value(QStringLiteral("consumed")).toBool(),
                 true);
    }

    void pairTakeBurnsTheCode()
    {
        PairCodeBook book(m_pairPath);
        QString error;
        QVERIFY2(book.issue(QStringLiteral("123456"), contribution(0x11), 1000, nullptr, &error),
                 qPrintable(error));
        QByteArray got;
        QVERIFY2(book.take(QStringLiteral("123456"), 1000, &got, &error), qPrintable(error));

        // 同一个码第二次进来就是 409。贡献值先预置成非空，证明失败时出参也被清掉。
        got = contribution(0x22);
        error.clear();
        QVERIFY(!book.take(QStringLiteral("123456"), 1000, &got, &error));
        QCOMPARE(error, QStringLiteral("pair_consumed"));
        QVERIFY(got.isEmpty());
    }

    // control：认不出的码**不写盘**，而且答复与「码错了」不可区分（§4.1 防探测）。
    void pairUnknownCodeDoesNotWrite()
    {
        PairCodeBook book(m_pairPath);
        QString error;
        QByteArray got = contribution(0x22);
        QVERIFY(!QFile::exists(m_pairPath));
        QVERIFY(!book.take(QStringLiteral("000000"), 1000, &got, &error));
        QCOMPARE(error, QStringLiteral("pair_invalid"));
        QVERIFY(got.isEmpty());
        QVERIFY(!QFile::exists(m_pairPath));

        // 形状都不对的输入走同一条答复，同样不碰文件。
        error.clear();
        QVERIFY(!book.take(QStringLiteral("12345"), 1000, &got, &error));
        QCOMPARE(error, QStringLiteral("pair_invalid"));
        QVERIFY(!QFile::exists(m_pairPath));

        // 正腿：同一本书能真的消费一个签发的码，证明上面的 pair_invalid 不是「书根本不通」。
        error.clear();
        QVERIFY2(book.issue(QStringLiteral("123456"), contribution(0x11), 1000, nullptr, &error),
                 qPrintable(error));
        QVERIFY2(book.take(QStringLiteral("123456"), 1000, &got, &error), qPrintable(error));
        QCOMPARE(got, contribution(0x11));
    }

    void pairExpiredCodeAnswersExpiredAndIsDeleted()
    {
        PairCodeBook book(m_pairPath);
        QString error;
        QVERIFY2(book.issue(QStringLiteral("123456"), contribution(0x11), 1000, nullptr, &error),
                 qPrintable(error));
        QByteArray got = contribution(0x22);
        QVERIFY(!book.take(QStringLiteral("123456"), 1301, &got, &error)); // 过期 1 秒
        QCOMPARE(error, QStringLiteral("pair_expired"));
        QVERIFY(got.isEmpty());
        // 过期行被删：再试同一个码时答复变成 pair_invalid，产物字节里也没有它了。
        QVERIFY(!readFileBytes(m_pairPath).contains("\"123456\""));
        error.clear();
        QVERIFY(!book.take(QStringLiteral("123456"), 1301, &got, &error));
        QCOMPARE(error, QStringLiteral("pair_invalid"));
        // 正腿：同一时刻还有一个没过期的码能消费，证明 pair_invalid 不是读取整体坏了。
        QVERIFY2(book.issue(QStringLiteral("654321"), contribution(0x33), 1000, nullptr, &error,
                            1000),
                 qPrintable(error));
        QVERIFY2(book.take(QStringLiteral("654321"), 1301, &got, &error), qPrintable(error));
        QCOMPARE(got, contribution(0x33));
    }

    void pairExpiryBoundaryIsStrictlyAfter()
    {
        PairCodeBook book(m_pairPath);
        QString error;
        QVERIFY2(book.issue(QStringLiteral("123456"), contribution(0x11), 1000, nullptr, &error),
                 qPrintable(error));
        // 恰好落在 expires_at 上仍算有效（桌面：`now > expires_at` 才过期）。
        QByteArray got;
        QVERIFY2(book.take(QStringLiteral("123456"), 1300, &got, &error), qPrintable(error));
        QCOMPARE(got, contribution(0x11));
    }

    // control：检查顺序是「已消费」先于「已过期」。反过来的话，一个被烧掉的码过了 TTL 会
    // 改口说 pair_expired，界面就会让用户去重新出码而不是告诉他这个码已经用过了。
    void pairControlConsumedOutranksExpired()
    {
        PairCodeBook book(m_pairPath);
        QString error;
        QVERIFY2(book.issue(QStringLiteral("123456"), contribution(0x11), 1000, nullptr, &error),
                 qPrintable(error));
        QByteArray got;
        QVERIFY2(book.take(QStringLiteral("123456"), 1100, &got, &error), qPrintable(error));
        error.clear();
        QVERIFY(!book.take(QStringLiteral("123456"), 5000, &got, &error));
        QCOMPARE(error, QStringLiteral("pair_consumed"));
    }

    void pairExpireSweepsOnlyLapsedRows()
    {
        PairCodeBook book(m_pairPath);
        QString error;
        QVERIFY2(book.issue(QStringLiteral("111111"), contribution(0x11), 1000, nullptr, &error, 100),
                 qPrintable(error)); // 1100 过期
        QVERIFY2(book.issue(QStringLiteral("222222"), contribution(0x22), 1000, nullptr, &error, 1000),
                 qPrintable(error)); // 2000 过期
        QCOMPARE(book.expire(1101, &error), 1);

        QByteArray got;
        // 正腿：没到期的那个还活着。
        QVERIFY2(book.take(QStringLiteral("222222"), 1101, &got, &error), qPrintable(error));
        QCOMPARE(got, contribution(0x22));
        error.clear();
        QVERIFY(!book.take(QStringLiteral("111111"), 1101, &got, &error));
        QCOMPARE(error, QStringLiteral("pair_invalid"));
    }

    void pairExpireKeepsCodeAtItsOwnExpiry()
    {
        PairCodeBook book(m_pairPath);
        QString error;
        QVERIFY2(book.issue(QStringLiteral("123456"), contribution(0x11), 1000, nullptr, &error, 100),
                 qPrintable(error));
        // 清扫与消费用同一个边界：now == expires_at 时既不该被扫掉，也不该被判过期。
        QCOMPARE(book.expire(1100, &error), 0);
        QByteArray got;
        QVERIFY2(book.take(QStringLiteral("123456"), 1100, &got, &error), qPrintable(error));
    }

    void pairExpireDoesNotCreateAFile()
    {
        PairCodeBook book(m_pairPath);
        QString error;
        QVERIFY(!QFile::exists(m_pairPath));
        QCOMPARE(book.expire(1000, &error), 0);
        QVERIFY(!QFile::exists(m_pairPath));
    }

    // control：读坏的表**不许**被 take / expire 顺手盖掉，恢复只能靠重新签发（或人工修）。
    // 每个坏样本都验「文件一字未动」，最后再用一份好样本证明检查器不是见谁都拒。
    void pairCorruptFileIsRefusedNotClobbered()
    {
        PairCodeBook book(m_pairPath);
        const QString b64 = QString::fromLatin1(contribution(0x11).toBase64());
        const QString shortB64 = QString::fromLatin1(contribution(0x11).left(31).toBase64());
        const struct
        {
            const char *name;
            QString payload;
            const char *expect;
        } cases[] = {
            {"garbage", QStringLiteral("这不是 JSON"), "corrupt"},
            {"empty", QString(), "corrupt"},
            {"no version", QStringLiteral(R"({"codes":[]})"), "bad_version"},
            {"future version", QStringLiteral(R"({"v":2,"codes":[]})"), "bad_version"},
            {"version as string", QStringLiteral(R"({"v":"1","codes":[]})"), "bad_version"},
            {"codes not array", QStringLiteral(R"({"v":1,"codes":{}})"), "corrupt"},
            {"row not object", QStringLiteral(R"({"v":1,"codes":[7]})"), "corrupt"},
            {"five digit code",
             QStringLiteral(R"({"v":1,"codes":[{"code":"12345","contribution":"%1",)"
                            R"("created_at":1000,"expires_at":1300,"consumed":false}]})")
                 .arg(b64),
             "corrupt"},
            {"non digit code",
             QStringLiteral(R"({"v":1,"codes":[{"code":"12345a","contribution":"%1",)"
                            R"("created_at":1000,"expires_at":1300,"consumed":false}]})")
                 .arg(b64),
             "corrupt"},
            {"short contribution",
             QStringLiteral(R"({"v":1,"codes":[{"code":"123456","contribution":"%1",)"
                            R"("created_at":1000,"expires_at":1300,"consumed":false}]})")
                 .arg(shortB64),
             "corrupt"},
            {"consumed as number",
             QStringLiteral(R"({"v":1,"codes":[{"code":"123456","contribution":"%1",)"
                            R"("created_at":1000,"expires_at":1300,"consumed":0}]})")
                 .arg(b64),
             "corrupt"},
            {"duplicate code",
             QStringLiteral(R"({"v":1,"codes":[)"
                            R"({"code":"123456","contribution":"%1","created_at":1000,)"
                            R"("expires_at":1300,"consumed":false},)"
                            R"({"code":"123456","contribution":"%1","created_at":1000,)"
                            R"("expires_at":1300,"consumed":false}]})")
                 .arg(b64),
             "corrupt"},
        };
        for (const auto &c : cases) {
            QVERIFY2(writePairRaw(c.payload), c.name);
            const QByteArray broken = readFileBytes(m_pairPath);
            QString error;
            QByteArray got;
            QVERIFY2(!book.take(QStringLiteral("123456"), 1000, &got, &error), c.name);
            QCOMPARE(error, QString::fromLatin1(c.expect));
            QVERIFY(got.isEmpty());
            error.clear();
            QCOMPARE(book.expire(5000, &error), -1);
            QCOMPARE(error, QString::fromLatin1(c.expect));
            QCOMPARE(readFileBytes(m_pairPath), broken);
        }

        // 正腿：形状正确的那一份是能读、能消费的。
        QVERIFY(writePairRaw(
            QStringLiteral(R"({"v":1,"codes":[{"code":"123456","contribution":"%1",)"
                           R"("created_at":1000,"expires_at":1300,"consumed":false}]})")
                .arg(b64)));
        QString error;
        QByteArray got;
        QVERIFY2(book.take(QStringLiteral("123456"), 1000, &got, &error), qPrintable(error));
        QCOMPARE(got, contribution(0x11));
    }

    void pairIssueRefusesDuplicateCode()
    {
        PairCodeBook book(m_pairPath);
        QString error;
        QVERIFY2(book.issue(QStringLiteral("123456"), contribution(0x11), 1000, nullptr, &error),
                 qPrintable(error));
        // 覆盖会悄悄作废另一端手里的活码，所以拒绝而不是替换（桌面里是主键冲突，行为一致）。
        QVERIFY(!book.issue(QStringLiteral("123456"), contribution(0x22), 1000, nullptr, &error));
        QCOMPARE(error, QStringLiteral("code_exists"));
        QByteArray got;
        QVERIFY2(book.take(QStringLiteral("123456"), 1000, &got, &error), qPrintable(error));
        QCOMPARE(got, contribution(0x11)); // 原来那份贡献值没被换掉

        // 过期但没来得及清扫的行同样占着这个码（与桌面主键一致）。
        error.clear();
        QVERIFY2(book.issue(QStringLiteral("111111"), contribution(0x33), 1000, nullptr, &error, 100),
                 qPrintable(error));
        QVERIFY(!book.issue(QStringLiteral("111111"), contribution(0x44), 5000, nullptr, &error));
        QCOMPARE(error, QStringLiteral("code_exists"));
    }

    void pairBadInputIsRejectedWithoutWriting()
    {
        PairCodeBook book(m_pairPath);
        QString error;
        QVERIFY(!book.issue(QStringLiteral("12345"), contribution(0x11), 1000, nullptr, &error));
        QCOMPARE(error, QStringLiteral("bad_code"));
        error.clear();
        QVERIFY(!book.issue(QStringLiteral("12345a"), contribution(0x11), 1000, nullptr, &error));
        QCOMPARE(error, QStringLiteral("bad_code"));
        error.clear();
        QVERIFY(!book.issue(QStringLiteral("123456"), contribution(0x11).left(31), 1000, nullptr,
                            &error));
        QCOMPARE(error, QStringLiteral("bad_contribution"));
        error.clear();
        QVERIFY(!book.issue(QStringLiteral("123456"), contribution(0x11), 1000, nullptr, &error, 0));
        QCOMPARE(error, QStringLiteral("bad_ttl"));
        QVERIFY(!QFile::exists(m_pairPath)); // 拒绝得干净：文件都没建
    }

    // control：生成器真的给出 6 位十进制并且会变。全零/常量在格式断言下也「合法」，
    // 所以必须另有一条「不止一个值」的腿。
    void pairGeneratedCodesAreSixDigits()
    {
        QSet<QString> seen;
        for (int i = 0; i < 200; ++i) {
            const QString code = PairCodeBook::generateCode();
            QCOMPARE(code.size(), PairCodeBook::kCodeDigits);
            for (const QChar ch : code) {
                QVERIFY(ch >= QLatin1Char('0') && ch <= QLatin1Char('9'));
            }
            seen.insert(code);
        }
        QVERIFY2(seen.size() > 1, "200 次生成只得到同一个码");

        const QByteArray a = PairCodeBook::generateContribution();
        const QByteArray b = PairCodeBook::generateContribution();
        QCOMPARE(a.size(), PairCodeBook::kContributionBytes);
        QCOMPARE(b.size(), PairCodeBook::kContributionBytes);
        QVERIFY(a != b);
    }

private:
    static QByteArray contribution(quint8 seed)
    {
        QByteArray bytes(PairCodeBook::kContributionBytes, Qt::Uninitialized);
        for (int i = 0; i < bytes.size(); ++i) {
            bytes[i] = static_cast<char>(seed + i);
        }
        return bytes;
    }

    bool writePairRaw(const QString &text) const
    {
        QFile file(m_pairPath);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            return false;
        }
        return file.write(text.toUtf8()) == text.toUtf8().size();
    }

    QJsonObject readPairDoc() const
    {
        QFile file(m_pairPath);
        if (!file.open(QIODevice::ReadOnly)) {
            return {};
        }
        return QJsonDocument::fromJson(file.readAll()).object();
    }

    static bool rowMentionsSecret(const QJsonObject &row)
    {
        for (auto it = row.constBegin(); it != row.constEnd(); ++it) {
            if (it.key().contains(QStringLiteral("secret"), Qt::CaseInsensitive)) {
                return true;
            }
        }
        return false;
    }

    static int countOccurrences(const QByteArray &haystack, const QByteArray &needle)
    {
        int count = 0;
        int from = haystack.indexOf(needle);
        while (from != -1) {
            ++count;
            from = haystack.indexOf(needle, from + 1);
        }
        return count;
    }

    static QByteArray readFileBytes(const QString &path)
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            return {};
        }
        return file.readAll();
    }
};

QTEST_GUILESS_MAIN(TestLanSyncStore)

#include "tst_lansync_store.moc"
