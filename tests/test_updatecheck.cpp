// The update check's two decisions that are worth pinning: which of two version strings
// is newer, and whether an answer off the network describes a release at all.
//
// Only these are testable here. The request itself is not: it needs the network, a
// working TLS backend and an endpoint, and a Qt test has none of the three. That path is
// exercised by running the application -- see docs/design/release_process.md.

#include "updatecheck.h"

#include <QTest>

class TestUpdateCheck : public QObject
{
    Q_OBJECT

private slots:
    void comparesVersions_data();
    void comparesVersions();

    void parsesGitHubReleaseObject();
    void parsesMinimalManifest();
    void derivesPageUrlWhenAbsent();
    void refusesAPageUrlOffTheRepository();

    void rejectsNonReleases_data();
    void rejectsNonReleases();

    // The skipped version is kept in QSettings; tests/isolatedsettings.cpp, linked into
    // every test binary, already points that at a throwaway store.
    void remembersASkippedVersion();
};

void TestUpdateCheck::comparesVersions_data()
{
    QTest::addColumn<QString>("left");
    QTest::addColumn<QString>("right");
    QTest::addColumn<int>("expected");

    QTest::newRow("equal") << "2026.11" << "2026.11" << 0;
    QTest::newRow("later month") << "2026.12" << "2026.11" << 1;
    QTest::newRow("earlier month") << "2026.11" << "2026.12" << -1;
    QTest::newRow("later year") << "2027.01" << "2026.12" << 1;
    // The one a string comparison gets backwards, and the reason this is not a string
    // comparison: "2026.9" sorts after "2026.10" alphabetically.
    QTest::newRow("two-digit month is later") << "2026.10" << "2026.9" << 1;
    QTest::newRow("leading zero is the same number") << "2026.09" << "2026.9" << 0;
    QTest::newRow("hotfix is newer") << "2026.11.1" << "2026.11" << 1;
    QTest::newRow("missing component is zero") << "2026.11.0" << "2026.11" << 0;
    QTest::newRow("hotfix ordering") << "2026.11.2" << "2026.11.10" << -1;
    // A build that is not a release is named by the day it was configured, so it reads as
    // newer than the release it came from. That is the safe direction: a developer is
    // never told to "upgrade" to the code already running.
    QTest::newRow("date build beats its release") << "2026.12.02" << "2026.12" << 1;
    // Total on nonsense rather than undefined: unparseable components count as zero.
    QTest::newRow("junk counts as zero") << "fortran" << "0.0" << 0;
}

void TestUpdateCheck::comparesVersions()
{
    QFETCH(QString, left);
    QFETCH(QString, right);
    QFETCH(int, expected);

    QCOMPARE(compareVersions(left, right), expected);
    // Antisymmetry, so neither argument order can drift on its own.
    QCOMPARE(compareVersions(right, left), -expected);
}

void TestUpdateCheck::parsesGitHubReleaseObject()
{
    // Trimmed to the fields we read, but shaped exactly as the API and the release asset
    // give it -- the point of reading only these two is that one parser serves both.
    const QByteArray body = R"({
        "tag_name": "2026.12",
        "name": "MeshLab 2026.12",
        "draft": false,
        "html_url": "https://github.com/cnr-isti-vclab/meshlab2/releases/tag/2026.12"
    })";

    const UpdateRelease release = parseRelease(body);
    QVERIFY(release.isValid());
    QCOMPARE(release.version, QStringLiteral("2026.12"));
    QCOMPARE(release.pageUrl,
             QStringLiteral("https://github.com/cnr-isti-vclab/meshlab2/releases/tag/2026.12"));
}

void TestUpdateCheck::parsesMinimalManifest()
{
    const UpdateRelease release = parseRelease(R"({"tag_name":"2026.12.1"})");
    QVERIFY(release.isValid());
    QCOMPARE(release.version, QStringLiteral("2026.12.1"));
}

void TestUpdateCheck::derivesPageUrlWhenAbsent()
{
    const UpdateRelease release = parseRelease(R"({"tag_name":"2026.12.1"})");
    QCOMPARE(release.pageUrl,
             QStringLiteral("https://github.com/cnr-isti-vclab/meshlab2/releases/tag/2026.12.1"));
}

void TestUpdateCheck::refusesAPageUrlOffTheRepository()
{
    // The answer is untrusted and this address is handed to the user's browser, so an
    // endpoint that has been tampered with must not be able to choose where that goes.
    const QByteArray body = R"({
        "tag_name": "2026.12",
        "html_url": "https://meshlab-downloads.example.com/get"
    })";

    const UpdateRelease release = parseRelease(body);
    QVERIFY(release.isValid());
    QCOMPARE(release.pageUrl,
             QStringLiteral("https://github.com/cnr-isti-vclab/meshlab2/releases/tag/2026.12"));
}

void TestUpdateCheck::rejectsNonReleases_data()
{
    QTest::addColumn<QByteArray>("body");

    QTest::newRow("empty") << QByteArray();
    QTest::newRow("not json") << QByteArray("hello");
    // What a captive portal or a misconfigured proxy answers with.
    QTest::newRow("a login page") << QByteArray("<!doctype html><html><body>Sign in</body></html>");
    QTest::newRow("an array") << QByteArray(R"([{"tag_name":"2026.12"}])");
    QTest::newRow("no tag") << QByteArray(R"({"html_url":"https://example.com"})");
    QTest::newRow("empty tag") << QByteArray(R"({"tag_name":""})");
    QTest::newRow("tag is not a version") << QByteArray(R"({"tag_name":"nightly"})");
    QTest::newRow("v prefix is not our grammar") << QByteArray(R"({"tag_name":"v2026.12"})");
    QTest::newRow("tag is a number") << QByteArray(R"({"tag_name":2026})");
    QTest::newRow("github error body")
        << QByteArray(R"({"message":"Not Found","status":"404"})");
}

void TestUpdateCheck::rejectsNonReleases()
{
    QFETCH(QByteArray, body);
    QVERIFY(!parseRelease(body).isValid());
}

void TestUpdateCheck::remembersASkippedVersion()
{
    QVERIFY(!UpdateCheck::isSkipped(QStringLiteral("2026.12")));
    UpdateCheck::skipVersion(QStringLiteral("2026.12"));
    QVERIFY(UpdateCheck::isSkipped(QStringLiteral("2026.12")));
    // Skipping one version says nothing about the next.
    QVERIFY(!UpdateCheck::isSkipped(QStringLiteral("2027.01")));
    UpdateCheck::skipVersion(QString());
    QVERIFY(!UpdateCheck::isSkipped(QStringLiteral("2026.12")));
}

QTEST_MAIN(TestUpdateCheck)
#include "test_updatecheck.moc"
