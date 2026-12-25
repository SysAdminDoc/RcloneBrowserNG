#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>

// rclone's own Google client ID, which a Google Drive remote uses unless it
// was given one, is being retired during 2026. Remotes that rely on it stop
// working when it goes.
namespace DriveClientId {

// rclone's steps for making a client ID.
inline constexpr char kGuideUrl[] =
    "https://rclone.org/drive/#making-your-own-client-id";

// The Google Drive remotes in `rclone config dump` output (config/dump gives
// the same on a remote rclone) that sign in with rclone's shared client ID.
// One with its own client_id or a service account isn't among them. Reads
// only whether those values are set.
QStringList RemotesOnSharedId(const QJsonObject &dump);

// One line of rich text naming those remotes and linking kGuideUrl. Empty
// for an empty list.
QString Notice(const QStringList &remotes);

} // namespace DriveClientId
