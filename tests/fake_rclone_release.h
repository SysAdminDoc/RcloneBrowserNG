#pragma once

#include "pgp_test_signer.h"
#include "rclone_installer.h"

#include <QCryptographicHash>
#include <QHash>
#include <QStringList>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>

#include <memory>

// A local stand-in for downloads.rclone.org, for tests of the rclone download.

inline quint32 Crc32(const QByteArray &data) {
  quint32 crc = 0xFFFFFFFFu;
  for (const char c : data) {
    crc ^= static_cast<quint8>(c);
    for (int bit = 0; bit < 8; ++bit) {
      crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
  }
  return ~crc;
}

inline void Put16(QByteArray &out, quint16 value) {
  out.append(static_cast<char>(value & 0xFF));
  out.append(static_cast<char>((value >> 8) & 0xFF));
}

inline void Put32(QByteArray &out, quint32 value) {
  Put16(out, static_cast<quint16>(value & 0xFFFF));
  Put16(out, static_cast<quint16>(value >> 16));
}

// A zip with every entry stored uncompressed, laid out the way rclone's
// release zips are: one folder holding the binary and its docs.
inline QByteArray StoredZip(const QList<QPair<QString, QByteArray>> &entries) {
  QByteArray zip;
  QByteArray central;
  for (const auto &entry : entries) {
    const QByteArray name = entry.first.toUtf8();
    const QByteArray &data = entry.second;
    const quint32 crc = Crc32(data);
    const quint32 offset = static_cast<quint32>(zip.size());
    Put32(zip, 0x04034b50u);
    Put16(zip, 20);
    Put16(zip, 0);
    Put16(zip, 0);
    Put16(zip, 0);
    Put16(zip, 0x21);
    Put32(zip, crc);
    Put32(zip, static_cast<quint32>(data.size()));
    Put32(zip, static_cast<quint32>(data.size()));
    Put16(zip, static_cast<quint16>(name.size()));
    Put16(zip, 0);
    zip.append(name);
    zip.append(data);

    Put32(central, 0x02014b50u);
    Put16(central, 20);
    Put16(central, 20);
    Put16(central, 0);
    Put16(central, 0);
    Put16(central, 0);
    Put16(central, 0x21);
    Put32(central, crc);
    Put32(central, static_cast<quint32>(data.size()));
    Put32(central, static_cast<quint32>(data.size()));
    Put16(central, static_cast<quint16>(name.size()));
    Put16(central, 0);
    Put16(central, 0);
    Put16(central, 0);
    Put16(central, 0);
    Put32(central, 0);
    Put32(central, offset);
    central.append(name);
  }
  const quint32 centralOffset = static_cast<quint32>(zip.size());
  zip.append(central);
  Put32(zip, 0x06054b50u);
  Put16(zip, 0);
  Put16(zip, 0);
  Put16(zip, static_cast<quint16>(entries.size()));
  Put16(zip, static_cast<quint16>(entries.size()));
  Put32(zip, static_cast<quint32>(central.size()));
  Put32(zip, centralOffset);
  Put16(zip, 0);
  return zip;
}

inline QByteArray Sha256Hex(const QByteArray &data) {
  return QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex();
}

// Just enough of downloads.rclone.org: fixed answers per path.
class FakeRelease {
public:
  FakeRelease() {
    QObject::connect(&mServer, &QTcpServer::newConnection, &mServer,
                     [this]() { accept(); });
    mServer.listen(QHostAddress::LocalHost, 0);
  }

  QUrl base() const {
    return QUrl(QStringLiteral("http://127.0.0.1:%1").arg(mServer.serverPort()));
  }

  void serve(const QString &path, const QByteArray &body, int status = 200) {
    mRoutes.insert(path, qMakePair(status, body));
  }

  // A release whose zip holds binary under rclone's real layout, with a
  // SHA256SUMS signed by the test key.
  // asMirror lays the same files out the way GitHub's release pages do.
  QByteArray publish(const QString &version, const QString &platform,
                     const QByteArray &binary, bool corruptSums = false,
                     bool asMirror = false) {
    const QByteArray zip = StoredZip(
        {{QStringLiteral("rclone-v%1-%2/README.txt").arg(version, platform),
          QByteArray("read me\n")},
         {RcloneInstaller::ArchiveMember(version, platform), binary}});
    const QString archive = RcloneInstaller::ArchiveName(version, platform);
    QByteArray hash = Sha256Hex(zip);
    if (corruptSums) {
      hash = Sha256Hex("something else");
    }
    const QString folder =
        (asMirror ? QStringLiteral("/download/v") : QStringLiteral("/v")) +
        version;
    serve(asMirror ? QStringLiteral("/latest/download/version.txt")
                   : QStringLiteral("/version.txt"),
          QStringLiteral("rclone v%1\n").arg(version).toUtf8());
    serve(folder + QStringLiteral("/SHA256SUMS"),
          PgpTestSigner::Clearsign(SumsText(version, archive, hash)));
    serve(folder + QLatin1Char('/') + archive, zip);
    return zip;
  }

  // The list's text before signing: another platform's line, then archive's.
  static QByteArray SumsText(const QString &version, const QString &archive,
                             const QByteArray &hash) {
    return Sha256Hex("other") + "  rclone-v" + version.toUtf8() +
           "-aix-ppc64.zip\n" + hash + "  " + archive.toUtf8() + "\n";
  }

  int hits(const QString &path) const { return mHits.value(path); }
  // Full addresses asked for, which is what a client sends a web proxy.
  QStringList proxied() const { return mProxied; }

private:
  void accept() {
    while (QTcpSocket *socket = mServer.nextPendingConnection()) {
      auto buffer = std::make_shared<QByteArray>();
      QObject::connect(socket, &QTcpSocket::readyRead, socket,
                       [this, socket, buffer]() {
                         buffer->append(socket->readAll());
                         if (!buffer->contains("\r\n\r\n")) {
                           return;
                         }
                         const QList<QByteArray> first =
                             buffer->left(buffer->indexOf("\r\n")).split(' ');
                         QString path =
                             first.size() > 1 ? QString::fromUtf8(first.at(1))
                                              : QString();
                         if (path.startsWith(QLatin1String("http://"))) {
                           mProxied << path;
                           path = QUrl(path).path();
                         }
                         mHits[path] += 1;
                         const auto route = mRoutes.value(
                             path, qMakePair(404, QByteArray("not found")));
                         QByteArray response =
                             "HTTP/1.1 " + QByteArray::number(route.first) +
                             (route.first == 200 ? " OK" : " Not Found") +
                             "\r\nContent-Length: " +
                             QByteArray::number(route.second.size()) +
                             "\r\nConnection: close\r\n\r\n";
                         response.append(route.second);
                         socket->write(response);
                         socket->disconnectFromHost();
                       });
      QObject::connect(socket, &QTcpSocket::disconnected, socket,
                       &QObject::deleteLater);
    }
  }

  QTcpServer mServer;
  QHash<QString, QPair<int, QByteArray>> mRoutes;
  QHash<QString, int> mHits;
  QStringList mProxied;
};

// The fake release, trusting the test key that signs its lists. A plain
// {base, platform} source trusts only rclone's own key, as the app does.
inline RcloneInstaller::Download::Source Trusting(const FakeRelease &release,
                                                  const QString &platform) {
  RcloneInstaller::Download::Source source{release.base(), platform};
  source.trustedKeys = {QByteArray(PgpTestSigner::kPublicKey)};
  return source;
}
