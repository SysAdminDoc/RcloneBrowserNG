#include "drive_client_id.h"

namespace DriveClientId {

QStringList RemotesOnSharedId(const QJsonObject &dump) {
  QStringList remotes;
  for (auto it = dump.constBegin(); it != dump.constEnd(); ++it) {
    const QJsonObject remote = it.value().toObject();
    const auto isSet = [&remote](const char *key) {
      return !remote.value(QLatin1String(key)).toString().trimmed().isEmpty();
    };
    if (remote.value(QLatin1String("type")).toString() !=
            QLatin1String("drive") ||
        isSet("client_id") || isSet("service_account_file") ||
        isSet("service_account_credentials") ||
        // Signs in with the computer's own Google Cloud account.
        remote.value(QLatin1String("env_auth")).toString() ==
            QLatin1String("true")) {
      continue;
    }
    remotes << it.key();
  }
  return remotes;
}

QString Notice(const QStringList &remotes) {
  if (remotes.isEmpty()) {
    return QString();
  }
  return QStringLiteral("%1 %2 rclone's shared Google client ID, which is "
                        "being retired, so sign-in can stop working. <a "
                        "href=\"%3\">Make your own client ID</a>")
      .arg(remotes.join(QStringLiteral(", ")).toHtmlEscaped(),
           remotes.size() == 1 ? QStringLiteral("uses")
                               : QStringLiteral("use"),
           QString::fromLatin1(kGuideUrl));
}

} // namespace DriveClientId
