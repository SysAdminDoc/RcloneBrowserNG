#include "http1_request.h"
#include "utils.h"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <QStringList>
#include <QTemporaryDir>
#include <QTest>
#include <QTextStream>

namespace {
struct RcSite {
  QString file;
  int line;
  QString text;
};

QList<RcSite> scanForRcPatterns(const QString &srcDir) {
  QList<RcSite> sites;
  QDir dir(srcDir);
  const QStringList files = dir.entryList(QStringList() << "*.cpp" << "*.h",
                                          QDir::Files);
  for (const QString &fileName : files) {
    QFile file(dir.filePath(fileName));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
      continue;
    }
    QTextStream in(&file);
    int lineNo = 0;
    while (!in.atEnd()) {
      ++lineNo;
      const QString line = in.readLine();
      if (line.contains("\"--rc-addr\"") || line.contains("--rc-no-auth") ||
          line.contains("\"rcd\"")) {
        sites.append({fileName, lineNo, line.trimmed()});
      }
    }
  }
  return sites;
}

// The sources this test was built from. Looking around the working
// directory missed them in a build folder outside the source tree.
QString sourceDir() {
  const QString path = QString::fromUtf8(RB_SOURCE_DIR);
  return QDir(path).exists() ? path : QString();
}

// Whether the process an argument list belongs to is given the rc login
// between that line and its start().
bool startsWithCredentials(const QStringList &lines, int line) {
  for (int i = line; i < lines.size(); ++i) {
    if (lines[i].contains("UseRcCredentials(")) {
      return true;
    }
    if (lines[i].contains("->start(GetRclone()")) {
      return false;
    }
  }
  return false;
}
} // namespace

class RcAuthRegressionTest : public QObject {
  Q_OBJECT

private slots:
  void rcEndpointsRequireAuth() {
    const QString srcDir = sourceDir();
    QVERIFY2(!srcDir.isEmpty(),
             qPrintable("no sources at " + QString::fromUtf8(RB_SOURCE_DIR)));

    const QList<RcSite> sites = scanForRcPatterns(srcDir);
    QVERIFY2(!sites.isEmpty(), "Found zero RC command sites -- test is broken");

    bool hasRcdStartup = false;
    bool hasMountRc = false;
    bool hasRcNoAuth = false;
    QStringList noAuthViolations;

    QHash<QString, QStringList> fileLines;
    QDir dir(srcDir);
    for (const QString &fileName :
         dir.entryList(QStringList() << "*.cpp", QDir::Files)) {
      QFile file(dir.filePath(fileName));
      if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QTextStream in(&file);
        fileLines[fileName] = in.readAll().split('\n');
      }
    }

    for (const auto &site : sites) {
      if (site.text.contains("--rc-no-auth")) {
        hasRcNoAuth = true;
        noAuthViolations << QString("%1:%2: %3")
                                .arg(site.file)
                                .arg(site.line)
                                .arg(site.text);
      }

      if (site.text.contains("\"rcd\"")) {
        hasRcdStartup = true;
      }
      if (site.text.contains("--rc-addr")) {
        hasMountRc = true;
      }
      if (!site.text.contains("--rc-no-auth")) {
        QVERIFY2(startsWithCredentials(fileLines.value(site.file), site.line),
                 qPrintable(QString("RC endpoint at %1:%2 starts without "
                                    "UseRcCredentials()")
                                .arg(site.file)
                                .arg(site.line)));
      }
    }

    // Other users on this computer can read a process's arguments.
    for (auto it = fileLines.cbegin(); it != fileLines.cend(); ++it) {
      for (int i = 0; i < it.value().size(); ++i) {
        const QString &line = it.value().at(i);
        QVERIFY2(!line.contains("\"--rc-user\"") &&
                     !line.contains("\"--rc-pass\""),
                 qPrintable(QString("rc login on a command line at %1:%2")
                                .arg(it.key())
                                .arg(i + 1)));
      }
    }

    QVERIFY2(!hasRcNoAuth,
             qPrintable("SECURITY: --rc-no-auth found in source:\n  " +
                         noAuthViolations.join("\n  ")));
    QVERIFY2(hasRcdStartup, "Expected at least one rcd startup site");
    QVERIFY2(hasMountRc, "Expected at least one --rc-addr site");
  }

  // The rc login and the config password share a child, whichever is set
  // first, and the child keeps the rest of the environment.
  void credentialsShareTheEnvironment() {
    QTemporaryDir dir;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
    QCoreApplication::setOrganizationName("rclone-browser-rc-auth-test");
    QCoreApplication::setApplicationName("rclone-browser-rc-auth-test");
    SetRclonePassword("config password");

    for (const bool rcFirst : {true, false}) {
      QProcess process;
      if (rcFirst) {
        UseRcCredentials(&process, "someone", "rc password");
      }
      UseRclonePassword(&process);
      if (!rcFirst) {
        UseRcCredentials(&process, "someone", "rc password");
      }
      const QProcessEnvironment env = process.processEnvironment();
      QCOMPARE(env.value("RCLONE_RC_USER"), QString("someone"));
      QCOMPARE(env.value("RCLONE_RC_PASS"), QString("rc password"));
      QCOMPARE(env.value("RCLONE_CONFIG_PASS"), QString("config password"));
      QVERIFY(env.contains("PATH"));
    }
    SetRclonePassword(QString());
  }

  // Qt CVE-2026-134946 is in HTTP/2, so no request may negotiate it.
  void noRequestUsesHttp2() {
    const QNetworkRequest request = Http1Request(QUrl("https://example.com/"));
    QCOMPARE(request.url(), QUrl("https://example.com/"));
    QVERIFY(!request.attribute(QNetworkRequest::Http2AllowedAttribute, true)
                 .toBool());

    // A request built any other way would leave Qt's default on. A function
    // that returns one has "const" after the bracket.
    static const QRegularExpression built(
        R"(QNetworkRequest(\s+\w+)?\s*[({](?!const\b))");
    const QDir dir(sourceDir());
    const QStringList files = dir.entryList({"*.cpp", "*.h"}, QDir::Files);
    QVERIFY(!files.isEmpty());
    for (const QString &name : files) {
      if (name == "http1_request.h") {
        continue;
      }
      QFile file(dir.filePath(name));
      QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
      const QStringList lines = QString::fromUtf8(file.readAll()).split('\n');
      for (int i = 0; i < lines.size(); ++i) {
        QVERIFY2(!lines.at(i).contains(built),
                 qPrintable(QString("%1:%2 builds a request without "
                                    "Http1Request()")
                                .arg(name)
                                .arg(i + 1)));
      }
    }
  }
};

QTEST_MAIN(RcAuthRegressionTest)
#include "rc_auth_regression_test.moc"
