/*
 * Copyright (c) 2014-2026 Alex Spataru <alex_spataru@outlook.com>
 *
 * SPDX-License-Identifier: MIT
 */

#include <QSimpleUpdater.h>

#include <QApplication>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>
#include <utility>

#include "LoopbackServers.h"

static const QByteArray kPayload = QByteArrayLiteral("QSimpleUpdater test payload\n");

//--------------------------------------------------------------------------------------------------
// Helpers
//--------------------------------------------------------------------------------------------------

/**
 * @brief Stands in for the desktop: records every URL the library asks it to open, so that no
 *        browser and no installer is ever started by the suite.
 */
class Desktop : public QObject {
  Q_OBJECT

public:
  QList<QUrl> opened;

public slots:

  void open(const QUrl& url) { opened.append(url); }
};

/**
 * @brief Returns the entry of a definitions file for one platform.
 */
static QJsonObject entry(const QString& version, const QString& download = QString())
{
  QJsonObject object;
  object.insert(QStringLiteral("latest-version"), version);
  object.insert(QStringLiteral("download-url"), download);
  object.insert(QStringLiteral("changelog"), QStringLiteral("<p>Faster.</p>"));
  return object;
}

/**
 * @brief Wraps entries into a definitions file. The suite reads the "test" entry, so it does
 *        not depend on the platform it runs on.
 */
static QByteArray appcast(const QJsonObject& test, const QJsonObject& other = QJsonObject())
{
  QJsonObject updates;
  updates.insert(QStringLiteral("test"), test);
  if (!other.isEmpty())
    updates.insert(QStringLiteral("other"), other);

  QJsonObject root;
  root.insert(QStringLiteral("updates"), updates);
  return QJsonDocument(root).toJson();
}

/**
 * @brief Returns the SHA-256 of some bytes, as a definitions file writes it.
 */
static QString sha256(const QByteArray& data)
{
  return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

/**
 * @brief Returns the content of a file, or nothing when it cannot be read.
 */
static QByteArray contentOf(const QString& path)
{
  QFile file(path);
  return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

/**
 * @brief Writes a file and returns true when all of it reached the disk.
 */
static bool writeFile(const QString& path, const QByteArray& data)
{
  QFile file(path);
  return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}

/**
 * @brief Returns the download window that was created since a snapshot of the top-level
 *        widgets was taken, which is the one of the updater a test has just made.
 */
static QWidget* downloadWindow(const QWidgetList& before)
{
  const QWidgetList now = QApplication::topLevelWidgets();
  for (QWidget* widget : now)
    if (!before.contains(widget) && widget->findChild<QPushButton*>(QStringLiteral("stopButton")))
      return widget;

  return nullptr;
}

/**
 * @brief Returns a loopback port nobody listens on: one the system handed out and got back.
 */
static int closedPort()
{
  QTcpServer server;
  if (!server.listen(QHostAddress::LocalHost))
    return 1;

  return server.serverPort();
}

//--------------------------------------------------------------------------------------------------
// Suite
//--------------------------------------------------------------------------------------------------

/**
 * @brief Drives QSimpleUpdater the way an application does, against servers on the loopback
 *        interface: a web server, an FTP server and plain files. No test needs the network, a
 *        display or a person: the dialogs are answered by a robot and the desktop is replaced
 *        by a recorder. Every test uses a URL of its own, because the shared instance keeps
 *        one updater per URL for the life of the process.
 */
class tst_Updater : public QObject {
  Q_OBJECT

private slots:
  void initTestCase();
  void cleanupTestCase();
  void init();
  void cleanup();

  void freshUpdaterHasSensibleDefaults();
  void settingsRoundTrip();
  void updatersAreIndependent();

  void newerVersionIsAnUpdate();
  void sameVersionIsNotAnUpdate();
  void platformKeySelectsTheEntry();
  void missingEntryIsNotAnUpdate();
  void brokenDefinitionsAreNotAnUpdate_data();
  void brokenDefinitionsAreNotAnUpdate();
  void unreachableServerIsNotAnUpdate();
  void oversizedDefinitionsAreIgnored();
  void customAppcastHandsOverTheBytes();
  void redirectKeepsTheUrl();
  void userAgentIsSent();
  void secondCheckReplacesTheFirst();
  void mandatoryFlagFollowsTheDefinitions();
  void mandatoryFlagHasAShortSpelling();

  void pageToOpenMustBeAWebPage_data();
  void pageToOpenMustBeAWebPage();
  void downloadMustBeAllowed_data();
  void downloadMustBeAllowed();

  void acceptedPromptOpensThePage();
  void declinedPromptDoesNothing();
  void refusedDownloadIsExplained();
  void upToDateIsAnnouncedWhenAsked();
  void downloadGoesToTheDesktopWithoutTheDownloader();

  void downloadIsSaved();
  void downloadNameComesFromTheUrlPath();
  void downloadNameFromTheServerStaysInTheFolder();
  void downloadWithMatchingChecksumIsKept();
  void downloadWithWrongChecksumIsDeleted_data();
  void downloadWithWrongChecksumIsDeleted();
  void failedDownloadIsReported();
  void emptyDownloadIsReported();
  void installerIsOpenedWhenAccepted();
  void installerIsKeptWhenDeclined();
  void credentialsFromSettingsAreUsed();
  void credentialsAreAskedForOtherwise();

  void ftpServesDefinitionsAndDownload();
  void ftpLogsInWithCredentials();
  void ftpWrongPasswordIsNotAnUpdate();
  void ftpWorksWithoutModernCommands();
  void ftpMissingFileIsNotAnUpdate();

  void fileShareServesDefinitionsAndDownload();
  void plainPathIsReadAsAFile();
  void trustedDefinitionsMayNameACleartextDownload();

  void mandatoryUpdateSaysSoInEveryPrompt();
  void unsupportedCheckCanBeRepeated();
  void unmountedShareIsNotAnUpdate();
  void downloadWithoutANameGetsOne();
  void slowDownloadIsSavedWhole();
  void stoppedDownloadLeavesNothingBehind();
  void refusedLoginFailsTheDownload();
  void missingInstallerIsReported();
  void diskTroubleFailsTheDownload_data();
  void diskTroubleFailsTheDownload();
  void ftpServerMisbehaving_data();
  void ftpServerMisbehaving();
  void ftpNobodyListeningIsNotAnUpdate();

private:
  [[nodiscard]] QString prepare(const QString& url);
  [[nodiscard]] bool check(const QString& url);
  [[nodiscard]] QString downloadInto(const QString& url, const QByteArray& definitions);

private:
  Desktop m_desktop;
  DialogRobot m_robot;
  HttpServer m_http;
  QTemporaryDir m_folder;
  QSimpleUpdater* m_updater;
};

/**
 * @brief Replaces the desktop for every scheme the library may hand to it.
 */
void tst_Updater::initTestCase()
{
  m_updater = QSimpleUpdater::getInstance();

  QVERIFY(m_http.listening());
  QVERIFY(m_folder.isValid());
  QDesktopServices::setUrlHandler(QStringLiteral("http"), &m_desktop, "open");
  QDesktopServices::setUrlHandler(QStringLiteral("https"), &m_desktop, "open");
  QDesktopServices::setUrlHandler(QStringLiteral("file"), &m_desktop, "open");
  QDesktopServices::setUrlHandler(QStringLiteral("ftp"), &m_desktop, "open");
}

/**
 * @brief Gives the desktop back before the recorder goes away.
 */
void tst_Updater::cleanupTestCase()
{
  QDesktopServices::unsetUrlHandler(QStringLiteral("http"));
  QDesktopServices::unsetUrlHandler(QStringLiteral("https"));
  QDesktopServices::unsetUrlHandler(QStringLiteral("file"));
  QDesktopServices::unsetUrlHandler(QStringLiteral("ftp"));
}

/**
 * @brief Starts every test with no queued answers and nothing opened.
 */
void tst_Updater::init()
{
  m_robot.reset();
  m_desktop.opened.clear();
}

/**
 * @brief A dialog nobody expected, or an answer no dialog asked for, fails the test.
 */
void tst_Updater::cleanup()
{
  QCOMPARE(m_robot.unexpected(), 0);
  QCOMPARE(m_robot.pending(), 0);
}

/**
 * @brief Configures the updater of a URL for a quiet check: version 1.0.0 installed, the
 *        "test" entry, no prompts, downloads into a folder of this URL's own, which is returned.
 */
QString tst_Updater::prepare(const QString& url)
{
  const QString folder = m_folder.filePath(QString::number(qHash(url), 16));

  m_updater->setPlatformKey(url, QStringLiteral("test"));
  m_updater->setModuleVersion(url, QStringLiteral("1.0.0"));
  m_updater->setNotifyOnUpdate(url, false);
  m_updater->setNotifyOnFinish(url, false);
  m_updater->setDownloadDir(url, folder);
  return folder;
}

/**
 * @brief Runs one check and returns true when it finished for that URL.
 */
bool tst_Updater::check(const QString& url)
{
  QSignalSpy finished(m_updater, &QSimpleUpdater::checkingFinished);
  m_updater->checkForUpdates(url);
  if (finished.isEmpty() && !finished.wait())
    return false;

  return finished.count() == 1 && finished.at(0).at(0).toString() == url;
}

/**
 * @brief Serves definitions under a URL of the web server, accepts the update prompt and
 *        returns the folder the download goes into. The application installs the file itself,
 *        so no install prompt follows.
 */
QString tst_Updater::downloadInto(const QString& url, const QByteArray& definitions)
{
  const QString folder = prepare(url);
  m_http.serve(QUrl(url).path(), definitions);
  m_updater->setNotifyOnUpdate(url, true);
  m_updater->setUseCustomInstallProcedures(url, true);
  m_robot.answer(QMessageBox::Yes);
  return folder;
}

//--------------------------------------------------------------------------------------------------
// Settings
//--------------------------------------------------------------------------------------------------

/**
 * @brief An updater nobody configured asks about updates, downloads them and takes its name
 *        and version from the application.
 */
void tst_Updater::freshUpdaterHasSensibleDefaults()
{
  const QString url      = m_http.url(QStringLiteral("/defaults.json"));
  const QStringList keys = {QStringLiteral("windows"),
                            QStringLiteral("osx"),
                            QStringLiteral("linux"),
                            QStringLiteral("android"),
                            QStringLiteral("ios")};

  QVERIFY(m_updater->getNotifyOnUpdate(url));
  QVERIFY(!m_updater->getNotifyOnFinish(url));
  QVERIFY(m_updater->getDownloaderEnabled(url));
  QVERIFY(!m_updater->usesCustomAppcast(url));
  QVERIFY(!m_updater->usesCustomInstallProcedures(url));
  QVERIFY(!m_updater->getMandatoryUpdate(url));
  QVERIFY(!m_updater->getUpdateAvailable(url));
  QVERIFY(m_updater->getOpenUrl(url).isEmpty());
  QVERIFY(m_updater->getChangelog(url).isEmpty());
  QVERIFY(m_updater->getDownloadUrl(url).isEmpty());
  QVERIFY(m_updater->getLatestVersion(url).isEmpty());
  QVERIFY(keys.contains(m_updater->getPlatformKey(url)));
  QCOMPARE(m_updater->getModuleName(url), QCoreApplication::applicationName());
  QCOMPARE(m_updater->getModuleVersion(url), QCoreApplication::applicationVersion());
  QVERIFY(m_updater->getUserAgentString(url).contains(QStringLiteral("QSimpleUpdater")));
}

/**
 * @brief Every setter is read back by its getter.
 */
void tst_Updater::settingsRoundTrip()
{
  const QString url = m_http.url(QStringLiteral("/settings.json"));

  m_updater->setModuleName(url, QStringLiteral("Textures"));
  m_updater->setModuleVersion(url, QStringLiteral("0.4"));
  m_updater->setPlatformKey(url, QStringLiteral("linux-arm64"));
  m_updater->setUserAgentString(url, QStringLiteral("Tests/1.0"));
  m_updater->setNotifyOnUpdate(url, false);
  m_updater->setNotifyOnFinish(url, true);
  m_updater->setDownloaderEnabled(url, false);
  m_updater->setUseCustomAppcast(url, true);
  m_updater->setUseCustomInstallProcedures(url, true);
  m_updater->setMandatoryUpdate(url, true);

  QCOMPARE(m_updater->getModuleName(url), QStringLiteral("Textures"));
  QCOMPARE(m_updater->getModuleVersion(url), QStringLiteral("0.4"));
  QCOMPARE(m_updater->getPlatformKey(url), QStringLiteral("linux-arm64"));
  QCOMPARE(m_updater->getUserAgentString(url), QStringLiteral("Tests/1.0"));
  QVERIFY(!m_updater->getNotifyOnUpdate(url));
  QVERIFY(m_updater->getNotifyOnFinish(url));
  QVERIFY(!m_updater->getDownloaderEnabled(url));
  QVERIFY(m_updater->usesCustomAppcast(url));
  QVERIFY(m_updater->usesCustomInstallProcedures(url));
  QVERIFY(m_updater->getMandatoryUpdate(url));
}

/**
 * @brief Two URLs are two updaters: configuring one leaves the other alone.
 */
void tst_Updater::updatersAreIndependent()
{
  const QString textures = m_http.url(QStringLiteral("/textures.json"));
  const QString sounds   = m_http.url(QStringLiteral("/sounds.json"));

  m_updater->setModuleName(textures, QStringLiteral("Textures"));
  m_updater->setModuleVersion(textures, QStringLiteral("0.4"));
  m_updater->setModuleName(sounds, QStringLiteral("Sounds"));
  m_updater->setModuleVersion(sounds, QStringLiteral("0.6"));
  m_updater->setNotifyOnUpdate(sounds, false);

  QCOMPARE(m_updater->getModuleName(textures), QStringLiteral("Textures"));
  QCOMPARE(m_updater->getModuleVersion(textures), QStringLiteral("0.4"));
  QCOMPARE(m_updater->getModuleName(sounds), QStringLiteral("Sounds"));
  QCOMPARE(m_updater->getModuleVersion(sounds), QStringLiteral("0.6"));
  QVERIFY(m_updater->getNotifyOnUpdate(textures));
  QVERIFY(!m_updater->getNotifyOnUpdate(sounds));
}

//--------------------------------------------------------------------------------------------------
// Checking
//--------------------------------------------------------------------------------------------------

/**
 * @brief A newer version in the definitions is reported with everything they say about it.
 */
void tst_Updater::newerVersionIsAnUpdate()
{
  const QString url      = m_http.url(QStringLiteral("/newer.json"));
  const QString download = m_http.url(QStringLiteral("/files/app.bin"));
  const QString folder   = prepare(url);
  m_http.serve(QStringLiteral("/newer.json"), appcast(entry(QStringLiteral("2.0.0"), download)));

  QVERIFY(check(url));
  QVERIFY(m_updater->getUpdateAvailable(url));
  QCOMPARE(m_updater->getLatestVersion(url), QStringLiteral("2.0.0"));
  QCOMPARE(m_updater->getDownloadUrl(url), download);
  QCOMPARE(m_updater->getChangelog(url), QStringLiteral("<p>Faster.</p>"));
  QVERIFY(m_updater->getOpenUrl(url).isEmpty());
  QVERIFY(!QDir(folder).exists());
}

/**
 * @brief The installed version, or an older one, is not an update.
 */
void tst_Updater::sameVersionIsNotAnUpdate()
{
  const QString url = m_http.url(QStringLiteral("/same.json"));
  Q_UNUSED(prepare(url));
  m_http.serve(QStringLiteral("/same.json"), appcast(entry(QStringLiteral("1.0.0"))));

  QVERIFY(check(url));
  QVERIFY(!m_updater->getUpdateAvailable(url));
  QCOMPARE(m_updater->getLatestVersion(url), QStringLiteral("1.0.0"));

  m_http.serve(QStringLiteral("/same.json"), appcast(entry(QStringLiteral("0.9.0"))));
  QVERIFY(check(url));
  QVERIFY(!m_updater->getUpdateAvailable(url));
}

/**
 * @brief The platform key picks the entry, and changing it changes the answer.
 */
void tst_Updater::platformKeySelectsTheEntry()
{
  const QString url = m_http.url(QStringLiteral("/platforms.json"));
  Q_UNUSED(prepare(url));
  m_http.serve(QStringLiteral("/platforms.json"),
               appcast(entry(QStringLiteral("1.0.0")), entry(QStringLiteral("3.0.0"))));

  QVERIFY(check(url));
  QVERIFY(!m_updater->getUpdateAvailable(url));

  m_updater->setPlatformKey(url, QStringLiteral("other"));
  QVERIFY(check(url));
  QVERIFY(m_updater->getUpdateAvailable(url));
  QCOMPARE(m_updater->getLatestVersion(url), QStringLiteral("3.0.0"));
}

/**
 * @brief Definitions with no entry for this platform are not an update.
 */
void tst_Updater::missingEntryIsNotAnUpdate()
{
  const QString url = m_http.url(QStringLiteral("/missing.json"));
  Q_UNUSED(prepare(url));
  m_http.serve(QStringLiteral("/missing.json"), appcast(entry(QStringLiteral("9.0.0"))));
  m_updater->setPlatformKey(url, QStringLiteral("plan9"));

  QVERIFY(check(url));
  QVERIFY(!m_updater->getUpdateAvailable(url));
  QVERIFY(m_updater->getLatestVersion(url).isEmpty());
}

/**
 * @brief What a server may send instead of definitions.
 */
void tst_Updater::brokenDefinitionsAreNotAnUpdate_data()
{
  QTest::addColumn<int>("status");
  QTest::addColumn<QByteArray>("body");

  QTest::newRow("not json") << 200 << QByteArray("<html>Sign in</html>");
  QTest::newRow("empty") << 200 << QByteArray();
  QTest::newRow("json array") << 200 << QByteArray("[1, 2, 3]");
  QTest::newRow("cut off") << 200 << QByteArray("{\"updates\": {\"test\": {\"latest-ver");
  QTest::newRow("wrong types") << 200 << QByteArray("{\"updates\": 7}");
  QTest::newRow("not found") << 404 << QByteArray();
  QTest::newRow("server error") << 500 << appcast(entry(QStringLiteral("9.0.0")));
}

/**
 * @brief Whatever comes back, the check finishes and reports no update.
 */
void tst_Updater::brokenDefinitionsAreNotAnUpdate()
{
  QFETCH(int, status);
  QFETCH(QByteArray, body);

  const QString path =
    QStringLiteral("/broken-%1.json").arg(QLatin1String(QTest::currentDataTag()));
  const QString url = m_http.url(path.simplified().replace(QLatin1Char(' '), QLatin1Char('-')));
  Q_UNUSED(prepare(url));

  HttpResponse response;
  response.status = status;
  response.body   = body;
  m_http.serve(QUrl(url).path(), response);

  QVERIFY(check(url));
  QVERIFY(!m_updater->getUpdateAvailable(url));
}

/**
 * @brief A server that is not there ends the check like any other failure.
 */
void tst_Updater::unreachableServerIsNotAnUpdate()
{
  const QString url = QStringLiteral("http://127.0.0.1:1/unreachable.json");
  Q_UNUSED(prepare(url));

  QVERIFY(check(url));
  QVERIFY(!m_updater->getUpdateAvailable(url));
}

/**
 * @brief Definitions far larger than any real ones are not parsed.
 */
void tst_Updater::oversizedDefinitionsAreIgnored()
{
  const QString url = m_http.url(QStringLiteral("/huge.json"));
  Q_UNUSED(prepare(url));

  QJsonObject huge = entry(QStringLiteral("9.0.0"));
  huge.insert(QStringLiteral("changelog"), QString(5 * 1024 * 1024, QLatin1Char('x')));
  m_http.serve(QStringLiteral("/huge.json"), appcast(huge));

  QVERIFY(check(url));
  QVERIFY(!m_updater->getUpdateAvailable(url));
}

/**
 * @brief With a custom appcast the bytes are handed over untouched and nothing is interpreted.
 */
void tst_Updater::customAppcastHandsOverTheBytes()
{
  const QString url     = m_http.url(QStringLiteral("/appcast.xml"));
  const QByteArray body = QByteArrayLiteral("<rss><item version=\"9.0.0\"/></rss>");
  Q_UNUSED(prepare(url));
  m_http.serve(QStringLiteral("/appcast.xml"), body);
  m_updater->setUseCustomAppcast(url, true);

  QSignalSpy downloaded(m_updater, &QSimpleUpdater::appcastDownloaded);
  QVERIFY(check(url));

  QCOMPARE(downloaded.count(), 1);
  QCOMPARE(downloaded.at(0).at(0).toString(), url);
  QCOMPARE(downloaded.at(0).at(1).toByteArray(), body);
  QVERIFY(!m_updater->getUpdateAvailable(url));
}

/**
 * @brief A redirect is followed, and the updater keeps answering to the URL it was given.
 */
void tst_Updater::redirectKeepsTheUrl()
{
  const QString url = m_http.url(QStringLiteral("/moved.json"));
  Q_UNUSED(prepare(url));

  HttpResponse redirect;
  redirect.status = 302;
  redirect.addHeader("Location", m_http.url(QStringLiteral("/current.json")).toUtf8());
  m_http.serve(QStringLiteral("/moved.json"), redirect);
  m_http.serve(QStringLiteral("/current.json"), appcast(entry(QStringLiteral("2.5.0"))));

  QVERIFY(check(url));
  QVERIFY(m_updater->getUpdateAvailable(url));
  QCOMPARE(m_updater->getLatestVersion(url), QStringLiteral("2.5.0"));
  QCOMPARE(m_http.hits(QStringLiteral("/current.json")), 1);

  QVERIFY(check(url));
  QCOMPARE(m_http.hits(QStringLiteral("/moved.json")), 2);
}

/**
 * @brief The User-Agent the application set reaches the server.
 */
void tst_Updater::userAgentIsSent()
{
  const QString url = m_http.url(QStringLiteral("/agent.json"));
  Q_UNUSED(prepare(url));
  m_http.serve(QStringLiteral("/agent.json"), appcast(entry(QStringLiteral("1.0.0"))));
  m_updater->setUserAgentString(url, QStringLiteral("Tests/4.2 (loopback)"));

  QVERIFY(check(url));
  QCOMPARE(m_http.header(QStringLiteral("/agent.json"), "user-agent"),
           QByteArray("Tests/4.2 (loopback)"));
}

/**
 * @brief Asking twice in a row gives one answer, not two.
 */
void tst_Updater::secondCheckReplacesTheFirst()
{
  const QString url = m_http.url(QStringLiteral("/twice.json"));
  Q_UNUSED(prepare(url));
  m_http.serve(QStringLiteral("/twice.json"), appcast(entry(QStringLiteral("2.0.0"))));

  QSignalSpy finished(m_updater, &QSimpleUpdater::checkingFinished);
  m_updater->checkForUpdates(url);
  m_updater->checkForUpdates(url);

  QTRY_COMPARE(finished.count(), 1);
  QTest::qWait(200);
  QCOMPARE(finished.count(), 1);
  QVERIFY(m_updater->getUpdateAvailable(url));
}

/**
 * @brief The definitions decide whether an update is mandatory when they say so, and leave the
 *        application's own setting alone when they do not.
 */
void tst_Updater::mandatoryFlagFollowsTheDefinitions()
{
  const QString url = m_http.url(QStringLiteral("/mandatory.json"));
  Q_UNUSED(prepare(url));

  QJsonObject mandatory = entry(QStringLiteral("1.0.0"));
  mandatory.insert(QStringLiteral("mandatory-update"), true);
  m_http.serve(QStringLiteral("/mandatory.json"), appcast(mandatory));
  QVERIFY(check(url));
  QVERIFY(m_updater->getMandatoryUpdate(url));

  mandatory.insert(QStringLiteral("mandatory-update"), false);
  m_http.serve(QStringLiteral("/mandatory.json"), appcast(mandatory));
  QVERIFY(check(url));
  QVERIFY(!m_updater->getMandatoryUpdate(url));

  m_updater->setMandatoryUpdate(url, true);
  m_http.serve(QStringLiteral("/mandatory.json"), appcast(entry(QStringLiteral("1.0.0"))));
  QVERIFY(check(url));
  QVERIFY(m_updater->getMandatoryUpdate(url));
}

/**
 * @brief Definitions in the wild write "mandatory" for "mandatory-update". Both are read, and
 *        the long spelling wins when a file carries the two.
 */
void tst_Updater::mandatoryFlagHasAShortSpelling()
{
  const QString url = m_http.url(QStringLiteral("/mandatory-short.json"));
  Q_UNUSED(prepare(url));

  QJsonObject mandatory = entry(QStringLiteral("1.0.0"));
  mandatory.insert(QStringLiteral("mandatory"), true);
  m_http.serve(QStringLiteral("/mandatory-short.json"), appcast(mandatory));
  QVERIFY(check(url));
  QVERIFY(m_updater->getMandatoryUpdate(url));

  mandatory.insert(QStringLiteral("mandatory"), false);
  m_http.serve(QStringLiteral("/mandatory-short.json"), appcast(mandatory));
  QVERIFY(check(url));
  QVERIFY(!m_updater->getMandatoryUpdate(url));

  mandatory.insert(QStringLiteral("mandatory"), true);
  mandatory.insert(QStringLiteral("mandatory-update"), false);
  m_http.serve(QStringLiteral("/mandatory-short.json"), appcast(mandatory));
  QVERIFY(check(url));
  QVERIFY(!m_updater->getMandatoryUpdate(url));
}

//--------------------------------------------------------------------------------------------------
// What the definitions may ask for
//--------------------------------------------------------------------------------------------------

/**
 * @brief Pages a definitions file may name, and whether the library will open them.
 */
void tst_Updater::pageToOpenMustBeAWebPage_data()
{
  QTest::addColumn<QString>("page");
  QTest::addColumn<bool>("kept");

  QTest::newRow("https") << "https://example.com/download" << true;
  QTest::newRow("http") << "http://example.com/download" << true;
  QTest::newRow("file") << "file:///etc/passwd" << false;
  QTest::newRow("ftp") << "ftp://example.com/app.bin" << false;
  QTest::newRow("smb") << "smb://server/share/app.exe" << false;
  QTest::newRow("javascript") << "javascript:alert(1)" << false;
  QTest::newRow("custom") << "ms-settings:windowsupdate" << false;
  QTest::newRow("path") << "/Applications/Calculator.app" << false;
}

/**
 * @brief A page that is not http or https reads as "no page".
 */
void tst_Updater::pageToOpenMustBeAWebPage()
{
  QFETCH(QString, page);
  QFETCH(bool, kept);

  const QString path = QStringLiteral("/page-%1.json").arg(QLatin1String(QTest::currentDataTag()));
  const QString url  = m_http.url(path);
  Q_UNUSED(prepare(url));

  QJsonObject object = entry(QStringLiteral("2.0.0"));
  object.insert(QStringLiteral("open-url"), page);
  m_http.serve(path, appcast(object));

  QVERIFY(check(url));
  QVERIFY(m_updater->getUpdateAvailable(url));
  QCOMPARE(m_updater->getOpenUrl(url), kept ? page : QString());
}

/**
 * @brief Downloads a definitions file fetched over http may name. http proves nothing, so
 *        another cleartext channel is no worse; the machine and its shares stay out of reach.
 */
void tst_Updater::downloadMustBeAllowed_data()
{
  QTest::addColumn<QString>("download");
  QTest::addColumn<bool>("kept");

  QTest::newRow("https") << "https://example.com/app.bin" << true;
  QTest::newRow("http") << "http://example.com/app.bin" << true;
  QTest::newRow("ftp") << "ftp://example.com/app.bin" << true;
  QTest::newRow("file") << "file:///usr/bin/true" << false;
  QTest::newRow("smb") << "smb://server/share/app.exe" << false;
  QTest::newRow("path") << "/usr/bin/true" << false;
  QTest::newRow("gopher") << "gopher://example.com/app.bin" << false;
  QTest::newRow("custom") << "myapp://install" << false;
}

/**
 * @brief A download the library refuses reads as "no download".
 */
void tst_Updater::downloadMustBeAllowed()
{
  QFETCH(QString, download);
  QFETCH(bool, kept);

  const QString path = QStringLiteral("/rule-%1.json").arg(QLatin1String(QTest::currentDataTag()));
  const QString url  = m_http.url(path);
  Q_UNUSED(prepare(url));
  m_http.serve(path, appcast(entry(QStringLiteral("2.0.0"), download)));

  QVERIFY(check(url));
  QVERIFY(m_updater->getUpdateAvailable(url));
  QCOMPARE(m_updater->getDownloadUrl(url), kept ? download : QString());
}

//--------------------------------------------------------------------------------------------------
// Prompts
//--------------------------------------------------------------------------------------------------

/**
 * @brief Saying yes to an update that names a page opens that page and downloads nothing.
 */
void tst_Updater::acceptedPromptOpensThePage()
{
  const QString url    = m_http.url(QStringLiteral("/page-yes.json"));
  const QString folder = prepare(url);

  QJsonObject object = entry(QStringLiteral("2.0.0"), m_http.url(QStringLiteral("/files/a.bin")));
  object.insert(QStringLiteral("open-url"), QStringLiteral("https://example.com/get"));
  m_http.serve(QStringLiteral("/page-yes.json"), appcast(object));
  m_updater->setNotifyOnUpdate(url, true);
  m_updater->setModuleName(url, QStringLiteral("Rocket"));
  m_robot.answer(QMessageBox::Yes);

  QVERIFY(check(url));
  QCOMPARE(m_desktop.opened, QList<QUrl>{QUrl(QStringLiteral("https://example.com/get"))});
  QCOMPARE(m_http.hits(QStringLiteral("/files/a.bin")), 0);
  QVERIFY(!QDir(folder).exists());
  QCOMPARE(m_robot.texts().size(), 1);
  QVERIFY(m_robot.texts().at(0).contains(QStringLiteral("Version 2.0.0 of Rocket")));
  QVERIFY(m_robot.texts().at(0).contains(QStringLiteral("Faster.")));
}

/**
 * @brief Saying no opens nothing and downloads nothing.
 */
void tst_Updater::declinedPromptDoesNothing()
{
  const QString url    = m_http.url(QStringLiteral("/page-no.json"));
  const QString folder = prepare(url);
  m_http.serve(QStringLiteral("/page-no.json"),
               appcast(entry(QStringLiteral("2.0.0"), m_http.url(QStringLiteral("/files/b.bin")))));
  m_updater->setNotifyOnUpdate(url, true);
  m_robot.answer(QMessageBox::No);

  QVERIFY(check(url));
  QVERIFY(m_updater->getUpdateAvailable(url));
  QVERIFY(m_desktop.opened.isEmpty());
  QCOMPARE(m_http.hits(QStringLiteral("/files/b.bin")), 0);
  QVERIFY(!QDir(folder).exists());
}

/**
 * @brief Saying yes to an update whose download the library refuses is answered with an
 *        explanation, and nothing is opened or fetched.
 */
void tst_Updater::refusedDownloadIsExplained()
{
  const QString url    = m_http.url(QStringLiteral("/refused.json"));
  const QString folder = prepare(url);
  m_http.serve(QStringLiteral("/refused.json"),
               appcast(entry(QStringLiteral("2.0.0"), QStringLiteral("file:///usr/bin/true"))));
  m_updater->setNotifyOnUpdate(url, true);
  m_updater->setModuleName(url, QStringLiteral("Rocket"));
  m_robot.answer(QMessageBox::Yes);
  m_robot.answer(QMessageBox::Close);

  QVERIFY(check(url));
  QVERIFY(m_updater->getUpdateAvailable(url));
  QVERIFY(m_updater->getDownloadUrl(url).isEmpty());
  QVERIFY(m_desktop.opened.isEmpty());
  QVERIFY(!QDir(folder).exists());
  QCOMPARE(m_robot.texts().size(), 2);
  QVERIFY(m_robot.texts().at(1).contains(QStringLiteral("cannot be downloaded automatically")));
  QVERIFY(m_robot.texts().at(1).contains(QStringLiteral("version 2.0.0 of Rocket")));
}

/**
 * @brief With notifications for every check, "nothing new" is said out loud.
 */
void tst_Updater::upToDateIsAnnouncedWhenAsked()
{
  const QString url = m_http.url(QStringLiteral("/latest.json"));
  Q_UNUSED(prepare(url));
  m_http.serve(QStringLiteral("/latest.json"), appcast(entry(QStringLiteral("1.0.0"))));
  m_updater->setNotifyOnFinish(url, true);
  m_updater->setModuleName(url, QStringLiteral("Rocket"));
  m_robot.answer(QMessageBox::Close);

  QVERIFY(check(url));
  QCOMPARE(m_robot.texts().size(), 1);
  QVERIFY(m_robot.texts().at(0).contains(QStringLiteral("latest version of Rocket")));
}

/**
 * @brief With the downloader off, the download URL goes to the desktop instead.
 */
void tst_Updater::downloadGoesToTheDesktopWithoutTheDownloader()
{
  const QString url      = m_http.url(QStringLiteral("/desktop.json"));
  const QString download = m_http.url(QStringLiteral("/files/c.bin"));
  const QString folder   = prepare(url);
  m_http.serve(QStringLiteral("/desktop.json"), appcast(entry(QStringLiteral("2.0.0"), download)));
  m_updater->setNotifyOnUpdate(url, true);
  m_updater->setDownloaderEnabled(url, false);
  m_robot.answer(QMessageBox::Yes);

  QVERIFY(check(url));
  QCOMPARE(m_desktop.opened, QList<QUrl>{QUrl(download)});
  QCOMPARE(m_http.hits(QStringLiteral("/files/c.bin")), 0);
  QVERIFY(!QDir(folder).exists());
}

//--------------------------------------------------------------------------------------------------
// Downloading
//--------------------------------------------------------------------------------------------------

/**
 * @brief An accepted update is downloaded whole, under its own name, with nothing left over.
 */
void tst_Updater::downloadIsSaved()
{
  const QString url      = m_http.url(QStringLiteral("/save.json"));
  const QString download = m_http.url(QStringLiteral("/files/save.bin"));
  const QString folder   = downloadInto(url, appcast(entry(QStringLiteral("2.0.0"), download)));
  m_http.serve(QStringLiteral("/files/save.bin"), kPayload);

  QSignalSpy saved(m_updater, &QSimpleUpdater::downloadFinished);
  QSignalSpy failed(m_updater, &QSimpleUpdater::downloadFailed);
  QVERIFY(check(url));
  QTRY_COMPARE(saved.count(), 1);

  const QString file = QDir(folder).filePath(QStringLiteral("save.bin"));
  QCOMPARE(saved.at(0).at(0).toString(), url);
  QCOMPARE(QDir::cleanPath(saved.at(0).at(1).toString()), QDir::cleanPath(file));
  QCOMPARE(contentOf(file), kPayload);
  QCOMPARE(QDir(folder).entryList(QDir::Files), QStringList{QStringLiteral("save.bin")});
  QVERIFY(failed.isEmpty());
  QVERIFY(m_desktop.opened.isEmpty());
}

/**
 * @brief The file is named after the path of the URL; a query string is not part of it.
 */
void tst_Updater::downloadNameComesFromTheUrlPath()
{
  const QString url      = m_http.url(QStringLiteral("/query.json"));
  const QString download = m_http.url(QStringLiteral("/files/app-2.0.bin?token=abc/def&x=1"));
  const QString folder   = downloadInto(url, appcast(entry(QStringLiteral("2.0.0"), download)));
  m_http.serve(QStringLiteral("/files/app-2.0.bin"), kPayload);

  QSignalSpy saved(m_updater, &QSimpleUpdater::downloadFinished);
  QVERIFY(check(url));
  QTRY_COMPARE(saved.count(), 1);

  QCOMPARE(QDir(folder).entryList(QDir::Files), QStringList{QStringLiteral("app-2.0.bin")});
}

/**
 * @brief A server may rename the download, but not move it: a name that climbs out of the
 *        folder is cut down to its last component.
 */
void tst_Updater::downloadNameFromTheServerStaysInTheFolder()
{
  const QString url      = m_http.url(QStringLiteral("/renamed.json"));
  const QString download = m_http.url(QStringLiteral("/files/download"));
  const QString folder   = downloadInto(url, appcast(entry(QStringLiteral("2.0.0"), download)));

  HttpResponse response;
  response.body = kPayload;
  response.addHeader("Content-Disposition", "attachment; filename=\"../../escaped.bin\"");
  m_http.serve(QStringLiteral("/files/download"), response);

  QSignalSpy saved(m_updater, &QSimpleUpdater::downloadFinished);
  QVERIFY(check(url));
  QTRY_COMPARE(saved.count(), 1);

  QCOMPARE(QDir(folder).entryList(QDir::Files), QStringList{QStringLiteral("escaped.bin")});
  QCOMPARE(contentOf(QDir(folder).filePath(QStringLiteral("escaped.bin"))), kPayload);
  QVERIFY(!QFile::exists(m_folder.filePath(QStringLiteral("escaped.bin"))));
  QVERIFY(!QFile::exists(QDir(m_folder.path()).filePath(QStringLiteral("../escaped.bin"))));
}

/**
 * @brief A download that has the SHA-256 the definitions promise is kept.
 */
void tst_Updater::downloadWithMatchingChecksumIsKept()
{
  const QString url      = m_http.url(QStringLiteral("/sha-ok.json"));
  const QString download = m_http.url(QStringLiteral("/files/sha-ok.bin"));

  QJsonObject object = entry(QStringLiteral("2.0.0"), download);
  object.insert(QStringLiteral("sha256"), sha256(kPayload).toUpper());
  const QString folder = downloadInto(url, appcast(object));
  m_http.serve(QStringLiteral("/files/sha-ok.bin"), kPayload);

  QSignalSpy saved(m_updater, &QSimpleUpdater::downloadFinished);
  QSignalSpy failed(m_updater, &QSimpleUpdater::downloadFailed);
  QVERIFY(check(url));
  QTRY_COMPARE(saved.count(), 1);

  QVERIFY(failed.isEmpty());
  QCOMPARE(contentOf(QDir(folder).filePath(QStringLiteral("sha-ok.bin"))), kPayload);
}

/**
 * @brief Checksums that do not vouch for the file that arrived.
 */
void tst_Updater::downloadWithWrongChecksumIsDeleted_data()
{
  QTest::addColumn<QString>("checksum");

  QTest::newRow("other-file") << sha256(QByteArrayLiteral("something else"));
  QTest::newRow("not-a-sha256") << "d41d8cd98f00b204e9800998ecf8427e";
  QTest::newRow("words") << "trust me";
}

/**
 * @brief Such a download is deleted and reported; it is never announced as finished.
 */
void tst_Updater::downloadWithWrongChecksumIsDeleted()
{
  QFETCH(QString, checksum);

  const QString tag      = QLatin1String(QTest::currentDataTag());
  const QString url      = m_http.url(QStringLiteral("/sha-%1.json").arg(tag));
  const QString download = m_http.url(QStringLiteral("/files/sha-%1.bin").arg(tag));

  QJsonObject object = entry(QStringLiteral("2.0.0"), download);
  object.insert(QStringLiteral("sha256"), checksum);
  const QString folder = downloadInto(url, appcast(object));
  m_http.serve(QUrl(download).path(), kPayload);

  QSignalSpy saved(m_updater, &QSimpleUpdater::downloadFinished);
  QSignalSpy failed(m_updater, &QSimpleUpdater::downloadFailed);
  QVERIFY(check(url));
  QTRY_COMPARE(failed.count(), 1);

  QCOMPARE(failed.at(0).at(0).toString(), url);
  QVERIFY(failed.at(0).at(1).toString().contains(QStringLiteral("checksum")));
  QVERIFY(saved.isEmpty());
  QVERIFY(QDir(folder).entryList(QDir::Files).isEmpty());
}

/**
 * @brief A download the server refuses is reported with a reason and leaves no file.
 */
void tst_Updater::failedDownloadIsReported()
{
  const QString url      = m_http.url(QStringLiteral("/gone.json"));
  const QString download = m_http.url(QStringLiteral("/files/gone.bin"));
  const QString folder   = downloadInto(url, appcast(entry(QStringLiteral("2.0.0"), download)));

  QSignalSpy saved(m_updater, &QSimpleUpdater::downloadFinished);
  QSignalSpy failed(m_updater, &QSimpleUpdater::downloadFailed);
  QVERIFY(check(url));
  QTRY_COMPARE(failed.count(), 1);

  QCOMPARE(failed.at(0).at(0).toString(), url);
  QVERIFY(!failed.at(0).at(1).toString().isEmpty());
  QVERIFY(saved.isEmpty());
  QVERIFY(QDir(folder).entryList(QDir::Files).isEmpty());
}

/**
 * @brief A download of zero bytes is a failure: there is nothing to install.
 */
void tst_Updater::emptyDownloadIsReported()
{
  const QString url      = m_http.url(QStringLiteral("/hollow.json"));
  const QString download = m_http.url(QStringLiteral("/files/hollow.bin"));
  const QString folder   = downloadInto(url, appcast(entry(QStringLiteral("2.0.0"), download)));
  m_http.serve(QStringLiteral("/files/hollow.bin"), QByteArray());

  QSignalSpy saved(m_updater, &QSimpleUpdater::downloadFinished);
  QSignalSpy failed(m_updater, &QSimpleUpdater::downloadFailed);
  QVERIFY(check(url));
  QTRY_COMPARE(failed.count(), 1);

  QVERIFY(saved.isEmpty());
  QVERIFY(QDir(folder).entryList(QDir::Files).isEmpty());
}

/**
 * @brief Without custom install procedures the library offers to install, and saying OK hands
 *        the downloaded file to the desktop.
 */
void tst_Updater::installerIsOpenedWhenAccepted()
{
  const QString url      = m_http.url(QStringLiteral("/install.json"));
  const QString download = m_http.url(QStringLiteral("/files/installer.bin"));
  const QString folder   = downloadInto(url, appcast(entry(QStringLiteral("2.0.0"), download)));
  m_http.serve(QStringLiteral("/files/installer.bin"), kPayload);
  m_updater->setUseCustomInstallProcedures(url, false);
  m_robot.answer(QMessageBox::Ok);

  QSignalSpy saved(m_updater, &QSimpleUpdater::downloadFinished);
  QVERIFY(check(url));
  QTRY_COMPARE(saved.count(), 1);
  QTRY_COMPARE(m_desktop.opened.size(), 1);

  const QString file = QDir(folder).filePath(QStringLiteral("installer.bin"));
  QCOMPARE(QDir::cleanPath(m_desktop.opened.at(0).toLocalFile()), QDir::cleanPath(file));
  QCOMPARE(contentOf(file), kPayload);
}

/**
 * @brief Saying Cancel to the install prompt opens nothing and keeps the file for later.
 */
void tst_Updater::installerIsKeptWhenDeclined()
{
  const QString url      = m_http.url(QStringLiteral("/later.json"));
  const QString download = m_http.url(QStringLiteral("/files/later.bin"));
  const QString folder   = downloadInto(url, appcast(entry(QStringLiteral("2.0.0"), download)));
  m_http.serve(QStringLiteral("/files/later.bin"), kPayload);
  m_updater->setUseCustomInstallProcedures(url, false);
  m_robot.answer(QMessageBox::Cancel);

  QSignalSpy saved(m_updater, &QSimpleUpdater::downloadFinished);
  QVERIFY(check(url));
  QTRY_COMPARE(saved.count(), 1);
  QTRY_COMPARE(m_robot.pending(), 0);

  QVERIFY(m_desktop.opened.isEmpty());
  QCOMPARE(contentOf(QDir(folder).filePath(QStringLiteral("later.bin"))), kPayload);
}

/**
 * @brief A server that wants a login gets the one the application configured, without a
 *        dialog.
 */
void tst_Updater::credentialsFromSettingsAreUsed()
{
  const QString url      = m_http.url(QStringLiteral("/private.json"));
  const QString download = m_http.url(QStringLiteral("/files/private.bin"));
  const QString folder   = downloadInto(url, appcast(entry(QStringLiteral("2.0.0"), download)));

  HttpResponse response;
  response.body          = kPayload;
  response.authorization = "jane:s3cret";
  m_http.serve(QStringLiteral("/files/private.bin"), response);
  m_updater->setDownloadUserName(url, QStringLiteral("jane"));
  m_updater->setDownloadPassword(url, QStringLiteral("s3cret"));

  QSignalSpy saved(m_updater, &QSimpleUpdater::downloadFinished);
  QVERIFY(check(url));
  QTRY_COMPARE(saved.count(), 1);

  QCOMPARE(m_robot.logins(), 0);
  QCOMPARE(contentOf(QDir(folder).filePath(QStringLiteral("private.bin"))), kPayload);
}

/**
 * @brief Without configured credentials the user is asked, and what is typed is used.
 */
void tst_Updater::credentialsAreAskedForOtherwise()
{
  const QString url      = m_http.url(QStringLiteral("/login.json"));
  const QString download = m_http.url(QStringLiteral("/files/login.bin"));
  const QString folder   = downloadInto(url, appcast(entry(QStringLiteral("2.0.0"), download)));

  HttpResponse response;
  response.body          = kPayload;
  response.authorization = "joe:hunter2";
  m_http.serve(QStringLiteral("/files/login.bin"), response);
  m_robot.logIn(QStringLiteral("joe"), QStringLiteral("hunter2"));

  QSignalSpy saved(m_updater, &QSimpleUpdater::downloadFinished);
  QVERIFY(check(url));
  QTRY_COMPARE(saved.count(), 1);

  QCOMPARE(m_robot.logins(), 1);
  QCOMPARE(contentOf(QDir(folder).filePath(QStringLiteral("login.bin"))), kPayload);
}

//--------------------------------------------------------------------------------------------------
// FTP
//--------------------------------------------------------------------------------------------------

/**
 * @brief Definitions and update both come from an FTP server, logged in anonymously.
 */
void tst_Updater::ftpServesDefinitionsAndDownload()
{
  FtpServer ftp;
  QVERIFY(ftp.listening());

  const QString url      = ftp.url(QStringLiteral("/pub/updates.json"));
  const QString download = ftp.url(QStringLiteral("/pub/app.bin"));
  const QString folder   = prepare(url);
  ftp.serve(QStringLiteral("/pub/updates.json"), appcast(entry(QStringLiteral("2.0.0"), download)));
  ftp.serve(QStringLiteral("/pub/app.bin"), kPayload);
  m_updater->setNotifyOnUpdate(url, true);
  m_updater->setUseCustomInstallProcedures(url, true);
  m_robot.answer(QMessageBox::Yes);

  QSignalSpy saved(m_updater, &QSimpleUpdater::downloadFinished);
  QVERIFY(check(url));
  QVERIFY(m_updater->getUpdateAvailable(url));
  QCOMPARE(m_updater->getDownloadUrl(url), download);
  QTRY_COMPARE(saved.count(), 1);

  QCOMPARE(contentOf(QDir(folder).filePath(QStringLiteral("app.bin"))), kPayload);
  QVERIFY(ftp.commands().contains(QStringLiteral("USER anonymous")));
  QVERIFY(ftp.commands().contains(QStringLiteral("TYPE I")));
  QVERIFY(ftp.commands().contains(QStringLiteral("RETR /pub/app.bin")));
}

/**
 * @brief An FTP server that wants a login gets the configured one.
 */
void tst_Updater::ftpLogsInWithCredentials()
{
  FtpServer ftp;
  ftp.requireLogin("deploy", "pa55word");

  const QString url = ftp.url(QStringLiteral("/updates.json"));
  Q_UNUSED(prepare(url));
  ftp.serve(QStringLiteral("/updates.json"), appcast(entry(QStringLiteral("2.0.0"))));
  m_updater->setDownloadUserName(url, QStringLiteral("deploy"));
  m_updater->setDownloadPassword(url, QStringLiteral("pa55word"));

  QVERIFY(check(url));
  QVERIFY(m_updater->getUpdateAvailable(url));
  QVERIFY(ftp.commands().contains(QStringLiteral("USER deploy")));
  QVERIFY(ftp.commands().contains(QStringLiteral("PASS pa55word")));
}

/**
 * @brief A refused FTP login ends the check with no update.
 */
void tst_Updater::ftpWrongPasswordIsNotAnUpdate()
{
  FtpServer ftp;
  ftp.requireLogin("deploy", "pa55word");

  const QString url = ftp.url(QStringLiteral("/locked.json"));
  Q_UNUSED(prepare(url));
  ftp.serve(QStringLiteral("/locked.json"), appcast(entry(QStringLiteral("2.0.0"))));
  m_updater->setDownloadUserName(url, QStringLiteral("deploy"));
  m_updater->setDownloadPassword(url, QStringLiteral("wrong"));

  QVERIFY(check(url));
  QVERIFY(!m_updater->getUpdateAvailable(url));
  QVERIFY(!ftp.commands().contains(QStringLiteral("RETR /locked.json")));
}

/**
 * @brief An old server with neither EPSV nor SIZE still serves the file, and the address its
 *        PASV reply names, which is not the server's, is not the one that gets connected to.
 */
void tst_Updater::ftpWorksWithoutModernCommands()
{
  FtpServer ftp;
  ftp.setSizeSupported(false);
  ftp.setExtendedPassiveSupported(false);

  const QString url = ftp.url(QStringLiteral("/legacy.json"));
  Q_UNUSED(prepare(url));
  ftp.serve(QStringLiteral("/legacy.json"), appcast(entry(QStringLiteral("2.0.0"))));

  QVERIFY(check(url));
  QVERIFY(m_updater->getUpdateAvailable(url));
  QVERIFY(ftp.commands().contains(QStringLiteral("EPSV")));
  QVERIFY(ftp.commands().contains(QStringLiteral("PASV")));
}

/**
 * @brief A file the FTP server does not have ends the check with no update.
 */
void tst_Updater::ftpMissingFileIsNotAnUpdate()
{
  FtpServer ftp;

  const QString url = ftp.url(QStringLiteral("/nowhere.json"));
  Q_UNUSED(prepare(url));

  QVERIFY(check(url));
  QVERIFY(!m_updater->getUpdateAvailable(url));
}

//--------------------------------------------------------------------------------------------------
// File shares
//--------------------------------------------------------------------------------------------------

/**
 * @brief Definitions and update both sit in a folder, the way they do on a mounted share, and
 *        definitions from there may point at a file next to them.
 */
void tst_Updater::fileShareServesDefinitionsAndDownload()
{
  QTemporaryDir share;
  QVERIFY(share.isValid());

  const QString url =
    QUrl::fromLocalFile(share.filePath(QStringLiteral("updates.json"))).toString();
  const QString download =
    QUrl::fromLocalFile(share.filePath(QStringLiteral("app.bin"))).toString();
  const QString folder = prepare(url);
  QVERIFY(writeFile(share.filePath(QStringLiteral("app.bin")), kPayload));
  QVERIFY(writeFile(share.filePath(QStringLiteral("updates.json")),
                    appcast(entry(QStringLiteral("2.0.0"), download))));
  m_updater->setNotifyOnUpdate(url, true);
  m_updater->setUseCustomInstallProcedures(url, true);
  m_robot.answer(QMessageBox::Yes);

  QSignalSpy saved(m_updater, &QSimpleUpdater::downloadFinished);
  QVERIFY(check(url));
  QCOMPARE(m_updater->getDownloadUrl(url), download);
  QTRY_COMPARE(saved.count(), 1);

  QCOMPARE(contentOf(QDir(folder).filePath(QStringLiteral("app.bin"))), kPayload);
  QCOMPARE(contentOf(share.filePath(QStringLiteral("app.bin"))), kPayload);
}

/**
 * @brief A plain absolute path works where a file URL does.
 */
void tst_Updater::plainPathIsReadAsAFile()
{
  QTemporaryDir share;
  QVERIFY(share.isValid());

  const QString url = share.filePath(QStringLiteral("updates.json"));
  Q_UNUSED(prepare(url));
  QVERIFY(writeFile(
    url, appcast(entry(QStringLiteral("2.0.0"), share.filePath(QStringLiteral("app.bin"))))));

  QVERIFY(check(url));
  QVERIFY(m_updater->getUpdateAvailable(url));
  QCOMPARE(m_updater->getDownloadUrl(url), share.filePath(QStringLiteral("app.bin")));
}

/**
 * @brief Definitions from a trusted place may send the download over cleartext, as they always
 *        could, with or without a SHA-256. The library warns about the missing one in the log.
 */
void tst_Updater::trustedDefinitionsMayNameACleartextDownload()
{
  QTemporaryDir share;
  QVERIFY(share.isValid());

  const QString url =
    QUrl::fromLocalFile(share.filePath(QStringLiteral("updates.json"))).toString();
  const QString download = m_http.url(QStringLiteral("/files/mirror.bin"));
  const QString folder   = prepare(url);
  m_http.serve(QStringLiteral("/files/mirror.bin"), kPayload);
  QVERIFY(writeFile(share.filePath(QStringLiteral("updates.json")),
                    appcast(entry(QStringLiteral("2.0.0"), download))));
  m_updater->setNotifyOnUpdate(url, true);
  m_updater->setUseCustomInstallProcedures(url, true);
  m_robot.answer(QMessageBox::Yes);

  QSignalSpy saved(m_updater, &QSimpleUpdater::downloadFinished);
  QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("has no sha256")));
  QVERIFY(check(url));
  QCOMPARE(m_updater->getDownloadUrl(url), download);
  QTRY_COMPARE(saved.count(), 1);
  QCOMPARE(contentOf(QDir(folder).filePath(QStringLiteral("mirror.bin"))), kPayload);
}

//--------------------------------------------------------------------------------------------------
// Corners
//--------------------------------------------------------------------------------------------------

/**
 * @brief A mandatory update says so when it asks to download and again when it asks to
 *        install. Both prompts are accepted here: backing out would close the application.
 */
void tst_Updater::mandatoryUpdateSaysSoInEveryPrompt()
{
  const QString url      = m_http.url(QStringLiteral("/must.json"));
  const QString download = m_http.url(QStringLiteral("/files/must.bin"));

  QJsonObject object = entry(QStringLiteral("2.0.0"), download);
  object.insert(QStringLiteral("mandatory-update"), true);
  const QString folder = downloadInto(url, appcast(object));
  m_http.serve(QStringLiteral("/files/must.bin"), kPayload);
  m_updater->setUseCustomInstallProcedures(url, false);
  m_robot.answer(QMessageBox::Ok);

  QSignalSpy saved(m_updater, &QSimpleUpdater::downloadFinished);
  QVERIFY(check(url));
  QTRY_COMPARE(saved.count(), 1);
  QTRY_COMPARE(m_desktop.opened.size(), 1);

  QCOMPARE(m_robot.texts().size(), 2);
  QVERIFY(m_robot.texts().at(0).contains(QStringLiteral("mandatory update")));
  QVERIFY(m_robot.texts().at(1).contains(QStringLiteral("mandatory update")));
  QCOMPARE(contentOf(QDir(folder).filePath(QStringLiteral("must.bin"))), kPayload);
}

/**
 * @brief A check the library cannot even start, because it does not speak the scheme, still
 *        finishes, and asking again while it is pending reports once.
 */
void tst_Updater::unsupportedCheckCanBeRepeated()
{
  const QString url = QStringLiteral("gopher://example.com/updates.json");
  Q_UNUSED(prepare(url));

  m_updater->checkForUpdates(url);
  QVERIFY(check(url));
  QVERIFY(!m_updater->getUpdateAvailable(url));
}

/**
 * @brief Definitions on a share that is not mounted end the check with no update. Windows
 *        reads a share directly and would wait for a server that does not exist.
 */
void tst_Updater::unmountedShareIsNotAnUpdate()
{
#ifdef Q_OS_WIN
  QSKIP("Windows resolves a share without looking at what is mounted");
#else
  const QString url = QStringLiteral("smb://qsu-no-such-server.invalid/updates/updates.json");
  Q_UNUSED(prepare(url));

  QVERIFY(check(url));
  QVERIFY(!m_updater->getUpdateAvailable(url));
#endif
}

/**
 * @brief A download URL that ends in a folder names no file, so the library picks a name.
 */
void tst_Updater::downloadWithoutANameGetsOne()
{
  const QString url      = m_http.url(QStringLiteral("/nameless.json"));
  const QString download = m_http.url(QStringLiteral("/files/latest/"));
  const QString folder   = downloadInto(url, appcast(entry(QStringLiteral("2.0.0"), download)));
  m_http.serve(QStringLiteral("/files/latest/"), kPayload);

  QSignalSpy saved(m_updater, &QSimpleUpdater::downloadFinished);
  QVERIFY(check(url));
  QTRY_COMPARE(saved.count(), 1);

  QCOMPARE(QDir(folder).entryList(QDir::Files), QStringList{QStringLiteral("QSU_Update.bin")});
  QCOMPARE(contentOf(QDir(folder).filePath(QStringLiteral("QSU_Update.bin"))), kPayload);
}

/**
 * @brief A download that pauses for longer than a second, long enough for the dialog to
 *        estimate the time that remains, is written piece by piece and ends up whole. The
 *        second piece is sent after a pause because Qt reports progress at intervals.
 */
void tst_Updater::slowDownloadIsSavedWhole()
{
  const QString url      = m_http.url(QStringLiteral("/slow.json"));
  const QString download = m_http.url(QStringLiteral("/files/slow.bin"));
  const QString folder   = downloadInto(url, appcast(entry(QStringLiteral("2.0.0"), download)));
  const QString part     = QDir(folder).filePath(QStringLiteral("slow.bin.part"));

  HttpResponse response;
  response.body      = kPayload;
  response.holdAfter = 4;
  m_http.serve(QStringLiteral("/files/slow.bin"), response);

  QSignalSpy saved(m_updater, &QSimpleUpdater::downloadFinished);
  QVERIFY(check(url));
  QTRY_COMPARE(m_http.hits(QStringLiteral("/files/slow.bin")), 1);
  QTest::qWait(300);
  m_http.trickle(4);
  QTRY_COMPARE(contentOf(part), kPayload.left(8));
  QVERIFY(saved.isEmpty());

  QTest::qWait(1100);
  m_http.release();
  QTRY_COMPARE(saved.count(), 1);

  QVERIFY(!QFile::exists(part));
  QCOMPARE(contentOf(QDir(folder).filePath(QStringLiteral("slow.bin"))), kPayload);
}

/**
 * @brief The Stop button asks before it stops a running download. Saying no keeps it going;
 *        saying yes removes the partial file, closes the window and reports nothing.
 */
void tst_Updater::stoppedDownloadLeavesNothingBehind()
{
  const QWidgetList before = QApplication::topLevelWidgets();
  const QString url        = m_http.url(QStringLiteral("/stop.json"));
  const QString download   = m_http.url(QStringLiteral("/files/stop.bin"));
  const QString folder     = downloadInto(url, appcast(entry(QStringLiteral("2.0.0"), download)));
  const QString part       = QDir(folder).filePath(QStringLiteral("stop.bin.part"));

  HttpResponse response;
  response.body      = kPayload;
  response.holdAfter = 4;
  m_http.serve(QStringLiteral("/files/stop.bin"), response);

  QSignalSpy saved(m_updater, &QSimpleUpdater::downloadFinished);
  QSignalSpy failed(m_updater, &QSimpleUpdater::downloadFailed);
  QVERIFY(check(url));
  QTRY_COMPARE(m_http.hits(QStringLiteral("/files/stop.bin")), 1);
  QTest::qWait(300);
  m_http.trickle(4);
  QTRY_VERIFY(QFile::exists(part));

  QWidget* window = downloadWindow(before);
  QVERIFY(window);
  auto* stop = window->findChild<QPushButton*>(QStringLiteral("stopButton"));
  QVERIFY(stop);

  m_robot.answer(QMessageBox::No);
  stop->click();
  QVERIFY(QFile::exists(part));
  QVERIFY(window->isVisible());

  m_robot.answer(QMessageBox::Yes);
  stop->click();
  QVERIFY(!QFile::exists(part));
  QVERIFY(!window->isVisible());

  m_http.release();
  QTest::qWait(200);
  QVERIFY(saved.isEmpty());
  QVERIFY(failed.isEmpty());
  QVERIFY(QDir(folder).entryList(QDir::Files).isEmpty());
}

/**
 * @brief A user who cancels the login dialog gets a failed download, not a dialog that waits
 *        forever.
 */
void tst_Updater::refusedLoginFailsTheDownload()
{
  const QString url      = m_http.url(QStringLiteral("/nologin.json"));
  const QString download = m_http.url(QStringLiteral("/files/nologin.bin"));
  const QString folder   = downloadInto(url, appcast(entry(QStringLiteral("2.0.0"), download)));

  HttpResponse response;
  response.body          = kPayload;
  response.authorization = "joe:hunter2";
  m_http.serve(QStringLiteral("/files/nologin.bin"), response);
  m_robot.refuseLogin();

  QSignalSpy saved(m_updater, &QSimpleUpdater::downloadFinished);
  QSignalSpy failed(m_updater, &QSimpleUpdater::downloadFailed);
  QVERIFY(check(url));
  QTRY_COMPARE(failed.count(), 1);

  QCOMPARE(m_robot.logins(), 1);
  QVERIFY(saved.isEmpty());
  QVERIFY(QDir(folder).entryList(QDir::Files).isEmpty());
}

/**
 * @brief The Open button of a download the user kept for later says so when the file has
 *        gone in the meantime, and hands nothing to the desktop.
 */
void tst_Updater::missingInstallerIsReported()
{
  const QWidgetList before = QApplication::topLevelWidgets();
  const QString url        = m_http.url(QStringLiteral("/vanished.json"));
  const QString download   = m_http.url(QStringLiteral("/files/vanished.bin"));
  const QString folder     = downloadInto(url, appcast(entry(QStringLiteral("2.0.0"), download)));
  const QString file       = QDir(folder).filePath(QStringLiteral("vanished.bin"));
  m_http.serve(QStringLiteral("/files/vanished.bin"), kPayload);
  m_updater->setUseCustomInstallProcedures(url, false);
  m_robot.answer(QMessageBox::Cancel);

  QSignalSpy saved(m_updater, &QSimpleUpdater::downloadFinished);
  QVERIFY(check(url));
  QTRY_COMPARE(saved.count(), 1);
  QTRY_COMPARE(m_robot.pending(), 0);
  QVERIFY(QFile::remove(file));

  QWidget* window = downloadWindow(before);
  QVERIFY(window);
  auto* open = window->findChild<QPushButton*>(QStringLiteral("openButton"));
  QVERIFY(open);
  QVERIFY(open->isEnabled());

  m_robot.answer(QMessageBox::Ok);
  m_robot.answer(QMessageBox::Close);
  open->click();

  QCOMPARE(m_robot.texts().size(), 4);
  QVERIFY(m_robot.texts().at(3).contains(QStringLiteral("Cannot find downloaded update")));
  QVERIFY(m_desktop.opened.isEmpty());
}

/**
 * @brief Ways the download folder can be in the way, and the reason the library gives.
 */
void tst_Updater::diskTroubleFailsTheDownload_data()
{
  QTest::addColumn<QString>("reason");

  QTest::newRow("folder") << "Cannot create the folder";
  QTest::newRow("part") << "Cannot write the update";
  QTest::newRow("target") << "Cannot replace the existing file";
}

/**
 * @brief A download folder that cannot be made, a partial file that cannot be written and a
 *        final name that is taken by a folder each fail the download with a reason, and none
 *        of them leaves a file behind.
 */
void tst_Updater::diskTroubleFailsTheDownload()
{
  QFETCH(QString, reason);

  const QString tag      = QString::fromLatin1(QTest::currentDataTag());
  const QString url      = m_http.url(QStringLiteral("/disk-%1.json").arg(tag));
  const QString download = m_http.url(QStringLiteral("/files/disk.bin"));
  const QString folder   = downloadInto(url, appcast(entry(QStringLiteral("2.0.0"), download)));
  m_http.serve(QStringLiteral("/files/disk.bin"), kPayload);

  QVERIFY(QDir().mkpath(folder));
  if (tag == QLatin1String("folder")) {
    QVERIFY(writeFile(QDir(folder).filePath(QStringLiteral("blocker")), kPayload));
    m_updater->setDownloadDir(url, QDir(folder).filePath(QStringLiteral("blocker/inside")));
  }

  if (tag == QLatin1String("part"))
    QVERIFY(QDir(folder).mkpath(QStringLiteral("disk.bin.part")));

  if (tag == QLatin1String("target"))
    QVERIFY(QDir(folder).mkpath(QStringLiteral("disk.bin/inside")));

  QSignalSpy saved(m_updater, &QSimpleUpdater::downloadFinished);
  QSignalSpy failed(m_updater, &QSimpleUpdater::downloadFailed);
  QVERIFY(check(url));
  QTRY_COMPARE(failed.count(), 1);

  QVERIFY2(failed.at(0).at(1).toString().contains(reason),
           qPrintable(failed.at(0).at(1).toString()));
  QVERIFY(saved.isEmpty());
  QVERIFY(!QFile::exists(QDir(folder).filePath(QStringLiteral("disk.bin.part")))
          || tag == QLatin1String("part"));
}

/**
 * @brief Servers that do not follow the script: what they say, and whether the definitions
 *        still arrive. An answer is written "VERB=reply".
 */
void tst_Updater::ftpServerMisbehaving_data()
{
  QTest::addColumn<QByteArray>("greeting");
  QTest::addColumn<QStringList>("answers");
  QTest::addColumn<bool>("update");

  const QByteArray ready    = "220 Ready\r\n";
  const QString deadPassive = QStringLiteral("EPSV=229 Entering Extended Passive Mode (|||%1|)");

  QTest::newRow("please wait") << QByteArray("120 In a minute\r\n") + ready << QStringList()
                               << true;
  QTest::newRow("chatty greeting")
    << QByteArray("220-Welcome\r\n").repeated(200) + ready << QStringList() << true;
  QTest::newRow("too busy") << QByteArray("421 Too many users\r\n") << QStringList() << false;
  QTest::newRow("endless line") << QByteArray(8192, 'x') << QStringList() << false;
  QTest::newRow("no passive mode")
    << ready << QStringList{QStringLiteral("EPSV=500 No"), QStringLiteral("PASV=500 No")} << false;
  QTest::newRow("no data port") << ready << QStringList{QStringLiteral("EPSV=229 Entering (soon)")}
                                << false;
  QTest::newRow("dead data port") << ready << QStringList{deadPassive.arg(closedPort())} << false;
  QTest::newRow("cut off") << ready << QStringList{QStringLiteral("SIZE=213 999999")} << false;
}

/**
 * @brief A server that is slow or chatty still serves the definitions; one that refuses,
 *        rambles, offers no data connection or sends less than it announced ends the check
 *        with no update, and never leaves it hanging.
 */
void tst_Updater::ftpServerMisbehaving()
{
  QFETCH(QByteArray, greeting);
  QFETCH(QStringList, answers);
  QFETCH(bool, update);

  FtpServer ftp;
  QVERIFY(ftp.listening());
  ftp.setGreeting(greeting);
  for (const QString& answer : std::as_const(answers))
    ftp.answer(answer.section(QLatin1Char('='), 0, 0).toLatin1(),
               answer.section(QLatin1Char('='), 1).toLatin1());

  const QString path =
    QStringLiteral("/odd-%1.json")
      .arg(QString::fromLatin1(QTest::currentDataTag()).remove(QLatin1Char(' ')));
  const QString url = ftp.url(path);
  Q_UNUSED(prepare(url));
  ftp.serve(path, appcast(entry(QStringLiteral("2.0.0"))));

  QVERIFY(check(url));
  QCOMPARE(m_updater->getUpdateAvailable(url), update);
}

/**
 * @brief An FTP address nobody listens on ends the check with no update.
 */
void tst_Updater::ftpNobodyListeningIsNotAnUpdate()
{
  const QString url = QStringLiteral("ftp://127.0.0.1:%1/updates.json").arg(closedPort());
  Q_UNUSED(prepare(url));

  QVERIFY(check(url));
  QVERIFY(!m_updater->getUpdateAvailable(url));
}

/**
 * @brief Runs the suite without a display and without native dialogs, with assertions that
 *        recover instead of aborting, under a name and version the defaults can be checked
 *        against.
 */
int main(int argc, char* argv[])
{
  if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM"))
    qputenv("QT_QPA_PLATFORM", "offscreen");

  qputenv("QSU_ASSERT_NONFATAL", "1");

  QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
  QApplication app(argc, argv);
  QCoreApplication::setApplicationName(QStringLiteral("tst_updater"));
  QCoreApplication::setApplicationVersion(QStringLiteral("1.0.0"));

  tst_Updater suite;
  return QTest::qExec(&suite, argc, argv);
}

#include "tst_updater.moc"
