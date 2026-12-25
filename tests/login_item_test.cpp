#include "login_item.h"

#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>

class LoginItemTest : public QObject {
  Q_OBJECT

private slots:
  // Each platform's entry starts this binary minimized and reads back to the
  // same path, odd characters included.
  void eachEntryStartsTheBinaryMinimized() {
    using P = LoginItem::Platform;
    const QString win = "C:/Program Files/Rclone Browser NG/RcloneBrowser.exe";
    const QString run = LoginItem::EntryText(P::Windows, win);
    QCOMPARE(run, QString("\"C:\\Program Files\\Rclone Browser NG\\"
                          "RcloneBrowser.exe\" --minimized"));
    QCOMPARE(LoginItem::BinaryFromEntry(P::Windows, run), win);

    const QString mac = "/Applications/R&B <NG>.app/Contents/MacOS/rclone-browser";
    const QString plist = LoginItem::EntryText(P::MacOS, mac);
    QVERIFY(plist.contains("<string>--minimized</string>"));
    QVERIFY(plist.contains("<key>RunAtLoad</key>\n  <true/>"));
    QVERIFY(plist.contains("R&amp;B &lt;NG&gt;"));
    QCOMPARE(LoginItem::BinaryFromEntry(P::MacOS, plist), mac);

    const QString appImage = "/home/me/Apps/My \"best\" $HOME 100%.AppImage";
    const QString desktop = LoginItem::EntryText(P::Linux, appImage);
    QVERIFY(desktop.startsWith("[Desktop Entry]\n"));
    QVERIFY(desktop.contains(" --minimized\n"));
    QVERIFY(desktop.contains("X-GNOME-Autostart-enabled=true"));
    QVERIFY(desktop.contains("100%%"));
    QCOMPARE(LoginItem::BinaryFromEntry(P::Linux, desktop), appImage);
  }

  // The entry is the switch's state, and a copy that moved takes it over.
  void theEntryIsTheStateAndFollowsAMovedCopy() {
    const LoginItem::Platform platform = LoginItem::CurrentPlatform();
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString location =
        platform == LoginItem::Platform::Windows
            ? QString("HKEY_CURRENT_USER\\Software\\rclone-browser-ng-test\\Run")
            : dir.path() + "/autostart";
    const auto cleanup = qScopeGuard([platform]() {
      if (platform == LoginItem::Platform::Windows) {
        QSettings("HKEY_CURRENT_USER\\Software", QSettings::NativeFormat)
            .remove("rclone-browser-ng-test");
      }
    });
    LoginItem item(platform, location);
    QVERIFY(!item.isEnabled());

    const QString gone = dir.path() + "/old/RcloneBrowser.exe";
    QString error;
    QVERIFY2(item.setEnabled(true, gone, &error), qPrintable(error));
    QVERIFY(item.isEnabled());
    QCOMPARE(item.registeredBinary(), gone);

    const QString here = QCoreApplication::applicationFilePath();
    QVERIFY(item.repair(here));
    QCOMPARE(item.registeredBinary(), here);
    // A copy that still exists keeps its entry.
    QVERIFY(!item.repair(dir.path() + "/other/RcloneBrowser.exe"));
    QCOMPARE(item.registeredBinary(), here);

    QVERIFY2(item.setEnabled(false, here, &error), qPrintable(error));
    QVERIFY(!item.isEnabled());
  }
};

QTEST_GUILESS_MAIN(LoginItemTest)
#include "login_item_test.moc"
