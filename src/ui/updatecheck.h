#pragma once

#include <QObject>
#include <QString>
#include <QUrl>

class QNetworkAccessManager;
class QNetworkReply;

// Asks whether a newer MeshLab has been released, and says so in the status bar.
//
// It never downloads and never installs: an auto-updater is a different commitment
// (code signing on three platforms, privilege elevation, rollback), and this is a
// notification. The release page opens in the browser and the user takes it from there.
//
// The request also serves as MeshLab's install census, which is why it carries the
// version and platform and why it is capped at one a day -- see
// docs/design/proposals/usage_statistics.md, tier 0. The payload is frozen at what the
// check functionally needs; anything else belongs in the opt-in channel, because adding
// a field here is not a schema change, it is a change of legal basis.
//
// Two endpoints. The primary is ours and counts; the fallback is the release asset on
// GitHub, which cannot count but cannot go down with us either, so the user-facing
// promise never depends on our uptime. Both answer with the same two fields -- the
// fallback *is* a GitHub release object -- so one parser serves both.

// The newest published release, as both endpoints describe it.
struct UpdateRelease
{
    QString version;  // the release tag, "2026.12"
    QString pageUrl;  // where to read about it
    bool isValid() const { return !version.isEmpty(); }
};

// Ordering over MeshLab's YYYY.MM[.N] version strings: component-wise and numeric, so
// 2026.9 < 2026.10 (which a string compare gets backwards) and 2026.11 < 2026.11.1. A
// missing component counts as zero, so 2026.11 == 2026.11.0. Non-numeric text in a
// component counts as zero as well, which keeps the function total; rejecting a version
// that makes no sense is parseRelease()'s job, not the comparison's.
//
// Note what this does with a non-release build, whose version is the day it was
// configured (2026.12.02): it compares *newer* than the release it was built from, so a
// developer is never told to upgrade to the code they are running. The automatic check
// is off in those builds anyway; this keeps the explicit one sensible.
int compareVersions(const QString &a, const QString &b);

// Reads the two fields our manifest and GitHub's release object have in common. Returns
// an invalid release for anything that is not an object carrying a plausible tag, which
// is what stops a captive-portal login page or an error body being read as a release.
UpdateRelease parseRelease(const QByteArray &json);

class UpdateCheck : public QObject
{
    Q_OBJECT
public:
    explicit UpdateCheck(QString currentVersion, QObject *parent = nullptr);

    // Silent, and at most one request a day. Everything fails quietly: an update check
    // that interrupts you because you are on a train is a bug. The caller decides
    // whether the user wants automatic checks at all -- keeping Preferences out of here
    // is what lets the test link Qt alone.
    void checkInBackground();

    // Help > Check for Updates. Always sends, always reports -- including failures, and
    // including "you are up to date", which is the answer the user asked for.
    void checkNow();

    // Remember that this version was offered and declined, so the background check stops
    // mentioning it. The explicit check ignores it.
    static void skipVersion(const QString &version);
    static bool isSkipped(const QString &version);

signals:
    // `explicitCheck` says which of the two calls above asked, so the window can answer
    // in kind: a line in the status bar for a check nobody asked for, a dialog for one
    // somebody did.
    void updateFound(const UpdateRelease &release, bool explicitCheck);
    // Explicit checks only. Carries what was found, so the message can name the release
    // even when it is not newer.
    void upToDate(const UpdateRelease &release);
    void failed(const QString &message);

private:
    void send(const QUrl &url, bool explicitCheck, bool mayFallBack);
    void receive(QNetworkReply *reply, bool explicitCheck, bool mayFallBack);

    QString m_currentVersion;
    QNetworkAccessManager *m_network = nullptr;
    bool m_inFlight = false;
};
