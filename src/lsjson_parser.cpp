#include "lsjson_parser.h"

#include "remote_path.h"

namespace LsjsonParser {

QVector<QJsonObject> StreamSplitter::feed(const QByteArray &data) {
  QVector<QJsonObject> objects;

  const qsizetype previousSize = mBuffer.size();
  mBuffer.append(data);

  for (qsizetype i = previousSize; i < mBuffer.size(); i++) {
    const char c = mBuffer.at(i);

    if (mInString) {
      // The escaped character can arrive in the next chunk, so whether one
      // is due is kept between calls.
      if (mEscaped) {
        mEscaped = false;
      } else if (c == '\\') {
        mEscaped = true;
      } else if (c == '"') {
        mInString = false;
      }
      continue;
    }

    if (c == '"') {
      mInString = true;
      mHadData = true;
      continue;
    }
    if (c == '{') {
      mHadData = true;
      if (mBraceDepth == 0) {
        mObjectStart = i;
      }
      mBraceDepth++;
    } else if (mBraceDepth == 0 && c != '[' && c != ']' && c != ',' &&
               c != ' ' && c != '\t' && c != '\r' && c != '\n') {
      // The array's own brackets and commas aren't content: an empty folder
      // lists as "[\n]\n".
      mHadData = true;
    } else if (c == '}') {
      mBraceDepth--;
      if (mBraceDepth == 0 && mObjectStart >= 0) {
        const QByteArray objectBytes =
            mBuffer.mid(mObjectStart, i - mObjectStart + 1);
        const QJsonDocument document = QJsonDocument::fromJson(objectBytes);
        if (document.isObject()) {
          objects.append(document.object());
        }
        mObjectStart = -1;
      }
    }
  }

  // Keep only the bytes of a record still being assembled, so the buffer does
  // not grow to the size of the whole listing.
  if (mObjectStart > 0) {
    mBuffer = mBuffer.mid(mObjectStart);
    mObjectStart = 0;
  } else if (mObjectStart < 0) {
    mBuffer.clear();
  }

  return objects;
}

QString FormatModTime(const QString &modTime) {
  const QDateTime parsed = QDateTime::fromString(modTime, Qt::ISODateWithMs);
  if (parsed.isValid()) {
    return parsed.toLocalTime().toString("yyyy-MM-dd HH:mm:ss");
  }
  // Some backends report a shape Qt will not take. Show the leading
  // date and time rather than nothing.
  if (modTime.length() >= 19) {
    return QString(modTime).left(19).replace('T', ' ');
  }
  return QString();
}

Entry DecodeEntry(const QJsonObject &object, const QString &parentPath) {
  Entry entry;
  entry.isFolder = object.value("IsDir").toBool();
  entry.name = object.value("Name").toString();
  entry.path = ChildRemotePathFromLsjson(parentPath, object);
  if (!entry.isFolder) {
    const double size = object.value("Size").toDouble();
    // Past what 64 bits hold isn't a size either, and the cast below would be
    // undefined for it.
    if (size < 0 || size >= 18446744073709551616.0) {
      entry.sizeKnown = false;
    } else {
      entry.size = static_cast<quint64>(size);
    }
  }
  entry.modified = FormatModTime(object.value("ModTime").toString());
  entry.id = object.value("ID").toString();
  return entry;
}

} // namespace LsjsonParser
