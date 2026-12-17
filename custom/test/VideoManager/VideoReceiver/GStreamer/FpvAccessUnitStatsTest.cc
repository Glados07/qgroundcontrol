#include "FpvAccessUnitStats.h"

#include <QtTest/QTest>

namespace {
using Codec = FpvAccessUnitStats::Codec;

bool configure(FpvAccessUnitStats &stats, Codec codec, const QByteArray &record, bool annexB = false)
{
    return stats.setCaps(codec, annexB, reinterpret_cast<const std::uint8_t *>(record.constData()), record.size());
}

bool add(FpvAccessUnitStats &stats, const QByteArray &hex)
{
    const auto au = QByteArray::fromHex(hex);
    return stats.addAccessUnit(reinterpret_cast<const std::uint8_t *>(au.constData()), au.size());
}

const QByteArray avcC = QByteArray::fromHex("0164001fff e1 0004 6764001f 01 0002 68e0");
const QByteArray hvcC = QByteArray::fromHex("01016000000090000000000078f000fcfdf8f800000f03"
                                          "a0 0001 0003 400180 a1 0001 0003 420180 a2 0001 0003 440180");
}

class FpvAccessUnitStatsTest : public QObject
{
    Q_OBJECT
private slots:
    void avcLengthPrefixes()
    {
        for (int width : {1, 2, 4}) {
            FpvAccessUnitStats stats;
            QByteArray config = avcC;
            config[4] = static_cast<char>(0xfc + width - 1);
            config += QByteArray::fromHex("fdf8f801 0002 6d80");
            QVERIFY(configure(stats, Codec::H264, config));
            QCOMPARE(int(stats.lengthSize), width);
            QVERIFY(stats.configSps == 1 && stats.configPps == 1 && !stats.configVps);
            const auto prefix = QByteArray((width - 1) * 2, '0') + "02";
            QVERIFY(add(stats, prefix + "65aa" + prefix + "65bb"));
            QVERIFY(add(stats, prefix + "41aa"));
            QVERIFY(stats.units == 2 && stats.keyframes == 1 && !stats.sps && !stats.pps);
        }
    }

    void hevcParameterSetsAndReconfiguration()
    {
        FpvAccessUnitStats stats;
        QVERIFY(configure(stats, Codec::H265, hvcC));
        QVERIFY(stats.lengthSize == 4 && stats.configVps == 1 && stats.configSps == 1 && stats.configPps == 1);
        QVERIFY(add(stats, "00000003 260180 00000003 260181"));
        QVERIFY(add(stats, "00000003 2a0180")); // CRA
        QVERIFY(add(stats, "00000003 2c0180")); // Reserved type 22
        QVERIFY(stats.units == 3 && stats.keyframes == 2);
        QVERIFY(stats.setCaps(Codec::H265, true));
        QVERIFY(!stats.configVps && !stats.configSps && !stats.configPps && !stats.lengthSize);
        QVERIFY(add(stats, "00000001 400180 000001 420180 000001 440180 00000001 200188 00"));
        QVERIFY(stats.units == 4 && stats.keyframes == 3);
        QVERIFY(stats.vps == 1 && stats.sps == 1 && stats.pps == 1);
    }

    void annexB()
    {
        FpvAccessUnitStats stats;
        QVERIFY(configure(stats, Codec::H264, QByteArray::fromHex("000001 67aa 000001 68aa"), true));
        QVERIFY(stats.configSps == 1 && stats.configPps == 1);
        QVERIFY(add(stats, "0000000001 67800000030165aa 000001 68ab 000001 41aa"));
        QVERIFY(!stats.keyframes && stats.sps == 1 && stats.pps == 1);
        QVERIFY(add(stats, "000001 6580 00000001 65aa"));
        QVERIFY(stats.keyframes == 1);
        QVERIFY(!add(stats, "000001 6580 000001"));     // Empty trailing NAL
        QVERIFY(!add(stats, "000001 000001 67aa"));     // Empty leading NAL
        QVERIFY(!add(stats, "67800000016580"));         // Missing initial start code
        QVERIFY(!add(stats, "000001 67"));               // Header with no parameter payload
        QVERIFY(!add(stats, "000001 e5aa"));             // Forbidden bit
        QVERIFY(!add(stats, "000000"));
        QVERIFY(stats.malformed == 6 && stats.units == 2 && stats.keyframes == 1 && stats.sps == 1);
    }

    void malformedRecords()
    {
        FpvAccessUnitStats stats;
        QVERIFY(!stats.setCaps(Codec::H265, false, nullptr, 44));
        for (Codec codec : {Codec::H264, Codec::H265}) {
            const auto &record = codec == Codec::H264 ? avcC : hvcC;
            QVERIFY(configure(stats, codec, record));
            for (int i = 0; i < record.size(); ++i) {
                QVERIFY(!configure(stats, codec, record.left(i)));
                QVERIFY(!stats.lengthSize && !stats.configVps && !stats.configSps && !stats.configPps);
            }
            QByteArray invalid = record;
            invalid[codec == Codec::H264 ? 4 : 21] = 2;
            QVERIFY(!configure(stats, codec, invalid));
            invalid = record;
            invalid[codec == Codec::H264 ? 8 : 28] = 0x42; // NAL type disagrees with array
            QVERIFY(!configure(stats, codec, invalid));
        }
        QVERIFY(!add(stats, "00000003 260180"));
        QVERIFY(!stats.malformed && !stats.units);
    }

    void malformedLengths()
    {
        FpvAccessUnitStats stats;
        QVERIFY(configure(stats, Codec::H265, hvcC));
        QVERIFY(!add(stats, "00000003 260180 00000003 420180 0000"));
        QVERIFY(!add(stats, "ffffffff 260180"));
        QVERIFY(!add(stats, "00000000"));
        QVERIFY(!add(stats, "00000001 26"));
        QVERIFY(!add(stats, "00000003 260080"));
        QVERIFY(!stats.addAccessUnit(nullptr, 0));
        QVERIFY(stats.malformed == 6 && !stats.keyframes && !stats.sps && !stats.units);
    }
};

QTEST_APPLESS_MAIN(FpvAccessUnitStatsTest)
#include "FpvAccessUnitStatsTest.moc"
