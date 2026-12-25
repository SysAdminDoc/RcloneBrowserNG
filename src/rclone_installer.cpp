#include "rclone_installer.h"
#include "http1_request.h"
#include "pgp_clearsign.h"
#include "rclone_security_floor.h"
#include "utils.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QLocale>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkProxyFactory>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTemporaryDir>
#include <QTimer>

#include <chrono>
#include <utility>

#if defined(Q_OS_WIN32)
#include <qt_windows.h>
#include <shellapi.h>
#endif

namespace RcloneInstaller {

namespace {

// rclone.exe is about 90 MB and its zip about 32 MB. Anything far past that
// isn't an rclone release.
constexpr qint64 kMaxDownload = 512LL * 1024 * 1024;
constexpr int kTransferTimeoutMs = 30000;
constexpr int kExtractTimeoutMs = 120000;
#if defined(Q_OS_WIN32)
constexpr int kHelperTimeoutMs = 60000;
#endif

QString &HelperOverride() {
  static QString path;
  return path;
}

#if defined(Q_OS_WIN32)
QString HelperProgram() {
  return HelperOverride().isEmpty() ? QCoreApplication::applicationFilePath()
                                    : HelperOverride();
}
#endif

bool SameDir(const QString &a, const QString &b) {
  const QString left = QDir::cleanPath(QFileInfo(a).absoluteFilePath());
  const QString right = QDir::cleanPath(QFileInfo(b).absoluteFilePath());
#if defined(Q_OS_WIN32)
  return left.compare(right, Qt::CaseInsensitive) == 0;
#else
  return left == right;
#endif
}

// A proxy field from Preferences, "http://user:pass@host:8080" or a bare
// "host:8080". NoProxy when it's empty or can't be read.
QNetworkProxy ProxyFrom(const QString &text, QNetworkProxy::ProxyType type) {
  const QString trimmed = text.trimmed();
  if (trimmed.isEmpty()) {
    return QNetworkProxy(QNetworkProxy::NoProxy);
  }
  const QUrl url(trimmed.contains(QLatin1String("://"))
                     ? trimmed
                     : QStringLiteral("http://") + trimmed);
  if (url.host().isEmpty()) {
    return QNetworkProxy(QNetworkProxy::NoProxy);
  }
  const bool socks =
      type == QNetworkProxy::Socks5Proxy ||
      url.scheme().startsWith(QLatin1String("socks"), Qt::CaseInsensitive);
  return QNetworkProxy(
      socks ? QNetworkProxy::Socks5Proxy : QNetworkProxy::HttpProxy,
      url.host(), static_cast<quint16>(url.port(socks ? 1080 : 80)),
      url.userName(QUrl::FullyDecoded), url.password(QUrl::FullyDecoded));
}

// The no-proxy list as rclone reads it: names cover their subdomains, and an
// address can be a range (127.0.0.0/8). "*" means every host.
bool SkipsProxy(const QString &noProxy, const QString &host) {
  const QHostAddress address(host);
  for (const QString &part : noProxy.split(QLatin1Char(','))) {
    QString entry = part.trimmed();
    if (entry.isEmpty()) {
      continue;
    }
    if (entry == QLatin1String("*")) {
      return true;
    }
    if (!address.isNull()) {
      const auto range = QHostAddress::parseSubnet(entry);
      if (entry == host ||
          (range.second >= 0 && address.isInSubnet(range))) {
        return true;
      }
      continue;
    }
    while (entry.startsWith(QLatin1Char('*')) ||
           entry.startsWith(QLatin1Char('.'))) {
      entry.remove(0, 1);
    }
    if (host.compare(entry, Qt::CaseInsensitive) == 0 ||
        host.endsWith(QLatin1Char('.') + entry, Qt::CaseInsensitive)) {
      return true;
    }
  }
  return false;
}

// The proxy saved in Preferences, which rclone gets through its environment,
// or the system's when none is saved.
class SavedProxyFactory : public QNetworkProxyFactory {
public:
  SavedProxyFactory() {
    const auto settings = GetSettings();
    if (!settings->value("Settings/useProxy").toBool()) {
      return;
    }
    const auto read = [&settings](const char *key,
                                  QNetworkProxy::ProxyType type) {
      return ProxyFrom(settings->value(QLatin1String(key)).toString(), type);
    };
    mHttp = read("Settings/http_proxy", QNetworkProxy::HttpProxy);
    mHttps = read("Settings/https_proxy", QNetworkProxy::HttpProxy);
    mSocks = read("Settings/socksProxy", QNetworkProxy::Socks5Proxy);
    mNoProxy = settings->value("Settings/no_proxy").toString();
  }

  QList<QNetworkProxy> queryProxy(const QNetworkProxyQuery &query) override {
    const bool https = query.protocolTag().compare(QLatin1String("https"),
                                                   Qt::CaseInsensitive) == 0;
    // A saved proxy for the other kind of address still beats going around
    // the proxy.
    for (const QNetworkProxy &proxy :
         {https ? mHttps : mHttp, mSocks, https ? mHttp : mHttps}) {
      if (proxy.type() == QNetworkProxy::NoProxy) {
        continue;
      }
      if (SkipsProxy(mNoProxy, query.peerHostName())) {
        return {QNetworkProxy(QNetworkProxy::NoProxy)};
      }
      return {proxy};
    }
    return systemProxyForQuery(query);
  }

private:
  QNetworkProxy mHttp{QNetworkProxy::NoProxy};
  QNetworkProxy mHttps{QNetworkProxy::NoProxy};
  QNetworkProxy mSocks{QNetworkProxy::NoProxy};
  QString mNoProxy;
};

QString Megabytes(qint64 bytes) {
  return QLocale().toString(static_cast<double>(bytes) / (1024.0 * 1024.0),
                            'f', 1);
}

#if defined(Q_OS_WIN32)
QString QuoteForShell(const QString &argument) {
  if (!argument.isEmpty() &&
      !argument.contains(QRegularExpression(QStringLiteral("[\\s\"]")))) {
    return argument;
  }
  // Windows paths can't hold a quote, so only a trailing backslash needs
  // doubling before the closing quote.
  QString body = argument;
  qsizetype trailing = 0;
  while (trailing < body.size() &&
         body.at(body.size() - 1 - trailing) == QLatin1Char('\\')) {
    ++trailing;
  }
  body += QString(trailing, QLatin1Char('\\'));
  return QLatin1Char('"') + body + QLatin1Char('"');
}
#endif

} // namespace

QString PlatformTag() {
  QString os;
#if defined(Q_OS_WIN32)
  os = QStringLiteral("windows");
#elif defined(Q_OS_MACOS)
  os = QStringLiteral("osx");
#elif defined(Q_OS_LINUX)
  os = QStringLiteral("linux");
#elif defined(Q_OS_FREEBSD)
  os = QStringLiteral("freebsd");
#else
  return QString();
#endif
  const QString cpu = QSysInfo::currentCpuArchitecture();
  QString arch;
  if (cpu == QLatin1String("x86_64")) {
    arch = QStringLiteral("amd64");
  } else if (cpu == QLatin1String("arm64")) {
    arch = QStringLiteral("arm64");
  } else if (cpu == QLatin1String("i386")) {
    arch = QStringLiteral("386");
  } else if (cpu == QLatin1String("arm") && os != QLatin1String("windows") &&
             os != QLatin1String("osx")) {
    arch = QStringLiteral("arm-v7");
  } else {
    return QString();
  }
  return os + QLatin1Char('-') + arch;
}

QString BinaryName(const QString &platform) {
  return platform.startsWith(QLatin1String("windows-"))
             ? QStringLiteral("rclone.exe")
             : QStringLiteral("rclone");
}

QString ParseVersionText(const QByteArray &text) {
  static const QRegularExpression pattern(
      QStringLiteral(R"(^rclone v(\d+\.\d+\.\d+)$)"));
  const QRegularExpressionMatch match =
      pattern.match(QString::fromUtf8(text).trimmed());
  return match.hasMatch() ? match.captured(1) : QString();
}

QString ArchiveName(const QString &version, const QString &platform) {
  return QStringLiteral("rclone-v%1-%2.zip").arg(version, platform);
}

QString ArchiveMember(const QString &version, const QString &platform) {
  return QStringLiteral("rclone-v%1-%2/%3")
      .arg(version, platform, BinaryName(platform));
}

QByteArray ChecksumFor(const QByteArray &sums, const QString &fileName) {
  static const QRegularExpression line(
      QStringLiteral(R"(^([0-9A-Fa-f]{64}) [ *](.+)$)"));
  for (const QByteArray &raw : sums.split('\n')) {
    const QRegularExpressionMatch match =
        line.match(QString::fromUtf8(raw).trimmed());
    if (match.hasMatch() && match.captured(2) == fileName) {
      return match.captured(1).toLower().toLatin1();
    }
  }
  return QByteArray();
}

QList<QByteArray> RcloneReleaseKeys() {
  return {QByteArray(PgpClearsign::kRcloneReleaseKey)};
}

QString InstallDir() {
#if defined(Q_OS_WIN32)
  return QCoreApplication::applicationDirPath();
#else
  return FallbackDir();
#endif
}

QString FallbackDir() {
  return QDir(QStandardPaths::writableLocation(
                  QStandardPaths::AppLocalDataLocation))
      .filePath(QStringLiteral("rclone"));
}

QString FindDownloaded() {
  const QString name = BinaryName(PlatformTag());
  for (const QString &dir : {InstallDir(), FallbackDir()}) {
    const QFileInfo candidate(QDir(dir).filePath(name));
    if (candidate.isFile() && candidate.isExecutable()) {
      return candidate.absoluteFilePath();
    }
  }
  return QString();
}

bool CanWriteTo(const QString &dir) {
  if (dir.isEmpty() || !QDir().mkpath(dir)) {
    return false;
  }
  QFile probe(QDir(dir).filePath(
      QStringLiteral(".rclone-browser-write-test-%1")
          .arg(QCoreApplication::applicationPid())));
  if (!probe.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
    return false;
  }
  probe.close();
  probe.remove();
  return true;
}

QString ConfigPathFromOutput(const QByteArray &output) {
  // "Configuration file is stored at:" or "Configuration file doesn't
  // exist, but rclone will use this path:", then the path on its own line.
  const QStringList lines =
      QString::fromUtf8(output).split(QRegularExpression(QStringLiteral("[\r\n]+")),
                                      Qt::SkipEmptyParts);
  if (lines.size() < 2 ||
      !lines.first().trimmed().startsWith(QStringLiteral("Configuration file"))) {
    return QString();
  }
  const QString path =
      QDir::cleanPath(QDir::fromNativeSeparators(lines.last().trimmed()));
  return QFileInfo(path).isAbsolute() ? path : QString();
}

void AskConfigPath(const QString &rclone, QObject *context,
                   const std::function<void(const QString &)> &done) {
  auto *process = new QProcess(context);
  auto answered = std::make_shared<bool>(false);
  const auto answer = [process, done, answered](const QString &path) {
    if (*answered) {
      return;
    }
    *answered = true;
    process->deleteLater();
    if (done) {
      done(path);
    }
  };
  QObject::connect(process, &QProcess::finished, process,
                   [process, answer](int code, QProcess::ExitStatus status) {
                     answer(status == QProcess::NormalExit && code == 0
                                ? ConfigPathFromOutput(
                                      process->readAllStandardOutput())
                                : QString());
                   });
  QObject::connect(process, &QProcess::errorOccurred, process,
                   [answer](QProcess::ProcessError error) {
                     if (error == QProcess::FailedToStart) {
                       answer(QString());
                     }
                   });
  // A stuck rclone ends here and answers with nothing.
  QTimer::singleShot(std::chrono::seconds(30), process,
                     [process]() { process->kill(); });
  process->setStandardInputFile(QProcess::nullDevice());
  process->start(rclone,
                 {QStringLiteral("config"), QStringLiteral("file"),
                  QStringLiteral("--ask-password=false")},
                 QIODevice::ReadOnly);
}

bool EnsureConfigFile(const QString &path) {
  if (path.isEmpty()) {
    return false;
  }
  const QFileInfo info(path);
  if (info.exists()) {
    return info.isFile();
  }
  if (!QDir().mkpath(info.absolutePath())) {
    return false;
  }
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
    // Something else may have made it in the meantime.
    return QFileInfo(path).isFile();
  }
  file.close();
  return true;
}

QString ConfigPathToStore(const QString &reported, bool portable,
                          const QString &appDir) {
  if (reported.isEmpty()) {
    return QString();
  }
  const QString clean = QDir::cleanPath(QDir::fromNativeSeparators(reported));
  if (!portable) {
    return QDir::toNativeSeparators(clean);
  }
  const QFileInfo info(clean);
#if defined(Q_OS_WIN32)
  const Qt::CaseSensitivity sameFolder = Qt::CaseInsensitive;
#else
  const Qt::CaseSensitivity sameFolder = Qt::CaseSensitive;
#endif
  const QString folder = QDir::cleanPath(info.absolutePath());
  const QString app = QDir::cleanPath(QDir::fromNativeSeparators(appDir));
  return folder.compare(app, sameFolder) == 0 ? info.fileName() : QString();
}

Extractor ExtractorFor(const QString &archive, const QString &member,
                       const QString &outDir) {
  const QStringList tarArguments = {
      QStringLiteral("-xf"), QDir::toNativeSeparators(archive),
      QStringLiteral("-C"), QDir::toNativeSeparators(outDir), member};
#if defined(Q_OS_WIN32)
  // From System32 by full path, never whatever "tar" PATH finds first.
  wchar_t system[MAX_PATH] = {};
  const UINT length = GetSystemDirectoryW(system, MAX_PATH);
  if (length == 0 || length >= MAX_PATH) {
    return Extractor();
  }
  const QString tar =
      QDir(QString::fromWCharArray(system, static_cast<int>(length)))
          .filePath(QStringLiteral("tar.exe"));
  if (!QFileInfo::exists(tar)) {
    return Extractor();
  }
  return Extractor{tar, tarArguments};
#elif defined(Q_OS_MACOS)
  return Extractor{QStringLiteral("/usr/bin/tar"), tarArguments};
#else
  const QString unzip = QStandardPaths::findExecutable(QStringLiteral("unzip"));
  if (!unzip.isEmpty()) {
    return Extractor{unzip,
                     {QStringLiteral("-q"), QStringLiteral("-o"), archive,
                      member, QStringLiteral("-d"), outDir}};
  }
  const QString bsdtar =
      QStandardPaths::findExecutable(QStringLiteral("bsdtar"));
  if (!bsdtar.isEmpty()) {
    return Extractor{bsdtar, tarArguments};
  }
  return Extractor();
#endif
}

QStringList HelperArguments(const QString &staged, const QByteArray &sha256) {
  return {QString::fromLatin1(kHelperFlag), QDir::toNativeSeparators(staged),
          QString::fromLatin1(sha256)};
}

int RunHelper(const QStringList &arguments) {
  const qsizetype at = arguments.indexOf(QString::fromLatin1(kHelperFlag));
  if (at < 0 || at + 2 >= arguments.size()) {
    return 2;
  }
  const QString staged = arguments.at(at + 1);
  const QByteArray expected = arguments.at(at + 2).toLatin1().toLower();
  if (expected.size() != 64) {
    return 2;
  }
  QFile in(staged);
  if (!in.open(QIODevice::ReadOnly) || in.size() > kMaxDownload) {
    return 4;
  }
  // Hashes the very bytes it writes, so swapping the staged file after the
  // app checked it gets nowhere.
  const QByteArray data = in.readAll();
  if (QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex() !=
      expected) {
    return 3;
  }
  // Only ever beside itself, under rclone's own name.
  QSaveFile out(QDir(QCoreApplication::applicationDirPath())
                    .filePath(BinaryName(PlatformTag())));
  if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size() ||
      !out.commit()) {
    return 5;
  }
  return 0;
}

QString HelperExitMessage(int code) {
  switch (code) {
  case 2:
    return QStringLiteral("the administrator step was started wrongly");
  case 3:
    return QStringLiteral(
        "the downloaded file changed before it could be copied");
  case 4:
    return QStringLiteral("the administrator step couldn't read the download");
  case 5:
    return QStringLiteral(
        "the administrator step couldn't write to the folder");
  default:
    return QStringLiteral("the administrator step stopped with code %1")
        .arg(code);
  }
}

void SetHelperProgram(const QString &path) { HelperOverride() = path; }

Download::Download(const Source &source, QObject *parent)
    : QObject(parent), mSource(source),
      mNetwork(new QNetworkAccessManager(this)) {
  if (mSource.mirror.isEmpty() &&
      mSource.base == QUrl(QString::fromLatin1(kDefaultBaseUrl))) {
    mSource.mirror = QUrl(QString::fromLatin1(kMirrorBaseUrl));
  }
  mNetwork->setProxyFactory(new SavedProxyFactory);
}

Download::~Download() { stopWork(); }

const QUrl &Download::base() const {
  return mOnMirror ? mSource.mirror : mSource.base;
}

QUrl Download::at(const QString &file) const {
  QUrl url = base();
  QString path = url.path();
  while (path.endsWith(QLatin1Char('/'))) {
    path.chop(1);
  }
  // GitHub keeps the files under /download/<tag>/, and the newest release's
  // under /latest/download/ as well.
  if (mVersion.isEmpty()) {
    path += mOnMirror ? QStringLiteral("/latest/download/")
                      : QStringLiteral("/");
  } else {
    path += (mOnMirror ? QStringLiteral("/download/v") : QStringLiteral("/v")) +
            mVersion + QLatin1Char('/');
  }
  url.setPath(path + file);
  return url;
}

void Download::start(const QString &destDir) {
  mDestDir = destDir;
  mDone = false;
  mNote.clear();
  mOnMirror = false;
  mFirstFailure.clear();
  if (mSource.platform.isEmpty()) {
    fail(QStringLiteral("rclone doesn't publish a build for this system (%1 "
                        "on %2). Install rclone another way and choose it in "
                        "Preferences.")
             .arg(QSysInfo::currentCpuArchitecture(),
                  QSysInfo::prettyProductName()));
    return;
  }
  mWork = std::make_unique<QTemporaryDir>();
  if (!mWork->isValid()) {
    fail(QStringLiteral("Couldn't make a temporary folder for the download: "
                        "%1")
             .arg(mWork->errorString()));
    return;
  }
  fetchVersion();
}

void Download::fetchVersion() {
  mVersion.clear();
  emit stage(mOnMirror
                 ? QStringLiteral("Finding the current rclone on GitHub...")
                 : QStringLiteral("Finding the current rclone..."));
  get(at(QStringLiteral("version.txt")), [this](const QByteArray &body) {
    mVersion = ParseVersionText(body);
    if (mVersion.isEmpty()) {
      fail(QStringLiteral("%1 didn't answer with an rclone version.")
               .arg(base().host()));
      return;
    }
    // version.txt isn't signed, and an old release's list carries a real
    // signature too. Refusing anything below the floor keeps a server from
    // steering the download to an rclone with known holes.
    if (RcloneSecurityFloor::IsBelowFloor(mVersion)) {
      fail(QStringLiteral("%1 offered rclone v%2, which is older than v%3, "
                          "the oldest version this app accepts. Nothing was "
                          "installed.")
               .arg(base().host(), mVersion,
                    QString::fromLatin1(RcloneSecurityFloor::kMinimumVersion)));
      return;
    }
    fetchSums();
  });
}

void Download::cancel() {
  mDone = true;
  stopWork();
}

void Download::stopWork() {
  if (mReply != nullptr) {
    QNetworkReply *reply = mReply;
    mReply = nullptr;
    reply->abort();
  }
  if (mExtractor != nullptr) {
    mExtractor->disconnect(this);
    mExtractor->kill();
    mExtractor->waitForFinished(2000);
    mExtractor->deleteLater();
    mExtractor = nullptr;
  }
  if (mHelperPoll != nullptr) {
    mHelperPoll->stop();
    mHelperPoll->deleteLater();
    mHelperPoll = nullptr;
  }
#if defined(Q_OS_WIN32)
  if (mHelperProcess != nullptr) {
    CloseHandle(static_cast<HANDLE>(mHelperProcess));
    mHelperProcess = nullptr;
  }
#endif
}

void Download::get(const QUrl &url,
                   std::function<void(const QByteArray &)> done,
                   bool reportProgress) {
  QNetworkRequest request = Http1Request(url);
  // Gives up after this long with no data, however long the whole file takes.
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
  request.setTransferTimeout(std::chrono::milliseconds(kTransferTimeoutMs));
#else
  request.setTransferTimeout(kTransferTimeoutMs);
#endif
  request.setHeader(QNetworkRequest::UserAgentHeader,
                    QStringLiteral("RcloneBrowserNG"));
  QNetworkReply *reply = mNetwork->get(request);
  mReply = reply;
  connect(reply, &QNetworkReply::downloadProgress, this,
          [this, reply, reportProgress](qint64 received, qint64 total) {
            if (received > kMaxDownload || total > kMaxDownload) {
              reply->setProperty("tooLarge", true);
              reply->abort();
              return;
            }
            if (reportProgress && !mDone) {
              emit progress(received, total);
            }
          });
  connect(reply, &QNetworkReply::finished, this, [this, reply, url, done]() {
    reply->deleteLater();
    if (mReply == reply) {
      mReply = nullptr;
    }
    if (mDone) {
      return;
    }
    const int status =
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (reply->error() != QNetworkReply::NoError || status != 200) {
      const bool tooLarge = reply->property("tooLarge").toBool();
      const QString why = tooLarge ? QStringLiteral("the download was too large")
                                   : reply->errorString();
      const QString problem =
          QStringLiteral("Couldn't download %1: %2")
              .arg(url.toString(QUrl::RemoveUserInfo), why);
      // A server that can't be reached or doesn't have the file gets one
      // more try on GitHub. A file that fails a check never does.
      if (!tooLarge && !mOnMirror && !mSource.mirror.isEmpty()) {
        mOnMirror = true;
        mFirstFailure = problem;
        fetchVersion();
        return;
      }
      fail(mFirstFailure.isEmpty()
               ? problem
               : mFirstFailure + QStringLiteral("\n\n") + problem);
      return;
    }
    done(reply->readAll());
  });
}

void Download::fetchSums() {
  emit stage(QStringLiteral("Checking rclone v%1...").arg(mVersion));
  get(at(QStringLiteral("SHA256SUMS")),
      [this](const QByteArray &body) {
        // The list comes from the same server as the zip, so its hash alone
        // only proves the download wasn't damaged. rclone's signature on the
        // list is what proves rclone published it.
        const PgpClearsign::Verified verified =
            PgpClearsign::Verify(body, mSource.trustedKeys);
        if (!verified.ok) {
          fail(QStringLiteral("rclone's checksum list for v%1 failed its "
                              "signature check (%2), so nothing was "
                              "installed.")
                   .arg(mVersion, verified.error));
          return;
        }
        const QString archive = ArchiveName(mVersion, mSource.platform);
        mExpected = ChecksumFor(verified.text, archive);
        if (mExpected.isEmpty()) {
          fail(QStringLiteral("rclone's checksum list has no entry for %1.")
                   .arg(archive));
          return;
        }
        fetchArchive();
      });
}

void Download::fetchArchive() {
  emit stage(QStringLiteral("Downloading rclone v%1...").arg(mVersion));
  get(at(ArchiveName(mVersion, mSource.platform)),
      [this](const QByteArray &body) { extract(body); }, true);
}

void Download::extract(const QByteArray &archive) {
  const QByteArray actual =
      QCryptographicHash::hash(archive, QCryptographicHash::Sha256).toHex();
  if (actual != mExpected) {
    fail(QStringLiteral("The download didn't match rclone's published "
                        "checksum, so it was thrown away. Try again later."));
    return;
  }
  const QString archivePath =
      mWork->filePath(ArchiveName(mVersion, mSource.platform));
  {
    QFile file(archivePath);
    if (!file.open(QIODevice::WriteOnly) ||
        file.write(archive) != archive.size()) {
      fail(QStringLiteral("Couldn't save the download to %1: %2")
               .arg(QDir::toNativeSeparators(archivePath),
                    file.errorString()));
      return;
    }
  }
  const QString outDir = mWork->filePath(QStringLiteral("unpacked"));
  QDir().mkpath(outDir);
  const QString member = ArchiveMember(mVersion, mSource.platform);
  const Extractor extractor = ExtractorFor(archivePath, member, outDir);
  if (extractor.program.isEmpty()) {
    fail(QStringLiteral("This system has no unzip tool (unzip or bsdtar), so "
                        "the download can't be unpacked. Install rclone from "
                        "your package manager and choose it in Preferences."));
    return;
  }

  emit stage(QStringLiteral("Unpacking rclone v%1...").arg(mVersion));
  mExtractor = new QProcess(this);
  mExtractor->setProgram(extractor.program);
  mExtractor->setArguments(extractor.arguments);
  mExtractor->setProcessChannelMode(QProcess::MergedChannels);
  QProcess *process = mExtractor;
  connect(process, &QProcess::errorOccurred, this,
          [this, process](QProcess::ProcessError error) {
            if (error != QProcess::FailedToStart || mExtractor != process) {
              return;
            }
            mExtractor = nullptr;
            process->deleteLater();
            fail(QStringLiteral("Couldn't start %1: %2")
                     .arg(QDir::toNativeSeparators(process->program()),
                          process->errorString()));
          });
  connect(process,
          static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
              &QProcess::finished),
          this,
          [this, process, outDir, member](int code,
                                          QProcess::ExitStatus status) {
            if (mExtractor != process) {
              return;
            }
            mExtractor = nullptr;
            process->deleteLater();
            const QString output =
                QString::fromLocal8Bit(process->readAll()).trimmed();
            const QString extracted = QDir(outDir).filePath(member);
            if (status != QProcess::NormalExit || code != 0 ||
                !QFileInfo(extracted).isFile()) {
              fail(QStringLiteral("Couldn't unpack rclone (%1 exited with "
                                  "%2). %3")
                       .arg(QFileInfo(process->program()).fileName(),
                            QString::number(code), output));
              return;
            }
            install(extracted);
          });
  QTimer::singleShot(kExtractTimeoutMs, process, [process]() {
    if (process->state() != QProcess::NotRunning) {
      process->kill();
    }
  });
  mExtractor->start();
}

void Download::install(const QString &extracted) {
  QFile file(extracted);
  if (!file.open(QIODevice::ReadOnly)) {
    fail(QStringLiteral("Couldn't read the unpacked rclone: %1")
             .arg(file.errorString()));
    return;
  }
  mBinary = file.readAll();
  file.close();
  mBinarySha =
      QCryptographicHash::hash(mBinary, QCryptographicHash::Sha256).toHex();

  QString path;
  QString error;
  if (CanWriteTo(mDestDir) && writeBinary(mDestDir, &path, &error)) {
    succeed(path);
    return;
  }
#if defined(Q_OS_WIN32)
  // The helper writes only beside itself, so this is the one folder it can
  // fill. Program Files is the usual reason to land here.
  if (SameDir(mDestDir, QFileInfo(HelperProgram()).absolutePath())) {
    installElevated(extracted);
    return;
  }
#endif
  installFallback(error.isEmpty()
                      ? QStringLiteral("it can't be written to")
                      : error);
}

void Download::installElevated(const QString &staged) {
#if defined(Q_OS_WIN32)
  emit stage(QStringLiteral("Saving rclone to %1...")
                 .arg(QDir::toNativeSeparators(mDestDir)));
  ShellRun run;
  run.program = HelperProgram();
  run.arguments = HelperArguments(staged, mBinarySha);
  run.timeoutMs = kHelperTimeoutMs;
  runThroughShell(run, [this](const QString &problem, quint32 code) {
    if (!problem.isEmpty()) {
      installFallback(problem);
      return;
    }
    const QString path = QDir(mDestDir).filePath(BinaryName(mSource.platform));
    if (code == 0 && QFileInfo(path).isFile()) {
      succeed(QFileInfo(path).absoluteFilePath());
      return;
    }
    installFallback(HelperExitMessage(static_cast<int>(code)));
  });
#else
  Q_UNUSED(staged);
  installFallback(QStringLiteral("it can't be written to"));
#endif
}

#if defined(Q_OS_WIN32)
void Download::runThroughShell(
    const ShellRun &run,
    std::function<void(const QString &problem, quint32 code)> done) {
  QStringList quoted;
  for (const QString &argument : run.arguments) {
    quoted << QuoteForShell(argument);
  }
  const std::wstring program =
      QDir::toNativeSeparators(run.program).toStdWString();
  const std::wstring parameters = quoted.join(QLatin1Char(' ')).toStdWString();

  SHELLEXECUTEINFOW info = {};
  info.cbSize = sizeof(info);
  info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC |
               SEE_MASK_FLAG_NO_UI | SEE_MASK_NO_CONSOLE;
  info.lpVerb = run.elevated ? L"runas" : L"open";
  info.lpFile = program.c_str();
  info.lpParameters = parameters.c_str();
  info.nShow = run.visible ? SW_SHOWNORMAL : SW_HIDE;
  if (!ShellExecuteExW(&info) || info.hProcess == nullptr) {
    const DWORD code = GetLastError();
    done(code == ERROR_CANCELLED
             ? QStringLiteral("the administrator prompt was declined")
             : QStringLiteral("the administrator step couldn't start (error "
                              "%1)")
                   .arg(code),
         0);
    return;
  }
  mHelperProcess = info.hProcess;
  mHelperPoll = new QTimer(this);
  mHelperPoll->setInterval(100);
  auto elapsed = std::make_shared<QElapsedTimer>();
  elapsed->start();
  const int timeoutMs = run.timeoutMs;
  connect(mHelperPoll, &QTimer::timeout, this, [=]() {
    const HANDLE process = static_cast<HANDLE>(mHelperProcess);
    const bool exited = WaitForSingleObject(process, 0) == WAIT_OBJECT_0;
    if (!exited && (timeoutMs == 0 || !elapsed->hasExpired(timeoutMs))) {
      return;
    }
    DWORD code = STILL_ACTIVE;
    if (exited) {
      GetExitCodeProcess(process, &code);
    }
    mHelperPoll->stop();
    mHelperPoll->deleteLater();
    mHelperPoll = nullptr;
    CloseHandle(process);
    mHelperProcess = nullptr;
    done(exited ? QString()
                : QStringLiteral("the administrator step didn't finish in "
                                 "time"),
         code);
  });
  mHelperPoll->start();
}
#endif

void Download::installFallback(const QString &reason) {
  const QString fallback = FallbackDir();
  QString path;
  QString error;
  if (!SameDir(fallback, mDestDir) && writeBinary(fallback, &path, &error)) {
    mNote = QStringLiteral("rclone couldn't be saved to %1 (%2), so it went "
                           "to %3 instead. It works the same from there.")
                .arg(QDir::toNativeSeparators(mDestDir), reason,
                     QDir::toNativeSeparators(fallback));
    succeed(path);
    return;
  }
  fail(QStringLiteral("Couldn't save rclone to %1: %2")
           .arg(QDir::toNativeSeparators(mDestDir),
                error.isEmpty() ? reason : error));
}

bool Download::writeBinary(const QString &dir, QString *path,
                           QString *error) {
  if (!QDir().mkpath(dir)) {
    *error = QStringLiteral("couldn't create %1")
                 .arg(QDir::toNativeSeparators(dir));
    return false;
  }
  const QString target = QDir(dir).filePath(BinaryName(mSource.platform));
  QSaveFile out(target);
  if (!out.open(QIODevice::WriteOnly) ||
      out.write(mBinary) != mBinary.size() || !out.commit()) {
    *error = out.errorString();
    return false;
  }
  QFile::setPermissions(target, QFile::ReadOwner | QFile::WriteOwner |
                                    QFile::ExeOwner | QFile::ReadGroup |
                                    QFile::ExeGroup | QFile::ReadOther |
                                    QFile::ExeOther);
  *path = QFileInfo(target).absoluteFilePath();
  return true;
}

void Download::succeed(const QString &path) {
  if (mDone) {
    return;
  }
  mDone = true;
  mBinary.clear();
  mWork.reset();
  emit finished(path);
}

void Download::fail(const QString &error) {
  if (mDone) {
    return;
  }
  mDone = true;
  stopWork();
  mBinary.clear();
  mWork.reset();
  emit failed(error);
}

void OfferDownload(
    QWidget *parent, const Download::Source &source, const QString &destDir,
    std::function<void(SetupChoice choice, const QString &rclonePath)> done) {
  QString text =
      QStringLiteral("Rclone Browser NG does its work through rclone, and "
                     "there's no rclone on this computer yet.\n\n"
                     "It can download the current rclone from rclone.org, "
                     "check it against rclone's published checksums and "
                     "save it in:\n%1")
          .arg(QDir::toNativeSeparators(destDir));
#if defined(Q_OS_WIN32)
  if (!CanWriteTo(destDir)) {
    text += QStringLiteral(
        "\n\nWindows will ask for permission to save into that folder.");
  }
#endif
  QMessageBox box(QMessageBox::Question, QStringLiteral("rclone not found"),
                  text, QMessageBox::NoButton, parent);
  QPushButton *download =
      box.addButton(QStringLiteral("Download rclone"), QMessageBox::AcceptRole);
  QPushButton *choose = box.addButton(QStringLiteral("Choose rclone..."),
                                      QMessageBox::ActionRole);
  box.addButton(QStringLiteral("Not now"), QMessageBox::RejectRole);
  box.setDefaultButton(download);
  box.exec();
  if (box.clickedButton() == choose) {
    done(SetupChoice::ChooseManually, QString());
    return;
  }
  if (box.clickedButton() != download) {
    done(SetupChoice::Later, QString());
    return;
  }
  RunDownload(parent, source, destDir, std::move(done));
}

void RunDownload(
    QWidget *parent, const Download::Source &source, const QString &destDir,
    std::function<void(SetupChoice choice, const QString &rclonePath)> done) {
  RunDownload(parent, new Download(source, parent), QStringLiteral("rclone"),
              QStringLiteral("You can choose an rclone you already have in "
                             "Preferences."),
              destDir, std::move(done));
}

void RunDownload(
    QWidget *parent, Download *job, const QString &name, const QString &hint,
    const QString &destDir,
    std::function<void(SetupChoice choice, const QString &path)> done) {
  auto *dialog = new QProgressDialog(
      QStringLiteral("Finding the current %1...").arg(name),
      QStringLiteral("Cancel"), 0, 0, parent);
  dialog->setWindowTitle(QStringLiteral("Downloading %1").arg(name));
  dialog->setWindowModality(Qt::WindowModal);
  dialog->setMinimumDuration(0);
  dialog->setAutoClose(false);
  dialog->setAutoReset(false);
  dialog->setMinimumWidth(420);
  // Closing the dialog also emits canceled, so every ending goes through
  // here once.
  auto settled = std::make_shared<bool>(false);
  auto settle = [job, dialog, settled]() {
    *settled = true;
    dialog->close();
    dialog->deleteLater();
    job->deleteLater();
  };

  QObject::connect(job, &Download::stage, dialog,
                   &QProgressDialog::setLabelText);
  QObject::connect(job, &Download::progress, dialog,
                   [job, dialog, name](qint64 received, qint64 total) {
                     if (total <= 0) {
                       return;
                     }
                     dialog->setMaximum(1000);
                     dialog->setValue(
                         static_cast<int>(received * 1000 / total));
                     dialog->setLabelText(
                         QStringLiteral("Downloading %1 v%2... %3 of %4 MB")
                             .arg(name, job->version(), Megabytes(received),
                                  Megabytes(total)));
                   });
  QObject::connect(dialog, &QProgressDialog::canceled, job,
                   [job, settled, settle, done]() {
                     if (*settled) {
                       return;
                     }
                     job->cancel();
                     settle();
                     done(SetupChoice::Later, QString());
                   });
  QObject::connect(job, &Download::finished, dialog,
                   [parent, job, name, settled, settle,
                    done](const QString &path) {
                     if (*settled) {
                       return;
                     }
                     const QString note = job->note();
                     settle();
                     if (!note.isEmpty()) {
                       QMessageBox::information(
                           parent, QStringLiteral("%1 downloaded").arg(name),
                           note);
                     }
                     done(SetupChoice::Installed, path);
                   });
  QObject::connect(job, &Download::failed, dialog,
                   [parent, name, hint, settled, settle,
                    done](const QString &error) {
                     if (*settled) {
                       return;
                     }
                     settle();
                     QMessageBox::warning(
                         parent, QStringLiteral("%1 download failed").arg(name),
                         error + QStringLiteral("\n\n") + hint);
                     done(SetupChoice::ChooseManually, QString());
                   });
  dialog->show();
  job->start(destDir);
}

} // namespace RcloneInstaller
