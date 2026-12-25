#include "serve_args.h"
#include "stream_widget.h"

#include <QLineEdit>
#include <QPlainTextEdit>
#include <QTest>

class ServeArgsTest : public QObject {
  Q_OBJECT

private slots:
  void eachProtocolsDefaults_data() {
    QTest::addColumn<QStringList>("args");
    QTest::addColumn<QStringList>("variables");
    QTest::addColumn<QString>("url");

    const QStringList login{"RCLONE_PASS", "RCLONE_USER"};
    const auto loopback = [](const char *protocol) {
      return QStringList{"serve",          protocol,     "--addr",
                         "127.0.0.1:8080", "--read-only"};
    };
    QTest::newRow("http") << loopback("http") << login
                          << "http://127.0.0.1:8080/";
    QTest::newRow("webdav")
        << loopback("webdav") << login << "http://127.0.0.1:8080/";
    QTest::newRow("ftp") << loopback("ftp") << login << "ftp://127.0.0.1:8080/";
    QTest::newRow("s3") << loopback("s3") << QStringList{"RCLONE_AUTH_KEY"}
                        << "http://127.0.0.1:8080/";
    QTest::newRow("nfs") << loopback("nfs") << QStringList()
                         << "127.0.0.1:8080";
    // Players find a DLNA server by its broadcasts, which loopback never sees.
    QTest::newRow("dlna")
        << QStringList{"serve", "dlna", "--addr", ":7879", "--read-only"}
        << QStringList() << ":7879";
  }

  void eachProtocolsDefaults() {
    QFETCH(QStringList, args);
    QFETCH(QStringList, variables);
    QFETCH(QString, url);
    const QString protocol = QTest::currentDataTag();

    const ServeArgs::Plan plan = ServeArgs::Build(protocol, QString(), false);
    QCOMPARE(plan.args, args);
    QCOMPARE(QStringList(plan.environment.keys()), variables);
    QCOMPARE(plan.url, url);
    QCOMPARE(plan.password.isEmpty(), variables.isEmpty());
    if (protocol == "s3") {
      // rclone reads this variable as a list and splits it at the comma
      // unless the pair is quoted (measured on v1.76.1).
      QCOMPARE(plan.environment.value("RCLONE_AUTH_KEY"),
               QString("\"%1,%2\"").arg(plan.user, plan.password));
    } else if (!variables.isEmpty()) {
      QCOMPARE(plan.environment.value("RCLONE_USER"), plan.user);
      QCOMPARE(plan.environment.value("RCLONE_PASS"), plan.password);
      QVERIFY(plan.password.size() >= 16);
      QVERIFY(plan.password !=
              ServeArgs::Build(protocol, QString(), false).password);
    }
    if (protocol == "dlna") {
      QVERIFY2(plan.access.contains("anyone on the network can read",
                                    Qt::CaseInsensitive),
               qPrintable(plan.access));
    }

    const QStringList writable = ServeArgs::Build(protocol, QString(), true).args;
    QCOMPARE(writable.contains("--read-only"),
             !ServeArgs::TakesWrites(protocol));
  }

  // rclone prints the password it read from the environment when it runs
  // with -vv, and the card is what a user copies into a bug report.
  void theCardShowsTheLoginAndKeepsItOutOfTheOutput() {
    const ServeArgs::Plan plan =
        ServeArgs::Build("webdav", ":9000", false);
    auto *rclone = new QProcess(this);
    StreamWidget card(rclone, nullptr, "remote:folder", plan.url);
    card.showServe(plan);

    const auto field = [&card](const char *name) {
      return card.findChild<QLineEdit *>(name);
    };
    QCOMPARE(field("stream")->text(), QString("http://localhost:9000/"));
    QVERIFY(!plan.password.isEmpty());
    QCOMPARE(field("user")->text(), plan.user);
    QCOMPARE(field("password")->text(), plan.password);
    QVERIFY(!field("password")->isHidden());

    rclone->start(QCoreApplication::applicationFilePath(),
                  {"--print", "Setting --pass \"" + plan.password + "\""});
    auto *output = card.findChild<QPlainTextEdit *>("output");
    QTRY_VERIFY_WITH_TIMEOUT(output->toPlainText().contains("Setting"), 30000);
    QVERIFY(!output->toPlainText().contains(plan.password));
    // A serve has no player process to stop.
    card.cancel();
    rclone->kill();
    QTRY_COMPARE_WITH_TIMEOUT(card.findChild<QToolButton *>("showDetails")
                                  ->text(),
                              QString("Stopped"), 30000);
  }
};

int main(int argc, char **argv) {
  if (argc == 3 && qstrcmp(argv[1], "--print") == 0) {
    puts(argv[2]);
    fflush(stdout);
    QThread::sleep(60);
    return 0;
  }
  QApplication app(argc, argv);
  ServeArgsTest test;
  return QTest::qExec(&test, argc, argv);
}
#include "serve_args_test.moc"
