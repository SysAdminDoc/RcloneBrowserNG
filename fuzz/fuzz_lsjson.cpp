// `rclone lsjson` output, as ItemModel::load reads it from rclone's pipe.
#include "fuzz_common.h"

#include "lsjson_parser.h"

#include <QJsonObject>
#include <QVector>

namespace {

struct Row {
  bool isFolder;
  QString name;
  QString path;
  quint64 size;
  bool sizeKnown;
  QString modified;

  bool operator==(const Row &other) const {
    return isFolder == other.isFolder && name == other.name &&
           path == other.path && size == other.size &&
           sizeKnown == other.sizeKnown && modified == other.modified;
  }
};

// The listing fed in pieces of `step` bytes, the way a pipe hands it over.
QVector<Row> List(const QByteArray &input, qsizetype step) {
  LsjsonParser::StreamSplitter splitter;
  QVector<Row> rows;
  for (qsizetype at = 0; at < input.size(); at += step) {
    for (const QJsonObject &object : splitter.feed(input.mid(at, step))) {
      const LsjsonParser::Entry entry =
          LsjsonParser::DecodeEntry(object, QStringLiteral("remote:folder"));
      rows.append({entry.isFolder, entry.name, entry.path, entry.size,
                   entry.sizeKnown, entry.modified});
    }
  }
  return rows;
}

} // namespace

extern "C" int LLVMFuzzerInitialize(int *, char ***) {
  Fuzz::Init();
  return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  const QByteArray input = Fuzz::Bytes(data, size);
  const QVector<Row> whole = List(input, qMax<qsizetype>(input.size(), 1));
  // Where rclone's writes happen to break can't change what the tree shows.
  if (input.size() > 1) {
    Fuzz::Require(List(input, 1 + input.size() / 2) == whole,
                  "a listing split in two reads differently");
  }
  if (input.size() <= 4096) {
    Fuzz::Require(List(input, 1) == whole,
                  "a listing fed a byte at a time reads differently");
  }
  LsjsonParser::FormatModTime(QString::fromUtf8(input));
  return 0;
}
