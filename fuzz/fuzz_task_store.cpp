// The saved-task files: tasks.json, a classic or NG tasks.bin, and a task
// export someone was sent. The app reads all three at start or on import.
#include "fuzz_common.h"

#include "job_options_store.h"

#include <QBuffer>

namespace {

JobOptionsStoreLoadResult Read(const QByteArray &bytes,
                               JobOptionsStoreLoadResult (*reader)(QIODevice *)) {
  QBuffer buffer;
  buffer.setData(bytes);
  buffer.open(QIODevice::ReadOnly);
  return reader(&buffer);
}

QByteArray Write(const QList<JobOptions *> &tasks,
                 bool (*writer)(QIODevice *, const QList<JobOptions *> &,
                                QString *)) {
  QBuffer buffer;
  buffer.open(QIODevice::WriteOnly);
  QString error;
  Fuzz::Require(writer(&buffer, tasks, &error), "tasks that can't be saved");
  return buffer.data();
}

// What the app does with tasks it read: saves them as tasks.json (and
// tasks.bin was the older home). Whatever it saved has to read back whole.
void SaveAndReload(const QList<JobOptions *> &tasks) {
  JobOptionsStoreLoadResult json =
      Read(Write(tasks, WriteJobOptionsStoreJson), ReadJobOptionsStoreJson);
  Fuzz::Require(json.error.isEmpty() && json.tasks.size() == tasks.size(),
                "saved tasks.json doesn't read back");
  ClearJobOptionsList(&json.tasks);
  JobOptionsStoreLoadResult bin =
      Read(Write(tasks, WriteJobOptionsStore), ReadJobOptionsStore);
  Fuzz::Require(bin.error.isEmpty() && bin.tasks.size() == tasks.size(),
                "saved tasks.bin doesn't read back");
  ClearJobOptionsList(&bin.tasks);
}

} // namespace

extern "C" int LLVMFuzzerInitialize(int *, char ***) {
  Fuzz::Init();
  return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  const QByteArray input = Fuzz::Bytes(data, size);
  for (auto reader : {ReadJobOptionsStoreJson, ReadJobOptionsStore,
                      ReadTaskExport}) {
    JobOptionsStoreLoadResult loaded = Read(input, reader);
    if (!loaded.tasks.isEmpty()) {
      SaveAndReload(loaded.tasks);
    }
    ClearJobOptionsList(&loaded.tasks);
  }
  return 0;
}
