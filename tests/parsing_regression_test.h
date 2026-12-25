#pragma once

#include <QObject>

class ParsingRegressionTest : public QObject {
  Q_OBJECT

private slots:
  void extractsStandardListing();
  void extractsChunkedListing();
  void extractsEmptyListing();
  void extractsNestedMetadata();
  void preservesLargeSizes();
  void aGoogleDocHasNoSize();
  void preservesUnicodeNames();
  void preservesSpecialPaths();
  void parsesModTimeVariants();
  void parsesTransferStats();
  void parsesErrorStats();
  void ignoresNonStatsLine();
  void clampsProgressAndFormatsCounts();
  void readsServerSideCopyStats();
  void aLogLineNamesItsFile();
};
