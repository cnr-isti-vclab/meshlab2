#include "updatecheck.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSettings>
#include <QSysInfo>
#include <QUrlQuery>

#include <algorithm>
#include <chrono>

namespace {

// Ours, and the only one that can count. On the project's own website rather than a
// vendor's, because the address is the one part of this a shipped binary cannot be talked
// out of: whatever serves www.meshlab.net can be swapped with a DNS change, for as long as
// MeshLab runs.
const char kPrimaryUrl[] = "https://www.meshlab.net/update/v1/latest.json";

// GitHub's own copy, published as a release asset by release.yml. Deliberately not the
// API: that is capped at 60 requests an hour per IP, shared with every other
// unauthenticated caller behind the same address, which a university NAT can exhaust
// before lunch. A release asset carries no such cap, and `latest` resolves itself, so
// there is no manifest to keep in step with anything.
const char kFallbackUrl[] =
    "https://github.com/cnr-isti-vclab/meshlab2/releases/latest/download/update.json";

// Where a release is read about, built from the tag rather than taken from the answer.
const char kReleasePagePrefix[] = "https://github.com/cnr-isti-vclab/meshlab2/releases/";

const char kLastCheckKey[] = "updateCheck/lastCheck";
const char kSkippedKey[] = "updateCheck/skippedVersion";

constexpr qint64 kCheckIntervalSeconds = 24 * 60 * 60;

// Decided at compile time, not from QSysInfo::productType(), which on Linux names the
// distribution ("ubuntu", "arch", "fedora"). That would be a fingerprinting bit nobody
// asked a question about; the three families are what our downloads are cut by, which is
// the only question this field exists to answer.
QString platformName()
{
#if defined(Q_OS_MACOS)
    return QStringLiteral("macos");
#elif defined(Q_OS_WIN)
    return QStringLiteral("windows");
#elif defined(Q_OS_LINUX)
    return QStringLiteral("linux");
#else
    return QStringLiteral("other");
#endif
}

// The architecture the binary was *built* for, not the one the machine reports: the
// interesting question is which build is in use (how many Macs still run the x86_64 one
// under Rosetta), and it is also what decides which download to offer.
QString architectureName()
{
    const QString arch = QSysInfo::buildCpuArchitecture();
    if (arch == QLatin1String("arm64") || arch == QLatin1String("x86_64"))
        return arch;
    return QStringLiteral("other");
}

QUrl primaryUrl(const QString &currentVersion)
{
    QUrl url{ QLatin1String(kPrimaryUrl) };
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("v"), currentVersion);
    query.addQueryItem(QStringLiteral("os"), platformName());
    query.addQueryItem(QStringLiteral("arch"), architectureName());
    url.setQuery(query);
    return url;
}

} // namespace

int compareVersions(const QString &a, const QString &b)
{
    const QStringList left = a.split(QLatin1Char('.'));
    const QStringList right = b.split(QLatin1Char('.'));
    const qsizetype count = std::max(left.size(), right.size());
    for (qsizetype i = 0; i < count; ++i) {
        const int l = i < left.size() ? left.at(i).toInt() : 0;
        const int r = i < right.size() ? right.at(i).toInt() : 0;
        if (l != r)
            return l < r ? -1 : 1;
    }
    return 0;
}

UpdateRelease parseRelease(const QByteArray &json)
{
    QJsonParseError error{};
    const QJsonDocument document = QJsonDocument::fromJson(json, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
        return {};

    const QJsonObject object = document.object();
    const QString tag = object.value(QStringLiteral("tag_name")).toString().trimmed();

    // A plausible tag is one release.yml would have accepted. Anything else -- an error
    // body, a captive portal's login page, a format we do not know yet -- is not a
    // release, and saying nothing beats offering a bad upgrade.
    static const QRegularExpression tagPattern(
        QStringLiteral("\\A[0-9]{4}\\.[0-9]{1,2}(\\.[0-9]+)*\\z"));
    if (!tagPattern.match(tag).hasMatch())
        return {};

    UpdateRelease release;
    release.version = tag;

    // The answer is untrusted data and this URL ends up in the user's browser, so an
    // endpoint that has been tampered with must not be able to hand us somewhere else to
    // open. Take html_url only when it is on the repository's own releases, and
    // otherwise build the page address from the tag.
    const QString advertised = object.value(QStringLiteral("html_url")).toString();
    release.pageUrl = advertised.startsWith(QLatin1String(kReleasePagePrefix))
        ? advertised
        : QString::fromLatin1(kReleasePagePrefix) + QStringLiteral("tag/") + tag;
    return release;
}

UpdateCheck::UpdateCheck(QString currentVersion, QObject *parent)
    : QObject(parent)
    , m_currentVersion(std::move(currentVersion))
{
}

void UpdateCheck::checkInBackground()
{
    if (m_inFlight)
        return;
    // A way out for anyone packaging MeshLab, running it on a build farm, or who simply
    // does not want it, that does not depend on a settings file being writable.
    if (qEnvironmentVariableIsSet("MESHLAB2_NO_UPDATE_CHECK"))
        return;

    QSettings settings;
    const QDateTime last = settings.value(QLatin1String(kLastCheckKey)).toDateTime();
    const QDateTime now = QDateTime::currentDateTimeUtc();
    if (last.isValid()) {
        const qint64 since = last.secsTo(now);
        // A clock that moved backwards leaves this negative; treat that as due rather
        // than locking the check out until the clock catches up again.
        if (since >= 0 && since < kCheckIntervalSeconds)
            return;
    }

    // Stamped when the request is *sent*, not when it succeeds, so a machine that is
    // offline all week asks once a day rather than once a launch. That cap is also what
    // makes the resulting count mean "installs in use" rather than "launches".
    settings.setValue(QLatin1String(kLastCheckKey), now);
    send(primaryUrl(m_currentVersion), false, true);
}

void UpdateCheck::checkNow()
{
    if (m_inFlight)
        return;
    QSettings().setValue(QLatin1String(kLastCheckKey), QDateTime::currentDateTimeUtc());
    send(primaryUrl(m_currentVersion), true, true);
}

void UpdateCheck::skipVersion(const QString &version)
{
    QSettings().setValue(QLatin1String(kSkippedKey), version);
}

bool UpdateCheck::isSkipped(const QString &version)
{
    return QSettings().value(QLatin1String(kSkippedKey)).toString() == version;
}

void UpdateCheck::send(const QUrl &url, bool explicitCheck, bool mayFallBack)
{
    if (!m_network)
        m_network = new QNetworkAccessManager(this);

    QNetworkRequest request(url);
    // Constant: the point of this request is to be one of many identical ones. Qt's
    // default header carries its own version, which is a fingerprinting bit for free.
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("MeshLab"));
    // No cookies in either direction. A Set-Cookie we honoured would be precisely the
    // per-install identifier the design refuses to have.
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    // Always ask. A cached answer would make the census undercount, and the body is a
    // couple of hundred bytes. For the same reason the endpoint must not be put behind a
    // CDN, and must not hand out a per-client ETag, which would be a supercookie.
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
    // The GitHub asset address redirects to the object store. The default policy follows
    // https -> https and refuses a downgrade, which is what we want; set it explicitly
    // so a future change of Qt's default cannot quietly break the fallback.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setAttribute(QNetworkRequest::AutoDeleteReplyOnFinishAttribute, true);
    request.setTransferTimeout(std::chrono::seconds(10));

    m_inFlight = true;
    QNetworkReply *reply = m_network->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, explicitCheck, mayFallBack] {
        receive(reply, explicitCheck, mayFallBack);
    });
}

void UpdateCheck::receive(QNetworkReply *reply, bool explicitCheck, bool mayFallBack)
{
    const bool transferred = reply->error() == QNetworkReply::NoError;
    const UpdateRelease release = transferred ? parseRelease(reply->readAll()) : UpdateRelease{};

    if (!release.isValid()) {
        // Our endpoint being down, unreachable, or answering with nonsense must not cost
        // the user the answer: GitHub has it too.
        if (mayFallBack) {
            send(QUrl{ QLatin1String(kFallbackUrl) }, explicitCheck, false);
            return;
        }
        m_inFlight = false;
        if (explicitCheck) {
            emit failed(transferred
                            ? tr("The update service did not answer with a release.")
                            : reply->errorString());
        }
        return;
    }

    m_inFlight = false;
    if (compareVersions(release.version, m_currentVersion) <= 0) {
        if (explicitCheck)
            emit upToDate(release);
        return;
    }
    // Declining a version silences the automatic check about it, never the explicit one:
    // asking in as many words deserves the real answer.
    if (!explicitCheck && isSkipped(release.version))
        return;
    emit updateFound(release, explicitCheck);
}
