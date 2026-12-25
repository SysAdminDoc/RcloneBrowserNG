#pragma once
#include "job_options.h"
#include <qfile.h>

class ListOfJobOptions : public QObject {
  Q_OBJECT

protected:
  ~ListOfJobOptions() override = default;
  ListOfJobOptions();

public:
  static ListOfJobOptions *getInstance();
  bool Persist(JobOptions *jo);
  void Persist();
  bool Forget(JobOptions *jo);
  // Saves a copy of `jo` right after it (see JobOptions::Duplicate) and
  // returns it.
  JobOptions *Duplicate(JobOptions *jo);
  // Saves the tasks in this order, the way the Tasks tab shows them after a
  // drag (kapitainsky#21). A task left out of `order` keeps its place
  // relative to the others, after the ones given.
  void Reorder(const QList<JobOptions *> &order);
  // Saves them sorted by name, ignoring case, once.
  void SortByName();
  QList<JobOptions *> &getTasks() { return tasks; }
  QString lastLoadError() const { return mLastLoadError; }
  static QString GetPersistenceFilePath();

signals:
  void tasksListUpdated();

private:
  static ListOfJobOptions *SavedJobOptions;
  static const QString persistenceFileName;
  static bool RestoreFromUserData(ListOfJobOptions &dataIn);

  QList<JobOptions *> tasks;
  QString mLastLoadError;
  bool PersistToUserData();
};
