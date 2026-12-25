#pragma once

#include "pch.h"

// The arguments, login and card text for `rclone serve`. A serve hands a
// remote's files to whoever can reach its port, so it starts out reachable
// from this computer only, with a login where the protocol has one, and
// read-only.
namespace ServeArgs {

struct Plan {
  // "serve", the protocol and its own flags. The caller adds the config, the
  // shared options and the path. Never the login: other users on this
  // computer can read a process's arguments.
  QStringList args;
  // The login, for the child's environment.
  QMap<QString, QString> environment;
  // What to connect to.
  QString url;
  // Empty for a protocol without a login. For s3 these are the access key
  // and the secret key.
  QString user;
  QString password;
  // Who can reach it and what they can do, in a sentence or two.
  QString access;
};

// The protocols this computer's rclone can serve.
QStringList Protocols();
// False for the ones that never take a write, whatever the flags say.
bool TakesWrites(const QString &protocol);
QString DefaultAddress(const QString &protocol);
// An empty address means the default one.
Plan Build(const QString &protocol, const QString &address, bool allowWrites);

} // namespace ServeArgs
