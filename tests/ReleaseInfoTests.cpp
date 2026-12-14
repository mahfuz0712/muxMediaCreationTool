#include "ReleaseInfo.h"
#include <QtTest>

namespace {
QByteArray release(const QString &assets) { return QByteArray("{\"tag_name\":\"v1\",\"assets\":[") + assets.toUtf8() + "]}"; }
QString asset(const QString &name, const QString &url, int size = 1200000000) {
    return QStringLiteral("{\"name\":\"%1\",\"browser_download_url\":\"%2\",\"size\":%3}").arg(name, url).arg(size);
}
const QString hex = QString(64, 'a');
}

class ReleaseInfoTests final : public QObject {
    Q_OBJECT
private slots:
    void picksIsoAndChecksum() {
        ReleaseAssets a; QString err;
        const auto json = release(asset("muxos-0.1.0-amd64.iso", "https://example.org/x.iso") + "," +
                                  asset("muxos-0.1.0-amd64.iso.sha256", "https://example.org/x.sha256", 100) + "," +
                                  asset("notes.txt", "https://example.org/n"));
        QVERIFY2(parseLatestRelease(json, &a, &err), qPrintable(err));
        QCOMPARE(a.isoName, QString("muxos-0.1.0-amd64.iso"));
        QCOMPARE(a.isoUrl.toString(), QString("https://example.org/x.iso"));
        QCOMPARE(a.checksumUrl.toString(), QString("https://example.org/x.sha256"));
    }
    void refusesReleaseWithoutChecksum() {
        QString err;
        QVERIFY(!parseLatestRelease(release(asset("muxos-0.1.0-amd64.iso", "https://example.org/x.iso")), nullptr, &err));
        QVERIFY(err.contains("sha256"));
    }
    void refusesReleaseWithoutIso() {
        QString err;
        QVERIFY(!parseLatestRelease(release(asset("other.zip", "https://example.org/o.zip")), nullptr, &err));
    }
    void refusesNonHttpsLinks() {
        QString err;
        const auto json = release(asset("muxos-1-amd64.iso", "http://example.org/x.iso") + "," + asset("muxos-1-amd64.iso.sha256", "https://example.org/s"));
        QVERIFY(!parseLatestRelease(json, nullptr, &err));
        QVERIFY(err.contains("HTTPS"));
    }
    void refusesChecksumOfAnotherFile() {
        QString err;
        const auto json = release(asset("muxos-1-amd64.iso", "https://e.org/x") + "," + asset("muxos-2-amd64.iso.sha256", "https://e.org/s"));
        QVERIFY(!parseLatestRelease(json, nullptr, &err));
    }
    void refusesGarbage() {
        QString err;
        QVERIFY(!parseLatestRelease("not json", nullptr, &err));
        QVERIFY(!parseLatestRelease("[]", nullptr, &err));
    }
    void parsesChecksumFileForms() {
        QCOMPARE(parseSha256File(hex.toUtf8(), "x.iso"), hex);
        QCOMPARE(parseSha256File((hex.toUpper() + "  x.iso\n").toUtf8(), "x.iso"), hex);
        QCOMPARE(parseSha256File((hex + " *x.iso").toUtf8(), "x.iso"), hex);
        const QString other(64, 'b');
        QCOMPARE(parseSha256File((other + "  y.iso\n" + hex + "  x.iso\n").toUtf8(), "x.iso"), hex);
        QCOMPARE(parseSha256File((other + "  y.iso\n").toUtf8(), "x.iso"), QString()); // only another file listed
    }
    void rejectsMalformedChecksumFiles() {
        QCOMPARE(parseSha256File("", "x.iso"), QString());
        QCOMPARE(parseSha256File("zz  x.iso", "x.iso"), QString());
        QCOMPARE(parseSha256File(QString(63, 'a').toUtf8(), "x.iso"), QString());
        QCOMPARE(parseSha256File(QString(65, 'a').toUtf8(), "x.iso"), QString());
    }
};
QTEST_GUILESS_MAIN(ReleaseInfoTests)
#include "ReleaseInfoTests.moc"
