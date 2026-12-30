/*
 * Copyright (c) 2014-2026 Alex Spataru <alex_spataru@outlook.com>
 *
 * SPDX-License-Identifier: MIT
 */

#include <QSimpleUpdater.h>

#include <QStringList>
#include <QTest>

/**
 * @brief Pins down what "newer" means: QSimpleUpdater::compareVersions() decides whether a
 *        user is offered an update, so every rule it follows has a row here.
 */
class tst_Versioning : public QObject {
  Q_OBJECT

private slots:
  void comparison_data();
  void comparison();
  void orderIsTotal();
};

/**
 * @brief Adds one row: is @p remote newer than @p local?
 */
static void row(const char* remote, const char* local, const bool newer)
{
  const QByteArray name = QByteArray(remote) + " vs " + local;
  QTest::newRow(name.constData()) << QString::fromLatin1(remote) << QString::fromLatin1(local)
                                  << newer;
}

/**
 * @brief The rules, one group after another: equal versions, the three numbers, the "v"
 *        prefix, short forms, pre-releases against releases and against each other, and text
 *        that is no version at all.
 */
void tst_Versioning::comparison_data()
{
  QTest::addColumn<QString>("remote");
  QTest::addColumn<QString>("local");
  QTest::addColumn<bool>("newer");

  row("0.0.1", "0.0.1", false);
  row("0.0.1", "v0.0.1", false);
  row("v0.0.1", "0.0.1", false);
  row("v0.0.1", "v0.0.1", false);
  row("1.0", "1.0.0", false);
  row("1", "1.0.0", false);
  row("1.0.0", "1", false);

  row("0.0.2", "0.0.1", true);
  row("v0.0.2", "0.0.1", true);
  row("0.0.2", "v0.0.1", true);
  row("0.0.1", "0.0.2", false);
  row("0.0.8", "0.0.2", true);
  row("v0.0.9", "0.0.8", true);
  row("v0.0.12", "v0.0.2", true);
  row("v0.0.112", "v0.0.2", true);
  row("0.0.2", "0.0.12", false);

  row("0.1.2", "0.0.8", true);
  row("v0.1.2", "v0.0.8", true);
  row("0.0.8", "0.1.2", false);
  row("v0.0.8", "v0.1.2", false);
  row("0.10.0", "0.9.0", true);
  row("0.9.0", "0.10.0", false);

  row("1.0.2", "0.9.8", true);
  row("1.1.2", "v0.7.8", true);
  row("v2.0.2", "1.9.8", true);
  row("2", "1.9.9", true);
  row("1.9.9", "2", false);
  row("10.0.0", "9.99.99", true);
  row("v100.2$.2", "v100.1.8", true);

  row("v1.0.0", "v1.0.0-alpha1", true);
  row("v1.0.0", "v1.0.0-alpha18", true);
  row("v1.0.0", "v1.0.0-beta0", true);
  row("v1.0.0", "v1.0.0-rc", true);
  row("v1.0.0", "v1.0.0-rc1", true);
  row("v1.0.0-alpha1", "v1.0.0", false);
  row("v1.0.0-alpha1000", "v1.0.0", false);
  row("v1.0.0-rc9", "v1.0.0", false);
  row("v1.0.0", "v0.1.0-beta9999", true);
  row("v1.0.0", "v2.0.0-beta9999", false);
  row("v1.0.1-alpha1", "v1.0.0", true);

  row("v1.0.0-alpha2", "v1.0.0-alpha1", true);
  row("v1.0.0-alpha1", "v1.0.0-alpha2", false);
  row("v1.0.0-alpha10", "v1.0.0-alpha2", true);
  row("v1.0.0-alpha2", "v1.0.0-alpha10", false);
  row("v1.0.0-alpha1", "v1.0.0-alpha19", false);
  row("v1.0.0-rc10", "v1.0.0-rc9", true);
  row("v1.0.0-rc9", "v1.0.0-rc10", false);
  row("v1.0.0-rc1", "v1.0.0-rc1", false);
  row("v1.0.0-rc2", "v1.0.0-rc1", true);

  row("v1.0.0-beta", "v1.0.0-alpha1", true);
  row("v1.0.0-beta0", "v1.0.0-alpha1", true);
  row("v1.0.0-beta2", "v1.0.0-alpha1", true);
  row("v1.0.0-beta19", "v1.0.0-alpha9999", true);
  row("v1.0.0-alpha1", "v1.0.0-beta2", false);
  row("v1.0.0-alpha9999", "v1.0.0-beta19", false);
  row("v1.0.0-rc1", "v1.0.0-alpha200", true);
  row("v1.0.0-rc1", "v1.0.0-beta2000", true);
  row("v1.0.0-alpha200", "v1.0.0-rc1", false);
  row("v1.0.0-beta2000", "v1.0.0-rc1", false);

  row("", "1.0.0", false);
  row("1.0.0", "", false);
  row("", "", false);
  row("latest", "1.0.0", false);
  row("2.0.0", "unknown", false);
}

/**
 * @brief Checks one row.
 */
void tst_Versioning::comparison()
{
  QFETCH(QString, remote);
  QFETCH(QString, local);
  QFETCH(bool, newer);

  QCOMPARE(QSimpleUpdater::compareVersions(remote, local), newer);
}

/**
 * @brief Walks a list of versions sorted oldest first and checks every pair: the later one is
 *        newer, the earlier one is not, and no version is newer than itself. A rule that
 *        contradicted another would show up as a pair that fails in one direction.
 */
void tst_Versioning::orderIsTotal()
{
  const QStringList ordered = {
    QStringLiteral("0.0.1"),
    QStringLiteral("0.0.2"),
    QStringLiteral("0.0.12"),
    QStringLiteral("0.1.0"),
    QStringLiteral("1.0.0-alpha1"),
    QStringLiteral("1.0.0-alpha2"),
    QStringLiteral("1.0.0-alpha10"),
    QStringLiteral("1.0.0-beta"),
    QStringLiteral("1.0.0-beta2"),
    QStringLiteral("1.0.0-rc1"),
    QStringLiteral("1.0.0-rc10"),
    QStringLiteral("1.0.0"),
    QStringLiteral("1.0.1"),
    QStringLiteral("2.0.0"),
    QStringLiteral("10.0.0"),
  };

  for (int newer = 0; newer < ordered.size(); ++newer) {
    QVERIFY2(!QSimpleUpdater::compareVersions(ordered.at(newer), ordered.at(newer)),
             qPrintable(ordered.at(newer)));

    for (int older = 0; older < newer; ++older) {
      const QString pair = ordered.at(newer) + QStringLiteral(" over ") + ordered.at(older);
      QVERIFY2(QSimpleUpdater::compareVersions(ordered.at(newer), ordered.at(older)),
               qPrintable(pair));
      QVERIFY2(!QSimpleUpdater::compareVersions(ordered.at(older), ordered.at(newer)),
               qPrintable(pair));
    }
  }
}

QTEST_APPLESS_MAIN(tst_Versioning)
#include "tst_versioning.moc"
