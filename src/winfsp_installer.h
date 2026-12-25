#pragma once

#include <QString>
#include <QUrl>
#include <QtGlobal>

#include <functional>

class QWidget;

#if defined(Q_OS_WIN32)

// Installs WinFsp when a mount needs it: finds the current stable MSI on
// WinFsp's GitHub releases, checks who signed it and hands it to Windows
// Installer, which asks for admin rights.
namespace WinFspInstaller {

inline constexpr char kReleaseUrl[] =
    "https://api.github.com/repos/winfsp/winfsp/releases/latest";
// The company WinFsp's installer is signed by.
inline constexpr char kPublisher[] = "NAVIMATICS LLC";

struct Source {
  QUrl release = QUrl(QString::fromLatin1(kReleaseUrl));
  QString publisher = QString::fromLatin1(kPublisher);
  // Runs without admin rights in place of Windows Installer. Only tests set
  // it.
  QString installer = QString();
};

// Why the file at path isn't something publisher signed, or empty when it is.
QString SignatureProblem(const QString &path, const QString &publisher);

// Says a mount needs WinFsp and offers to install it or open its download
// page. installed runs only once Windows Installer has finished with it.
void Offer(QWidget *parent, const Source &source,
           const std::function<void()> &installed);

} // namespace WinFspInstaller

#endif
