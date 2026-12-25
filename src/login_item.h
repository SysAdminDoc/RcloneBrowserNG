#pragma once

#include <QString>

// Starts the app minimized when the user logs in: a value under the HKCU Run
// key on Windows, a LaunchAgent on macOS, an XDG autostart entry on Linux.
class LoginItem {
public:
  enum class Platform { Windows, MacOS, Linux };

  static Platform CurrentPlatform();
  // Where entries go: the Run key on Windows, a folder elsewhere.
  static QString DefaultLocation(Platform platform);
  // The program a login should start. From an AppImage that's the AppImage
  // file, not the folder it mounts.
  static QString CurrentBinary();
  // The entry that starts `binary` minimized: the Run value on Windows, the
  // plist on macOS, the .desktop file on Linux.
  static QString EntryText(Platform platform, const QString &binary);
  // The program an entry starts, empty when it can't be read.
  static QString BinaryFromEntry(Platform platform, const QString &entry);

  explicit LoginItem(Platform platform = CurrentPlatform(),
                     const QString &location = QString());

  bool isEnabled() const;
  QString registeredBinary() const;
  bool setEnabled(bool enabled, const QString &binary, QString *error);
  // Points an entry left by a copy that has since moved at `binary`. True
  // when it rewrote one.
  bool repair(const QString &binary);

private:
  Platform mPlatform;
  QString mLocation;

  QString entryFile() const;
  QString readEntry() const;
};
