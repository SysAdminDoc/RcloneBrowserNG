#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QStringList>

// What a second launch tells the copy that's already running. It used to
// send "raise" and exit, so files from Explorer's "Send to" were dropped
// when the app was open.
namespace InstanceMessage {

inline QByteArray Encode(const QStringList &sendToFiles) {
  if (sendToFiles.isEmpty()) {
    return QByteArrayLiteral("raise");
  }
  QJsonObject object;
  object.insert("sendTo", QJsonArray::fromStringList(sendToFiles));
  return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

// The files to upload, or none for a plain "raise" (which is also what an
// older version sends).
inline QStringList SendToFiles(const QByteArray &message) {
  const QJsonDocument document = QJsonDocument::fromJson(message);
  QStringList files;
  for (const QJsonValue &value :
       document.object().value("sendTo").toArray()) {
    if (!value.toString().isEmpty()) {
      files << value.toString();
    }
  }
  return files;
}

} // namespace InstanceMessage
