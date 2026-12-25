#include "instance_message.h"

#include <QTest>

class InstanceMessageTest : public QObject {
  Q_OBJECT

private slots:
  // A second launch from Explorer's "Send to" used to tell the running copy
  // only "raise", so the files were lost when the app was already open.
  void sendToFilesReachTheRunningCopy() {
    const QStringList files = {"C:\\Users\\me\\a b.txt",
                               QString::fromUtf8("C:\\d\\na\xc3\xafve.jpg"),
                               "\\\\nas\\share\\folder"};
    QCOMPARE(InstanceMessage::SendToFiles(InstanceMessage::Encode(files)),
             files);
  }

  // A plain launch, and an older version that only knows "raise", just
  // bring the window up.
  void aPlainLaunchOnlyRaises() {
    QCOMPARE(InstanceMessage::Encode({}), QByteArray("raise"));
    QVERIFY(InstanceMessage::SendToFiles("raise").isEmpty());
    QVERIFY(InstanceMessage::SendToFiles(QByteArray()).isEmpty());
  }
};

QTEST_GUILESS_MAIN(InstanceMessageTest)
#include "instance_message_test.moc"
