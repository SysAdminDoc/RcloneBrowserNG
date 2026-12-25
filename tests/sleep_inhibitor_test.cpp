#include "sleep_inhibitor.h"

#include <QtTest>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

class SleepInhibitorTest : public QObject {
  Q_OBJECT

private slots:
  // Each helper lets go by itself once the app is gone, so a crash can't
  // leave the computer awake.
  void eachPlatformHoldsSleepOffUntilTheAppIsGone() {
    QCOMPARE(SleepInhibitor::HelperCommand(SleepInhibitor::Platform::MacOS, 42),
             QStringList({"caffeinate", "-i", "-w", "42"}));
    const QStringList onLinux =
        SleepInhibitor::HelperCommand(SleepInhibitor::Platform::Linux, 42);
    QCOMPARE(onLinux.first(), QString("systemd-inhibit"));
    QVERIFY(onLinux.contains("--what=sleep:idle"));
    QVERIFY(onLinux.contains("--mode=block"));
    QCOMPARE(onLinux.last(), QString("cat"));
    QVERIFY(SleepInhibitor::HelperCommand(SleepInhibitor::Platform::Windows, 42)
                .isEmpty());
  }

  void holdingTwiceStillLetsGoOnce() {
    SleepInhibitor inhibitor;
    QVERIFY(!inhibitor.isHeld());
    inhibitor.setHeld(true);
    inhibitor.setHeld(true);
    QVERIFY(inhibitor.isHeld());
#ifdef Q_OS_WIN
    // Windows hands back the state it replaces, so asking again shows what
    // the hold set.
    const EXECUTION_STATE held = SetThreadExecutionState(ES_CONTINUOUS);
    QVERIFY(held & ES_SYSTEM_REQUIRED);
    QVERIFY(held & ES_CONTINUOUS);
    SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);
#endif
    inhibitor.setHeld(false);
    QVERIFY(!inhibitor.isHeld());
#ifdef Q_OS_WIN
    QVERIFY(!(SetThreadExecutionState(ES_CONTINUOUS) & ES_SYSTEM_REQUIRED));
#endif
  }
};

QTEST_GUILESS_MAIN(SleepInhibitorTest)
#include "sleep_inhibitor_test.moc"
