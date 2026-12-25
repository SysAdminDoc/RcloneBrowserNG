#include "vfs_upload_state.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>

namespace {

VfsUploadState invalidState(const QString &error) {
  VfsUploadState state;
  state.error = error;
  return state;
}

bool hasNumericValue(const QJsonObject &object, const QString &key) {
  return object.contains(key) && object.value(key).isDouble();
}

int numericCount(const QJsonObject &object, const QString &key) {
  const double value = object.value(key).toDouble();
  return value > 0 ? static_cast<int>(value) : 0;
}

quint64 numericBytes(const QJsonObject &object, const QString &key) {
  const double value = object.value(key).toDouble();
  return value > 0 ? static_cast<quint64>(value) : 0;
}

QJsonObject parseObject(const QByteArray &json, VfsUploadState *state) {
  QJsonParseError parseError;
  const QJsonDocument doc = QJsonDocument::fromJson(json, &parseError);
  if (parseError.error != QJsonParseError::NoError) {
    *state = invalidState(QString("failed to parse rc JSON at offset %1: %2")
                              .arg(parseError.offset)
                              .arg(parseError.errorString()));
    return QJsonObject();
  }
  if (!doc.isObject()) {
    *state = invalidState("rc response was not a JSON object");
    return QJsonObject();
  }
  return doc.object();
}

} // namespace

VfsUploadState ParseVfsQueueState(const QByteArray &json) {
  VfsUploadState state;
  const QJsonObject root = parseObject(json, &state);
  if (!state.error.isEmpty()) {
    return state;
  }

  if (!root.contains("queue")) {
    state.valid = true;
    return state;
  }
  if (!root.value("queue").isArray()) {
    return invalidState("vfs/queue response did not contain a queue array");
  }

  state.valid = true;
  const QJsonArray queue = root.value("queue").toArray();
  state.pendingFiles = queue.size();
  for (const auto &value : queue) {
    if (!value.isObject()) {
      return invalidState("vfs/queue contained a non-object queue item");
    }

    const QJsonObject item = value.toObject();
    if (hasNumericValue(item, "size")) {
      state.pendingBytes += numericBytes(item, "size");
    } else {
      state.bytesKnown = false;
    }
  }
  return state;
}

VfsUploadState ParseVfsStatsUploadState(const QByteArray &json) {
  VfsUploadState state;
  const QJsonObject root = parseObject(json, &state);
  if (!state.error.isEmpty()) {
    return state;
  }

  const QJsonValue diskCacheValue = root.value("diskCache");
  if (diskCacheValue.isUndefined() || diskCacheValue.isNull()) {
    state.valid = true;
    return state;
  }
  if (!diskCacheValue.isObject()) {
    return invalidState("vfs/stats diskCache was not a JSON object");
  }

  state.valid = true;
  state.bytesKnown = false;
  const QJsonObject diskCache = diskCacheValue.toObject();
  state.pendingFiles += numericCount(diskCache, "uploadsQueued");
  state.pendingFiles += numericCount(diskCache, "uploadsInProgress");

  const QStringList byteKeys = {"dirtyBytes", "bytesToUpload",
                                "uploadsQueuedBytes",
                                "uploadsInProgressBytes"};
  for (const QString &key : byteKeys) {
    if (hasNumericValue(diskCache, key)) {
      if (!state.bytesKnown) {
        state.pendingBytes = 0;
        state.bytesKnown = true;
      }
      state.pendingBytes += numericBytes(diskCache, key);
    }
  }

  return state;
}

qint64 ParseVfsCacheBytes(const QByteArray &statsJson) {
  const QJsonObject diskCache =
      QJsonDocument::fromJson(statsJson).object().value("diskCache").toObject();
  if (!hasNumericValue(diskCache, "bytesUsed")) {
    return -1;
  }
  const auto used = static_cast<qint64>(numericBytes(diskCache, "bytesUsed"));
  if (used == 0 && hasNumericValue(diskCache, "files") &&
      numericBytes(diskCache, "files") > 0) {
    return kVfsCacheNotCounted;
  }
  return used;
}

QString DescribePendingUploads(const VfsUploadState &state) {
  if (!state.hasPendingUploads()) {
    return QStringLiteral("nothing");
  }
  const QString files = state.pendingFiles == 1
                            ? QStringLiteral("1 file")
                            : QString("%1 files").arg(state.pendingFiles);
  return QString("%1 (%2)").arg(
      files, state.bytesKnown ? FormatUploadByteSize(state.pendingBytes)
                              : QStringLiteral("size unknown"));
}

QString DescribeVfsCache(const VfsCacheReading &reading) {
  QString text = QStringLiteral("Waiting to upload: ") +
                 DescribePendingUploads(reading.pending) + QLatin1Char('.');
  text += reading.cacheBytes == kVfsCacheNotCounted
              ? QStringLiteral(" Cache: not counted yet.")
          : reading.cacheBytes < 0
              ? QStringLiteral(" No disk cache.")
              : QStringLiteral(" Cache: ") +
                    FormatUploadByteSize(
                        static_cast<quint64>(reading.cacheBytes));
  return text;
}

QStringList VfsRefreshParams() {
  return {QStringLiteral("recursive=true"), QStringLiteral("_async=true")};
}

qint64 ParseRcJobId(const QByteArray &json) {
  const QJsonValue id = QJsonDocument::fromJson(json).object().value("jobid");
  return id.isDouble() ? static_cast<qint64>(id.toDouble()) : -1;
}

RcJobStatus ParseRcJobStatus(const QByteArray &json) {
  RcJobStatus status;
  const QJsonDocument doc = QJsonDocument::fromJson(json);
  if (!doc.isObject() || !doc.object().contains("finished")) {
    return status;
  }
  const QJsonObject root = doc.object();
  status.valid = true;
  status.finished = root.value("finished").toBool();
  status.success = root.value("success").toBool();
  status.error = root.value("error").toString();
  status.seconds = root.value("duration").toDouble();
  return status;
}

QString FormatUploadByteSize(quint64 size) {
  static const char prefix[] = "KMGTPE";
  for (int i = sizeof(prefix) - 2; i >= 0; i--) {
    const quint64 base = quint64(1) << ((i + 1) * 10);
    if (size >= base) {
      const double value = double(size) / double(base);
      return QString("%1 %2")
          .arg(value, 0, 'f', value >= 100 ? 0 : 1)
          .arg(QChar(prefix[i]));
    }
  }
  return QString("%1 B").arg(size);
}
