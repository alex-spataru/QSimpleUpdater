/*
 * Copyright (c) 2014-2026 Alex Spataru <alex_spataru@outlook.com>
 *
 * SPDX-License-Identifier: MIT
 */

#include <QApplication>
#include <QDir>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTest>

#include "Downloader.h"
#include "FtpReply.h"
#include "QsuAssert.h"
#include "Transport.h"

/**
 * @brief Covers the parts of the library a host cannot reach through QSimpleUpdater: the rules
 *        that decide which channel is trusted, the parsers of the FTP client, the matching of
 *        mounted shares and the text the download dialog shows. It is built from the library's
 *        sources, so it works whether the library is static or shared.
 */
class tst_Transport : public QObject {
  Q_OBJECT

private slots:
  void channels_data();
  void channels();
  void downloadRules_data();
  void downloadRules();
  void locations_data();
  void locations();
  void checksums_data();
  void checksums();
  void mounts_data();
  void mounts();
  void sharesThatCannotResolve_data();
  void sharesThatCannotResolve();
  void otherUrlsPassThroughShareResolution();
  void unsupportedSchemeFailsFromTheEventLoop();
  void ftpReplyCodes_data();
  void ftpReplyCodes();
  void ftpPassivePorts_data();
  void ftpPassivePorts();
  void ftpRefusesCommandInjection_data();
  void ftpRefusesCommandInjection();
  void sizes_data();
  void sizes();
  void remainingTimes_data();
  void remainingTimes();
  void suggestedFileNames_data();
  void suggestedFileNames();
  void failedAssertionRunsItsRecovery();
};

//--------------------------------------------------------------------------------------------------
// Channels and trust
//--------------------------------------------------------------------------------------------------

/**
 * @brief Each channel with what it is allowed to claim.
 */
void tst_Transport::channels_data()
{
  QTest::addColumn<QString>("url");
  QTest::addColumn<bool>("supported");
  QTest::addColumn<bool>("local");
  QTest::addColumn<bool>("secure");
  QTest::addColumn<bool>("browsable");

  QTest::newRow("https") << "https://example.com/a" << true << false << true << true;
  QTest::newRow("http") << "http://example.com/a" << true << false << false << true;
  QTest::newRow("ftp") << "ftp://example.com/a" << true << false << false << false;
  QTest::newRow("file") << "file:///srv/updates/a" << true << true << true << false;
  QTest::newRow("smb") << "smb://server/share/a" << true << true << true << false;
  QTest::newRow("upper case") << "HTTPS://EXAMPLE.COM/a" << true << false << true << true;
  QTest::newRow("gopher") << "gopher://example.com/a" << false << false << false << false;
  QTest::newRow("javascript") << "javascript:alert(1)" << false << false << false << false;
  QTest::newRow("custom") << "myapp://launch" << false << false << false << false;
  QTest::newRow("no host") << "https:///a" << true << false << true << false;
  QTest::newRow("relative") << "updates.json" << false << false << false << false;
  QTest::newRow("empty") << "" << false << false << false << false;
}

/**
 * @brief Checks the four predicates for one URL.
 */
void tst_Transport::channels()
{
  QFETCH(QString, url);
  QFETCH(bool, supported);
  QFETCH(bool, local);
  QFETCH(bool, secure);
  QFETCH(bool, browsable);

  const QUrl parsed(url);
  QCOMPARE(Transport::isSupported(parsed), supported);
  QCOMPARE(Transport::isLocal(parsed), local);
  QCOMPARE(Transport::isSecure(parsed), secure);
  QCOMPARE(Transport::isBrowsable(parsed), browsable);
}

/**
 * @brief The whole trust table: where the definitions came from, what they point at, whether
 *        the download may go ahead, and whether it steps down to a channel that proves nothing.
 */
void tst_Transport::downloadRules_data()
{
  QTest::addColumn<QString>("appcast");
  QTest::addColumn<QString>("download");
  QTest::addColumn<bool>("allowed");
  QTest::addColumn<bool>("downgrade");

  const QString https = QStringLiteral("https://example.com/updates.json");
  const QString http  = QStringLiteral("http://example.com/updates.json");
  const QString ftp   = QStringLiteral("ftp://example.com/updates.json");
  const QString file  = QStringLiteral("file:///srv/updates/updates.json");
  const QString smb   = QStringLiteral("smb://server/updates/updates.json");

  QTest::newRow("https to https") << https << "https://cdn.example.com/a" << true << false;
  QTest::newRow("https to http") << https << "http://cdn.example.com/a" << true << true;
  QTest::newRow("https to ftp") << https << "ftp://example.com/a" << true << true;
  QTest::newRow("https to file") << https << "file:///usr/bin/true" << false << false;
  QTest::newRow("https to smb") << https << "smb://server/share/a" << false << false;

  QTest::newRow("http to http") << http << "http://cdn.example.com/a" << true << false;
  QTest::newRow("http to https") << http << "https://cdn.example.com/a" << true << false;
  QTest::newRow("http to ftp") << http << "ftp://example.com/a" << true << false;
  QTest::newRow("http to file") << http << "file:///usr/bin/true" << false << false;
  QTest::newRow("ftp to ftp") << ftp << "ftp://example.com/a" << true << false;
  QTest::newRow("ftp to smb") << ftp << "smb://server/share/a" << false << false;

  QTest::newRow("file to file") << file << "file:///srv/updates/a" << true << false;
  QTest::newRow("file to smb") << file << "smb://server/share/a" << true << false;
  QTest::newRow("smb to smb") << smb << "smb://server/updates/a" << true << false;
  QTest::newRow("smb to https") << smb << "https://example.com/a" << true << false;
  QTest::newRow("file to http") << file << "http://example.com/a" << true << true;
  QTest::newRow("smb to ftp") << smb << "ftp://example.com/a" << true << true;

  QTest::newRow("to gopher") << http << "gopher://example.com/a" << false << false;
  QTest::newRow("to custom") << https << "myapp://install" << false << false;
  QTest::newRow("to nothing") << https << "" << false << false;
}

/**
 * @brief The trust rules, one row per pair of channels: what may be fetched at all, and which
 *        allowed pairs step down from a channel that proves its origin to one that does not.
 */
void tst_Transport::downloadRules()
{
  QFETCH(QString, appcast);
  QFETCH(QString, download);
  QFETCH(bool, allowed);
  QFETCH(bool, downgrade);

  QCOMPARE(Transport::downloadAllowed(QUrl(appcast), QUrl(download)), allowed);
  QCOMPARE(Transport::isDowngrade(QUrl(appcast), QUrl(download)), downgrade);
}

/**
 * @brief Locations as people write them, and the scheme each one ends up with.
 */
void tst_Transport::locations_data()
{
  QTest::addColumn<QString>("location");
  QTest::addColumn<QString>("scheme");

  QTest::newRow("https url") << "https://example.com/updates.json" << "https";
  QTest::newRow("ftp url") << "ftp://example.com/updates.json" << "ftp";
  QTest::newRow("smb url") << "smb://server/share/updates.json" << "smb";
  QTest::newRow("file url") << "file:///srv/updates.json" << "file";
  QTest::newRow("relative name") << "updates.json" << "";
  QTest::newRow("absolute path") << QDir::tempPath() + "/updates.json" << "file";
}

/**
 * @brief An absolute path becomes a file URL; everything else is read as the URL it is.
 */
void tst_Transport::locations()
{
  QFETCH(QString, location);
  QFETCH(QString, scheme);

  QCOMPARE(Transport::toUrl(location).scheme(), scheme);
}

/**
 * @brief What counts as a SHA-256.
 */
void tst_Transport::checksums_data()
{
  QTest::addColumn<QString>("checksum");
  QTest::addColumn<bool>("valid");

  const QString digest =
    QStringLiteral("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");

  QTest::newRow("lower case") << digest << true;
  QTest::newRow("upper case") << digest.toUpper() << true;
  QTest::newRow("too short") << digest.left(63) << false;
  QTest::newRow("too long") << digest + "0" << false;
  QTest::newRow("not hex") << digest.left(63) + "g" << false;
  QTest::newRow("md5") << "d41d8cd98f00b204e9800998ecf8427e" << false;
  QTest::newRow("empty") << "" << false;
}

/**
 * @brief Checks one checksum.
 */
void tst_Transport::checksums()
{
  QFETCH(QString, checksum);
  QFETCH(bool, valid);

  QCOMPARE(Transport::isSha256(checksum), valid);
}

//--------------------------------------------------------------------------------------------------
// File shares
//--------------------------------------------------------------------------------------------------

/**
 * @brief Device names as macOS and Linux report them for a mounted share.
 */
void tst_Transport::mounts_data()
{
  QTest::addColumn<QString>("device");
  QTest::addColumn<QString>("host");
  QTest::addColumn<QString>("share");
  QTest::addColumn<bool>("matches");

  QTest::newRow("linux cifs") << "//fileserver/updates" << "fileserver" << "updates" << true;
  QTest::newRow("macos smbfs") << "//jane@fileserver/updates" << "fileserver" << "updates" << true;
  QTest::newRow("macos domain") << "//CORP;jane@fileserver/updates" << "fileserver" << "updates"
                                << true;
  QTest::newRow("case") << "//FileServer/Updates" << "fileserver" << "updates" << true;
  QTest::newRow("encoded space") << "//fileserver/Team%20Updates" << "fileserver" << "Team Updates"
                                 << true;
  QTest::newRow("backslashes") << "\\\\fileserver\\updates" << "fileserver" << "updates" << true;
  QTest::newRow("trailing slash") << "//fileserver/updates/" << "fileserver" << "updates" << true;
  QTest::newRow("other server") << "//backup/updates" << "fileserver" << "updates" << false;
  QTest::newRow("other share") << "//fileserver/music" << "fileserver" << "updates" << false;
  QTest::newRow("share prefix") << "//fileserver/updates2" << "fileserver" << "updates" << false;
  QTest::newRow("local disk") << "/dev/disk3s1" << "fileserver" << "updates" << false;
  QTest::newRow("nfs") << "fileserver:/updates" << "fileserver" << "updates" << false;
  QTest::newRow("deeper path") << "//fileserver/updates/sub" << "fileserver" << "updates" << false;
  QTest::newRow("no host asked") << "//fileserver/updates" << "" << "updates" << false;
  QTest::newRow("no share asked") << "//fileserver/updates" << "fileserver" << "" << false;
}

/**
 * @brief Checks one device name against a server and a share.
 */
void tst_Transport::mounts()
{
  QFETCH(QString, device);
  QFETCH(QString, host);
  QFETCH(QString, share);
  QFETCH(bool, matches);

  QCOMPARE(Transport::mountMatches(device, host, share), matches);
}

/**
 * @brief smb URLs that name no file on a share, or try to climb out of it.
 */
void tst_Transport::sharesThatCannotResolve_data()
{
  QTest::addColumn<QString>("url");

  QTest::newRow("no share") << "smb://fileserver";
  QTest::newRow("no host") << "smb:///updates/app.json";
  QTest::newRow("climbs out") << "smb://fileserver/updates/../../etc/passwd";
}

/**
 * @brief Such a URL resolves to nothing on every platform.
 */
void tst_Transport::sharesThatCannotResolve()
{
  QFETCH(QString, url);

  QVERIFY(!Transport::resolveShare(QUrl(url)).isValid());
}

/**
 * @brief Only smb URLs are rewritten. A share that is not mounted resolves to nothing, except
 *        on Windows, which reads the UNC path itself.
 */
void tst_Transport::otherUrlsPassThroughShareResolution()
{
  const QUrl web(QStringLiteral("https://example.com/updates.json"));
  const QUrl file(QStringLiteral("file:///srv/updates.json"));
  const QUrl share(QStringLiteral("smb://qsu-no-such-server.invalid/updates/app.json"));

  QCOMPARE(Transport::resolveShare(web), web);
  QCOMPARE(Transport::resolveShare(file), file);

#ifdef Q_OS_WIN
  QCOMPARE(Transport::resolveShare(share).toLocalFile(),
           QStringLiteral("//qsu-no-such-server.invalid/updates/app.json"));
#else
  QVERIFY(!Transport::resolveShare(share).isValid());
#endif
}

/**
 * @brief A URL that cannot be fetched still gives a reply, and the reply fails only after the
 *        caller had the chance to connect to it.
 */
void tst_Transport::unsupportedSchemeFailsFromTheEventLoop()
{
  QNetworkAccessManager manager;
  QNetworkReply* reply = Transport::get(
    manager, QUrl(QStringLiteral("gopher://example.com/a")), QString(), QString(), QString());

  QVERIFY(reply != nullptr);
  QVERIFY(!reply->isFinished());

  QSignalSpy finished(reply, &QNetworkReply::finished);
  QTRY_COMPARE(finished.count(), 1);
  QVERIFY(reply->isFinished());
  QCOMPARE(reply->error(), QNetworkReply::ProtocolUnknownError);
  QVERIFY(!reply->errorString().isEmpty());
}

//--------------------------------------------------------------------------------------------------
// FTP parsing
//--------------------------------------------------------------------------------------------------

/**
 * @brief Lines an FTP server sends, and the code each one carries.
 */
void tst_Transport::ftpReplyCodes_data()
{
  QTest::addColumn<QByteArray>("line");
  QTest::addColumn<int>("code");

  QTest::newRow("final") << QByteArray("226 Transfer complete") << 226;
  QTest::newRow("code only") << QByteArray("200") << 200;
  QTest::newRow("multi-line start") << QByteArray("220-Welcome") << -1;
  QTest::newRow("multi-line text") << QByteArray(" to this server") << -1;
  QTest::newRow("text") << QByteArray("hello") << -1;
  QTest::newRow("too low") << QByteArray("099 nope") << -1;
  QTest::newRow("too high") << QByteArray("600 nope") << -1;
  QTest::newRow("short") << QByteArray("22") << -1;
  QTest::newRow("empty") << QByteArray() << -1;
}

/**
 * @brief Checks one line.
 */
void tst_Transport::ftpReplyCodes()
{
  QFETCH(QByteArray, line);
  QFETCH(int, code);

  QCOMPARE(FtpReply::replyCode(line), code);
}

/**
 * @brief Passive replies in both forms, and the broken ones a client must not act on.
 */
void tst_Transport::ftpPassivePorts_data()
{
  QTest::addColumn<QByteArray>("line");
  QTest::addColumn<int>("port");

  QTest::newRow("epsv") << QByteArray("229 Entering Extended Passive Mode (|||50123|)") << 50123;
  QTest::newRow("pasv") << QByteArray("227 Entering Passive Mode (192,168,1,2,195,203)") << 50123;
  QTest::newRow("pasv spaces") << QByteArray("227 ok (10, 0, 0, 1, 4, 1)") << 1025;
  QTest::newRow("epsv zero") << QByteArray("229 ok (|||0|)") << -1;
  QTest::newRow("epsv too high") << QByteArray("229 ok (|||70000|)") << -1;
  QTest::newRow("epsv text") << QByteArray("229 ok (|||port|)") << -1;
  QTest::newRow("pasv byte too high") << QByteArray("227 ok (10,0,0,1,256,1)") << -1;
  QTest::newRow("pasv five fields") << QByteArray("227 ok (10,0,0,1,4)") << -1;
  QTest::newRow("no parentheses") << QByteArray("227 Entering Passive Mode") << -1;
  QTest::newRow("unclosed") << QByteArray("229 ok (|||50123|") << -1;
}

/**
 * @brief Checks one passive reply.
 */
void tst_Transport::ftpPassivePorts()
{
  QFETCH(QByteArray, line);
  QFETCH(int, port);

  QCOMPARE(FtpReply::passivePort(line), port);
}

/**
 * @brief URLs whose path or login would end the FTP command they are sent in and start
 *        another one.
 */
void tst_Transport::ftpRefusesCommandInjection_data()
{
  QTest::addColumn<QString>("url");

  QTest::newRow("path") << "ftp://127.0.0.1:1/app.bin%0D%0ADELE%20app.bin";
  QTest::newRow("user") << "ftp://jane%0D%0ASITE%20EXEC@127.0.0.1:1/app.bin";
  QTest::newRow("password") << "ftp://jane:pw%0AQUIT@127.0.0.1:1/app.bin";
  QTest::newRow("no path") << "ftp://127.0.0.1:1";
}

/**
 * @brief Such a URL is refused before a single byte is sent.
 */
void tst_Transport::ftpRefusesCommandInjection()
{
  QFETCH(QString, url);

  FtpReply reply{QUrl(url)};
  QSignalSpy finished(&reply, &QNetworkReply::finished);

  QTRY_COMPARE(finished.count(), 1);
  QCOMPARE(reply.error(), QNetworkReply::ProtocolInvalidOperationError);
  QVERIFY(FtpReply::isCleanArgument(QStringLiteral("pub/app.bin")));
  QVERIFY(!FtpReply::isCleanArgument(QStringLiteral("a\r\nb")));
}

//--------------------------------------------------------------------------------------------------
// Dialog text
//--------------------------------------------------------------------------------------------------

/**
 * @brief Byte counts and how the dialog writes them.
 */
void tst_Transport::sizes_data()
{
  QTest::addColumn<qint64>("bytes");
  QTest::addColumn<QString>("text");

  QTest::newRow("nothing") << qint64(0) << "0 bytes";
  QTest::newRow("negative") << qint64(-5) << "0 bytes";
  QTest::newRow("bytes") << qint64(1023) << "1023 bytes";
  QTest::newRow("one kilobyte") << qint64(1024) << "1.0 KB";
  QTest::newRow("kilobytes") << qint64(1536) << "1.5 KB";
  QTest::newRow("one megabyte") << qint64(1048576) << "1.0 MB";
  QTest::newRow("almost two megabytes") << qint64(1992294) << "1.9 MB";
  QTest::newRow("one gigabyte") << qint64(1073741824) << "1.0 GB";
  QTest::newRow("gigabytes") << qint64(3758096384) << "3.5 GB";
}

/**
 * @brief Checks one size.
 */
void tst_Transport::sizes()
{
  QFETCH(qint64, bytes);
  QFETCH(QString, text);

  QCOMPARE(Downloader::formatSize(bytes), text);
}

/**
 * @brief Remaining times and how the dialog writes them.
 */
void tst_Transport::remainingTimes_data()
{
  QTest::addColumn<qreal>("seconds");
  QTest::addColumn<QString>("text");

  QTest::newRow("negative") << qreal(-3) << "1 second";
  QTest::newRow("nothing") << qreal(0) << "1 second";
  QTest::newRow("one second") << qreal(1) << "1 second";
  QTest::newRow("seconds") << qreal(42) << "42 seconds";
  QTest::newRow("a minute sharp") << qreal(60) << "60 seconds";
  QTest::newRow("one minute") << qreal(80) << "1 minute";
  QTest::newRow("minutes") << qreal(600) << "10 minutes";
  QTest::newRow("two hours sharp") << qreal(7200) << "120 minutes";
  QTest::newRow("hours") << qreal(10800) << "about 3 hours";
}

/**
 * @brief Checks one remaining time.
 */
void tst_Transport::remainingTimes()
{
  QFETCH(qreal, seconds);
  QFETCH(QString, text);

  QCOMPARE(Downloader::formatTimeRemaining(seconds), text);
}

/**
 * @brief Content-Disposition headers, the honest ones and the ones that try to write somewhere
 *        else.
 */
void tst_Transport::suggestedFileNames_data()
{
  QTest::addColumn<QString>("header");
  QTest::addColumn<QString>("name");

  QTest::newRow("quoted") << "attachment; filename=\"setup.exe\"" << "setup.exe";
  QTest::newRow("bare") << "attachment; filename=setup.exe" << "setup.exe";
  QTest::newRow("spaces") << "attachment; filename = \"My App.dmg\"" << "My App.dmg";
  QTest::newRow("more fields") << "attachment; filename=\"a.zip\"; size=12" << "a.zip";
  QTest::newRow("climbs out") << "attachment; filename=\"../../evil.sh\"" << "evil.sh";
  QTest::newRow("absolute") << "attachment; filename=\"/etc/cron.d/evil\"" << "evil";
  QTest::newRow("windows path") << "attachment; filename=\"..\\..\\evil.bat\"" << "evil.bat";
  QTest::newRow("only dots") << "attachment; filename=\"..\"" << "";
  QTest::newRow("no name") << "attachment" << "";
  QTest::newRow("empty") << "" << "";
}

/**
 * @brief Checks that only the last component of a suggested name survives.
 */
void tst_Transport::suggestedFileNames()
{
  QFETCH(QString, header);
  QFETCH(QString, name);

  QCOMPARE(Downloader::fileNameFromDisposition(header), name);
}

//--------------------------------------------------------------------------------------------------
// Assertions
//--------------------------------------------------------------------------------------------------

/**
 * @brief Returns the value unless it is negative, which the assertion turns into -1.
 */
static int checkedValue(const int value)
{
  QSU_ASSERT(value >= 0, return -1);
  return value;
}

/**
 * @brief A failed QSU_ASSERT reports once and runs its recovery instead of the guarded code.
 *        main() sets QSU_ASSERT_NONFATAL, so a debug build takes the same path a release build
 *        does.
 */
void tst_Transport::failedAssertionRunsItsRecovery()
{
  QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("assertion .* failed")));

  QCOMPARE(checkedValue(7), 7);
  QCOMPARE(checkedValue(-7), -1);
  QCOMPARE(checkedValue(-8), -1);
}

/**
 * @brief Runs the suite without a display, with assertions that recover instead of aborting.
 */
int main(int argc, char* argv[])
{
  if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM"))
    qputenv("QT_QPA_PLATFORM", "offscreen");

  qputenv("QSU_ASSERT_NONFATAL", "1");

  QApplication app(argc, argv);
  tst_Transport suite;
  return QTest::qExec(&suite, argc, argv);
}

#include "tst_transport.moc"
