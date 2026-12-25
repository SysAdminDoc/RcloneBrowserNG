#include "login_item.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>

namespace {
const char kRunValueName[] = "Rclone Browser NG";
const char kAgentLabel[] = "io.github.sysadmindoc.rclonebrowserng.login";
const char kDesktopFileName[] = "rclone-browser-ng.desktop";

QString XmlEscaped(QString text) {
  return text.replace('&', "&amp;").replace('<', "&lt;").replace('>', "&gt;");
}

QString XmlUnescaped(QString text) {
  return text.replace("&lt;", "<").replace("&gt;", ">").replace("&amp;", "&");
}

// An Exec argument in double quotes. The desktop entry spec escapes ", `, $
// and \ inside quotes, and the string rules double the backslash again.
QString DesktopQuoted(const QString &path) {
  QString out;
  for (const QChar c : path) {
    if (c == '\\') {
      out += "\\\\\\\\";
    } else if (c == '"' || c == '`' || c == '$') {
      out += '\\';
      out += c;
    } else if (c == '%') {
      out += "%%";
    } else {
      out += c;
    }
  }
  return '"' + out + '"';
}

QString DesktopUnquoted(const QString &exec) {
  if (!exec.startsWith('"')) {
    return exec.section(' ', 0, 0);
  }
  QString out;
  for (int i = 1; i < exec.size(); ++i) {
    const QChar c = exec.at(i);
    if (c == '"') {
      return out;
    }
    if (c == '\\' && exec.mid(i, 4) == QLatin1String("\\\\\\\\")) {
      out += '\\';
      i += 3;
    } else if (c == '\\' && i + 1 < exec.size()) {
      out += exec.at(++i);
    } else if (c == '%' && exec.mid(i, 2) == QLatin1String("%%")) {
      out += '%';
      ++i;
    } else {
      out += c;
    }
  }
  return QString();
}
} // namespace

LoginItem::Platform LoginItem::CurrentPlatform() {
#if defined(Q_OS_WIN)
  return Platform::Windows;
#elif defined(Q_OS_MACOS)
  return Platform::MacOS;
#else
  return Platform::Linux;
#endif
}

QString LoginItem::DefaultLocation(Platform platform) {
  switch (platform) {
  case Platform::Windows:
    return "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\"
           "Run";
  case Platform::MacOS:
    return QDir::homePath() + "/Library/LaunchAgents";
  case Platform::Linux:
    break;
  }
  const QString config =
      QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
  return (config.isEmpty() ? QDir::homePath() + "/.config" : config) +
         "/autostart";
}

QString LoginItem::CurrentBinary() {
  const QString appImage = qEnvironmentVariable("APPIMAGE");
  if (!appImage.isEmpty() && QFileInfo::exists(appImage)) {
    return appImage;
  }
  return QCoreApplication::applicationFilePath();
}

QString LoginItem::EntryText(Platform platform, const QString &binary) {
  switch (platform) {
  case Platform::Windows:
    return QString("\"%1\" --minimized").arg(QDir::toNativeSeparators(binary));
  case Platform::MacOS:
    return QString(
               "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
               "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
               "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
               "<plist version=\"1.0\">\n"
               "<dict>\n"
               "  <key>Label</key>\n"
               "  <string>%1</string>\n"
               "  <key>ProgramArguments</key>\n"
               "  <array>\n"
               "    <string>%2</string>\n"
               "    <string>--minimized</string>\n"
               "  </array>\n"
               "  <key>RunAtLoad</key>\n"
               "  <true/>\n"
               "</dict>\n"
               "</plist>\n")
        .arg(QString(kAgentLabel), XmlEscaped(binary));
  case Platform::Linux:
    break;
  }
  return QString("[Desktop Entry]\n"
                 "Type=Application\n"
                 "Name=Rclone Browser NG\n"
                 "Comment=Starts minimized to the tray at login\n"
                 "Exec=%1 --minimized\n"
                 "Icon=io.github.sysadmindoc.rclonebrowserng\n"
                 "Terminal=false\n"
                 "X-GNOME-Autostart-enabled=true\n")
      .arg(DesktopQuoted(binary));
}

QString LoginItem::BinaryFromEntry(Platform platform, const QString &entry) {
  switch (platform) {
  case Platform::Windows:
    if (entry.startsWith('"')) {
      return QDir::fromNativeSeparators(entry.section('"', 1, 1));
    }
    return QDir::fromNativeSeparators(entry.section(' ', 0, 0));
  case Platform::MacOS: {
    static const QRegularExpression program(
        "<key>ProgramArguments</key>\\s*<array>\\s*<string>([^<]*)</string>");
    const QRegularExpressionMatch match = program.match(entry);
    return match.hasMatch() ? XmlUnescaped(match.captured(1)) : QString();
  }
  case Platform::Linux:
    break;
  }
  for (const QString &line : entry.split('\n')) {
    if (line.startsWith("Exec=")) {
      return DesktopUnquoted(line.mid(5).trimmed());
    }
  }
  return QString();
}

LoginItem::LoginItem(Platform platform, const QString &location)
    : mPlatform(platform),
      mLocation(location.isEmpty() ? DefaultLocation(platform) : location) {}

QString LoginItem::entryFile() const {
  return mLocation + "/" +
         (mPlatform == Platform::MacOS ? QString(kAgentLabel) + ".plist"
                                       : QString(kDesktopFileName));
}

QString LoginItem::readEntry() const {
  if (mPlatform == Platform::Windows) {
    return QSettings(mLocation, QSettings::NativeFormat)
        .value(kRunValueName)
        .toString();
  }
  QFile file(entryFile());
  if (!file.open(QIODevice::ReadOnly)) {
    return QString();
  }
  return QString::fromUtf8(file.readAll());
}

bool LoginItem::isEnabled() const { return !readEntry().isEmpty(); }

QString LoginItem::registeredBinary() const {
  const QString entry = readEntry();
  return entry.isEmpty() ? QString() : BinaryFromEntry(mPlatform, entry);
}

bool LoginItem::setEnabled(bool enabled, const QString &binary,
                           QString *error) {
  if (mPlatform == Platform::Windows) {
    QSettings run(mLocation, QSettings::NativeFormat);
    if (enabled) {
      run.setValue(kRunValueName, EntryText(mPlatform, binary));
    } else {
      run.remove(kRunValueName);
    }
    run.sync();
    if (run.status() != QSettings::NoError) {
      if (error) {
        *error = "Windows didn't let the app change its startup entry.";
      }
      return false;
    }
    return true;
  }

  if (!enabled) {
    QFile file(entryFile());
    if (file.exists() && !file.remove()) {
      if (error) {
        *error = QString("Can't remove %1: %2")
                     .arg(QDir::toNativeSeparators(entryFile()),
                          file.errorString());
      }
      return false;
    }
    return true;
  }
  if (!QDir().mkpath(mLocation)) {
    if (error) {
      *error = QString("Can't create %1").arg(mLocation);
    }
    return false;
  }
  QSaveFile file(entryFile());
  if (!file.open(QIODevice::WriteOnly)) {
    if (error) {
      *error = QString("Can't write %1: %2").arg(entryFile(), file.errorString());
    }
    return false;
  }
  file.write(EntryText(mPlatform, binary).toUtf8());
  if (!file.commit()) {
    if (error) {
      *error = QString("Can't write %1: %2").arg(entryFile(), file.errorString());
    }
    return false;
  }
  return true;
}

bool LoginItem::repair(const QString &binary) {
  const QString registered = registeredBinary();
  const Qt::CaseSensitivity paths = mPlatform == Platform::Windows
                                        ? Qt::CaseInsensitive
                                        : Qt::CaseSensitive;
  if (!isEnabled() || registered.compare(binary, paths) == 0) {
    return false;
  }
  // Another copy that still exists keeps its entry. Only a moved or deleted
  // one hands it over.
  if (!registered.isEmpty() && QFileInfo::exists(registered)) {
    return false;
  }
  return setEnabled(true, binary, nullptr);
}
