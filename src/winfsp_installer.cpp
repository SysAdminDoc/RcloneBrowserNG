#include "winfsp_installer.h"

#if defined(Q_OS_WIN32)

#include "rclone_installer.h"
#include "winfsp_floor.h"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QTemporaryDir>

#include <memory>

#include <qt_windows.h>
// After windows.h, which they need.
#include <softpub.h>
#include <wincrypt.h>
#include <wintrust.h>

namespace WinFspInstaller {

namespace {

struct Package {
  QString version;
  QUrl url;
};

// The MSI among a release's files. The release also has a zip of tests.
Package PackageFromRelease(const QByteArray &json) {
  static const QRegularExpression name(
      QStringLiteral(R"(^winfsp-(\d+\.\d+\.\d+)\.msi$)"));
  const QJsonArray assets =
      QJsonDocument::fromJson(json).object().value("assets").toArray();
  for (const QJsonValue &asset : assets) {
    const QRegularExpressionMatch match =
        name.match(asset.toObject().value("name").toString());
    if (match.hasMatch()) {
      return {match.captured(1),
              QUrl(asset.toObject().value("browser_download_url").toString())};
    }
  }
  return {};
}

// What Windows Installer's exit code means, empty for an install that worked.
QString ExitProblem(quint32 code) {
  switch (code) {
  case ERROR_SUCCESS:
  case ERROR_SUCCESS_REBOOT_INITIATED:
  case ERROR_SUCCESS_REBOOT_REQUIRED:
    return QString();
  case ERROR_INSTALL_USEREXIT:
    return QStringLiteral("the installation was cancelled");
  case ERROR_INSTALL_ALREADY_RUNNING:
    return QStringLiteral("Windows is busy with another installation");
  default:
    return QStringLiteral("the installer stopped with code %1").arg(code);
  }
}

// From System32 by full path, never whatever "msiexec" PATH finds first.
QString WindowsInstaller() {
  wchar_t system[MAX_PATH] = {};
  const UINT length = GetSystemDirectoryW(system, MAX_PATH);
  if (length == 0 || length >= MAX_PATH) {
    return QString();
  }
  return QDir(QString::fromWCharArray(system, static_cast<int>(length)))
      .filePath(QStringLiteral("msiexec.exe"));
}

RcloneInstaller::Download::Source From(const QUrl &release) {
  RcloneInstaller::Download::Source source;
  source.base = release;
  return source;
}

class Job : public RcloneInstaller::Download {
public:
  Job(const WinFspInstaller::Source &source, QObject *parent)
      : Download(From(source.release), parent), mSource(source) {}
  ~Job() override { unlock(); }

  void start(const QString &) override {
    emit stage(QStringLiteral("Finding the current WinFsp..."));
    get(mSource.release, [this](const QByteArray &body) {
      const Package package = PackageFromRelease(body);
      if (package.version.isEmpty()) {
        fail(QStringLiteral("WinFsp's release list had no installer in it."));
        return;
      }
      if (WinFspFloor::IsBelowFloor(package.version)) {
        fail(QStringLiteral("GitHub offered WinFsp %1, which is older than "
                            "%2, the oldest version without known security "
                            "holes. Nothing was installed.")
                 .arg(package.version,
                      QString::fromLatin1(WinFspFloor::kMinimumVersion)));
        return;
      }
      mVersion = package.version;
      emit stage(QStringLiteral("Downloading WinFsp v%1...").arg(mVersion));
      get(
          package.url, [this](const QByteArray &msi) { install(msi); }, true);
    });
  }

private:
  void install(const QByteArray &msi) {
    const QString path =
        mFolder.filePath(QStringLiteral("winfsp-%1.msi").arg(mVersion));
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(msi) != msi.size()) {
      fail(QStringLiteral("Couldn't save the download to %1: %2")
               .arg(QDir::toNativeSeparators(path), file.errorString()));
      return;
    }
    file.close();
    // Held open so nothing can change the file between the check and the
    // install, which runs with admin rights.
    mLock = CreateFileW(
        QDir::toNativeSeparators(path).toStdWString().c_str(), GENERIC_READ,
        FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (mLock == INVALID_HANDLE_VALUE) {
      fail(QStringLiteral("Couldn't open the download at %1 (error %2).")
               .arg(QDir::toNativeSeparators(path))
               .arg(GetLastError()));
      return;
    }
    const QString problem = SignatureProblem(path, mSource.publisher);
    if (!problem.isEmpty()) {
      fail(QStringLiteral("The WinFsp download failed its signature check: "
                          "%1. Nothing was installed.")
               .arg(problem));
      return;
    }

    emit stage(QStringLiteral("Installing WinFsp v%1...").arg(mVersion));
    ShellRun run;
    run.elevated = mSource.installer.isEmpty();
    run.program = run.elevated ? WindowsInstaller() : mSource.installer;
    run.arguments = QStringList{
        QStringLiteral("/i"), QDir::toNativeSeparators(path),
        QStringLiteral("/qb"), QStringLiteral("/norestart")};
    run.visible = run.elevated;
    runThroughShell(run, [this](const QString &notRun, quint32 code) {
      unlock();
      const QString why = notRun.isEmpty() ? ExitProblem(code) : notRun;
      if (!why.isEmpty()) {
        fail(QStringLiteral("WinFsp wasn't installed: %1.").arg(why));
        return;
      }
      succeed(QString());
    });
  }

  void unlock() {
    if (mLock != INVALID_HANDLE_VALUE) {
      CloseHandle(mLock);
      mLock = INVALID_HANDLE_VALUE;
    }
  }

  const WinFspInstaller::Source mSource;
  QTemporaryDir mFolder;
  HANDLE mLock = INVALID_HANDLE_VALUE;
};

// The company named in the certificate that signed the file.
QString SignerOf(HANDLE state) {
  CRYPT_PROVIDER_DATA *provider = WTHelperProvDataFromStateData(state);
  CRYPT_PROVIDER_SGNR *signer =
      provider == nullptr
          ? nullptr
          : WTHelperGetProvSignerFromChain(provider, 0, FALSE, 0);
  CRYPT_PROVIDER_CERT *certificate =
      signer == nullptr ? nullptr : WTHelperGetProvCertFromChain(signer, 0);
  if (certificate == nullptr) {
    return QString();
  }
  wchar_t name[256] = {};
  CertGetNameStringW(certificate->pCert, CERT_NAME_ATTR_TYPE, 0,
                     const_cast<char *>(szOID_ORGANIZATION_NAME), name, 256);
  return QString::fromWCharArray(name);
}

} // namespace

QString SignatureProblem(const QString &path, const QString &publisher) {
  const std::wstring file = QDir::toNativeSeparators(path).toStdWString();
  WINTRUST_FILE_INFO info = {};
  info.cbStruct = sizeof(info);
  info.pcwszFilePath = file.c_str();
  WINTRUST_DATA data = {};
  data.cbStruct = sizeof(data);
  data.dwUIChoice = WTD_UI_NONE;
  // A revocation lookup would turn down a good file whenever the
  // certificate's server can't be reached.
  data.fdwRevocationChecks = WTD_REVOKE_NONE;
  data.dwUnionChoice = WTD_CHOICE_FILE;
  data.pFile = &info;
  data.dwStateAction = WTD_STATEACTION_VERIFY;
  GUID policy = WINTRUST_ACTION_GENERIC_VERIFY_V2;
  const HWND noWindow = static_cast<HWND>(INVALID_HANDLE_VALUE);
  const LONG status = WinVerifyTrust(noWindow, &policy, &data);
  const QString signer =
      status == ERROR_SUCCESS ? SignerOf(data.hWVTStateData) : QString();
  data.dwStateAction = WTD_STATEACTION_CLOSE;
  WinVerifyTrust(noWindow, &policy, &data);

  if (status == TRUST_E_NOSIGNATURE) {
    return QStringLiteral("it isn't signed");
  }
  if (status == TRUST_E_BAD_DIGEST) {
    return QStringLiteral("it was changed after it was signed");
  }
  if (status != ERROR_SUCCESS) {
    return QStringLiteral("Windows doesn't trust its signature (error 0x%1)")
        .arg(static_cast<quint32>(status), 8, 16, QLatin1Char('0'));
  }
  if (signer != publisher) {
    return QStringLiteral("it's signed by \"%1\" and not by \"%2\"")
        .arg(signer, publisher);
  }
  return QString();
}

void Offer(QWidget *parent, const Source &source,
           const std::function<void()> &installed) {
  QMessageBox box(QMessageBox::Warning, QStringLiteral("WinFsp required"),
                  WinFspFloor::InstallAdvice() +
                      QStringLiteral("\n\nThe app can download it from there, "
                                     "check its signature and install it. "
                                     "Windows will ask for permission."),
                  QMessageBox::Cancel, parent);
  QPushButton *install = box.addButton(QStringLiteral("Install WinFsp"),
                                       QMessageBox::AcceptRole);
  QPushButton *page = box.addButton(QStringLiteral("Open download page"),
                                    QMessageBox::ActionRole);
  box.setDefaultButton(install);
  box.exec();
  if (box.clickedButton() == page) {
    QDesktopServices::openUrl(QUrl(WinFspFloor::kDownloadUrl));
    return;
  }
  if (box.clickedButton() != install) {
    return;
  }
  RcloneInstaller::RunDownload(
      parent, new Job(source, parent), QStringLiteral("WinFsp"),
      QStringLiteral("You can also install it yourself from %1")
          .arg(QLatin1String(WinFspFloor::kDownloadUrl)),
      QString(),
      [installed](RcloneInstaller::SetupChoice choice, const QString &) {
        if (choice == RcloneInstaller::SetupChoice::Installed) {
          installed();
        }
      });
}

} // namespace WinFspInstaller

#endif
