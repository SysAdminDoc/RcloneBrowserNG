#include "serve_args.h"
#include "utils.h"

#include <QHostAddress>

namespace ServeArgs {

namespace {

// "127.0.0.1" from "127.0.0.1:8080", "::1" from "[::1]:8080" and nothing from
// ":8080", which listens on every address.
QString hostOf(const QString &address) {
  QString host = address.left(address.lastIndexOf(QLatin1Char(':')));
  if (host.startsWith(QLatin1Char('[')) && host.endsWith(QLatin1Char(']'))) {
    host = host.mid(1, host.size() - 2);
  }
  return host;
}

bool isLoopback(const QString &address) {
  const QString host = hostOf(address);
  return host == QLatin1String("localhost") || QHostAddress(host).isLoopback();
}

// The address as something on this computer can open it.
QString reachable(const QString &address) {
  const QString host = hostOf(address);
  if (host.isEmpty() || host == QLatin1String("0.0.0.0") ||
      host == QLatin1String("::")) {
    return QStringLiteral("localhost") +
           address.mid(address.lastIndexOf(QLatin1Char(':')));
  }
  return address;
}

} // namespace

QStringList Protocols() {
  QStringList protocols{"http", "webdav", "ftp", "dlna", "s3"};
#if !defined(Q_OS_WIN32)
  protocols << "nfs"; // rclone's Windows builds don't have it
#endif
  return protocols;
}

bool TakesWrites(const QString &protocol) {
  return protocol != QLatin1String("http") && protocol != QLatin1String("dlna");
}

QString DefaultAddress(const QString &protocol) {
  // Players find a DLNA server by its broadcasts, which loopback never sees.
  return protocol == QLatin1String("dlna") ? QStringLiteral(":7879")
                                           : QStringLiteral("127.0.0.1:8080");
}

Plan Build(const QString &protocol, const QString &address, bool allowWrites) {
  Plan plan;
  const QString listen =
      address.isEmpty() ? DefaultAddress(protocol) : address;
  const bool writes = allowWrites && TakesWrites(protocol);
  plan.args << "serve" << protocol << "--addr" << listen;
  if (!writes) {
    plan.args << "--read-only";
  }

  if (protocol == QLatin1String("s3")) {
    plan.user = MakeRcPassword().left(20).toUpper();
    plan.password = MakeRcPassword();
    // rclone reads this variable as a CSV list, so the pair needs quotes to
    // keep its comma ("invalid auth pair" without them, v1.76.1).
    plan.environment.insert(
        "RCLONE_AUTH_KEY",
        QString("\"%1,%2\"").arg(plan.user, plan.password));
  } else if (protocol == QLatin1String("http") ||
             protocol == QLatin1String("webdav") ||
             protocol == QLatin1String("ftp")) {
    plan.user = "user-" + MakeRcPassword().left(6);
    plan.password = MakeRcPassword();
    plan.environment.insert("RCLONE_USER", plan.user);
    plan.environment.insert("RCLONE_PASS", plan.password);
  }

  if (protocol == QLatin1String("dlna") || protocol == QLatin1String("nfs")) {
    plan.url = listen;
  } else {
    plan.url = QString("%1://%2/")
                   .arg(protocol == QLatin1String("ftp")
                            ? QStringLiteral("ftp")
                            : QStringLiteral("http"),
                        reachable(listen));
  }

  const QString can = writes ? QStringLiteral("read and change")
                             : QStringLiteral("read");
  if (protocol == QLatin1String("dlna")) {
    plan.access = QStringLiteral("DLNA has no login. Anyone on the network "
                                 "can read everything in this folder.");
  } else if (isLoopback(listen)) {
    plan.access =
        QString("Only programs on this computer can reach it. They can %1 "
                "the files%2.")
            .arg(can, plan.user.isEmpty() ? QString()
                                          : QStringLiteral(" with this login"));
  } else if (plan.user.isEmpty()) {
    plan.access = QString("This protocol has no login. Anyone on the network "
                          "can %1 the files.")
                      .arg(can);
  } else {
    plan.access = QString("Anyone on the network who has this login can %1 "
                          "the files. The login isn't encrypted on the way.")
                      .arg(can);
  }
  return plan;
}

} // namespace ServeArgs
