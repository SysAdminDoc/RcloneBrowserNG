#include "drive_client_id.h"

#include <QJsonDocument>
#include <QTest>

// rclone's own Google client ID is being retired during 2026. A Drive remote
// made with the defaults has no client_id and stops working with it. The
// dumps are `rclone config dump`, which is also what config/dump answers on
// a remote rclone.
class DriveClientIdTest : public QObject {
  Q_OBJECT

private slots:
  void namesOnlyRemotesOnTheSharedId_data() {
    QTest::addColumn<QByteArray>("remote");
    QTest::addColumn<bool>("shared");
    QTest::newRow("defaults")
        << QByteArray(R"({"type":"drive","scope":"drive","token":"{}"})")
        << true;
    QTest::newRow("empty client_id")
        << QByteArray(R"({"type":"drive","client_id":"","client_secret":""})")
        << true;
    QTest::newRow("own client_id")
        << QByteArray(R"({"type":"drive","client_id":"1.example"})") << false;
    QTest::newRow("service account file")
        << QByteArray(R"({"type":"drive","service_account_file":"sa.json"})")
        << false;
    QTest::newRow("service account credentials")
        << QByteArray(
               R"({"type":"drive","service_account_credentials":"{}"})")
        << false;
    QTest::newRow("another backend")
        << QByteArray(R"({"type":"dropbox"})") << false;
  }

  void namesOnlyRemotesOnTheSharedId() {
    QFETCH(QByteArray, remote);
    QFETCH(bool, shared);
    const QJsonDocument dump =
        QJsonDocument::fromJson("{\"work\":" + remote + "}");
    QVERIFY(dump.isObject());
    QCOMPARE(DriveClientId::RemotesOnSharedId(dump.object()),
             shared ? QStringList{"work"} : QStringList());
  }

  void theNoticeNamesTheRemotesAndLinksTheGuide() {
    const QString one = DriveClientId::Notice({"my <drive>"});
    QVERIFY2(one.contains("my &lt;drive&gt; uses"), qPrintable(one));
    QVERIFY(one.contains(
        "href=\"https://rclone.org/drive/#making-your-own-client-id\""));
    const QString two = DriveClientId::Notice({"a", "b"});
    QVERIFY2(two.contains("a, b use "), qPrintable(two));
    QVERIFY(DriveClientId::Notice({}).isEmpty());
  }
};

QTEST_APPLESS_MAIN(DriveClientIdTest)
#include "drive_client_id_test.moc"
