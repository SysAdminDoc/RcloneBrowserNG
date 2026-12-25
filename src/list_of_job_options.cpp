#include "list_of_job_options.h"
#include "job_options_store.h"
#include <algorithm>
#include <QDataStream>
#include <qdir.h>
#include <qlogging.h>
#include <qstandardpaths.h>
#include <utils.h>

ListOfJobOptions *ListOfJobOptions::SavedJobOptions = nullptr;
const QString ListOfJobOptions::persistenceFileName = "tasks.json";

ListOfJobOptions::ListOfJobOptions() {}

ListOfJobOptions *ListOfJobOptions::getInstance() {
  if (SavedJobOptions == nullptr) {
    SavedJobOptions = new ListOfJobOptions();
    RestoreFromUserData(*SavedJobOptions);
  }
  return SavedJobOptions;
}

bool ListOfJobOptions::Persist(JobOptions *jo) {
  bool isNew = !this->tasks.contains(jo);
  if (isNew)
    this->tasks.append(jo);
  else {
    //    int ix = tasks.indexOf(jo);
    //    JobOptions *old = tasks[ix];
    //    qDebug() << QString("old [%1] New [%2]")
    //                    .arg(old->description)
    //                    .arg(jo->description);
  }
  PersistToUserData();
  return isNew;
}

void ListOfJobOptions::Persist() { PersistToUserData(); }

bool ListOfJobOptions::Forget(JobOptions *jo) {
  bool isKnown = this->tasks.contains(jo);
  if (!isKnown)
    return false;
  int ix = tasks.indexOf(jo);
  tasks.removeAt(ix);
  //  qDebug() << QString("removed [%1]").arg(jo->description);
  PersistToUserData();
  return isKnown;
}

JobOptions *ListOfJobOptions::Duplicate(JobOptions *jo) {
  const qsizetype ix = tasks.indexOf(jo);
  if (ix < 0) {
    return nullptr;
  }
  QStringList names;
  for (const JobOptions *task : tasks) {
    names << task->description;
  }
  auto *copy = new JobOptions(jo->Duplicate(names));
  tasks.insert(ix + 1, copy);
  PersistToUserData();
  return copy;
}

void ListOfJobOptions::Reorder(const QList<JobOptions *> &order) {
  QList<JobOptions *> reordered;
  reordered.reserve(tasks.size());
  for (JobOptions *task : order) {
    if (tasks.contains(task) && !reordered.contains(task)) {
      reordered << task;
    }
  }
  for (JobOptions *task : tasks) {
    if (!reordered.contains(task)) {
      reordered << task;
    }
  }
  if (reordered == tasks) {
    return;
  }
  tasks = reordered;
  PersistToUserData();
}

void ListOfJobOptions::SortByName() {
  std::stable_sort(tasks.begin(), tasks.end(),
                   [](const JobOptions *a, const JobOptions *b) {
                     return QString::localeAwareCompare(
                                a->description.toCaseFolded(),
                                b->description.toCaseFolded()) < 0;
                   });
  PersistToUserData();
}

QString ListOfJobOptions::GetPersistenceFilePath() {

  QDir outputDir;

  if (IsPortableMode()) {
    outputDir = QDir(PortableDataDirectory());
  } else {

    // get data location folder from Qt  - OS dependend
    outputDir = QDir(QStandardPaths::writableLocation(
        QStandardPaths::AppLocalDataLocation));
  }

  if (!outputDir.exists()) {
    outputDir.mkpath(".");
  }
  return outputDir.absoluteFilePath(persistenceFileName);
}

bool ListOfJobOptions::RestoreFromUserData(ListOfJobOptions &dataIn) {
  const QString jsonPath = GetPersistenceFilePath();
  QString binPath = jsonPath;
  binPath.replace(".json", ".bin");

  SavedTasksLoadResult loaded = LoadSavedTasks(jsonPath, binPath);
  dataIn.mLastLoadError = loaded.error;
  if (!loaded.loaded) {
    return false;
  }
  ClearJobOptionsList(&dataIn.tasks);
  dataIn.tasks = loaded.tasks;
  if (loaded.fromLegacyFile) {
    dataIn.PersistToUserData();
  }
  return true;
}

bool ListOfJobOptions::PersistToUserData() {
  // QSaveFile writes to a temporary file and renames atomically on commit,
  // so a crash mid-write can no longer wipe every saved task
  QSaveFile file(GetPersistenceFilePath());
  if (!file.open(QIODevice::WriteOnly))
    return false;
  QString error;
  if (!WriteJobOptionsStoreJson(&file, tasks, &error))
    return false;

  if (!file.commit())
    return false;

  emit tasksListUpdated();

  return true;
}
