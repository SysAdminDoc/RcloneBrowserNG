#include "rc_job_result.h"
#include "test_app_data.h"
#include "rclone_exit_code.h"
#include "rclone_rc_engine.h"
#include "shared_bandwidth.h"
#include "test_rclone.h"
#include "utils.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkProxyFactory>
#include <QNetworkReply>
#include <QProcess>
#include <QScopeGuard>
#include <QSet>
#include <QSettings>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QTimer>

#include <memory>

// Proves the engine really takes the sync/* route, which no test of the
// request builder can show. The two routes are told apart by the stats group
// they report: a sync/* job is given an explicit "rclonebrowser-N", while an
// async core/command job inherits rclone's own "job/<id>".
//
// This drives a real rclone rcd, because the interesting failures are all on
// the wire. Probing v1.75.0 while writing this: an unknown key inside _config
// is accepted with HTTP 200 and silently ignored, and _filter in the nested
// shape rclone's own options/info reports is likewise accepted and filters
// nothing. Neither shows up without actually copying files and looking.

// A system proxy lookup that takes 35 seconds. Qt makes the lookup on the
// thread that sends a request, so the event loop waits with it. On Windows
// with "Automatically detect settings" on, the first one in a process is a
// WPAD search, which only the network's DHCP and DNS answers bound.
class SlowProxyFactory : public QNetworkProxyFactory {
public:
  static inline int asked = 0;
  QList<QNetworkProxy> queryProxy(const QNetworkProxyQuery &) override {
    asked++;
    QThread::msleep(35000);
    return {QNetworkProxy(QNetworkProxy::NoProxy)};
  }
};

// A web server for rclone's http backend, which reads a folder as a page of
// links and a file as its bytes. Each path can be given its own status and
// a wait before it answers, to stand in for a remote that's slow or failing
// in one place.
class FakeWebFolders : public QObject {
public:
  FakeWebFolders() {
    QObject::connect(&mServer, &QTcpServer::newConnection, this,
                     [this]() { accept(); });
    mServer.listen(QHostAddress::LocalHost, 0);
  }

  QString url() const {
    return QStringLiteral("http://127.0.0.1:%1/").arg(mServer.serverPort());
  }

  // path ends with '/', and each link is a name in it ("a.txt", "sub/").
  void addFolder(const QString &path, const QStringList &links) {
    QByteArray page = "<html><body>\n";
    for (const QString &link : links) {
      page += "<a href=\"" + link.toUtf8() + "\">" + link.toUtf8() + "</a>\n";
    }
    page += "</body></html>\n";
    mFolders.insert(path, page);
  }

  void addFile(const QString &path, const QByteArray &body) {
    mFiles.insert(path, body);
  }

  // Answers path with status, after waitMs, whatever is there. With once,
  // only the first request for it.
  void answer(const QString &path, int status, int waitMs = 0,
              bool once = false) {
    mOverrides.insert(path, qMakePair(status, waitMs));
    if (once) {
      mOnce.insert(path);
    }
  }

  int requests(const QString &path) const { return mRequests.value(path); }

private:
  void accept() {
    while (QTcpSocket *socket = mServer.nextPendingConnection()) {
      QObject::connect(socket, &QTcpSocket::readyRead, socket,
                       [this, socket]() { read(socket); });
      QObject::connect(socket, &QTcpSocket::disconnected, socket,
                       &QObject::deleteLater);
    }
  }

  void read(QTcpSocket *socket) {
    if (socket->property("answered").toBool()) {
      return;
    }
    QByteArray seen = socket->property("seen").toByteArray() + socket->readAll();
    socket->setProperty("seen", seen);
    if (!seen.contains("\r\n\r\n")) {
      return;
    }
    socket->setProperty("answered", true);
    const QList<QByteArray> first = seen.left(seen.indexOf("\r\n")).split(' ');
    const bool head = !first.isEmpty() && first.at(0) == "HEAD";
    const QString path =
        first.size() > 1 ? QString::fromUtf8(QByteArray::fromPercentEncoding(
                               first.at(1)))
                         : QString();
    mRequests[path]++;

    int status = 404;
    QByteArray type = "text/plain";
    QByteArray body;
    if (mFiles.contains(path)) {
      status = 200;
      type = "application/octet-stream";
      body = mFiles.value(path);
    } else if (mFolders.contains(path)) {
      status = 200;
      type = "text/html";
      body = mFolders.value(path);
    }
    int waitMs = 0;
    if (mOverrides.contains(path)) {
      status = mOverrides.value(path).first;
      waitMs = mOverrides.value(path).second;
      if (status != 200) {
        body.clear();
      }
      if (mOnce.remove(path)) {
        mOverrides.remove(path);
      }
    }
    QByteArray reply = "HTTP/1.1 " + QByteArray::number(status) + " " +
                       (status == 200 ? QByteArray("OK") : QByteArray("No")) +
                       "\r\nContent-Type: " + type + "\r\nContent-Length: " +
                       QByteArray::number(body.size()) +
                       "\r\nConnection: close\r\n\r\n";
    if (!head) {
      reply += body;
    }
    // The timer is the socket's, so a caller that hung up takes it along.
    QTimer::singleShot(waitMs, socket, [socket, reply]() {
      socket->write(reply);
      socket->disconnectFromHost();
    });
  }

  QTcpServer mServer;
  QHash<QString, QByteArray> mFolders;
  QHash<QString, QByteArray> mFiles;
  QHash<QString, QPair<int, int>> mOverrides;
  QSet<QString> mOnce;
  QHash<QString, int> mRequests;
};

class RcRouteTest : public QObject {
  Q_OBJECT

private:
  QTemporaryDir mDir;
  QString mRclone;
  QString mConfigPath;
  int mWebRemotes = 0;

  QString makeTree(const QString &name) {
    const QString root = QDir(mDir.path()).filePath(name);
    QDir().mkpath(root + "/sub");
    for (const QString &rel : {QStringLiteral("keep.txt"),
                               QStringLiteral("drop.tmp"),
                               QStringLiteral("sub/keep2.txt"),
                               QStringLiteral("sub/drop2.tmp")}) {
      QFile file(root + "/" + rel);
      if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        file.write(rel.toUtf8());
      }
    }
    return root;
  }

  static QStringList filesUnder(const QString &root) {
    QStringList found;
    QDirIterator it(root, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
      found << QDir(root).relativeFilePath(it.next());
    }
    found.sort();
    return found;
  }

  // Runs one transfer to completion and hands back the group it was given.
  QString runAndWait(RcloneRcEngine &engine, const QStringList &args,
                     bool *started,
                     RcloneRcEngine::StartedJob *startedJob = nullptr) {
    RcloneRcEngine::StartedJob result;
    bool called = false;
    engine.runCommand(args, this,
                      [&](const RcloneRcEngine::StartedJob &job) {
                        result = job;
                        called = true;
                      });
    // Bringing the daemon up and reading its option tables takes a few round
    // trips before the job is even posted.
    QTest::qWait(0);
    bool ok = QTest::qWaitFor([&]() { return called; }, 60000);
    if (!ok) {
      *started = false;
      return QString();
    }
    if (startedJob) {
      *startedJob = result;
    }
    *started = result.jobId >= 0;
    if (result.jobId < 0) {
      qWarning("job did not start: %s", qPrintable(result.error));
      return result.group;
    }

    // One status request at a time, and state the callback owns a share of,
    // since an answer can arrive after this returns.
    auto finished = std::make_shared<bool>(false);
    auto asking = std::make_shared<bool>(false);
    const bool done = QTest::qWaitFor(
        [&]() {
          if (!*asking) {
            *asking = true;
            engine.jobStatus(result.jobId, this,
                             [finished, asking](const QJsonObject &status,
                                                const QString &error) {
                               *asking = false;
                               if (!error.isEmpty() ||
                                   status.value("finished").toBool()) {
                                 *finished = true;
                               }
                             });
          }
          return *finished;
        },
        60000);
    if (!done) {
      qWarning("job %lld didn't finish within a minute",
               static_cast<long long>(result.jobId));
      *started = false;
    }
    return result.group;
  }

  // Deletes keep.txt, the sub folder and a file that isn't there, all under
  // tree, through one job/batch call, and hands back the finished job's
  // status.
  QJsonObject runDeleteBatch(RcloneRcEngine &engine, const QString &tree,
                             const QStringList &extraOptions,
                             RcloneRcEngine::StartedJob *started) {
    RcDeleteBatch::Plan plan;
    plan.extraOptions = extraOptions;
    const QList<QPair<QString, bool>> entries = {
        {"keep.txt", false}, {"sub", true}, {"missing.txt", false}};
    for (const auto &entry : entries) {
      RcDeleteBatch::Item item;
      // The fixture's "local" remote is an alias for the temporary folder.
      item.target = "local:" + tree + "/" + entry.first;
      item.label = entry.first;
      item.folder = entry.second;
      plan.items.append(item);
    }

    bool called = false;
    engine.runDeleteBatch(plan, this,
                          [&](const RcloneRcEngine::StartedJob &job) {
                            *started = job;
                            called = true;
                          });
    if (!QTest::qWaitFor([&]() { return called; }, 60000) ||
        started->jobId < 0) {
      return QJsonObject();
    }

    auto finished = std::make_shared<QJsonObject>();
    auto asking = std::make_shared<bool>(false);
    const bool done = QTest::qWaitFor(
        [&]() {
          if (!*asking) {
            *asking = true;
            engine.jobStatus(started->jobId, this,
                             [finished, asking](const QJsonObject &status,
                                                const QString &error) {
                               *asking = false;
                               if (error.isEmpty() &&
                                   status.value("finished").toBool()) {
                                 *finished = status;
                               }
                             });
          }
          return !finished->isEmpty();
        },
        60000);
    if (!done) {
      qWarning("batch job %lld didn't finish within a minute",
               static_cast<long long>(started->jobId));
    }
    return *finished;
  }

private slots:
  void cleanupTestCase() { TestAppData::Remove(); }

  void initTestCase() {
    QVERIFY(mDir.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, mDir.path());
    QCoreApplication::setOrganizationName("rclone-browser-rc-route-test");
    QCoreApplication::setApplicationName("rclone-browser-rc-route-test");
    TestAppData::Isolate();

    mRclone = FindRcloneForTests();
    if (mRclone.isEmpty()) {
      QSKIP("rclone is not on PATH and RCLONE_BROWSER_TEST_RCLONE is unset");
    }

    mConfigPath = QDir(mDir.path()).filePath("rclone.conf");
    QFile config(mConfigPath);
    QVERIFY(config.open(QIODevice::WriteOnly | QIODevice::Text));
    config.write("[local]\ntype = alias\nremote = " +
                 mDir.path().toUtf8() + "\n");
    config.close();

    SetRclone(mRclone);
    SetRcloneConf(mConfigPath);
  }

  // The engine's own rclone never sits behind a proxy, so a slow system proxy
  // lookup can't hold up its start. Before, the start's first request waited
  // on the lookup, and a 35 second one ran the start past its 30 seconds.
  void aSlowProxyLookupDoesNotHoldUpTheFirstStart() {
    const bool system = QNetworkProxyFactory::usesSystemConfiguration();
    SlowProxyFactory::asked = 0;
    QNetworkProxyFactory::setApplicationProxyFactory(new SlowProxyFactory);
    const auto restore = qScopeGuard([system]() {
      QNetworkProxyFactory::setApplicationProxyFactory(nullptr);
      QNetworkProxyFactory::setUseSystemConfiguration(system);
    });

    RcloneRcEngine engine;
    bool done = false;
    bool ok = false;
    QString error;
    engine.ensureStartedAsync(this, [&](bool started, const QString &why) {
      ok = started;
      error = why;
      done = true;
    });
    QVERIFY(QTest::qWaitFor([&]() { return done; }, 90000));
    QVERIFY2(ok, qPrintable(error));
    QCOMPARE(SlowProxyFactory::asked, 0);
  }

  // A copy whose every flag maps onto an rclone option goes native, and the
  // filter has to reach the wire in the shape rclone honours: the nested form
  // is accepted and does nothing.
  void aMappableCopyTakesTheSyncRouteAndItsFilterApplies() {
    const QString source = makeTree("src-native");
    const QString dest = QDir(mDir.path()).filePath("dst-native");

    RcloneRcEngine engine;
    QStringList args;
    args << "copy" << "--transfers" << "2" << "--exclude" << "*.tmp"
         << "--verbose" << "--stats" << "1s" << source << dest;

    bool started = false;
    const QString group = runAndWait(engine, args, &started);
    QVERIFY2(started, "the transfer never started");
    QVERIFY2(group.startsWith("rclonebrowser-"),
             qPrintable("group was " + group));

    QCOMPARE(filesUnder(dest),
             QStringList() << "keep.txt" << "sub/keep2.txt");
  }

  // On a PC that's short of memory rcd took longer than five seconds to
  // answer, and the transfer was refused.
  void aSlowDaemonStillStartsItsJob() {
    const QString source = makeTree("src-slow");
    const QString dest = QDir(mDir.path()).filePath("dst-slow");
    qputenv("SLEEPY_STUB_SECONDS", "8");
    qputenv("SLEEPY_STUB_RCLONE", mRclone.toLocal8Bit());
    SetRclone(QString::fromLocal8Bit(SLEEPY_STUB_PATH));
    const auto restore = qScopeGuard([this]() {
      qunsetenv("SLEEPY_STUB_SECONDS");
      qunsetenv("SLEEPY_STUB_RCLONE");
      SetRclone(mRclone);
    });

    RcloneRcEngine engine;
    bool started = false;
    runAndWait(engine, {"copy", source, dest}, &started);
    QVERIFY2(started, "the transfer never started");
    QCOMPARE(filesUnder(dest).size(), 4);
  }

  // --one-file-system is a real rclone flag that options/info does not list,
  // so it cannot be mapped. Dropping it would change what the transfer does,
  // so the whole request falls back to running the CLI in the daemon.
  void anUnmappableFlagFallsBackToCoreCommand() {
    const QString source = makeTree("src-fallback");
    const QString dest = QDir(mDir.path()).filePath("dst-fallback");

    RcloneRcEngine engine;
    QStringList args;
    args << "copy" << "--one-file-system" << "--verbose" << source << dest;

    bool started = false;
    const QString group = runAndWait(engine, args, &started);
    QVERIFY2(started, "the transfer never started");
    QVERIFY2(group.startsWith("job/"), qPrintable("group was " + group));

    QCOMPARE(filesUnder(dest).size(), 4);
  }

  // sync/bisync takes --resync, --recover and --workdir as its own
  // parameters, so those runs stay on the daemon. --localtime is a bisync
  // flag sync/bisync doesn't take, so that run goes to core/command.
  void bisyncsOwnFlagsTakeTheSyncRoute() {
    const QString path1 = makeTree("bisync-one");
    const QString path2 = QDir(mDir.path()).filePath("bisync-two");
    QVERIFY(QDir().mkpath(path2));
    const QString workdir = QDir(mDir.path()).filePath("bisync-work");

    RcloneRcEngine engine;
    bool started = false;
    QString group = runAndWait(
        engine, {"bisync", "--resync", "--workdir", workdir, path1, path2},
        &started);
    QVERIFY2(started, "the resync never started");
    QVERIFY2(group.startsWith("rclonebrowser-"),
             qPrintable("group was " + group));
    QCOMPARE(filesUnder(path2), filesUnder(path1));
    const QStringList listings =
        QDir(workdir).entryList({"*.lst"}, QDir::Files);
    QCOMPARE(listings.size(), 2);

    // An interrupted run leaves only the backup listings, and only
    // --recover goes on from them instead of asking for a resync
    // (cmd/bisync/operations.go).
    for (const QString &name : listings) {
      const QString listing = QDir(workdir).filePath(name);
      QVERIFY(QFile::rename(listing, listing + "-old"));
    }
    QFile added(path1 + "/added.txt");
    QVERIFY(added.open(QIODevice::WriteOnly));
    added.write("added");
    added.close();
    group = runAndWait(
        engine, {"bisync", "--recover", "--workdir", workdir, path1, path2},
        &started);
    QVERIFY2(started, "the recover never started");
    QVERIFY2(group.startsWith("rclonebrowser-"),
             qPrintable("group was " + group));
    QVERIFY2(QFile::exists(path2 + "/added.txt"),
             "the recover run didn't copy the new file");

    group = runAndWait(
        engine, {"bisync", "--localtime", "--workdir", workdir, path1, path2},
        &started);
    QVERIFY2(started, "the --localtime run never started");
    QVERIFY2(group.startsWith("job/"), qPrintable("group was " + group));
  }

  // The remote form creates through config/create. On rclone 1.76.1 a
  // create over an existing name replaces that remote, and one that fails
  // leaves a section holding only its type, so a taken name is refused
  // and a failed create is cleaned up.
  void aNewRemoteIsCreatedAndAnExistingOneIsLeftAlone() {
    QFile configFile(mConfigPath);
    QVERIFY(configFile.open(QIODevice::ReadOnly));
    const QByteArray original = configFile.readAll();
    configFile.close();
    const auto restore = qScopeGuard([this, original]() {
      QFile file(mConfigPath);
      if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        file.write(original);
      }
    });
    auto readConfig = [this]() {
      QFile file(mConfigPath);
      return file.open(QIODevice::ReadOnly | QIODevice::Text)
                 ? QString::fromUtf8(file.readAll())
                 : QString();
    };
    RcloneRcEngine engine;
    auto create = [&](const QString &name, const QString &type,
                      const QJsonObject &parameters) {
      bool called = false;
      QString result;
      engine.createRemote(
          name, type, parameters, this,
          [&](const RcloneRcEngine::RemoteSetupStep &step) {
            result = step.error.isEmpty() && !step.finished()
                         ? QStringLiteral("asked ") + step.state
                         : step.error;
            called = true;
          });
      return QTest::qWaitFor([&]() { return called; }, 60000)
                 ? result
                 : QStringLiteral("no answer");
    };

    const QString target = QDir(mDir.path()).filePath("made-target");
    QString error = create("made", "alias", QJsonObject{{"remote", target}});
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(readConfig().contains("[made]"));
    QVERIFY(readConfig().contains("remote = " + target));

    error = create("local", "alias", QJsonObject{{"remote", target}});
    QVERIFY2(error.contains("already exists"), qPrintable(error));
    QVERIFY(readConfig().contains("remote = " + mDir.path() + "\n"));

    error = create("broken", "nosuchbackend", QJsonObject());
    QVERIFY(!error.isEmpty());
    QVERIFY2(!readConfig().contains("[broken]"), qPrintable(readConfig()));
  }

  // rclone's Drive setup asks its questions without signing in to anything
  // until "Use web browser to automatically authenticate" is answered, and
  // this never answers that one: a yes would open a browser. Measured on
  // rclone 1.76.1: with env_auth one Yes/No question finishes the remote,
  // and without it come the client ID warning, the client ID, the client
  // secret (Sensitive) and then the browser question.
  void aRemoteSetupAnswersRclonesQuestionsAndACancelLeavesNothing() {
    QFile configFile(mConfigPath);
    QVERIFY(configFile.open(QIODevice::ReadOnly));
    const QByteArray original = configFile.readAll();
    configFile.close();
    static QStringList *logged = nullptr;
    QStringList messages;
    logged = &messages;
    const QtMessageHandler previous = qInstallMessageHandler(
        [](QtMsgType, const QMessageLogContext &, const QString &message) {
          if (logged != nullptr) {
            logged->append(message);
          }
        });
    const auto restore = qScopeGuard([this, original, previous]() {
      qInstallMessageHandler(previous);
      logged = nullptr;
      QFile file(mConfigPath);
      if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        file.write(original);
      }
    });
    auto readConfig = [this]() {
      QFile file(mConfigPath);
      return file.open(QIODevice::ReadOnly | QIODevice::Text)
                 ? QString::fromUtf8(file.readAll())
                 : QString();
    };

    RcloneRcEngine engine;
    using Step = RcloneRcEngine::RemoteSetupStep;
    auto waitFor = [](bool *called, Step *step) {
      if (!QTest::qWaitFor([called]() { return *called; }, 60000)) {
        step->error = "no answer";
      }
      return *step;
    };
    auto create = [&](const QString &name, const QJsonObject &parameters) {
      bool called = false;
      Step step;
      engine.createRemote(name, "drive", parameters, this,
                          [&](const Step &got) {
                            step = got;
                            called = true;
                          });
      return waitFor(&called, &step);
    };
    auto answer = [&](const QString &name, const Step &asked,
                      const QString &value, bool isPassword) {
      bool called = false;
      Step step;
      engine.answerRemoteQuestion(name, asked.state, value, isPassword, this,
                                  [&](const Step &got) {
                                    step = got;
                                    called = true;
                                  });
      return waitFor(&called, &step);
    };

    Step step = create("teamdrive", QJsonObject{{"env_auth", "true"}});
    QVERIFY2(step.error.isEmpty(), qPrintable(step.error));
    QCOMPARE(step.state, QStringLiteral("teamdrive_ok"));
    QCOMPARE(step.option.value("Name").toString(),
             QStringLiteral("config_change_team_drive"));
    QVERIFY(step.option.value("Exclusive").toBool());
    step = answer("teamdrive", step, "false", false);
    QVERIFY2(step.error.isEmpty(), qPrintable(step.error));
    QVERIFY(step.finished());
    QVERIFY2(readConfig().contains("[teamdrive]\ntype = drive\nenv_auth = true"),
             qPrintable(readConfig()));

    step = create("signin", QJsonObject());
    QCOMPARE(step.state, QStringLiteral("client_id_warning"));
    step = answer("signin", step, "false", false);
    QCOMPARE(step.state, QStringLiteral("client_id_set"));
    QVERIFY(step.option.value("Required").toBool());
    step = answer("signin", step, "test-client-id", false);
    QCOMPARE(step.state, QStringLiteral("client_secret_set"));
    QVERIFY(step.option.value("Sensitive").toBool());
    step = answer("signin", step, "setup-secret-value", false);
    QVERIFY2(step.state.startsWith("*oauth-islocal"), qPrintable(step.state));
    QCOMPARE(step.option.value("Name").toString(),
             QStringLiteral("config_is_local"));
    QVERIFY(readConfig().contains("client_secret = setup-secret-value"));
    // Cancelled at the browser question: the half made remote goes.
    bool cancelled = false;
    engine.cancelRemoteSetup("signin", this, [&]() { cancelled = true; });
    QVERIFY(QTest::qWaitFor([&]() { return cancelled; }, 60000));
    QVERIFY2(!readConfig().contains("[signin]"), qPrintable(readConfig()));
    QVERIFY(!readConfig().contains("setup-secret-value"));

    // A password question's answer is obscured before rclone gets it, and
    // a step rclone refuses removes the remote too.
    step = create("refused", QJsonObject());
    step = answer("refused", step, "false", false);
    QCOMPARE(step.state, QStringLiteral("client_id_set"));
    step = answer("refused", step, "plain-client-id", true);
    QCOMPARE(step.state, QStringLiteral("client_secret_set"));
    QVERIFY(readConfig().contains("[refused]"));
    QVERIFY(!readConfig().contains("plain-client-id"));
    step.state = "*bogus";
    step = answer("refused", step, QString(), false);
    QVERIFY2(step.error.contains("bogus"), qPrintable(step.error));
    QVERIFY2(!readConfig().contains("[refused]"), qPrintable(readConfig()));

    for (const QString &message : std::as_const(messages)) {
      QVERIFY2(!message.contains("setup-secret-value") &&
                   !message.contains("plain-client-id"),
               qPrintable(message));
    }
  }

  // core/command runs a second rclone inside the daemon, and that one reads
  // the default rclone.conf unless it's told otherwise. A remote that only
  // exists in the config chosen in Preferences has to resolve there too.
  void coreCommandReadsTheConfigFromPreferences() {
    makeTree("src-conf");
    const QString dest = QDir(mDir.path()).filePath("dst-conf");

    RcloneRcEngine engine;
    QStringList args;
    // The fixture's "local" remote is an alias for the temporary folder.
    args << "copy" << "--one-file-system" << "--verbose" << "local:src-conf"
         << dest;

    bool started = false;
    const QString group = runAndWait(engine, args, &started);
    QVERIFY2(started, "the transfer never started");
    QVERIFY2(group.startsWith("job/"), qPrintable("group was " + group));

    QCOMPARE(filesUnder(dest).size(), 4);
  }

  // sync/copy takes a directory Fs and fails a file source with "is a file
  // not a directory", while the CLI splits it and copies the one file. The
  // engine has to notice before it commits to the route.
  void aSingleFileSourceStaysOnCoreCommand() {
    const QString source = makeTree("src-onefile");
    const QString dest = QDir(mDir.path()).filePath("dst-onefile");

    RcloneRcEngine engine;
    QStringList args;
    args << "copy" << "--verbose" << (source + "/keep.txt") << dest;

    bool started = false;
    const QString group = runAndWait(engine, args, &started);
    QVERIFY2(started, "the transfer never started");
    QVERIFY2(group.startsWith("job/"), qPrintable("group was " + group));

    QCOMPARE(filesUnder(dest), QStringList() << "keep.txt");
  }

  // Issue #23: a folder picked in the remote browser was copied by a
  // separate rclone with no live progress, "because the source is a single
  // file". The check asked operations/stat what the source was, and stat on a
  // folder lists the whole parent folder. When that listing failed or ran
  // past the request timeout, the answer was read as "a file".
  void aFolderStaysAFolderWhenItsParentWontList_data() {
    QTest::addColumn<QString>("path");
    QTest::addColumn<int>("status");
    QTest::addColumn<int>("waitMs");
    QTest::addColumn<bool>("once");
    QTest::newRow("the parent's listing fails")
        << QStringLiteral("/big/") << 500 << 0 << false;
    // Longer than the engine waits for an rc call.
    QTest::newRow("the parent's listing is slow")
        << QStringLiteral("/big/") << 200 << 14000 << false;
    // The other way round, which worked before and has to keep working:
    // rclone can't say whether the name is a file, and the parent's listing
    // is what shows the folder. A bucket at the root of an S3 remote answers
    // like this every time (v1.76.0: "Key must not be empty"). Here it's
    // only the first lookup, because the http backend takes a name it can't
    // look up for a file when it opens it.
    QTest::newRow("the name can't be looked up as a file")
        << QStringLiteral("/big/src") << 500 << 0 << true;
  }

  void aFolderStaysAFolderWhenItsParentWontList() {
    QFETCH(QString, path);
    QFETCH(int, status);
    QFETCH(int, waitMs);
    QFETCH(bool, once);

    FakeWebFolders web;
    web.addFolder("/big/", {"src/", "other.txt"});
    web.addFolder("/big/src/", {"keep.txt", "sub/"});
    web.addFolder("/big/src/sub/", {"keep2.txt"});
    web.addFile("/big/other.txt", "other");
    web.addFile("/big/src/keep.txt", "keep");
    web.addFile("/big/src/sub/keep2.txt", "keep2");
    web.answer(path, status, waitMs, once);

    // A remote of its own for each row, since each has its own server.
    const QString remote = QString("web%1").arg(++mWebRemotes);
    QFile config(mConfigPath);
    QVERIFY(config.open(QIODevice::Append | QIODevice::Text));
    config.write("\n[" + remote.toUtf8() + "]\ntype = http\nurl = " +
                 web.url().toUtf8() + "\n");
    config.close();
    const QString dest = QDir(mDir.path()).filePath("dst-" + remote);

    RcloneRcEngine engine;
    QStringList args;
    args << "copy" << "--verbose" << (remote + ":big/src") << dest;

    bool started = false;
    RcloneRcEngine::StartedJob job;
    const QString group = runAndWait(engine, args, &started, &job);
    QVERIFY2(started, "the transfer never started");
    QVERIFY2(group.startsWith("rclonebrowser-"),
             qPrintable(QString("a folder left sync/* (group %1): %2")
                            .arg(group, job.routeNote)));
    QCOMPARE(filesUnder(dest),
             QStringList() << "keep.txt" << "sub/keep2.txt");
  }

  // When the check itself fails, the card has to say that, with rclone's own
  // words. It used to say the source was a single file whatever went wrong.
  void aSourceThatCantBeCheckedSaysWhy() {
    const QString dest = QDir(mDir.path()).filePath("dst-unchecked");

    RcloneRcEngine engine;
    QStringList args;
    args << "copy" << "--verbose" << "notconfigured:some/folder" << dest;

    bool started = false;
    RcloneRcEngine::StartedJob job;
    runAndWait(engine, args, &started, &job);
    QVERIFY2(!job.routeNote.contains("single file"),
             qPrintable("the note was: " + job.routeNote));
    QVERIFY2(job.routeNote.contains("notconfigured"),
             qPrintable("the note was: " + job.routeNote));
  }

  // The other half of #23: a run that can't take sync/* went to
  // core/command, whose card shows nothing until the run is over. A caller
  // on the daemon's own PC can ask for the run back and start it as a
  // process it can watch.
  void aRunSyncCantTakeComesBackWhenAskedFor() {
    const QString source = makeTree("src-ownprocess");
    const QString dest = QDir(mDir.path()).filePath("dst-ownprocess");

    RcloneRcEngine engine;
    QStringList args;
    args << "copy" << "--verbose" << (source + "/keep.txt") << dest;

    RcloneRcEngine::StartedJob job;
    bool called = false;
    engine.runCommand(
        args, this,
        [&](const RcloneRcEngine::StartedJob &started) {
          job = started;
          called = true;
        },
        RcloneRcEngine::Fallback::OwnProcess);
    QVERIFY(QTest::qWaitFor([&]() { return called; }, 60000));
    QVERIFY2(job.ownProcess, qPrintable("error: " + job.error));
    QCOMPARE(job.jobId, -1);
    QVERIFY(!job.refused);
    QVERIFY2(job.routeNote.contains("single file"),
             qPrintable("the note was: " + job.routeNote));
    // The daemon was left out of it.
    QTest::qWait(1500);
    QCOMPARE(filesUnder(dest), QStringList());
  }

  // A job with its own --bwlimit went to core/command, where its card showed
  // nothing until the end. With the daemon on this PC it comes back to run
  // as a process card, which shows progress as it goes and keeps the limit.
  void aJobWithItsOwnLimitComesBackToRunWatched() {
    const QString source = makeTree("src-ownlimit");
    const QString dest = QDir(mDir.path()).filePath("dst-ownlimit");

    RcloneRcEngine engine;
    RcloneRcEngine::StartedJob job;
    bool called = false;
    engine.runCommand(
        QStringList{"copy", "--bwlimit", "1M", source, dest}, this,
        [&](const RcloneRcEngine::StartedJob &started) {
          job = started;
          called = true;
        },
        RcloneRcEngine::Fallback::OwnProcess);
    QVERIFY(QTest::qWaitFor([&]() { return called; }, 60000));
    QVERIFY2(job.ownProcess, qPrintable("error: " + job.error));
    QVERIFY2(job.routeNote.contains("--bwlimit"),
             qPrintable("the note was: " + job.routeNote));
    QTest::qWait(1500);
    QCOMPARE(filesUnder(dest), QStringList());
  }

  // The dual-pane view's local side is the on-the-fly ":local" remote, so its
  // transfers start with a colon. Read as a local file name that doesn't
  // exist, a folder there went to core/command and lost its live progress.
  void anOnTheFlySourceIsCheckedAsARemote_data() {
    QTest::addColumn<QString>("prefix");
    QTest::addColumn<QString>("item");
    QTest::addColumn<bool>("native");
    QTest::newRow("a folder") << QStringLiteral(":local:") << QString() << true;
    QTest::newRow("a quoted option holding a colon")
        << QStringLiteral(":local,description='a:b':") << QString() << true;
    QTest::newRow("a file") << QStringLiteral(":local:")
                            << QStringLiteral("/keep.txt") << false;
#if defined(Q_OS_WIN)
    // Split only at '/', this path had no folder, so the daemon looked for
    // all of it in its working folder and a file went to sync/* and failed.
    QTest::newRow("a file in backslashes") << QStringLiteral(":local:")
                                           << QStringLiteral("\\keep.txt")
                                           << false;
#endif
  }

  void anOnTheFlySourceIsCheckedAsARemote() {
    QFETCH(QString, prefix);
    QFETCH(QString, item);
    QFETCH(bool, native);
    QString tag = "otf-" + QString::fromLatin1(QTest::currentDataTag());
    tag.replace(QLatin1Char(' '), QLatin1Char('-'));
    const QString source = makeTree(tag + "-src");
    const QString dest = QDir(mDir.path()).filePath(tag + "-dst");

    RcloneRcEngine engine;
    QStringList args;
    const QString folder = item.startsWith(QLatin1Char('\\'))
                               ? QDir::toNativeSeparators(source)
                               : source;
    args << "copy" << "--verbose" << (prefix + folder + item) << dest;

    bool started = false;
    const QString group = runAndWait(engine, args, &started);
    QVERIFY2(started, "the transfer never started");
    QVERIFY2(group.startsWith(native ? "rclonebrowser-" : "job/"),
             qPrintable("group was " + group));
    QCOMPARE(filesUnder(dest).size(), native ? 4 : 1);
  }

  // rclone ignores a path's global.<option> for a job started over rc.
  // Measured on v1.76.0, sync/sync deleted these files while the CLI moves
  // them into the backup folder, which is what the deletion check promised.
  // The run has to take the CLI in the daemon.
  void aPathThatSetsAGlobalOptionRunsOnCoreCommand() {
    const QString source = QDir(mDir.path()).filePath("global-src");
    QVERIFY(QDir().mkpath(source));
    const QString dest = makeTree("global-dst");
    const QString backup = QDir(mDir.path()).filePath("global-bak");

    RcloneRcEngine engine;
    QStringList args;
    args << "sync" << "--verbose" << source
         << (":local,global.backup_dir=':local:" + backup + "':" + dest);

    bool started = false;
    const QString group = runAndWait(engine, args, &started);
    QVERIFY2(started, "the transfer never started");
    QVERIFY2(group.startsWith("job/"), qPrintable("group was " + group));

    QVERIFY2(filesUnder(dest).isEmpty(),
             qPrintable("left in the destination: " +
                        filesUnder(dest).join(", ")));
    QCOMPARE(filesUnder(backup), QStringList() << "drop.tmp" << "keep.txt"
                                               << "sub/drop2.tmp"
                                               << "sub/keep2.txt");
  }

  // The same option set by rclone.conf, as a key of the remote's own, inside
  // the remote's value, or by the remote's environment variable. None of it
  // shows in the arguments, and sync/sync ignores all of it.
  void aConfigThatSetsAGlobalOptionRunsOnCoreCommand_data() {
    QTest::addColumn<QString>("how");
    QTest::newRow("a key") << QStringLiteral("key");
    QTest::newRow("a value") << QStringLiteral("value");
    QTest::newRow("a variable") << QStringLiteral("variable");
  }

  void aConfigThatSetsAGlobalOptionRunsOnCoreCommand() {
    QFETCH(QString, how);
    const QString tag = "conf-" + how;
    const QString root = mDir.path();
    const QString source = QDir(root).filePath(tag + "-src");
    QVERIFY(QDir().mkpath(source));
    const QString dest = makeTree(tag + "-dst");
    const QString backup = QDir(root).filePath(tag + "-bak");

    QByteArray section = "[bk]\ntype = alias\n";
    QByteArray variable;
    if (how == "key") {
      section += "remote = " + root.toUtf8() + "\nglobal.backup_dir = bk:" +
                 (tag + "-bak").toUtf8() + "\n";
    } else if (how == "value") {
      section += "remote = :local,global.backup_dir=':local:" +
                 backup.toUtf8() + "':" + root.toUtf8() + "\n";
    } else {
      section += "remote = " + root.toUtf8() + "\n";
      variable = "RCLONE_CONFIG_BK_GLOBAL.BACKUP_DIR";
    }
    const QString configPath = QDir(root).filePath(tag + ".conf");
    QFile config(configPath);
    QVERIFY(config.open(QIODevice::WriteOnly | QIODevice::Text));
    config.write(section);
    config.close();

    // The other tests read the fixture's config and a clean environment.
    struct Restore {
      QString fixture;
      QByteArray name;
      ~Restore() {
        SetRcloneConf(fixture);
        if (!name.isEmpty()) {
          qunsetenv(name.constData());
        }
      }
    } restore{mConfigPath, variable};
    SetRcloneConf(configPath);
    if (!variable.isEmpty()) {
      QVERIFY(qputenv(variable.constData(), "bk:" + (tag + "-bak").toUtf8()));
    }

    RcloneRcEngine engine;
    QStringList args;
    args << "sync" << "--verbose" << source << ("bk:" + tag + "-dst");

    bool started = false;
    const QString group = runAndWait(engine, args, &started);
    QVERIFY2(started, "the transfer never started");
    QVERIFY2(group.startsWith("job/"), qPrintable("group was " + group));

    QVERIFY2(filesUnder(dest).isEmpty(),
             qPrintable("left in the destination: " +
                        filesUnder(dest).join(", ")));
    QCOMPARE(filesUnder(backup), QStringList() << "drop.tmp" << "keep.txt"
                                               << "sub/drop2.tmp"
                                               << "sub/keep2.txt");
  }

  // The job card's next try reads the config again. A section that gained a
  // global. option after the first try sends the next one to core/command,
  // which applies it, where posting sync/sync again would skip it.
  void aRetryReadsTheConfigAgain() {
    const QString tag = "retry";
    const QString root = mDir.path();
    const QString source = QDir(root).filePath(tag + "-src");
    QVERIFY(QDir().mkpath(source));
    const QString dest = makeTree(tag + "-dst");
    const QString backup = QDir(root).filePath(tag + "-bak");
    const QString configPath = QDir(root).filePath(tag + ".conf");
    QFile config(configPath);
    QVERIFY(config.open(QIODevice::WriteOnly | QIODevice::Text));
    config.write("[bk]\ntype = alias\nremote = " + root.toUtf8() + "\n");
    config.close();
    struct Restore {
      QString fixture;
      ~Restore() { SetRcloneConf(fixture); }
    } restore{mConfigPath};
    SetRcloneConf(configPath);

    RcloneRcEngine engine;
    const QStringList args{"sync", "--retries", "3", source,
                           "bk:" + tag + "-dst"};
    bool started = false;
    RcloneRcEngine::StartedJob first;
    runAndWait(engine, args, &started, &first);
    QVERIFY2(started, "the first try never started");
    QCOMPARE(first.endpoint, QStringLiteral("sync/sync"));
    QVERIFY(filesUnder(dest).isEmpty());

    // Between the tries a file turns up in the destination again and the
    // section gets a backup folder.
    QFile late(dest + "/late.txt");
    QVERIFY(late.open(QIODevice::WriteOnly));
    late.write("late");
    late.close();
    QVERIFY(config.open(QIODevice::Append | QIODevice::Text));
    config.write("global.backup_dir = bk:" + (tag + "-bak").toUtf8() + "\n");
    config.close();

    RcloneRcEngine::StartedJob next;
    bool called = false;
    engine.retry(first.endpoint, first.payload, args, 2, this,
                 [&](const RcloneRcEngine::StartedJob &job) {
                   next = job;
                   called = true;
                 });
    QVERIFY(QTest::qWaitFor([&]() { return called; }, 60000));
    QVERIFY2(next.jobId >= 0, qPrintable(next.error));
    QVERIFY2(next.routeNote.contains("global."), qPrintable(next.routeNote));
    QVERIFY(next.endpoint.isEmpty());
    QVERIFY2(next.group.startsWith("job/"), qPrintable(next.group));

    auto finished = std::make_shared<QJsonObject>();
    auto asking = std::make_shared<bool>(false);
    QVERIFY(QTest::qWaitFor(
        [&]() {
          if (!*asking) {
            *asking = true;
            engine.jobStatus(next.jobId, this,
                             [finished, asking](const QJsonObject &status,
                                                const QString &error) {
                               *asking = false;
                               if (error.isEmpty() &&
                                   status.value("finished").toBool()) {
                                 *finished = status;
                               }
                             });
          }
          return !finished->isEmpty();
        },
        60000));
    QVERIFY2(finished->value("success").toBool(),
             qPrintable(finished->value("error").toString()));
    QVERIFY(filesUnder(dest).isEmpty());
    QCOMPARE(filesUnder(backup), QStringList() << "late.txt");
  }

  // A section's global.dry_run = false wins over --dry-run on the command
  // line, so a dry run that went to core/command over it deleted the whole
  // destination. sync/sync skips the option and keeps the run dry.
  void aDryRunStaysOnTheDaemonWhenTheConfigTurnsItOff() {
    const QString tag = QStringLiteral("conf-dry");
    const QString root = mDir.path();
    const QString source = QDir(root).filePath(tag + "-src");
    QVERIFY(QDir().mkpath(source));
    const QString dest = makeTree(tag + "-dst");

    const QString configPath = QDir(root).filePath(tag + ".conf");
    QFile config(configPath);
    QVERIFY(config.open(QIODevice::WriteOnly | QIODevice::Text));
    config.write("[bk]\ntype = alias\nremote = " + root.toUtf8() +
                 "\nglobal.dry_run = false\n");
    config.close();
    struct Restore {
      QString fixture;
      ~Restore() { SetRcloneConf(fixture); }
    } restore{mConfigPath};
    SetRcloneConf(configPath);

    RcloneRcEngine engine;
    QStringList args;
    args << "sync" << "--dry-run" << "--verbose" << source
         << ("bk:" + tag + "-dst");

    bool started = false;
    const QString group = runAndWait(engine, args, &started);
    QVERIFY2(started, "the transfer never started");
    QVERIFY2(group.startsWith("rclonebrowser-"),
             qPrintable("group was " + group));
    QCOMPARE(filesUnder(dest), QStringList() << "drop.tmp" << "keep.txt"
                                             << "sub/drop2.tmp"
                                             << "sub/keep2.txt");
  }

  // A dry run that can't take sync/* runs as the CLI, where a section's
  // global.dry_run = false turned it into a real run: a flag sync/* can't
  // take or a single-file source deleted or copied for real (v1.76.0). Such
  // a run doesn't start. With the key set true, or with no key, it runs on
  // core/command and stays dry.
  void aDryRunTheCliWouldRunForRealDoesNotStart_data() {
    QTest::addColumn<QString>("why");
    QTest::addColumn<QString>("key");
    QTest::addColumn<bool>("starts");
    for (const char *why : {"flag", "file"}) {
      QTest::addRow("%s, key false", why)
          << QString::fromLatin1(why) << QStringLiteral("false") << false;
      QTest::addRow("%s, key 0", why)
          << QString::fromLatin1(why) << QStringLiteral("0") << false;
      QTest::addRow("%s, key true", why)
          << QString::fromLatin1(why) << QStringLiteral("true") << true;
      QTest::addRow("%s, no key", why)
          << QString::fromLatin1(why) << QString() << true;
    }
  }

  void aDryRunTheCliWouldRunForRealDoesNotStart() {
    QFETCH(QString, why);
    QFETCH(QString, key);
    QFETCH(bool, starts);
    const QString tag = QStringLiteral("dry-cli-%1-%2")
                            .arg(why, key.isEmpty() ? QStringLiteral("none")
                                                    : key);
    const QString root = mDir.path();
    const QString source = QDir(root).filePath(tag + "-src");
    QVERIFY(QDir().mkpath(source));
    QFile added(source + "/new.txt");
    QVERIFY(added.open(QIODevice::WriteOnly));
    added.write("new");
    added.close();
    const QString dest = makeTree(tag + "-dst");
    const QStringList before = filesUnder(dest);

    QByteArray section = "[bk]\ntype = alias\nremote = " + root.toUtf8() + "\n";
    if (!key.isEmpty()) {
      section += "global.dry_run = " + key.toUtf8() + "\n";
    }
    const QString configPath = QDir(root).filePath(tag + ".conf");
    QFile config(configPath);
    QVERIFY(config.open(QIODevice::WriteOnly | QIODevice::Text));
    config.write(section);
    config.close();
    struct Restore {
      QString fixture;
      ~Restore() { SetRcloneConf(fixture); }
    } restore{mConfigPath};
    SetRcloneConf(configPath);

    RcloneRcEngine engine;
    QStringList args;
    if (why == QLatin1String("flag")) {
      args << "sync" << "--dry-run" << "--one-file-system" << source;
    } else {
      args << "copy" << "--dry-run" << (source + "/new.txt");
    }
    args << ("bk:" + tag + "-dst");

    bool started = false;
    RcloneRcEngine::StartedJob job;
    const QString group = runAndWait(engine, args, &started, &job);
    QCOMPARE(started, starts);
    if (starts) {
      QVERIFY2(group.startsWith("job/"), qPrintable("group was " + group));
      QVERIFY(!job.refused);
    } else {
      QVERIFY(job.refused);
      QVERIFY2(job.error.contains("global.dry_run") &&
                   job.error.contains("bk"),
               qPrintable(job.error));
    }
    QCOMPARE(filesUnder(dest), before);
  }

  // A task that names its own --config runs with that rclone.conf, so the
  // check reads that one, not the app's.
  void aTasksOwnConfigIsTheOneChecked_data() {
    QTest::addColumn<bool>("inlineValue");
    QTest::addColumn<bool>("taskOff");
    QTest::addColumn<bool>("appOff");
    QTest::addColumn<bool>("starts");
    QTest::newRow("its config turns it off") << false << true << false
                                             << false;
    QTest::newRow("its config= turns it off") << true << true << false
                                              << false;
    QTest::newRow("only the app's config turns it off")
        << false << false << true << true;
    QTest::newRow("neither turns it off") << true << false << false << true;
  }

  void aTasksOwnConfigIsTheOneChecked() {
    QFETCH(bool, inlineValue);
    QFETCH(bool, taskOff);
    QFETCH(bool, appOff);
    QFETCH(bool, starts);
    const QString tag = QStringLiteral("own-conf-%1-%2-%3")
                            .arg(int(inlineValue))
                            .arg(int(taskOff))
                            .arg(int(appOff));
    const QString root = mDir.path();
    const QString source = QDir(root).filePath(tag + "-src");
    QVERIFY(QDir().mkpath(source));
    QFile added(source + "/new.txt");
    QVERIFY(added.open(QIODevice::WriteOnly));
    added.write("new");
    added.close();
    const QString dest = makeTree(tag + "-dst");
    const QStringList before = filesUnder(dest);

    const auto writeConfig = [&](const QString &name, bool off) {
      QByteArray text = "[bk]\ntype = alias\nremote = " + root.toUtf8() + "\n";
      if (off) {
        text += "global.dry_run = false\n";
      }
      const QString path = QDir(root).filePath(tag + "-" + name + ".conf");
      QFile file(path);
      if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return QString();
      }
      file.write(text);
      return path;
    };
    const QString appConfig = writeConfig("app", appOff);
    const QString taskConfig = writeConfig("task", taskOff);
    QVERIFY(!appConfig.isEmpty());
    QVERIFY(!taskConfig.isEmpty());
    struct Restore {
      QString fixture;
      ~Restore() { SetRcloneConf(fixture); }
    } restore{mConfigPath};
    SetRcloneConf(appConfig);

    RcloneRcEngine engine;
    QStringList args{"sync", "--dry-run"};
    if (inlineValue) {
      args << ("--config=" + taskConfig);
    } else {
      args << "--config" << taskConfig;
    }
    args << source << ("bk:" + tag + "-dst");

    bool started = false;
    RcloneRcEngine::StartedJob job;
    const QString group = runAndWait(engine, args, &started, &job);
    QCOMPARE(started, starts);
    if (starts) {
      QVERIFY2(group.startsWith("job/"), qPrintable("group was " + group));
    } else {
      QVERIFY(job.refused);
      QVERIFY2(job.error.contains("global.dry_run"), qPrintable(job.error));
    }
    QCOMPARE(filesUnder(dest), before);
  }

  // A daemon started with RCLONE_COMPARE_DEST keeps it in every job, so with
  // the task's --copy-dest sync/* ran the compare-dest and dropped the other.
  // The CLI refuses the pair before it copies anything.
  void aCopyDestWithTheDaemonsCompareDestIsRefused() {
    const QString root = mDir.path();
    const QString tag = QStringLiteral("env-pair");
    const QString source = makeTree(tag + "-src");
    const QString compare = QDir(root).filePath(tag + "-cmp");
    const QString copyFrom = QDir(root).filePath(tag + "-cpy");
    const QString dest = QDir(root).filePath(tag + "-dst");
    QVERIFY(QDir().mkpath(compare));
    QVERIFY(QDir().mkpath(copyFrom));
    QVERIFY(QDir().mkpath(dest));
    struct Restore {
      ~Restore() { qunsetenv("RCLONE_COMPARE_DEST"); }
    } restore;
    QVERIFY(qputenv("RCLONE_COMPARE_DEST", compare.toUtf8()));

    RcloneRcEngine engine;
    const QStringList args{"copy", "--copy-dest", copyFrom, source, dest};
    bool started = false;
    RcloneRcEngine::StartedJob job;
    runAndWait(engine, args, &started, &job);
    QVERIFY2(job.routeNote.contains("--compare-dest with --copy-dest"),
             qPrintable("route: " + job.routeNote + " / " + job.error));
    QCOMPARE(filesUnder(dest), QStringList());
  }

  // A download of several selected items puts its filter rules ahead of the
  // command, and the fixture's own --config reaches core/command as a pair.
  // Right after args[0] that pair split the first --filter from its rule, and
  // rclone stopped on "unknown command" with nothing copied.
  void leadingFilterRulesKeepTheirValuesOnCoreCommand() {
    const QString source = makeTree(QStringLiteral("lead-src"));
    const QString dest = QDir(mDir.path()).filePath(QStringLiteral("lead-dst"));

    RcloneRcEngine engine;
    QStringList args;
    args << "--filter" << "+ /keep.txt" << "--filter" << "+ /sub/**"
         << "--filter" << "- *" << "copy" << "--verbose" << source << dest;

    bool started = false;
    const QString group = runAndWait(engine, args, &started);
    QVERIFY2(started, "the transfer never started");
    QVERIFY2(group.startsWith("job/"), qPrintable("group was " + group));
    QCOMPARE(filesUnder(dest), QStringList() << "keep.txt" << "sub/drop2.tmp"
                                             << "sub/keep2.txt");
  }

  // The app adds its --config to what core/command runs. A --config=<file>
  // in the task's own options has to win, as it does when a local rclone
  // runs the same arguments, and a "--" can't turn the pair into two more
  // paths.
  void coreCommandKeepsTheTasksConfigAndEndOfFlags_data() {
    QTest::addColumn<bool>("leadingFilter");
    QTest::addColumn<bool>("inlineConfig");
    QTest::newRow("inline config, leading filter") << true << true;
    QTest::newRow("inline config, command first") << false << true;
    QTest::newRow("end of flags, leading filter") << true << false;
    QTest::newRow("end of flags, command first") << false << false;
  }

  void coreCommandKeepsTheTasksConfigAndEndOfFlags() {
    QFETCH(bool, leadingFilter);
    QFETCH(bool, inlineConfig);
    const QString tag = QStringLiteral("cfg-%1-%2")
                            .arg(inlineConfig ? 1 : 0)
                            .arg(leadingFilter ? 1 : 0);
    const QString source = makeTree(tag + "-src");
    const QString dest = QDir(mDir.path()).filePath(tag + "-dst");

    QStringList args;
    if (leadingFilter) {
      args << "--filter" << "+ /keep.txt" << "--filter" << "- *";
    }
    args << "copy";
    if (inlineConfig) {
      // Only this config has the remote, so the copy fails when the app's
      // config wins.
      const QString userConf = QDir(mDir.path()).filePath(tag + ".conf");
      QFile file(userConf);
      QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Text));
      file.write("[uc]\ntype = alias\nremote = " + mDir.path().toUtf8() +
                 "\n");
      file.close();
      args << "--config=" + userConf << "uc:" + tag + "-src" << dest;
    } else {
      args << "--verbose" << "--" << source << dest;
    }

    RcloneRcEngine engine;
    bool started = false;
    const QString group = runAndWait(engine, args, &started);
    QVERIFY2(started, "the transfer never started");
    QVERIFY2(group.startsWith("job/"), qPrintable("group was " + group));
    QStringList expected;
    expected << "keep.txt";
    if (!leadingFilter) {
      expected << "drop.tmp" << "sub/drop2.tmp" << "sub/keep2.txt";
      expected.sort();
    }
    QCOMPARE(filesUnder(dest), expected);
  }

  // core/bwlimit is the only live tuning rclone actually offers. Measured on
  // v1.75.0: setting main.Transfers to 8 mid-job left the running job at one
  // file in flight for eight seconds while a job started afterwards used all
  // eight, so concurrency is fixed when the sync starts and no control for it
  // can exist on a running job's panel.
  void theBandwidthLimitCanBeReadAndChangedOnALiveDaemon() {
    RcloneRcEngine engine;

    QJsonObject initial;
    QString initialError;
    bool got = false;
    engine.ensureStartedAsync(this, [&](bool ok, const QString &error) {
      QVERIFY2(ok, qPrintable(error));
      engine.bandwidthLimit(QString(), this,
                            [&](const QJsonObject &response,
                                const QString &responseError) {
                              initial = response;
                              initialError = responseError;
                              got = true;
                            });
    });
    QVERIFY(QTest::qWaitFor([&]() { return got; }, 60000));
    QVERIFY2(initialError.isEmpty(), qPrintable(initialError));
    QCOMPARE(initial.value("rate").toString(), QStringLiteral("off"));

    // rclone rewrites the rate it is given, so a panel that echoed back what
    // the user typed would show "1M" while the daemon holds "1Mi".
    QJsonObject applied;
    bool set = false;
    engine.bandwidthLimit("1M", this,
                          [&](const QJsonObject &response, const QString &) {
                            applied = response;
                            set = true;
                          });
    QVERIFY(QTest::qWaitFor([&]() { return set; }, 30000));
    QCOMPARE(applied.value("rate").toString(), QStringLiteral("1Mi"));
    QCOMPARE(applied.value("bytesPerSecond").toDouble(), 1048576.0);

    // And it is really on the daemon, not just in the reply.
    QJsonObject reread;
    bool again = false;
    engine.bandwidthLimit(QString(), this,
                          [&](const QJsonObject &response, const QString &) {
                            reread = response;
                            again = true;
                          });
    QVERIFY(QTest::qWaitFor([&]() { return again; }, 30000));
    QCOMPARE(reread.value("rate").toString(), QStringLiteral("1Mi"));

    bool cleared = false;
    engine.bandwidthLimit("off", this,
                          [&](const QJsonObject &, const QString &) {
                            cleared = true;
                          });
    QVERIFY(QTest::qWaitFor([&]() { return cleared; }, 30000));
  }

  // core/bwlimit takes one rate, so a timetable Limit is read the way
  // rclone's LimitAt reads it and each side of a pair is split on its own.
  void theStatusBarLimitIsSplitAndReadFromItsTimetable() {
    QCOMPARE(SharedBandwidth::Share("1M", 3), QString("349525B"));
    QCOMPARE(SharedBandwidth::Share("10M:1M", 2),
             QString("5242880B:524288B"));
    QCOMPARE(SharedBandwidth::Share("off:1M", 2), QString("off:524288B"));
    QCOMPARE(SharedBandwidth::Share("off", 4), QString("off"));
    // rclone reads a zero limit as none.
    QCOMPARE(SharedBandwidth::Share("0", 2), QString("off"));

    // 2026-12-25 is a Friday.
    const QDateTime friday(QDate(2026, 12, 25), QTime(10, 30));
    const QString daily = "08:00,512k 12:00,10M";
    QCOMPARE(SharedBandwidth::RateAt(daily, friday), QString("512k"));
    // Before the day's first entry, the day before's last one holds.
    QCOMPARE(SharedBandwidth::RateAt(daily, friday.addSecs(-3 * 3600)),
             QString("10M"));
    QCOMPARE(SharedBandwidth::RateAt("Mon-00:00,1M Fri-09:00,2M:off", friday),
             QString("2M:off"));
    // Nothing yet this week, so last week's last entry holds.
    QCOMPARE(SharedBandwidth::RateAt("Sat-09:00,3M Fri-11:00,1M", friday),
             QString("3M"));
    QCOMPARE(SharedBandwidth::RateAt("1M:512k", friday), QString("1M:512k"));
    QCOMPARE(SharedBandwidth::RateAt(QString(), friday), QString("off"));
    // rclone 1.76 refuses a time without its colon, and runs leave it out.
    QCOMPARE(SharedBandwidth::RateAt("0800,1M", friday), QString("off"));

    QVERIFY(SharedBandwidth::HasOwnLimit({"copy", "--bwlimit=1M", "a", "b"}));
    QVERIFY(!SharedBandwidth::HasOwnLimit(
        {"copy", "--bwlimit-file", "1M", "a", "b"}));
  }

  // Classic tracker 116: three uploads at a Limit of 5M moved 15M. The
  // daemon's jobs share its bucket and an own-process job gets an even
  // share, and both move while they run when a job starts or ends or the
  // Limit changes.
  void theStatusBarLimitIsSharedLiveByTheDaemonAndItsOwnProcesses() {
    RcloneRcEngine engine;
    SharedBandwidth shared;
    shared.setActive(true);
    shared.setLimit("1M");
    shared.setEngine(&engine);
    QCOMPARE(engine.sharedLimit(), QString("1048576B"));

    const auto daemonRate = [&]() {
      double rate = -1;
      bool got = false;
      engine.bandwidthLimit(QString(), this,
                            [&](const QJsonObject &response, const QString &) {
                              rate = response.value("bytesPerSecond").toDouble(-1);
                              got = true;
                            });
      return QTest::qWaitFor([&]() { return got; }, 10000) ? rate : -1.0;
    };
    bool up = false;
    engine.ensureStartedAsync(this, [&](bool ok, const QString &error) {
      QVERIFY2(ok, qPrintable(error));
      up = true;
    });
    QVERIFY(QTest::qWaitFor([&]() { return up; }, 60000));
    // The daemon starts with it, before any job is posted.
    QCOMPARE(daemonRate(), 1048576.0);

    // A copy as its own rclone, of a file big enough to outlast the test.
    const QString source = QDir(mDir.path()).filePath("shared-src");
    QDir().mkpath(source);
    QFile big(source + "/big.bin");
    QVERIFY(big.open(QIODevice::WriteOnly));
    QVERIFY(big.resize(64 * 1024 * 1024));
    big.close();
    const QStringList args{"copy", source,
                           QDir(mDir.path()).filePath("shared-dst")};
    QProcess copy;
    const QStringList flags = shared.joinProcess(&copy, args);
    QVERIFY2(flags.contains("--rc"), qPrintable(flags.join(' ')));
    // Alone, it starts with the whole Limit, and the daemon keeps its part.
    QCOMPARE(flags.value(flags.indexOf("--bwlimit") + 1), QString("1048576B"));
    QCOMPARE(engine.sharedLimit(), QString("524288B"));
    copy.start(mRclone, GetRcloneConf() + flags + args);
    QVERIFY(copy.waitForStarted(10000));
    const auto stopCopy = qScopeGuard([&copy]() {
      copy.kill();
      copy.waitForFinished(5000);
    });

    const QString address = flags.value(flags.indexOf("--rc-addr") + 1);
    const QProcessEnvironment env = copy.processEnvironment();
    QNetworkAccessManager network;
    const auto processRate = [&]() {
      QNetworkRequest request(
          QUrl(QString("http://%1/core/bwlimit").arg(address)));
      request.setHeader(QNetworkRequest::ContentTypeHeader,
                        "application/json");
      request.setRawHeader(
          "Authorization",
          "Basic " + (env.value("RCLONE_RC_USER") + ":" +
                      env.value("RCLONE_RC_PASS"))
                         .toUtf8()
                         .toBase64());
      QNetworkReply *reply = network.post(request, QByteArray("{}"));
      const bool answered =
          QTest::qWaitFor([reply]() { return reply->isFinished(); }, 5000);
      const double rate =
          answered && reply->error() == QNetworkReply::NoError
              ? QJsonDocument::fromJson(reply->readAll())
                    .object()
                    .value("bytesPerSecond")
                    .toDouble(-1)
              : -1;
      reply->deleteLater();
      return rate;
    };
    QVERIFY2(QTest::qWaitFor([&]() { return processRate() == 1048576.0; },
                             10000),
             "the own-process job didn't start with its share");

    // A job starts on the daemon: two ways now, moved on the running copy.
    QObject card;
    shared.daemonJobStarted(&card);
    QVERIFY2(QTest::qWaitFor([&]() { return processRate() == 524288.0; },
                             5000),
             "the running copy kept the whole Limit");
    QCOMPARE(daemonRate(), 524288.0);

    // A new Limit reaches both within seconds.
    shared.setLimit("2M");
    QVERIFY(QTest::qWaitFor([&]() { return processRate() == 1048576.0; },
                            5000));
    QCOMPARE(daemonRate(), 1048576.0);

    // The daemon's job ends, then the copy: each time the rest gets more.
    shared.daemonJobFinished(&card);
    QVERIFY(QTest::qWaitFor([&]() { return processRate() == 2097152.0; },
                            5000));
    copy.kill();
    QVERIFY(copy.waitForFinished(10000));
    QVERIFY(QTest::qWaitFor([&]() { return shared.processCount() == 0; },
                            5000));
    QCOMPARE(engine.sharedLimit(), QString("2097152B"));
    QCOMPARE(daemonRate(), 2097152.0);

    // A job with its own limit is left alone.
    QProcess own;
    QVERIFY(shared.joinProcess(&own, {"copy", "--bwlimit", "64k", "a", "b"})
                .isEmpty());
  }

  // Deleting is not a sync operation at all, and there is no sync/delete.
  void aNonSyncCommandStaysOnCoreCommand() {
    const QString source = makeTree("src-delete");

    RcloneRcEngine engine;
    QStringList args;
    args << "delete" << "--verbose" << source;

    bool started = false;
    const QString group = runAndWait(engine, args, &started);
    QVERIFY2(started, "the command never started");
    QVERIFY2(group.startsWith("job/"), qPrintable("group was " + group));
  }

  // Several selected items go to rclone as one job/batch call. rclone calls
  // the whole job a success even when an item in it failed, so the item that
  // wasn't there has to come out of the per-item results.
  void severalDeletesGoThroughOneBatchAndNameTheFailure() {
    const QString root = makeTree("batch-delete");

    RcloneRcEngine engine;
    RcloneRcEngine::StartedJob started;
    const QJsonObject status = runDeleteBatch(
        engine, "batch-delete", QStringList() << "--fast-list", &started);
    QVERIFY2(started.jobId >= 0, qPrintable(started.error));
    QVERIFY2(started.group.startsWith("rclonebrowser-"),
             qPrintable("group was " + started.group));
    QVERIFY2(!status.isEmpty(), "the batch never finished");

    const QStringList failures =
        RcDeleteBatch::Failures(status.value("output"), started.batchLabels);
    QCOMPARE(failures.size(), 1);
    QVERIFY2(failures.first().startsWith("missing.txt: "),
             qPrintable(failures.first()));
    // The job card reads it through RcJobResult and must agree.
    const RcJobResult::Result result =
        RcJobResult::Read(status, started.batchLabels);
    QVERIFY(!result.success);
    QCOMPARE(result.output, failures);
    QCOMPARE(result.problems, failures);
    QCOMPARE(result.error, QString("1 of %1 items couldn't be deleted.")
                               .arg(started.batchLabels.size()));

    QCOMPARE(filesUnder(root), QStringList() << "drop.tmp");
    QVERIFY(!QDir(root + "/sub").exists());
  }

  // A section's global.max_delete = 0 stops each `rclone delete`, and
  // job/batch deleted both files anyway (measured on v1.76.1). So the batch
  // is refused with the reason, and the app runs one job per item.
  void aBatchIsRefusedWhenTheConfigSetsAGlobalOption() {
    const QString root = makeTree("batch-global");
    const QString configPath = QDir(mDir.path()).filePath("batch-global.conf");
    QFile config(configPath);
    QVERIFY(config.open(QIODevice::WriteOnly | QIODevice::Text));
    config.write("[local]\ntype = alias\nremote = " + mDir.path().toUtf8() +
                 "\n[bk]\ntype = alias\nremote = " + root.toUtf8() +
                 "\nglobal.max_delete = 0\n");
    config.close();
    struct Restore {
      QString fixture;
      ~Restore() { SetRcloneConf(fixture); }
    } restore{mConfigPath};
    SetRcloneConf(configPath);

    RcloneRcEngine engine;
    RcloneRcEngine::StartedJob started;
    runDeleteBatch(engine, "batch-global", QStringList(), &started);
    QCOMPARE(started.jobId, -1);
    QVERIFY2(started.error.contains("bk") && started.error.contains("global."),
             qPrintable(started.error));
    QCOMPARE(filesUnder(root).size(), 4);
  }

  // The default options ride along in the batch's _config. rclone ignores a
  // _config key it doesn't know without an error, so only deleting nothing
  // under --dry-run shows the option really arrived.
  void theDefaultOptionsReachTheBatch() {
    const QString root = makeTree("batch-dry-run");

    RcloneRcEngine engine;
    RcloneRcEngine::StartedJob started;
    const QJsonObject status = runDeleteBatch(
        engine, "batch-dry-run", QStringList() << "--dry-run", &started);
    QVERIFY2(started.jobId >= 0, qPrintable(started.error));
    QVERIFY2(!status.isEmpty(), "the batch never finished");

    QCOMPARE(filesUnder(root).size(), 4);
  }

  // The source a scheduled sync finds empty: an unplugged drive, an expired
  // login. The cap has to reach the daemon's _config and stop the deletes
  // there, and the reason has to come back where the job card reads it.
  // job/status only says "failed to delete N files"; core/stats lastError
  // carries rclone's cap message.
  void theDeleteCapStopsASyncOnTheDaemon() {
    const QString source = QDir(mDir.path()).filePath("cap-empty-src");
    QVERIFY(QDir().mkpath(source));
    const QString dest = QDir(mDir.path()).filePath("cap-dst");
    QVERIFY(QDir().mkpath(dest));
    for (int i = 1; i <= 5; ++i) {
      QFile file(dest + QString("/f%1.txt").arg(i));
      QVERIFY(file.open(QIODevice::WriteOnly));
      file.write("keep me");
    }

    RcloneRcEngine engine;
    RcloneRcEngine::StartedJob job;
    bool called = false;
    engine.runCommand(QStringList() << "sync" << "--max-delete" << "2"
                                    << source << dest,
                      this, [&](const RcloneRcEngine::StartedJob &started) {
                        job = started;
                        called = true;
                      });
    QVERIFY2(QTest::qWaitFor([&]() { return called; }, 60000),
             "the sync never started");
    QVERIFY2(job.jobId >= 0, qPrintable(job.error));
    QVERIFY2(job.group.startsWith("rclonebrowser-"),
             qPrintable("group was " + job.group));

    auto status = std::make_shared<QJsonObject>();
    auto asking = std::make_shared<bool>(false);
    QVERIFY2(QTest::qWaitFor(
                 [&]() {
                   if (!*asking) {
                     *asking = true;
                     engine.jobStatus(job.jobId, this,
                                      [status, asking](const QJsonObject &s,
                                                       const QString &error) {
                                        *asking = false;
                                        if (error.isEmpty() &&
                                            s.value("finished").toBool()) {
                                          *status = s;
                                        }
                                      });
                   }
                   return !status->isEmpty();
                 },
                 60000),
             "the sync never finished");
    QVERIFY2(!status->value("success").toBool(),
             "a sync stopped by the cap reported success");
    QCOMPARE(filesUnder(dest).size(), 3);

    QJsonObject stats;
    bool statsCalled = false;
    engine.coreStats(job.group, this,
                     [&](const QJsonObject &s, const QString &) {
                       stats = s;
                       statsCalled = true;
                     });
    QVERIFY(QTest::qWaitFor([&]() { return statsCalled; }, 30000));
    const QString lastError = stats.value("lastError").toString();
    QVERIFY2(RcloneExitCode::IsDeleteCapError(lastError),
             qPrintable("lastError was: " + lastError + " / job error: " +
                        status->value("error").toString()));
  }

  // A Sync with a flag options/info doesn't list (--one-file-system) goes
  // through core/command. job/status calls that job a success whenever the
  // daemon ran the command; the cap stop is only in the child rclone's
  // output.
  void theDeleteCapStopsASyncOnCoreCommand() {
    const QString source = QDir(mDir.path()).filePath("cap-cmd-src");
    QVERIFY(QDir().mkpath(source));
    const QString dest = QDir(mDir.path()).filePath("cap-cmd-dst");
    QVERIFY(QDir().mkpath(dest));
    for (int i = 1; i <= 5; ++i) {
      QFile file(dest + QString("/f%1.txt").arg(i));
      QVERIFY(file.open(QIODevice::WriteOnly));
      file.write("keep me");
    }

    RcloneRcEngine engine;
    RcloneRcEngine::StartedJob job;
    bool called = false;
    engine.runCommand(QStringList() << "sync" << "--one-file-system"
                                    << "--max-delete" << "2" << source << dest,
                      this, [&](const RcloneRcEngine::StartedJob &started) {
                        job = started;
                        called = true;
                      });
    QVERIFY2(QTest::qWaitFor([&]() { return called; }, 60000),
             "the sync never started");
    QVERIFY2(job.jobId >= 0, qPrintable(job.error));
    QVERIFY2(job.group.startsWith("job/"),
             qPrintable("expected the core/command route, group was " +
                        job.group));

    auto status = std::make_shared<QJsonObject>();
    auto asking = std::make_shared<bool>(false);
    QVERIFY2(QTest::qWaitFor(
                 [&]() {
                   if (!*asking) {
                     *asking = true;
                     engine.jobStatus(job.jobId, this,
                                      [status, asking](const QJsonObject &s,
                                                       const QString &error) {
                                        *asking = false;
                                        if (error.isEmpty() &&
                                            s.value("finished").toBool()) {
                                          *status = s;
                                        }
                                      });
                   }
                   return !status->isEmpty();
                 },
                 60000),
             "the sync never finished");
    QCOMPARE(filesUnder(dest).size(), 3);

    const RcJobResult::Result result = RcJobResult::Read(*status, {});
    QVERIFY2(!result.success,
             qPrintable("a capped sync read as a success: " +
                        QJsonDocument(*status).toJson()));
    QVERIFY2(!result.deleteCapLine.isEmpty(),
             qPrintable("no cap line in: " + result.output.join('\n')));
    QVERIFY(!result.error.isEmpty());
  }

  // --max-transfer stops a run on purpose, and the CLI route calls exit 8 a
  // success. Every daemon route must read it the same way: core/command
  // (a Sync with an unlisted flag), sync/sync and sync/copy.
  void aTransferLimitStopReadsAsFinishedOnEveryRoute() {
    const QString source = QDir(mDir.path()).filePath("limit-src");
    QVERIFY(QDir().mkpath(source));
    {
      QFile big(source + "/big.bin");
      QVERIFY(big.open(QIODevice::WriteOnly));
      QByteArray block(64 * 1024, '\0');
      for (int i = 0; i < 32; ++i) {
        block.fill(char('a' + i % 26));
        big.write(block);
      }
    }

    const QList<QStringList> routes{
        {"sync", "--one-file-system"},
        {"sync", "--delete-during"},
        {"copy"},
    };
    QStringList groups;
    for (const QStringList &command : routes) {
      const QString dest = QDir(mDir.path()).filePath(
          "limit-dst-" + command.join('_').remove('-'));
      QVERIFY(QDir().mkpath(dest));
      RcloneRcEngine engine;
      RcloneRcEngine::StartedJob job;
      const QJsonObject status = RunToEnd(
          engine,
          QStringList(command) << "--max-transfer" << "1k" << "--transfers"
                               << "1" << source << dest,
          &job);
      QVERIFY2(!status.isEmpty(), qPrintable(command.first() + " never finished"));
      groups << job.group;
      const RcJobResult::Result result = RcJobResult::Read(status, {});
      QVERIFY2(result.exitCode == 8 && result.success,
               qPrintable(QString("%1 via %2 read as exit %3: %4")
                              .arg(command.first(), job.group)
                              .arg(result.exitCode)
                              .arg(QString::fromUtf8(
                                  QJsonDocument(status).toJson()))));
      QVERIFY(result.error.isEmpty());
    }
    // Each route really ran: --one-file-system sends the first Sync through
    // core/command, and the other two go to sync/sync and sync/copy.
    QVERIFY2(groups.at(0).startsWith("job/"), qPrintable(groups.join(", ")));
    QVERIFY2(groups.at(1).startsWith("rclonebrowser-"),
             qPrintable(groups.join(", ")));
    QVERIFY2(groups.at(2).startsWith("rclonebrowser-"),
             qPrintable(groups.join(", ")));
  }

  // Every Sync the app builds names a delete timing. Each one has to reach
  // sync/sync with that timing applied, so its card reads live stats from
  // its own group. A --max-transfer stop shows the timing: before and
  // during delete first, and after skips the deletes once the copy failed.
  void eachDeleteTimingRunsOnTheSyncRoute() {
    const QString source = QDir(mDir.path()).filePath("timing-src");
    QVERIFY(QDir().mkpath(source));
    {
      QFile big(source + "/big.bin");
      QVERIFY(big.open(QIODevice::WriteOnly));
      QByteArray block(64 * 1024, '\0');
      for (int i = 0; i < 32; ++i) {
        block.fill(char('a' + i % 26));
        big.write(block);
      }
    }
    const QList<QPair<QString, bool>> timings{{"--delete-before", true},
                                              {"--delete-during", true},
                                              {"--delete-after", false}};
    for (const auto &timing : timings) {
      const QString dest = QDir(mDir.path()).filePath(
          "timing-dst" + QString(timing.first).remove('-'));
      QVERIFY(QDir().mkpath(dest));
      for (int i = 1; i <= 3; ++i) {
        QFile old(dest + QString("/old%1.txt").arg(i));
        QVERIFY(old.open(QIODevice::WriteOnly));
        old.write("old");
      }
      // The options a default Sync from the transfer dialog carries.
      const QStringList args{"sync",
                             timing.first,
                             "--max-delete",
                             "100",
                             "--verbose",
                             "--transfers",
                             "1",
                             "--checkers",
                             "8",
                             "--contimeout",
                             "60s",
                             "--timeout",
                             "300s",
                             "--retries",
                             "1",
                             "--low-level-retries",
                             "10",
                             "--max-transfer",
                             "1k",
                             "--use-json-log",
                             "--stats",
                             "1s",
                             "--stats-file-name-length",
                             "0",
                             source,
                             dest};
      RcloneRcEngine engine;
      RcloneRcEngine::StartedJob job;
      const QJsonObject status = RunToEnd(engine, args, &job);
      QVERIFY2(!status.isEmpty(), qPrintable(timing.first + " never finished"));
      QVERIFY2(job.group.startsWith("rclonebrowser-"),
               qPrintable(timing.first + " ran via " + job.group));

      const QStringList left = filesUnder(dest);
      const bool deletedFirst = !left.contains("old1.txt");
      QVERIFY2(deletedFirst == timing.second,
               qPrintable(timing.first + " left " + left.join(", ")));

      QJsonObject stats;
      bool statsCalled = false;
      engine.coreStats(job.group, this,
                       [&](const QJsonObject &s, const QString &) {
                         stats = s;
                         statsCalled = true;
                       });
      QVERIFY(QTest::qWaitFor([&]() { return statsCalled; }, 30000));
      QVERIFY2(stats.value("bytes").toDouble() > 0,
               qPrintable(timing.first + " stats: " +
                          QJsonDocument(stats).toJson()));
    }
  }

  // sync/copy takes --error-on-no-transfer into its _config, then reports a
  // run that copied nothing as plain success. The process route exits 9, so
  // the card reads the transfer count to say the same.
  void nothingToCopyOnTheNativeRouteReadsAsExit9() {
    const QString source = QDir(mDir.path()).filePath("none-src");
    const QString dest = QDir(mDir.path()).filePath("none-dst");
    QVERIFY(QDir().mkpath(source));
    QVERIFY(QDir().mkpath(dest));
    for (const QString &dir : {source, dest}) {
      QFile same(dir + "/same.txt");
      QVERIFY(same.open(QIODevice::WriteOnly));
      same.write("unchanged");
    }
    {
      // setFileTime needs the file open.
      QFile copy(dest + "/same.txt");
      QVERIFY(copy.open(QIODevice::ReadWrite));
      QVERIFY(copy.setFileTime(
          QFileInfo(source + "/same.txt").lastModified(),
          QFileDevice::FileModificationTime));
    }

    const QStringList args{"copy", "--error-on-no-transfer", source, dest};
    RcloneRcEngine engine;
    RcloneRcEngine::StartedJob job;
    const QJsonObject status = RunToEnd(engine, args, &job);
    QVERIFY2(!status.isEmpty(), "the copy never finished");
    QVERIFY2(job.group.startsWith("rclonebrowser-"), qPrintable(job.group));
    const RcJobResult::Result result = RcJobResult::Read(status, {});
    QVERIFY(!result.fromCommand);
    QVERIFY2(result.success && result.exitCode == 0,
             qPrintable(QString::fromUtf8(QJsonDocument(status).toJson())));

    QJsonObject stats;
    bool statsCalled = false;
    engine.coreStats(job.group, this,
                     [&](const QJsonObject &s, const QString &) {
                       stats = s;
                       statsCalled = true;
                     });
    QVERIFY(QTest::qWaitFor([&]() { return statsCalled; }, 30000));
    QCOMPARE(stats.value("transfers").toInt(), 0);
    QCOMPARE(RcJobResult::WithNoTransferExit(
                 result.exitCode, stats.value("transfers").toInt(), args),
             9);
  }

  void noTransferExitNeedsTheFlagAndNothingCopied() {
    const QStringList flag{"copy", "--error-on-no-transfer", "a:", "b:"};
    QCOMPARE(RcJobResult::WithNoTransferExit(0, 0, flag), 9);
    QCOMPARE(RcJobResult::WithNoTransferExit(
                 0, 0, {"copy", "--error-on-no-transfer=true", "a:", "b:"}),
             9);
    QCOMPARE(RcJobResult::WithNoTransferExit(0, 1, flag), 0);
    QCOMPARE(RcJobResult::WithNoTransferExit(8, 0, flag), 8);
    QCOMPARE(RcJobResult::WithNoTransferExit(0, 0, {"copy", "a:", "b:"}), 0);
    QCOMPARE(RcJobResult::WithNoTransferExit(0, 0, {}), 0);
  }

  // The shapes job/status comes back in, one per route, as rclone sends them.
  void readsEachRoutesResult() {
    const QJsonObject plain{{"finished", true},
                            {"success", true},
                            {"error", ""},
                            {"output", QJsonObject()}};
    RcJobResult::Result result = RcJobResult::Read(plain, {});
    QVERIFY(result.success);
    QVERIFY(result.error.isEmpty());
    QVERIFY(result.output.isEmpty());

    const QJsonObject failed{
        {"finished", true},
        {"success", false},
        {"error", "failed to delete 3 files"},
        {"output", QJsonObject()}};
    result = RcJobResult::Read(failed, {});
    QVERIFY(!result.success);
    QCOMPARE(result.error, QString("failed to delete 3 files"));
    QVERIFY(result.deleteCapLine.isEmpty());

    const QJsonObject commandOk{
        {"finished", true},
        {"success", true},
        {"error", ""},
        {"output", QJsonObject{{"error", false},
                               {"result", "Transferred: 2 / 2, 100%\n"}}}};
    result = RcJobResult::Read(commandOk, {});
    QVERIFY(result.success);
    QCOMPARE(result.output, QStringList() << "Transferred: 2 / 2, 100%");

    const QJsonObject commandFailed{
        {"finished", true},
        {"success", true},
        {"error", ""},
        {"output",
         QJsonObject{{"error", true},
                     {"result", "NOTICE: f1.txt: Deleted\n"
                                "ERROR : Local file system: not deleting "
                                "files as there were IO errors\n"}}}};
    result = RcJobResult::Read(commandFailed, {});
    QVERIFY(!result.success);
    QVERIFY(!result.error.isEmpty());
    QVERIFY(result.deleteCapLine.isEmpty());
    QCOMPARE(result.exitCode, 1);
    // The log now comes back a line at a time, so the card can leave out
    // the lines nobody reads.
    QCOMPARE(result.output,
             QStringList() << "NOTICE: f1.txt: Deleted"
                           << "ERROR : Local file system: not deleting files "
                              "as there were IO errors");
  }

  // core/command never gives the child's exit code, so the result reads it
  // from the log. Lines as rclone v1.76.0 logged them (2026-11-15).
  void infersTheChildExitCodeFromItsLog() {
    const QString transferLimit = Log({
        Line("info", "Starting bandwidth limiter at 50Ki Byte/s"),
        Line("notice",
             "Removing partially written file on error: max transfer limit "
             "reached as set by --max-transfer",
             "big.bin.344ab8b0.partial"),
        Line("error",
             "Failed to copy: max transfer limit reached as set by "
             "--max-transfer",
             "big.bin"),
        Line("error", "Cancelling sync due to fatal error: max transfer limit "
                      "reached as set by --max-transfer"),
        Line("error", "Fatal error received - not attempting retries"),
        Line("notice", "Failed to copy: max transfer limit reached as set by "
                       "--max-transfer"),
    });
    RcJobResult::Result result = RcJobResult::Read(Command(true, transferLimit), {});
    QCOMPARE(result.exitCode, 8);
    QVERIFY(result.success);
    QVERIFY(result.error.isEmpty());
    QVERIFY(result.deleteCapLine.isEmpty());

    const QString duration = Log({
        Line("error", "Failed to copy: context deadline exceeded", "big.bin"),
        Line("error", "max transfer duration reached as set by --max-duration",
             "Local file system at //?/C:/dest"),
        Line("error", "Fatal error received - not attempting retries"),
        Line("notice", "Failed to copy with 3 errors: last error was: max "
                       "transfer duration reached as set by --max-duration"),
    });
    result = RcJobResult::Read(Command(true, duration), {});
    QCOMPARE(result.exitCode, 10);
    QVERIFY(result.success);

    const QString nothing = Log({Line("info", "There was nothing to transfer")});
    result = RcJobResult::Read(Command(true, nothing), {});
    QCOMPARE(result.exitCode, 9);
    QVERIFY(result.success);
    QVERIFY(result.error.isEmpty());

    // A run with nothing to transfer that also hit an error failed on the
    // error, and without --error-on-no-transfer it isn't a stop at all.
    const QString nothingButBroken =
        Log({Line("error", "Failed to read directory: access denied", "docs"),
             Line("info", "There was nothing to transfer")});
    result = RcJobResult::Read(Command(true, nothingButBroken), {});
    QCOMPARE(result.exitCode, 1);
    QVERIFY(!result.success);
    QVERIFY(!result.error.isEmpty());
    result = RcJobResult::Read(Command(false, nothing), {});
    QCOMPARE(result.exitCode, 0);
    QVERIFY(result.success);

    // rclone logs a retry that came good at error level, after the first
    // attempt's errors (lines measured on rclone 1.76.0). Those errors were
    // retried away, so only what follows the last good attempt counts.
    const QString retried = Log({
        Line("error", "Failed to copy: The process cannot access the file",
             "locked.bin"),
        Line("error", "Attempt 1/3 failed with 1 errors and: The process "
                      "cannot access the file"),
        Line("error", "Attempt 2/3 succeeded"),
        Line("info", "There was nothing to transfer"),
    });
    result = RcJobResult::Read(Command(true, retried), {});
    QCOMPARE(result.exitCode, 9);
    QVERIFY(result.success);
    const QString retriedThenBroken =
        Log({Line("error", "Attempt 2/3 succeeded"),
             Line("error", "Failed to read directory: access denied", "docs"),
             Line("info", "There was nothing to transfer")});
    QCOMPARE(RcJobResult::ExitCodeFromLog(retriedThenBroken), 1);
    QVERIFY(RcJobResult::Read(Command(true, retried), {}).fromCommand);

    const QString capped = Log({
        Line("notice", "Deleted", "a.txt"),
        Line("error", "Couldn't delete: --max-delete threshold reached",
             "b.txt"),
        Line("notice", "Failed to sync: --max-delete threshold reached"),
    });
    result = RcJobResult::Read(Command(true, capped), {});
    QCOMPARE(result.exitCode, 7);
    QVERIFY(!result.success);
    QCOMPARE(result.deleteCapLine,
             QString("b.txt: Couldn't delete: --max-delete threshold reached"));
  }

  // resolveExitCode (cmd/cmd.go) takes a missing folder or file, then an
  // error worth a retry, ahead of a no-retry or a fatal one, and cmd.Run's
  // last line names the error the child exits on. Lines as rclone v1.76.0
  // logged them (2026-11-16).
  void readsTheChildsExitCodeFromTheErrorItEndedOn_data() {
    QTest::addColumn<QString>("log");
    QTest::addColumn<int>("exitCode");
    const QString refused =
        "failed to make fs for --backup-dir \":ftp,host=127.0.0.1,port=1:bk\": "
        "NewFs: failed to make FTP connection to \"127.0.0.1:1\": dial tcp "
        "127.0.0.1:1: connectex: No connection could be made because the "
        "target machine actively refused it.";
    const QString noSection =
        "failed to make fs for --backup-dir \"nosuch:bk\": didn't find "
        "section in config file (\"nosuch\")";
    const QString fatalLine = Line(
        "error", "Fatal error received - not attempting retries");
    const QString cantRetryLine = Line(
        "error", "Can't retry any of the errors - not attempting retries");
    QTest::newRow("missing folder")
        << Log({Line("error",
                     "error reading source root directory: directory not found",
                     "Local file system at //?/C:/src"),
                Line("error", "Attempt 1/3 failed with 1 errors and: "
                              "directory not found"),
                Line("error", "Attempt 3/3 failed with 1 errors and: "
                              "directory not found"),
                Line("notice", "Failed to copy: directory not found")})
        << 3;
    QTest::newRow("missing folder, several errors")
        << Log({Line("notice", "Failed to sync with 2 errors: last error "
                               "was: directory not found")})
        << 3;
    QTest::newRow("missing file")
        << Log({Line("notice", "Failed to copyto: object not found")}) << 4;
    QTest::newRow("fatal, refused")
        << Log({fatalLine, Line("notice", "Failed to sync: " + refused)}) << 5;
    QTest::newRow("fatal, no section")
        << Log({fatalLine, Line("notice", "Failed to sync: " + noSection)})
        << 7;
    QTest::newRow("no section, not fatal")
        << Log({Line("notice", "Failed to sync: " + noSection)}) << 1;
    QTest::newRow("can't retry")
        << Log({cantRetryLine, Line("notice", "Failed to copy: boom")}) << 6;
    QTest::newRow("immutable")
        << Log({Line("notice", "Failed to copy: immutable file modified")})
        << 6;
    QTest::newRow("bisync aborted")
        << Log({Line("notice", "Failed to bisync: bisync aborted")}) << 7;
    QTest::newRow("bisync aborted, several errors")
        << Log({Line("notice", "Failed to bisync with 2 errors: last error "
                               "was: bisync aborted")})
        << 7;
    // A soft --max-transfer stop's error is no-retry, so the copy returned
    // the locked file's plain error ahead of it, and the CLI exited 1 on
    // that (measured on v1.76.0).
    QTest::newRow("limit stop, but a plain error last")
        << Log({Line("error",
                     "Failed to copy: read \\\\?\\C:\\lk\\a_locked.txt: The "
                     "process cannot access the file because another process "
                     "has locked a portion of the file.",
                     "a_locked.txt"),
                Line("error", "max transfer limit reached as set by "
                              "--max-transfer",
                     "b.txt"),
                Line("notice", "Failed to copy with 2 errors: last error was: "
                               "read \\\\?\\C:\\lk\\a_locked.txt: The process "
                               "cannot access the file because another "
                               "process has locked a portion of the file.")})
        << 1;
    QTest::newRow("duration stop, but a reset last")
        << Log({Line("error", "max transfer duration reached as set by "
                              "--max-duration"),
                Line("notice", "Failed to copy with 2 errors: last error was: "
                               "read: connection reset by peer")})
        << 5;
    QTest::newRow("source file changed")
        << Log({Line("notice", "Failed to copy: can't copy - source file is "
                               "being updated (size changed from 3145728 to "
                               "3149728)")})
        << 6;
    // A file's own line starts with its name, and the error it names isn't
    // the one the run ended on.
    QTest::newRow("a file's line")
        << Log({Line("error", "Failed to copy: directory not found", "a.txt")})
        << 1;
    // A remote that can't be opened fails before cmd.Run, with its own line.
    QTest::newRow("can't open the destination")
        << Log({Line("critical", "Failed to create file system for "
                                 "destination \":ftp:x\": NewFs: failed to "
                                 "make FTP connection: connection refused")})
        << 1;
    // What rclone refuses before the command runs exits 2: an error the
    // command returned to Main, a flag it doesn't know, which Main logs
    // before --use-json-log took effect, and a count of paths CheckArgs
    // can't take. A destination that's a file is fs.Fatalf, which exits 1.
    QTest::newRow("bisync, first path a file")
        << Log({Line("notice", "Config file \"x.conf\" not found - using "
                               "defaults"),
                Line("notice", "Fatal error: paths must be existing "
                               "directories"),
                "Error: paths must be existing directories",
                "Usage:", "  rclone bisync remote1:path1 remote2:path2 [flags]"})
        << 2;
    QTest::newRow("a flag rclone doesn't know")
        << Log({"Error: unknown flag: --nope", "Usage:",
                "2026/11/16 11:05:43 NOTICE: Fatal error: unknown flag: --nope"})
        << 2;
    QTest::newRow("too many paths")
        << Log({"Usage:", "  rclone copy source:path dest:path [flags]",
                "Command copy needs 2 arguments maximum: you provided 4 non "
                "flag arguments: [\"a\" \"b\" \"x\" \"y\"]"})
        << 2;
    QTest::newRow("bisync, second path a file")
        << Log({Line("critical", "Source doesn't exist or is a directory and "
                                 "destination is a file")})
        << 1;
    QTest::newRow("a critical fatal error")
        << Log({Line("critical", "Fatal error: mount failed")}) << 1;
    QTest::newRow("webdav chunk, 500 until its retries ran out")
        << Log({Line("error", "Failed to copy: uploading chunk failed: 500 "
                              "Internal Server Error",
                     "big.bin"),
                Line("notice", "Failed to copy: uploading chunk failed: 500 "
                               "Internal Server Error")})
        << 6;
  }

  void readsTheChildsExitCodeFromTheErrorItEndedOn() {
    QFETCH(QString, log);
    QFETCH(int, exitCode);
    QCOMPARE(RcJobResult::ExitCodeFromLog(log), exitCode);
    const RcJobResult::Result result = RcJobResult::Read(Command(true, log), {});
    QCOMPARE(result.exitCode, exitCode);
    QVERIFY(!result.success);
  }

  // What resolveExitCode makes of an error from its text: the end of the
  // chain, where Go's "%s: %w" leaves the cause, for an error fs.ErrorDirNotFound,
  // fs.ErrorObjectNotFound or a root fserrors.ShouldRetry retries, and a
  // retriableErrorStrings phrase anywhere.
  void readsTheCauseOfAnError_data() {
    QTest::addColumn<QString>("error");
    QTest::addColumn<int>("cause");
    QTest::newRow("folder") << QString("directory not found") << 3;
    QTest::newRow("folder, wrapped")
        << QString("error reading source root directory: directory not found")
        << 3;
    QTest::newRow("file")
        << QString("failed to open source object: object not found") << 4;
    QTest::newRow("EOF") << QString("read: EOF") << 5;
    QTest::newRow("unexpected EOF") << QString("unexpected EOF") << 5;
    QTest::newRow("reset")
        << QString("read tcp 10.0.0.2:50122->10.0.0.9:22: read: connection "
                   "reset by peer")
        << 5;
    QTest::newRow("refused, Windows")
        << QString("dial tcp 127.0.0.1:1: connectex: No connection could be "
                   "made because the target machine actively refused it.")
        << 5;
    QTest::newRow("timeout")
        << QString("dial tcp 10.255.255.1:21: i/o timeout") << 5;
    QTest::newRow("deadline") << QString("context deadline exceeded") << 5;
    QTest::newRow("TLS handshake")
        << QString("Get \"https://example.com/\": net/http: TLS handshake "
                   "timeout")
        << 5;
    QTest::newRow("client timeout")
        << QString("Get \"https://example.com/\": context deadline exceeded "
                   "(Client.Timeout exceeded while awaiting headers)")
        << 5;
    QTest::newRow("GOAWAY")
        << QString("http2: server sent GOAWAY and closed the connection; "
                   "LastStreamID=1, ErrCode=NO_ERROR")
        << 5;
    // Only the end of the chain is its cause.
    QTest::newRow("folder, not the cause")
        << QString("directory not found: retrying with the parent") << -1;
    QTest::newRow("EOF, part of a word") << QString("read past XEOF") << -1;
    QTest::newRow("immutable") << QString("immutable file modified") << -1;
    QTest::newRow("plain") << QString("boom") << -1;
    QTest::newRow("empty") << QString() << -1;
    // A backend's no-low-level-retry mark: ShouldRetry says no to it before
    // it looks at the cause. webdav marks a chunk only once its retries ran
    // out on an error worth one.
    QTest::newRow("webdav chunk, reset")
        << QString("uploading chunk failed: Put \"https://dav.example/up/1\": "
                   "read tcp 10.0.0.2:5->10.0.0.9:443: read: connection reset "
                   "by peer")
        << -1;
    QTest::newRow("webdav chunk, missing folder")
        << QString("uploading chunk failed: directory not found") << 3;
    QTest::newRow("sftp host key, refused after")
        << QString("couldn't connect SSH: ssh: handshake failed: sftp: server "
                   "offered ssh-ed25519 key with fingerprint SHA256:x but no "
                   "key is pinned for this algorithm in host_keys; re-run with "
                   "--sftp-pin-host-key to accept on first use")
        << -1;
  }

  void readsTheCauseOfAnError() {
    QFETCH(QString, error);
    QFETCH(int, cause);
    QCOMPARE(RcJobResult::CauseExitCode(error), cause);
  }

  // resolveExitCode's order once the cause has its say: no-retry, 6, ahead
  // of fatal, 7, else 1.
  void ordersTheExitCodesLikeTheCli_data() {
    QTest::addColumn<QString>("error");
    QTest::addColumn<bool>("fatal");
    QTest::addColumn<bool>("noRetry");
    QTest::addColumn<int>("exitCode");
    QTest::newRow("cause first")
        << QString("directory not found") << true << true << 3;
    QTest::newRow("worth a retry, though fatal")
        << QString("connection refused") << true << false << 5;
    QTest::newRow("no-retry deadline")
        << QString("context deadline exceeded") << false << true << 5;
    QTest::newRow("no-retry before fatal")
        << QString("boom") << true << true << 6;
    QTest::newRow("immutable")
        << QString("immutable file modified") << false << false << 6;
    QTest::newRow("fatal") << QString("boom") << true << false << 7;
    QTest::newRow("plain") << QString("boom") << false << false << 1;
    QTest::newRow("source file changed")
        << QString("can't copy - source file is being updated (mod time "
                   "changed from 2026-11-16 09:00:00 +0000 UTC to 2026-11-16 "
                   "09:00:01 +0000 UTC)")
        << false << false << 6;
    QTest::newRow("webdav chunk out of retries, fatal")
        << QString("uploading chunk failed: unexpected EOF") << true << false
        << 6;
    QTest::newRow("webdav chunk, plain")
        << QString("uploading chunk failed: 403 Forbidden") << false << false
        << 1;
    // webdav retries a chunk on these statuses, which its error puts last.
    QTest::newRow("webdav chunk, 500")
        << QString("uploading chunk failed: 500 Internal Server Error")
        << false << false << 6;
    QTest::newRow("webdav chunk, 503 with a Sabre body")
        << QString("uploading chunk failed: System in maintenance mode.: "
                   "Sabre\\DAV\\Exception\\ServiceUnavailable: 503 Service "
                   "Unavailable")
        << false << false << 6;
    QTest::newRow("webdav chunk, 429 with no reason")
        << QString("uploading chunk failed: 429") << false << false << 6;
    QTest::newRow("webdav chunk, 500 in the message, 400 last")
        << QString("uploading chunk failed: upstream said 500 Busy: 400 Bad "
                   "Request")
        << false << false << 1;
    QTest::newRow("webdav chunk, 5000 is no status")
        << QString("uploading chunk failed: 5000") << false << false << 1;
  }

  void ordersTheExitCodesLikeTheCli() {
    QFETCH(QString, error);
    QFETCH(bool, fatal);
    QFETCH(bool, noRetry);
    QFETCH(int, exitCode);
    QCOMPARE(RcJobResult::ExitCodeForError(error, fatal, noRetry), exitCode);
  }

  // The log of a long run is mostly stats every second and a line per file.
  // The card shows rclone's notices and errors, the log panel only the
  // errors and warnings, and neither gets thousands of lines in one go.
  void keepsTheCardToTheLinesThatMatter() {
    QStringList lines;
    lines << Stats(1) << Line("info", "Copied (new)", "a.txt")
          << Line("notice", "Deleted", "old.txt")
          << Line("warning", "Can't follow symlink", "link")
          << Line("error", "Failed to copy: access denied", "b.txt") << Stats(2)
          << "panic: plain text from a crash";
    RcJobResult::Result result =
        RcJobResult::Read(Command(false, Log(lines)), {});
    QVERIFY(result.success);
    QCOMPARE(result.output,
             QStringList() << "old.txt: Deleted" << "link: Can't follow symlink"
                           << "b.txt: Failed to copy: access denied"
                           << "panic: plain text from a crash");
    QCOMPARE(result.problems,
             QStringList() << "link: Can't follow symlink"
                           << "b.txt: Failed to copy: access denied"
                           << "panic: plain text from a crash");

    // Past the card's own line limit, the log is cut to its last lines with
    // a note, rather than the pane dropping lines silently.
    const qsizetype total = RcJobResult::kMaxShownLines + 50;
    lines.clear();
    for (qsizetype i = 0; i < total; i++) {
      lines << Line("notice", "Deleted", QString("f%1.txt").arg(i)) << Stats(1);
    }
    result = RcJobResult::Read(Command(false, Log(lines)), {});
    QCOMPARE(result.output.size(), RcJobResult::kMaxShownLines + 1);
    QCOMPARE(result.output.first(), QString("(50 earlier lines left out)"));
    QCOMPARE(result.output.at(1), QString("f50.txt: Deleted"));
    QCOMPARE(result.output.last(), QString("f%1.txt: Deleted").arg(total - 1));
    QVERIFY(result.problems.isEmpty());

    // The log panel gets at most its own 500 lines of problems.
    const qsizetype errors = RcJobResult::kMaxProblems + 20;
    lines.clear();
    for (qsizetype i = 0; i < errors; i++) {
      lines << Line("error", "Failed to copy: denied", QString("e%1").arg(i));
    }
    result = RcJobResult::Read(Command(false, Log(lines)), {});
    QCOMPARE(result.problems.size(), RcJobResult::kMaxProblems + 1);
    QCOMPARE(result.problems.first(), QString("(20 earlier problems left out)"));
    QCOMPARE(result.problems.last(),
             QString("e%1: Failed to copy: denied").arg(errors - 1));
    QCOMPARE(result.output.size(), errors);
  }

private:
  // Starts args on the daemon and waits for job/status to say finished.
  // Empty when it never started or never finished.
  QJsonObject RunToEnd(RcloneRcEngine &engine, const QStringList &args,
                       RcloneRcEngine::StartedJob *job) {
    bool called = false;
    engine.runCommand(args, this,
                      [&](const RcloneRcEngine::StartedJob &started) {
                        *job = started;
                        called = true;
                      });
    if (!QTest::qWaitFor([&]() { return called; }, 60000) || job->jobId < 0) {
      qWarning() << "never started:" << job->error;
      return QJsonObject();
    }
    auto status = std::make_shared<QJsonObject>();
    auto asking = std::make_shared<bool>(false);
    const bool finished = QTest::qWaitFor(
        [&]() {
          if (!*asking) {
            *asking = true;
            engine.jobStatus(job->jobId, this,
                             [status, asking](const QJsonObject &s,
                                              const QString &error) {
                               *asking = false;
                               if (error.isEmpty() &&
                                   s.value("finished").toBool()) {
                                 *status = s;
                               }
                             });
          }
          return !status->isEmpty();
        },
        60000);
    if (!finished) {
      qWarning() << "job" << job->jobId << "never finished";
    }
    return *status;
  }

  static QString Line(const QString &level, const QString &msg,
                      const QString &object = QString()) {
    QJsonObject line{{"time", "2026-11-15T19:10:39.2225348-05:00"},
                     {"level", level},
                     {"msg", msg},
                     {"source", "sync/sync.go:313"}};
    if (!object.isEmpty()) {
      line.insert("object", object);
      line.insert("objectType", "*local.Object");
    }
    return QString::fromUtf8(QJsonDocument(line).toJson(QJsonDocument::Compact));
  }

  static QString Stats(int bytes) {
    const QJsonObject line{
        {"level", "info"},
        {"msg", "\nTransferred:   \t  0 B / 0 B, -, 0 B/s, ETA -\n"},
        {"stats", QJsonObject{{"bytes", bytes}, {"transfers", 0}}}};
    return QString::fromUtf8(QJsonDocument(line).toJson(QJsonDocument::Compact));
  }

  static QString Log(const QStringList &lines) {
    return lines.join('\n') + '\n';
  }

  static QJsonObject Command(bool error, const QString &log) {
    return QJsonObject{{"finished", true},
                       {"success", true},
                       {"error", ""},
                       {"output", QJsonObject{{"error", error}, {"result", log}}}};
  }
};

QTEST_MAIN(RcRouteTest)
#include "rc_route_test.moc"
