#include "fake_rclone_release.h"
#include "winfsp_floor.h"
#include "winfsp_installer.h"

#include <QAbstractButton>
#include <QApplication>
#include <QDate>
#include <QFile>
#include <QMessageBox>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <cstring>

// The WinFsp check used to warn only at 2.1.25156 and older and recommend
// 2026 Beta1, which lacks CVE-2026-7162 and seven later fixes. Pin the floor
// against each published build, the shape of the warning and where it sends
// people.
class WinFspFloorTest : public QObject {
  Q_OBJECT

private:
  QTemporaryDir mDir;

private slots:
  void initTestCase() {
    // The download reads the saved proxy, so its settings are this test's own.
    QVERIFY(mDir.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                       mDir.path());
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setOrganizationName(QStringLiteral("rbng-test"));
    QCoreApplication::setApplicationName(QStringLiteral("winfsp_floor_test"));
  }

  void warnsBelowTheFloor_data() {
    QTest::addColumn<QString>("version");
    QTest::addColumn<bool>("warns");
    // GetFileVersionInfo reports four parts, so the rows use that form.
    QTest::newRow("2.0 (WinFsp 2023)") << "2.0.23075.0" << true;
    // WinFsp 2025, the stable before 2026. None of the 2026 fixes.
    QTest::newRow("2.1.25156 stable") << "2.1.25156.0" << true;
    // 2026 Beta1: CVE-2026-3006 only.
    QTest::newRow("2.2.26112 Beta1") << "2.2.26112.0" << true;
    // 2026 Beta2: adds CVE-2026-7162.
    QTest::newRow("2.2.26183 Beta2") << "2.2.26183.0" << true;
    QTest::newRow("2.2.26194 Beta3") << "2.2.26194.0" << true;
    // 2026 Beta4: two more fixes, five still missing.
    QTest::newRow("2.2.26215 Beta4") << "2.2.26215.0" << true;
    // 2026 Beta5: four more fixes, one still missing.
    QTest::newRow("2.2.26286 Beta5") << "2.2.26286.0" << true;
    // WinFsp 2026, the stable release: every published fix.
    QTest::newRow("2.2.26323 stable") << "2.2.26323.0" << false;
    QTest::newRow("three parts") << "2.2.26323" << false;
    QTest::newRow("later build") << "2.2.26330.0" << false;
    QTest::newRow("next release") << "2.3.0.0" << false;
  }

  void warnsBelowTheFloor() {
    QFETCH(QString, version);
    QFETCH(bool, warns);
    QCOMPARE(WinFspFloor::IsBelowFloor(version), warns);
  }

  void staysQuietWhenTheVersionIsUnknown() {
    // windowsFileVersion returns an empty string when the DLL has no
    // version resource.
    QVERIFY(!WinFspFloor::IsBelowFloor(QString()));
    QVERIFY(!WinFspFloor::IsBelowFloor("  "));
    QVERIFY(!WinFspFloor::IsBelowFloor("unknown"));
    // A zeroed version resource reads as all zeros. That's not a build.
    QVERIFY(!WinFspFloor::IsBelowFloor("0.0.0.0"));
    QVERIFY(!WinFspFloor::IsBelowFloor("0"));
    // A real build with zero parts still counts.
    QVERIFY(WinFspFloor::IsBelowFloor("0.0.0.1"));
  }

  void warningNamesTheFixesAndTheBuild() {
    const QString text = WinFspFloor::Warning("2.2.26112.0");
    QVERIFY(text.contains("2.2.26112.0"));
    QVERIFY(text.contains("CVE-2026-3006"));
    QVERIFY(text.contains("CVE-2026-7162"));
    QVERIFY(text.contains("seven more"));
    QVERIFY(text.contains(WinFspFloor::kMinimumVersion));
    QVERIFY(text.contains("WinFsp 2026"));
    QCOMPARE(QString(WinFspFloor::kRecommendedRelease), QString("WinFsp 2026"));
    QVERIFY(text.contains(WinFspFloor::kDownloadUrl));
    QCOMPARE(QString(WinFspFloor::kDownloadUrl),
             QString("https://github.com/winfsp/winfsp/releases/tag/v2.2"));
    // WinFsp 2026 is a normal release now, and winget installs it.
    QVERIFY(text.contains("winget"));
    QVERIFY(!text.contains("marked as a beta"));
    // The old text sent people to Beta1, which is still below the floor.
    QVERIFY(!text.contains("Beta1 or newer"));
  }

  void installAdviceNamesTheStableBuild() {
    const QString text = WinFspFloor::InstallAdvice();
    QVERIFY(text.contains("WinFsp 2026"));
    QVERIFY(text.contains(WinFspFloor::kDownloadUrl));
    QVERIFY(text.contains("winget"));
    QVERIFY(!text.contains("beta", Qt::CaseInsensitive));
    QVERIFY(!text.contains("WinFsp 2025"));
  }

  void theRecordedInstallFolderIsCheckedFirst() {
    // WinFsp installed somewhere else used to count as not installed.
    const QStringList custom =
        WinFspFloor::DllCandidates("D:\\Tools\\WinFsp\\");
    QCOMPARE(custom.first(), QString("D:/Tools/WinFsp/bin/winfsp-x64.dll"));
    QCOMPARE(custom.size(), 4);
    QVERIFY(custom.contains("C:/Program Files (x86)/WinFsp/bin/winfsp-x64.dll"));

    const QStringList defaults = WinFspFloor::DllCandidates(QString());
    QCOMPARE(defaults,
             (QStringList{"C:/Program Files (x86)/WinFsp/bin/winfsp-x64.dll",
                          "C:/Program Files/WinFsp/bin/winfsp-x64.dll",
                          "C:/Windows/System32/winfsp-x64.dll"}));
    QCOMPARE(WinFspFloor::DllCandidates("C:\\Program Files (x86)\\WinFsp\\"),
             defaults);
    QCOMPARE(WinFspFloor::DllCandidates("c:\\program files (x86)\\winfsp\\")
                 .size(),
             3);
  }

  void theInstallFolderComesFromTheRegistry() {
#if defined(Q_OS_WIN32)
    // Decide whether WinFsp is installed without the reader under test, so
    // a read that comes back empty fails instead of skipping. The installer
    // always records its folder.
    if (!QFileInfo::exists(
            "C:/Program Files (x86)/WinFsp/bin/winfsp-x64.dll")) {
      QSKIP("WinFsp isn't installed in its default folder on this computer");
    }
    const QString dir = WinFspFloor::InstallDirFromRegistry();
    QVERIFY2(!dir.isEmpty(), "WinFsp is installed but its folder wasn't read");
    QVERIFY2(QFileInfo(dir).isDir(), qPrintable(dir));
    QVERIFY2(QFileInfo::exists(WinFspFloor::DllCandidates(dir).first()),
             qPrintable(dir));
#else
    QSKIP("WinFsp is Windows only");
#endif
  }

  void installsWinFspOnlyWhenItsSignatureIsGood_data() {
#if defined(Q_OS_WIN32)
    QTest::addColumn<QString>("publisher");
    QTest::addColumn<bool>("changed");
    QTest::addColumn<int>("exitCode");
    QTest::addColumn<QString>("problem");
    const QString microsoft = QStringLiteral("Microsoft Corporation");
    QTest::newRow("installed") << microsoft << false << 0 << QString();
    QTest::newRow("restart needed") << microsoft << false << 3010 << QString();
    QTest::newRow("cancelled in the installer")
        << microsoft << false << 1602 << QStringLiteral("was cancelled");
    QTest::newRow("signed by someone else")
        << QString::fromLatin1(WinFspInstaller::kPublisher) << false << 0
        << QStringLiteral("signed by \"Microsoft Corporation\"");
    QTest::newRow("changed after signing")
        << microsoft << true << 0 << QStringLiteral("changed after");
    // The real release from GitHub, up to the point of installing it.
    if (qEnvironmentVariableIsSet("RCLONE_BROWSER_TEST_LIVE_WINFSP")) {
      QTest::newRow("the real one")
          << QString::fromLatin1(WinFspInstaller::kPublisher) << false << 0
          << QString();
    }
#endif
  }

  // This program stands in for Windows Installer (see main), and a Microsoft
  // DLL for the MSI, since it carries a signature of its own.
  void installsWinFspOnlyWhenItsSignatureIsGood() {
#if !defined(Q_OS_WIN32)
    QSKIP("WinFsp is Windows only");
#else
    QFETCH(QString, publisher);
    QFETCH(bool, changed);
    QFETCH(int, exitCode);
    QFETCH(QString, problem);

    WinFspInstaller::Source source;
    source.publisher = publisher;
    source.installer = QCoreApplication::applicationFilePath();
    FakeRelease release;
    const bool live = QString(QTest::currentDataTag()) == "the real one";
    if (!live) {
      QFile signedFile(
          QStringLiteral("C:/Windows/System32/vcruntime140.dll"));
      if (!signedFile.open(QIODevice::ReadOnly)) {
        QSKIP("the Visual C++ runtime isn't installed");
      }
      QByteArray msi = signedFile.readAll();
      if (changed) {
        const qsizetype middle = msi.size() / 2;
        msi[middle] = static_cast<char>(msi.at(middle) ^ 1);
      }
      release.serve("/files/winfsp.msi", msi);
      release.serve(
          "/latest",
          QString(R"({"tag_name": "v2.2", "assets": [
            {"name": "winfsp-tests-2.2.26323.zip",
             "browser_download_url": "%1/files/tests.zip"},
            {"name": "winfsp-2.2.26323.msi",
             "browser_download_url": "%1/files/winfsp.msi"}]})")
              .arg(release.base().toString())
              .toUtf8());
      source.release = QUrl(release.base().toString() + "/latest");
    }

    const QString log = mDir.filePath("installer.txt");
    QFile::remove(log);
    qputenv("RB_INSTALLER_LOG", QFile::encodeName(log));
    qputenv("RB_INSTALLER_EXIT", QByteArray::number(exitCode));

    QStringList boxes;
    QTimer answer;
    connect(&answer, &QTimer::timeout, this, [&boxes]() {
      auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
      if (box == nullptr) {
        return;
      }
      boxes << box->text();
      for (QAbstractButton *button : box->buttons()) {
        if (button->text() == "Install WinFsp") {
          button->click();
          return;
        }
      }
      box->close();
    });
    answer.start(50);

    int installed = 0;
    WinFspInstaller::Offer(nullptr, source, [&installed]() { ++installed; });
    // Qt waits twice as long again after a miss, and a test gets 5 minutes.
    QTRY_VERIFY_WITH_TIMEOUT(installed > 0 || boxes.size() > 1, 60000);
    QCOMPARE(boxes.size(), problem.isEmpty() ? 1 : 2);
    QCOMPARE(installed, problem.isEmpty() ? 1 : 0);
    QVERIFY2(boxes.last().contains(problem), qPrintable(boxes.last()));

    // The installer runs only for a file that passed, and nothing can change
    // the file while it does.
    QFile seen(log);
    const bool ran = seen.open(QIODevice::ReadOnly);
    QCOMPARE(ran, problem.isEmpty() || exitCode != 0);
    if (ran) {
      const QStringList lines =
          QString::fromUtf8(seen.readAll()).split('\n', Qt::SkipEmptyParts);
      QCOMPARE(lines.size(), 5);
      QCOMPARE(lines.at(0), QString("/i"));
      QVERIFY2(QRegularExpression(R"(\\winfsp-2\.\d+\.\d+\.msi$)")
                   .match(lines.at(1))
                   .hasMatch(),
               qPrintable(lines.at(1)));
      QCOMPARE(lines.at(2), QString("/qb"));
      QCOMPARE(lines.at(3), QString("/norestart"));
      QCOMPARE(lines.at(4), QString("locked"));
    }
#endif
  }

  void reviewDateIsParseableAndNotInTheFuture() {
    // scripts/release_check.py ages this date out. A typo there would
    // either never expire or block every release.
    const QDate reviewed =
        QDate::fromString(WinFspFloor::kReviewedDate, Qt::ISODate);
    QVERIFY2(reviewed.isValid(), WinFspFloor::kReviewedDate);
    QVERIFY(reviewed <= QDate::currentDate());
    QVERIFY(WinFspFloor::kReviewIntervalDays > 0);
  }

  void raisingTheFloorWarnsAgain() {
    // Someone warned about 2.1.25156 under the old 2.1.25156 floor was told
    // to get Beta1. The key has to differ from the bare version they were
    // keyed on before, or they never hear about the stable 2026 release.
    QVERIFY(WinFspFloor::WarnedKey("2.1.25156.0") != "2.1.25156.0");
    QVERIFY(WinFspFloor::WarnedKey("2.1.25156.0")
                .contains(WinFspFloor::kMinimumVersion));
    QCOMPARE(WinFspFloor::WarnedKey(" 2.1.25156.0 "),
             WinFspFloor::WarnedKey("2.1.25156.0"));
  }
};

int main(int argc, char **argv) {
  // Windows Installer's part: write down what it was given, whether the file
  // could be written to, and end the way the test says.
  if (argc > 2 && std::strcmp(argv[1], "/i") == 0) {
    const QCoreApplication app(argc, argv);
    const QStringList given = QCoreApplication::arguments().mid(1);
    QFile msi(given.at(1));
    const bool writable =
        msi.open(QIODevice::ReadWrite | QIODevice::ExistingOnly);
    QFile log(qEnvironmentVariable("RB_INSTALLER_LOG"));
    if (!log.open(QIODevice::WriteOnly)) {
      return 1;
    }
    log.write((given.join('\n') + (writable ? "\nwritable" : "\nlocked"))
                  .toUtf8());
    return qEnvironmentVariableIntValue("RB_INSTALLER_EXIT");
  }
  QApplication app(argc, argv);
  WinFspFloorTest test;
  return QTest::qExec(&test, argc, argv);
}
#include "winfsp_floor_test.moc"
