#pragma once

#include "pch.h"

#include "run_report.h"

// A finished run's changes, from the report a job card kept (RunReport):
// what was added, replaced, deleted and what failed, with a filter. note
// says why there's no report when path is empty, or what the report leaves
// out.
class RunReportDialog : public QDialog {
public:
  RunReportDialog(const QString &title, const QString &path,
                  const QString &command, const QString &note,
                  QWidget *parent = nullptr);

private:
  QVector<RunReport::Entry> mEntries;
  QComboBox *mKind = nullptr;
  QLineEdit *mText = nullptr;
  QTableWidget *mTable = nullptr;
  QLabel *mEmpty = nullptr;

  void refresh();
};
