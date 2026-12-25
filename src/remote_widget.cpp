#include "remote_widget.h"
#include "export_list_writer.h"
#include "export_dialog.h"
#include "folder_compare.h"
#include "icon_cache.h"
#include "item_model.h"
#include "list_of_job_options.h"
#include "mount_options.h"
#include "progress_dialog.h"
#include "rclone_capabilities.h"
#include "remote_daemon.h"
#include "remote_path.h"
#include "selection_arguments.h"
#include "transfer_dialog.h"
#include "interface_polish.h"
#include "utils.h"

#include <functional>

QStringList RemoteWidget::getDriveSharedArgs() const {
  if (ui.checkBoxShared->isChecked())
    return QStringList() << "--drive-shared-with-me";
  return QStringList();
}

namespace {
// New folder, rename and move with a remote rclone: one API call instead of
// a local rclone process. No timeout, since moving a big folder takes as long
// as it takes.
void RunOnRemoteDaemon(QWidget *owner, const QString &title,
                       const RemoteDaemon::Request &request,
                       const std::function<void()> &done) {
  RemoteDaemon::Call(
      request.endpoint, request.payload, owner,
      [owner, title, done](const QJsonObject &, const QString &error) {
        if (!error.isEmpty()) {
          QMessageBox::warning(owner, title, error);
          return;
        }
        done();
      },
      0);
}

// The same for a rename or move, which RemoteDaemon::Move sends where a
// global. option in the daemon's rclone.conf applies.
void MoveOnRemoteDaemon(QWidget *owner, const QString &title,
                        const QString &remote, const QString &from,
                        const QString &to, bool isFolder,
                        const std::function<void()> &done) {
  RemoteDaemon::Move(
      remote, from, to, isFolder, owner,
      [owner, title, done](const QJsonObject &, const QString &error) {
        if (!error.isEmpty()) {
          QMessageBox::warning(owner, title, error);
          return;
        }
        done();
      });
}

QString fingerprintFromLsjson(const QByteArray &data) {
  QJsonParseError parseError;
  const QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);
  if (parseError.error != QJsonParseError::NoError) {
    return QString();
  }

  QJsonObject obj;
  if (doc.isArray() && !doc.array().isEmpty() && doc.array().first().isObject()) {
    obj = doc.array().first().toObject();
  } else if (doc.isObject()) {
    obj = doc.object();
  }
  if (obj.isEmpty()) {
    return QString();
  }

  return obj.value("ModTime").toString() + "|" +
         QString::number(obj.value("Size").toVariant().toLongLong());
}

QString propertyLine(const QString &label, const QString &value) {
  return label.toHtmlEscaped() + ": " + value.toHtmlEscaped();
}

bool hasFilePropertiesObject(const QByteArray &stdoutData) {
  QJsonParseError parseError;
  const QJsonDocument doc = QJsonDocument::fromJson(stdoutData, &parseError);
  return parseError.error == QJsonParseError::NoError && doc.isArray() &&
         !doc.array().isEmpty() && doc.array().first().isObject();
}

QString formatFilePropertiesHtml(const QString &path,
                                 const QByteArray &stdoutData,
                                 const QByteArray &stderrData,
                                 const QString &fallbackError) {
  QStringList lines;
  lines << QString("<b>%1</b>").arg(QFileInfo(path).fileName().toHtmlEscaped());

  QJsonParseError parseError;
  const QJsonDocument doc = QJsonDocument::fromJson(stdoutData, &parseError);
  const QJsonArray arr = doc.array();
  if (parseError.error == QJsonParseError::NoError && !arr.isEmpty()) {
    const QJsonObject obj = arr.first().toObject();
    const qint64 size = obj.value("Size").toVariant().toLongLong();
    // rclone reports -1 for a file it has no size for, such as a Google Doc.
    lines << propertyLine(
        "Size", size < 0 ? QString("Unknown")
                         : GetNiceSize(static_cast<quint64>(size)) +
                               QString(" (%L1 bytes)").arg(size));

    const QString modTime = obj.value("ModTime").toString();
    if (!modTime.isEmpty()) {
      const QDateTime dt = QDateTime::fromString(modTime, Qt::ISODateWithMs);
      lines << propertyLine(
          "Modified",
          dt.isValid() ? dt.toLocalTime().toString("yyyy-MM-dd HH:mm:ss")
                       : modTime);
    }

    const QString mimeType = obj.value("MimeType").toString();
    if (!mimeType.isEmpty()) {
      lines << propertyLine("Type", mimeType);
    }

    const QJsonObject hashes = obj.value("Hashes").toObject();
    for (auto it = hashes.begin(); it != hashes.end(); ++it) {
      lines << propertyLine(it.key(), it.value().toString());
    }

    const QJsonObject meta = obj.value("Metadata").toObject();
    if (!meta.isEmpty()) {
      lines << "<br><b>Metadata</b>";
      for (auto it = meta.begin(); it != meta.end(); ++it) {
        lines << propertyLine(it.key(), it.value().toString());
      }
    }
  } else {
    lines << "Could not retrieve properties.";
    const QString err =
        fallbackError.isEmpty()
            ? QString::fromUtf8(stderrData).trimmed().left(300)
            : fallbackError;
    if (!err.isEmpty()) {
      lines << err.toHtmlEscaped();
    }
  }

  return lines.join("<br>");
}
} // namespace

void CheckRemoteFingerprint(
    QWidget *dialogParent, QObject *context, const QString &operation,
    const QStringList &arguments, int timeoutMs,
    std::function<void(const QString &fingerprint, const QString &error)>
        done) {
  // Every connection below uses the process as its context, and the process
  // belongs to context, so nothing fires after context is destroyed.
  auto *process = new QProcess(context);
  UseRclonePassword(process);
  process->setProgram(GetRclone());
  process->setArguments(arguments);
  process->setProcessChannelMode(QProcess::SeparateChannels);

  auto *progress =
      new QProgressDialog(operation, "Cancel", 0, 0, dialogParent);
  progress->setWindowTitle("Open/Edit");
  progress->setWindowModality(Qt::WindowModal);
  progress->setMinimumDuration(500);
  progress->setAutoClose(false);
  progress->setAutoReset(false);
  UiPolish::SetWindowDefaults(progress, QSize(420, 120));
  QPointer<QProgressDialog> safeProgress(progress);
  QObject::connect(process, &QObject::destroyed, progress,
                   &QObject::deleteLater);

  auto *timeout = new QTimer(process);
  timeout->setSingleShot(true);

  struct State {
    bool completed = false;
    QString abortError;
  };
  auto state = std::make_shared<State>();

  auto finish = [=](const QString &fingerprint, const QString &error) {
    if (state->completed) {
      return;
    }
    // Set first: closing a QProgressDialog emits canceled.
    state->completed = true;
    timeout->stop();
    if (safeProgress) {
      safeProgress->close();
      safeProgress->deleteLater();
    }
    process->deleteLater();
    done(fingerprint, error);
  };

  auto abortProcess = [=](const QString &message) {
    if (state->completed || !state->abortError.isEmpty()) {
      return;
    }
    state->abortError = message;
    if (safeProgress) {
      safeProgress->setLabelText(message);
    }
    if (process->state() == QProcess::NotRunning) {
      finish(QString(), message);
      return;
    }
    process->kill();
  };

  QObject::connect(timeout, &QTimer::timeout, process, [=]() {
    abortProcess("Timed out while checking the remote file version.");
  });
  QObject::connect(progress, &QProgressDialog::canceled, process,
                   [=]() { abortProcess("Remote version check cancelled."); });
  QObject::connect(process, &QProcess::errorOccurred, process,
                   [=](QProcess::ProcessError processError) {
                     if (processError == QProcess::FailedToStart) {
                       finish(QString(), state->abortError.isEmpty()
                                             ? QString("Failed to start rclone.")
                                             : state->abortError);
                     }
                   });
  QObject::connect(
      process,
      static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
          &QProcess::finished),
      process, [=](int code, QProcess::ExitStatus status) {
        const QByteArray stderrData = process->readAllStandardError();
        if (!state->abortError.isEmpty()) {
          finish(QString(), state->abortError);
        } else if (status != QProcess::NormalExit || code != 0) {
          QString error = QString::fromUtf8(stderrData).trimmed();
          if (error.isEmpty()) {
            error = "Could not read the remote file version.";
          }
          finish(QString(), error);
        } else {
          finish(fingerprintFromLsjson(process->readAllStandardOutput()),
                 QString());
        }
      });

  process->start(QIODevice::ReadOnly);
  if (!state->completed) {
    timeout->start(timeoutMs);
    progress->open();
  }
}

namespace {
void showPlainPreviewWarning(QWidget *parent, const QString &message) {
  QMessageBox box(parent);
  box.setIcon(QMessageBox::Warning);
  box.setWindowTitle("Preview");
  box.setTextFormat(Qt::PlainText);
  box.setText(message);
  box.exec();
}

class RemoteEditSession : public QObject {
public:
  RemoteEditSession(const QString &remoteFile, const QString &fileName,
                    const QStringList &driveSharedArgs, QWidget *dialogParent,
                    QObject *parent)
      : QObject(parent), mRemoteFile(remoteFile),
        mDriveSharedArgs(driveSharedArgs), mDialogParent(dialogParent) {
    mTempDir.setAutoRemove(true);
    mLocalFile = QDir(mTempDir.path()).filePath(fileName);
    mUploadTimer.setSingleShot(true);
    mUploadTimer.setInterval(1200);

    QObject::connect(&mWatcher, &QFileSystemWatcher::fileChanged, this,
                     [this](const QString &path) {
                       if (QFileInfo::exists(path) &&
                           !mWatcher.files().contains(path)) {
                         mWatcher.addPath(path);
                       }
                       mUploadTimer.start();
                     });
    QObject::connect(&mUploadTimer, &QTimer::timeout, this,
                     [this]() { uploadNow(); });
  }

  bool downloadAndOpen() {
    if (!mTempDir.isValid()) {
      QMessageBox::warning(mDialogParent, "Open/Edit",
                           "Could not create a temporary edit folder.");
      return false;
    }

    QProcess process;
    UseRclonePassword(&process);
    process.setProgram(GetRclone());
    process.setArguments(QStringList()
                         << "copyto" << GetRcloneConf() << mDriveSharedArgs
                         << GetDefaultRcloneOptionsList() << mRemoteFile
                         << mLocalFile);
    process.setProcessChannelMode(QProcess::MergedChannels);

    ProgressDialog progress("Open/Edit", "Downloading...", mRemoteFile,
                            &process, mDialogParent);
    if (progress.exec() != QDialog::Accepted ||
        process.exitStatus() != QProcess::NormalExit ||
        process.exitCode() != 0) {
      return false;
    }

    mChecking = true;
    CheckRemoteFingerprint(
        mDialogParent, this, "Checking downloaded file version...",
        lsjsonArguments(), kFingerprintTimeoutMs,
        [this](const QString &fingerprint, const QString &) {
          mChecking = false;
          mRemoteFingerprint = fingerprint;
          mWatcher.addPath(mLocalFile);
          if (!QDesktopServices::openUrl(QUrl::fromLocalFile(mLocalFile))) {
            QMessageBox::warning(mDialogParent, "Open/Edit",
                                 "Could not open the downloaded file.");
            deleteLater();
          }
        });
    return true;
  }

private:
  QTemporaryDir mTempDir;
  QFileSystemWatcher mWatcher;
  QTimer mUploadTimer;
  QString mRemoteFile;
  QString mLocalFile;
  QString mRemoteFingerprint;
  QStringList mDriveSharedArgs;
  QWidget *mDialogParent = nullptr;
  // A version check is on screen. A save that lands meanwhile waits for
  // the next tick of the upload timer.
  bool mChecking = false;
  static constexpr int kFingerprintTimeoutMs = 30000;

  QStringList lsjsonArguments() const {
    return QStringList() << "lsjson" << GetRcloneConf() << mDriveSharedArgs
                         << GetDefaultRcloneOptionsList() << mRemoteFile;
  }

  void uploadNow() {
    if (!QFileInfo::exists(mLocalFile)) {
      return;
    }
    if (!mWatcher.files().contains(mLocalFile)) {
      mWatcher.addPath(mLocalFile);
    }

    if (mChecking) {
      mUploadTimer.start();
      return;
    }
    mChecking = true;
    CheckRemoteFingerprint(mDialogParent, this,
                           "Checking remote file version...",
                           lsjsonArguments(), kFingerprintTimeoutMs,
                           [this](const QString &fingerprint, const QString &) {
                             mChecking = false;
                             uploadChecked(fingerprint);
                           });
  }

  void uploadChecked(const QString &currentFingerprint) {
    if (!QFileInfo::exists(mLocalFile)) {
      return;
    }
    // The question and the upload window below run their own event loops,
    // where the upload timer can fire again.
    mChecking = true;
    auto release = qScopeGuard([this]() { mChecking = false; });
    if (!mRemoteFingerprint.isEmpty() && !currentFingerprint.isEmpty() &&
        currentFingerprint != mRemoteFingerprint) {
      QMessageBox box(mDialogParent);
      box.setIcon(QMessageBox::Warning);
      box.setWindowTitle("Remote file changed");
      box.setText("The remote file changed after it was opened.");
      box.setInformativeText(
          "Overwrite the remote file with your local edit?");
      QPushButton *overwrite =
          box.addButton("Overwrite Remote", QMessageBox::AcceptRole);
      box.addButton(QMessageBox::Cancel);
      box.exec();
      if (box.clickedButton() != overwrite) {
        return;
      }
    }

    QProcess process;
    UseRclonePassword(&process);
    process.setProgram(GetRclone());
    process.setArguments(QStringList()
                         << "copyto" << GetRcloneConf() << mDriveSharedArgs
                         << GetDefaultRcloneOptionsList() << "--verbose"
                         << "--use-json-log"
                         << "--stats" << "1s"
                         << "--stats-file-name-length" << "0" << mLocalFile
                         << mRemoteFile);
    process.setProcessChannelMode(QProcess::MergedChannels);

    ProgressDialog progress("Open/Edit", "Uploading saved changes...",
                            mRemoteFile, &process, mDialogParent);
    if (progress.exec() == QDialog::Accepted &&
        process.exitStatus() == QProcess::NormalExit &&
        process.exitCode() == 0) {
      release.dismiss();
      CheckRemoteFingerprint(
          mDialogParent, this, "Refreshing remote file version...",
          lsjsonArguments(), kFingerprintTimeoutMs,
          [this](const QString &fingerprint, const QString &) {
            mChecking = false;
            mRemoteFingerprint = fingerprint;
          });
    }
  }
};
} // namespace

RemoteWidget::RemoteWidget(IconCache *iconCache, const QString &remote,
                           bool isLocal, bool isGoogle, bool isGooglePhotos,
                           QWidget *parent)
    : QWidget(parent), mRemote(remote) {
  ui.setupUi(this);
  ui.horizontalLayout->setContentsMargins(10, 10, 10, 10);
  ui.verticalLayout->setSpacing(8);
  ui.buttonsGrid->setContentsMargins(10, 8, 10, 8);
  ui.buttonsGrid->setHorizontalSpacing(6);
  ui.buttonsGrid->setVerticalSpacing(6);
  ui.splitter->setHandleWidth(6);
  UiPolish::SetToolbarSurface(ui.buttons);
  UiPolish::SetPathField(ui.path, "Current remote path");
  ui.path->setPlaceholderText("Select a folder or file");
  mBackButton = new QToolButton(this);
  mBackButton->setIcon(UiPolish::ActionIcon(UiPolish::ActionGlyph::Back));
  mBackButton->setToolTip("Go back");
  mBackButton->setAccessibleName("Navigate back");
  mBackButton->setAutoRaise(true);
  mBackButton->setEnabled(false);
  QObject::connect(mBackButton, &QToolButton::clicked, this,
                   &RemoteWidget::goBack);

  mForwardButton = new QToolButton(this);
  mForwardButton->setIcon(
      UiPolish::ActionIcon(UiPolish::ActionGlyph::Forward));
  mForwardButton->setToolTip("Go forward");
  mForwardButton->setAccessibleName("Navigate forward");
  mForwardButton->setAutoRaise(true);
  mForwardButton->setEnabled(false);
  QObject::connect(mForwardButton, &QToolButton::clicked, this,
                   &RemoteWidget::goForward);

  mBreadcrumbBar = new QWidget(this);
  mBreadcrumbBar->setObjectName("breadcrumbBar");
  mBreadcrumbBar->installEventFilter(this);
  mBreadcrumbLayout = new QHBoxLayout(mBreadcrumbBar);
  mBreadcrumbLayout->setContentsMargins(0, 0, 0, 0);
  mBreadcrumbLayout->setSpacing(4);
  // The path field sits in the column above the file list. Inserting the
  // navigation controls into that column gave each one a full-width row, so
  // they get a row of their own and the path field joins it, taking the
  // breadcrumb's place while a path is typed.
  if (auto *column =
          qobject_cast<QBoxLayout *>(ui.path->parentWidget()->layout())) {
    const int pathIndex = column->indexOf(ui.path);
    if (pathIndex >= 0) {
      column->removeWidget(ui.path);
      auto *navigationRow = new QHBoxLayout();
      navigationRow->setContentsMargins(0, 0, 0, 0);
      navigationRow->setSpacing(4);
      navigationRow->addWidget(mBackButton);
      navigationRow->addWidget(mForwardButton);
      navigationRow->addWidget(mBreadcrumbBar, 1);
      navigationRow->addWidget(ui.path, 1);
      column->insertLayout(pathIndex, navigationRow);
    }
  }
  ui.path->installEventFilter(this);
  ui.path->hide();
  ui.tree->installEventFilter(this);
  UiPolish::SetNavigationView(ui.tree, "Remote file browser");
  ui.tree->setRootIsDecorated(true);
  ui.tree->setIndentation(18);
  ui.tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
  ui.tree->setDragEnabled(true);
  ui.tree->setDragDropMode(QAbstractItemView::DragDrop);
  ui.tree->setDefaultDropAction(Qt::CopyAction);

  QString root = isLocal ? "/" : QString();

#ifndef Q_OS_WIN
  isLocal = false;
#endif
  // With a remote rclone the "local" disk is the daemon's, which may not
  // use backslashes at all.
  const bool remoteDaemon = RemoteDaemon::IsEnabled();
  if (remoteDaemon) {
    isLocal = false;
  }
  mIsLocal = isLocal;

  auto settings = GetSettings();
  QString rcloneVersion = settings->value("Settings/rcloneVersion").toString();
  ui.tree->setAlternatingRowColors(
      settings->value("Settings/rowColors", false).toBool());
  ui.checkBoxShared->setChecked(false);
  ui.checkBoxShared->setDisabled(!isGoogle);
  if (!isGoogle) {
    ui.checkBoxShared->hide();
  }
  {
    auto *trashButton = ui.buttonTrash;
    trashButton->setIcon(UiPolish::ActionIcon(UiPolish::ActionGlyph::Delete));
    if (isGoogle) {
      trashButton->setToolTip("List trashed files in this Google Drive remote.");
      trashButton->setAccessibleName("Browse Google Drive trash");
    } else {
      trashButton->setToolTip(
          "Clean up trash or old versions for this remote (rclone cleanup).");
      trashButton->setAccessibleName("Clean up remote trash");
    }
    if (!isGoogle || remoteDaemon) {
      trashButton->hide();
    }
    QObject::connect(trashButton, &QPushButton::clicked, this, [this, remote, trashButton, isGoogle]() {
      if (isGoogle) {
        trashButton->setEnabled(false);
        trashButton->setText("Loading...");
        auto *proc = new QProcess(this);
        UseRclonePassword(proc);
        proc->setProgram(GetRclone());
        proc->setArguments(QStringList()
                          << "lsjson" << GetRcloneConf() << "--drive-trashed-only"
                          << getDriveSharedArgs() << "-R" << "--no-mimetype"
                          << remote + ":");
        proc->setProcessChannelMode(QProcess::SeparateChannels);
        QObject::connect(
            proc,
            static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
                &QProcess::finished),
            this, [this, proc, remote, trashButton](int code, QProcess::ExitStatus) {
              proc->deleteLater();
              trashButton->setEnabled(true);
              trashButton->setText("Trash");
              if (code != 0) {
                QString err =
                    QString::fromUtf8(proc->readAllStandardError()).trimmed();
                QMessageBox::warning(this, "Trash",
                                     "Could not list trashed files:\n" +
                                         err.left(500));
                return;
              }
              QJsonDocument doc =
                  QJsonDocument::fromJson(proc->readAllStandardOutput());
              QJsonArray arr = doc.array();
              if (arr.isEmpty()) {
                QMessageBox::information(this, "Trash",
                                         "No trashed files found.");
                return;
              }
              QStringList items;
              for (const auto &val : arr) {
                QJsonObject obj = val.toObject();
                QString path = obj.value("Path").toString();
                qint64 size = obj.value("Size").toVariant().toLongLong();
                items << (size < 0
                              ? path
                              : QString("%1  (%2)")
                                    .arg(path, GetNiceSize(
                                                   static_cast<quint64>(size))));
              }
              QDialog dlg(this);
              dlg.setWindowTitle(
                  QString("Trashed files in %1").arg(remote));
              dlg.resize(600, 400);
              UiPolish::SetWindowDefaults(&dlg, QSize(520, 320));
              auto *dlgLayout = new QVBoxLayout(&dlg);
              auto *list = new QListWidget(&dlg);
              UiPolish::SetNavigationView(list, "Trashed files");
              list->addItems(items);
              dlgLayout->addWidget(list);
              auto *hint = new QLabel(
                  QString("%1 trashed file(s). Use the Google Drive web "
                          "interface to restore.")
                      .arg(arr.size()),
                  &dlg);
              UiPolish::SetMuted(hint);
              dlgLayout->addWidget(hint);
              auto *close = new QPushButton("Close", &dlg);
              QObject::connect(close, &QPushButton::clicked, &dlg,
                               &QDialog::accept);
              dlgLayout->addWidget(close);
              dlg.exec();
            });
        QTimer::singleShot(30000, proc, [proc]() {
          if (proc->state() != QProcess::NotRunning)
            proc->kill();
        });
        proc->start();
      } else {
        int btn = QMessageBox::question(
            this, "Clean Up",
            QString("Run rclone cleanup on %1?\n\n"
                    "This permanently deletes trashed files, old versions, "
                    "and other backend-specific garbage. This cannot be undone.")
                .arg(remote),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (btn != QMessageBox::Yes)
          return;
        trashButton->setEnabled(false);
        trashButton->setText("Cleaning...");
        auto *proc = new QProcess(this);
        UseRclonePassword(proc);
        proc->setProgram(GetRclone());
        proc->setArguments(QStringList()
                          << "cleanup" << GetRcloneConf()
                          << remote + ":");
        proc->setProcessChannelMode(QProcess::SeparateChannels);
        QObject::connect(
            proc,
            static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
                &QProcess::finished),
            this, [this, proc, trashButton](int code, QProcess::ExitStatus) {
              proc->deleteLater();
              trashButton->setEnabled(true);
              trashButton->setText("Trash");
              if (code == 0) {
                QMessageBox::information(this, "Clean Up",
                                         "Cleanup completed successfully.");
              } else {
                QString err =
                    QString::fromUtf8(proc->readAllStandardError()).trimmed();
                QMessageBox::warning(this, "Clean Up",
                                     "Cleanup failed:\n" + err.left(500));
              }
            });
        QTimer::singleShot(60000, proc, [proc]() {
          if (proc->state() != QProcess::NotRunning)
            proc->kill();
        });
        proc->start();
      }
    });

    mTrashButton = trashButton;
  }

  ui.refresh->setIcon(UiPolish::ActionIcon(UiPolish::ActionGlyph::Refresh));
  ui.mkdir->setIcon(UiPolish::ActionIcon(UiPolish::ActionGlyph::NewFolder));
  ui.rename->setIcon(UiPolish::FileIcon());
  ui.move->setIcon(UiPolish::ActionIcon(UiPolish::ActionGlyph::Move));
  ui.purge->setIcon(UiPolish::ActionIcon(UiPolish::ActionGlyph::Delete));
  ui.mount->setIcon(UiPolish::ActionIcon(UiPolish::ActionGlyph::Mount));
  ui.stream->setIcon(UiPolish::ActionIcon(UiPolish::ActionGlyph::Stream));
  ui.upload->setIcon(UiPolish::ActionIcon(UiPolish::ActionGlyph::Upload));
  ui.download->setIcon(UiPolish::ActionIcon(UiPolish::ActionGlyph::Download));
  ui.getSize->setIcon(UiPolish::ActionIcon(UiPolish::ActionGlyph::Size));
  ui.getTree->setIcon(UiPolish::ActionIcon(UiPolish::ActionGlyph::Tree));
  ui.export_->setIcon(UiPolish::ActionIcon(UiPolish::ActionGlyph::Export));
  ui.link->setIcon(UiPolish::ActionIcon(UiPolish::ActionGlyph::Link));

  ui.buttonRefresh->setDefaultAction(ui.refresh);
  ui.buttonMkdir->setDefaultAction(ui.mkdir);
  ui.buttonRename->setDefaultAction(ui.rename);
  ui.buttonMove->setDefaultAction(ui.move);
  ui.buttonPurge->setDefaultAction(ui.purge);
  ui.buttonMount->setDefaultAction(ui.mount);
  ui.buttonStream->setDefaultAction(ui.stream);
  ui.buttonUpload->setDefaultAction(ui.upload);
  ui.buttonDownload->setDefaultAction(ui.download);
  ui.buttonTree->setDefaultAction(ui.getTree);
  ui.buttonLink->setDefaultAction(ui.link);
  ui.buttonSize->setDefaultAction(ui.getSize);
  ui.buttonExport->setDefaultAction(ui.export_);
  ui.upload->setText("Upload");
  ui.download->setText("Download");
  ui.getSize->setText("Size");
  ui.getTree->setText("Tree");
  ui.export_->setText("Export");
  ui.link->setText("Public Link");
  const QList<QToolButton *> browserButtons = {
      ui.buttonRefresh, ui.buttonMkdir, ui.buttonRename, ui.buttonMove,
      ui.buttonPurge,   ui.buttonMount, ui.buttonStream, ui.buttonUpload,
      ui.buttonDownload, ui.buttonSize, ui.buttonTree, ui.buttonLink,
      ui.buttonExport};
  for (QToolButton *button : browserButtons) {
    button->setMinimumHeight(34);
    button->setIconSize(QSize(18, 18));
    // Tool buttons default to a fixed width, so a column of two different
    // labels showed two different widths. Filling the column lines them up.
    button->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
  }
  UiPolish::SetPrimaryButton(ui.buttonUpload);
  UiPolish::SetPrimaryButton(ui.buttonDownload);
  UiPolish::SetDestructiveButton(ui.buttonPurge);

  auto setActionTooltip = [](QAction *action, const QString &text) {
    action->setToolTip(text);
    action->setStatusTip(text);
  };
  const QString refreshTip = "Reload the selected folder.";
  const QString mkdirTip = "Create a folder in the selected location.";
  const QString renameTip = "Rename the selected file or folder.";
  const QString moveTip =
      "Move the selected file or folder to another remote path.";
  const QString purgeTip = "Delete the selected file or folder.";
  const QString mountTip = "Mount the selected folder locally.";
  const QString streamTip = "Stream the selected file to an external player.";
  const QString uploadTip = "Upload local files or folders to this remote.";
  const QString downloadTip = "Download the selected item locally.";
  const QString sizeTip = "Calculate total size for the selected folder.";
  const QString treeTip = "Show the directory tree for the selected folder.";
  const QString exportTip = "Export a file list for the selected folder.";
  const QString linkTip = "Create a public link when the backend supports it.";
  setActionTooltip(ui.refresh, refreshTip);
  setActionTooltip(ui.mkdir, mkdirTip);
  setActionTooltip(ui.rename, renameTip);
  setActionTooltip(ui.move, moveTip);
  setActionTooltip(ui.purge, purgeTip);
  setActionTooltip(ui.mount, mountTip);
  setActionTooltip(ui.stream, streamTip);
  setActionTooltip(ui.upload, uploadTip);
  setActionTooltip(ui.download, downloadTip);
  setActionTooltip(ui.getSize, sizeTip);
  setActionTooltip(ui.getTree, treeTip);
  setActionTooltip(ui.export_, exportTip);
  setActionTooltip(ui.link, linkTip);
  ui.buttonRefresh->setAccessibleName("Refresh folder");
  ui.buttonMkdir->setAccessibleName("Create folder");
  ui.buttonRename->setAccessibleName("Rename selected item");
  ui.buttonMove->setAccessibleName("Move selected item");
  ui.buttonPurge->setAccessibleName("Delete selected item");
  ui.buttonMount->setAccessibleName("Mount selected folder");
  ui.buttonStream->setAccessibleName("Stream selected file");
  ui.buttonUpload->setAccessibleName("Upload to this remote");
  ui.buttonDownload->setAccessibleName("Download selected item");
  ui.buttonSize->setAccessibleName("Calculate selected size");
  ui.buttonTree->setAccessibleName("Show selected directory tree");
  ui.buttonExport->setAccessibleName("Export selected file list");
  ui.buttonLink->setAccessibleName("Create public link");

  mFileFilter = new QLineEdit(this);
  mFileFilter->setPlaceholderText("Filter files in current folder");
  mFileFilter->setClearButtonEnabled(true);
  mFileFilter->setAccessibleName("Filter files");
  mFileFilter->setVisible(false);
  UiPolish::SetPathField(mFileFilter, "Filter files");
  if (auto *layout =
          qobject_cast<QVBoxLayout *>(ui.tree->parentWidget()->layout())) {
    layout->insertWidget(layout->indexOf(ui.tree), mFileFilter);
  }

  auto *pathTools = new QWidget(this);
  auto *pathToolsLayout = new QHBoxLayout(pathTools);
  pathToolsLayout->setContentsMargins(0, 0, 0, 0);
  pathToolsLayout->setSpacing(4);
  auto *filterFilesButton = new QToolButton(pathTools);
  filterFilesButton->setIcon(UiPolish::ActionIcon(UiPolish::ActionGlyph::Filter));
  filterFilesButton->setText("Filter");
  filterFilesButton->setCheckable(true);
  filterFilesButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  UiPolish::SetCompactToolButton(
      filterFilesButton, "Show file filter",
      "Show or hide the filter field for the current folder.");
  auto *editPathButton = new QToolButton(pathTools);
  editPathButton->setIcon(UiPolish::ActionIcon(UiPolish::ActionGlyph::Path));
  editPathButton->setText("Path");
  editPathButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  UiPolish::SetCompactToolButton(
      editPathButton, "Edit current path",
      "Type a loaded remote path directly.");
  // Trash used to share this grid cell with Filter and Path, so on a Google
  // Drive remote the buttons sat on top of each other.
  ui.buttonsGrid->removeWidget(ui.buttonTrash);
  ui.buttonTrash->setMaximumHeight(QWIDGETSIZE_MAX);
  pathToolsLayout->addWidget(ui.buttonTrash);
  pathToolsLayout->addWidget(filterFilesButton);
  pathToolsLayout->addWidget(editPathButton);
  for (QAbstractButton *button :
       {static_cast<QAbstractButton *>(ui.buttonTrash),
        static_cast<QAbstractButton *>(filterFilesButton),
        static_cast<QAbstractButton *>(editPathButton)}) {
    button->setMinimumHeight(34);
    button->setIconSize(QSize(18, 18));
  }
  ui.buttonsGrid->addWidget(pathTools, 1, 6);

  ui.tree->sortByColumn(0, Qt::AscendingOrder);
  ui.tree->header()->setSectionsMovable(false);
  ui.tree->header()->setHighlightSections(false);
  ui.tree->header()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);

  auto *model = new ItemModel(iconCache, remote, isGooglePhotos, this);
  mModel = model;
  QObject::connect(ui.checkBoxShared, &QCheckBox::toggled, model,
                   &ItemModel::setDriveShared);
  if (isGoogle && !isGooglePhotos) {
    // rclone reports no "last opened" date, but it can list Shared with Me
    // by the day each item was shared (kapitainsky#122).
    auto *sharedDate = new QCheckBox("Shared date", this);
    sharedDate->setObjectName("checkBoxSharedDate");
    sharedDate->setToolTip("Show and sort by the date each item was shared "
                           "with you. Only this tab's listing uses it.");
    sharedDate->setEnabled(false);
    ui.buttonsGrid->addWidget(sharedDate, 1, ui.buttonsGrid->columnCount(),
                              Qt::AlignRight);
    QObject::connect(ui.checkBoxShared, &QCheckBox::toggled, sharedDate,
                     &QWidget::setEnabled);
    QObject::connect(sharedDate, &QCheckBox::toggled, this,
                     [this, model](bool checked) {
                       model->setSharedDate(checked);
                       if (!ui.checkBoxShared->isChecked()) {
                         return;
                       }
                       for (int row = 0; row < model->rowCount(QModelIndex()); ++row) {
                         model->refresh(model->index(row, 0, QModelIndex()));
                       }
                     });
  }
  ui.tree->setModel(model);
  QTimer::singleShot(0, ui.tree, SLOT(setFocus()));

  auto applyFileFilter = [this, model]() {
    QString text = mFileFilter->text();
    if (!mFileFilter->isVisible())
      return;
    QModelIndex root = ui.tree->rootIndex();
    int rows = model->rowCount(root);
    for (int i = 0; i < rows; ++i) {
      QModelIndex idx = model->index(i, 0, root);
      bool match =
          text.isEmpty() ||
          model->data(idx, Qt::DisplayRole)
              .toString()
              .contains(text, Qt::CaseInsensitive);
      ui.tree->setRowHidden(i, root, !match);
    }
  };

  QObject::connect(mFileFilter, &QLineEdit::textChanged, this, applyFileFilter);
  QObject::connect(model, &QAbstractItemModel::layoutChanged, this,
                   applyFileFilter);

  QObject::connect(filterFilesButton, &QToolButton::toggled, this,
                   [this](bool checked) {
                     mFileFilter->setVisible(checked);
                     if (checked) {
                       mFileFilter->setFocus(Qt::OtherFocusReason);
                       mFileFilter->selectAll();
                     } else {
                       mFileFilter->clear();
                       ui.tree->setFocus(Qt::OtherFocusReason);
                     }
                   });
  QObject::connect(editPathButton, &QToolButton::clicked, this,
                   [this]() { showPathEditor(); });
  QObject::connect(ui.path, &QLineEdit::returnPressed, this,
                   [this]() { openPath(ui.path->text()); });
  QObject::connect(model, &ItemModel::loaded, this,
                   [this](const QModelIndex &parent, const QString &error) {
                     if (!mWalking || QModelIndex(mWalkAt) != parent) {
                       return;
                     }
                     if (!error.isEmpty()) {
                       // loadFailed already showed rclone's message.
                       stopWalk(QString());
                       return;
                     }
                     continueWalk();
                   });

  // selection helper - actions can fire while nothing is selected, so never
  // call .front() on an empty list
  auto selectedIndex = [=]() -> QModelIndex {
    auto rows = ui.tree->selectionModel()->selectedRows();
    return rows.isEmpty() ? QModelIndex() : rows.front();
  };

  auto confirmUnambiguousDestructiveAction =
      [=](const QModelIndex &index, const QString &operation) -> bool {
    if (!model->hasDuplicateSiblingName(index)) {
      return true;
    }

    const QString name = model->data(index, Qt::DisplayRole).toString();
    const QString path = model->path(index).path();
    QMessageBox box(this);
    box.setIcon(QMessageBox::Warning);
    box.setWindowTitle(operation);
    box.setText(QString("More than one item named \"%1\" exists in this "
                        "folder.")
                    .arg(name));
    box.setInformativeText(
        QString("rclone path operations address this selection as:\n\n%1:%2\n\n"
                "On remotes that allow duplicate names, such as Google Drive, "
                "that path can match more than the row currently selected.")
            .arg(remote, path));
    QPushButton *continueButton = box.addButton("Continue Anyway",
                                                QMessageBox::AcceptRole);
    box.addButton(QMessageBox::Cancel);
    box.exec();
    return box.clickedButton() == continueButton;
  };

  // rclone failures used to leave a silently empty folder, which reads as
  // "no files here" - surface them instead
  auto errorShowing = std::make_shared<bool>(false);
  QObject::connect(
      model, &ItemModel::loadFailed, this,
      [=](const QString &path, const QString &error) {
        if (*errorShowing) {
          return;
        }
        *errorShowing = true;

        bool tokenExpired = false;
        static const QStringList tokenPatterns = {
            "token expired", "oauth2: cannot fetch token",
            "invalid_grant", "authError", "unauthorized",
            "403 Forbidden", "401 Unauthorized",
            "token has been revoked", "token has been expired"};
        for (const auto &p : tokenPatterns) {
          if (error.contains(p, Qt::CaseInsensitive)) {
            tokenExpired = true;
            break;
          }
        }

        if (tokenExpired) {
          QMessageBox box(this);
          box.setIcon(QMessageBox::Warning);
          box.setWindowTitle("Authentication expired");
          box.setText(
              QString("The token for \"%1\" appears to have expired.")
                  .arg(remote));
          box.setInformativeText(
              "Reconnect opens a terminal to re-authenticate this remote "
              "with rclone.\n\n" +
              error.left(400));
          auto *reconnect =
              box.addButton("Reconnect", QMessageBox::AcceptRole);
          box.addButton(QMessageBox::Cancel);
          box.exec();
          if (box.clickedButton() == reconnect) {
            emit requestReconnect(remote);
          }
        } else {
          QMessageBox::warning(
              this, "Listing failed",
              QString("rclone could not list \"%1:%2\".\n\n%3")
                  .arg(remote, path, error.left(600)));
        }
        *errorShowing = false;
      },
      Qt::QueuedConnection);

  QObject::connect(model, &QAbstractItemModel::layoutChanged, this, [=]() {
    ui.tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    ui.tree->resizeColumnToContents(1);
    ui.tree->resizeColumnToContents(2);
  });

  QObject::connect(
      ui.tree->selectionModel(), &QItemSelectionModel::selectionChanged, this,
      [=]() {
        auto rows = ui.tree->selectionModel()->selectedRows();
        const qsizetype count = rows.size();
        const QString selectTip = "Select a file or folder first.";

        for (auto child : findChildren<QAction *>()) {
          child->setDisabled(count == 0);
        }

        if (count == 0) {
          setActionTooltip(ui.refresh, "Select a loaded folder to refresh.");
          setActionTooltip(ui.mkdir, "Select a folder before creating a child folder.");
          setActionTooltip(ui.rename, selectTip);
          setActionTooltip(ui.move, selectTip);
          setActionTooltip(ui.purge, selectTip);
          setActionTooltip(ui.mount, "Select a folder to mount.");
          setActionTooltip(ui.stream, "Select a file to stream.");
          setActionTooltip(ui.upload, "Select a folder before uploading.");
          setActionTooltip(ui.download, selectTip);
          setActionTooltip(ui.getSize, "Select a folder to calculate its size.");
          setActionTooltip(ui.getTree, "Select a folder to show its tree.");
          setActionTooltip(ui.export_, "Select a folder to export a file list.");
          setActionTooltip(ui.link, selectTip);
          showPathMessage(QString());
          return;
        }

        bool multiSelect = (count > 1);
        QModelIndex index = rows.front();

        bool topLevel = model->isTopLevel(index);
        bool isFolder = model->isFolder(index);
        bool loading = model->isLoading(index);
        bool driveShared = false;

        ui.rename->setDisabled(multiSelect || topLevel);
        ui.move->setDisabled(multiSelect || topLevel);
        ui.mount->setDisabled(multiSelect || !isFolder);
        ui.stream->setDisabled(multiSelect || isFolder);
        ui.link->setDisabled(multiSelect);
        ui.getTree->setDisabled(multiSelect || !isFolder);
        ui.export_->setDisabled(multiSelect || !isFolder);

        QDir path;
        if (loading) {
          ui.refresh->setDisabled(true);
          ui.move->setDisabled(true);
          ui.rename->setDisabled(true);
          ui.purge->setDisabled(true);
          ui.mount->setDisabled(true);
          ui.stream->setDisabled(true);
          ui.upload->setDisabled(true);
          ui.download->setDisabled(true);
          ui.checkBoxShared->setDisabled(true);
          path = model->path(model->parent(index));
          showPathMessage("Loading " + displayPath(path.path()));
        } else {
          ui.refresh->setDisabled(false);
          driveShared = ui.checkBoxShared->checkState();
          ui.mkdir->setDisabled(driveShared);
          if (!multiSelect) {
            ui.rename->setDisabled(topLevel || driveShared);
            ui.move->setDisabled(topLevel || driveShared);
          }
          ui.purge->setDisabled(topLevel || driveShared);
          ui.upload->setDisabled(driveShared);

#if defined(Q_OS_WIN32)
          unsigned int result =
              compareVersion(rcloneVersion.toStdString(), "1.50");
          if (result == 2) {
            ui.mount->setDisabled(true);
          } else if (!multiSelect) {
            ui.mount->setDisabled(!isFolder);
          }
#else
#if defined(Q_OS_OPENBSD) || defined(Q_OS_NETBSD)
          ui.mount->setDisabled(true);
#else
          if (!multiSelect) {
            ui.mount->setDisabled(!isFolder);
          }
#endif
#endif

          if (!multiSelect) {
            ui.stream->setDisabled(isFolder);
          }
          ui.checkBoxShared->setDisabled(!isGoogle);
          path = model->path(index);
          if (multiSelect) {
            showPathMessage(QString("%1 items selected").arg(count));
          } else {
            showBreadcrumbForIndex(index);
          }
        }

        if (!multiSelect) {
          ui.getSize->setDisabled(!isFolder);
          ui.getTree->setDisabled(!isFolder);
          ui.export_->setDisabled(!isFolder);
        }

        const QString singleOnly = "Select one item to use this action.";
        const QString folderOnly = "Select a folder to use this action.";
        const QString fileOnly = "Select a file to use this action.";
        const QString rootLocked =
            "This action is not available at the remote root.";
        const QString sharedLocked =
            "Not available while browsing Google Drive Shared with Me.";
        const QString loadingLocked = "Wait for the current listing to finish.";
        auto tipFor = [&](QAction *action, const QString &enabledTip,
                          const QString &disabledTip) {
          setActionTooltip(action, action->isEnabled() ? enabledTip
                                                       : disabledTip);
        };
        const QString renameDisabled =
            loading ? loadingLocked
                    : (multiSelect ? singleOnly
                                   : (topLevel ? rootLocked : sharedLocked));
        const QString &moveDisabled = renameDisabled;
        const QString folderDisabled =
            loading ? loadingLocked : (multiSelect ? singleOnly : folderOnly);
        const QString streamDisabled =
            loading ? loadingLocked : (multiSelect ? singleOnly : fileOnly);
        const QString mutableDisabled =
            loading ? loadingLocked : (driveShared ? sharedLocked : rootLocked);
        tipFor(ui.refresh, refreshTip, loadingLocked);
        tipFor(ui.mkdir, mkdirTip, driveShared ? sharedLocked : folderOnly);
        tipFor(ui.rename, renameTip, renameDisabled);
        tipFor(ui.move, moveTip, moveDisabled);
        tipFor(ui.purge, purgeTip, mutableDisabled);
        tipFor(ui.mount, mountTip, folderDisabled);
        tipFor(ui.stream, streamTip, streamDisabled);
        tipFor(ui.upload, uploadTip, driveShared ? sharedLocked : folderOnly);
        tipFor(ui.download, downloadTip, loading ? loadingLocked : selectTip);
        tipFor(ui.getSize, sizeTip, folderDisabled);
        tipFor(ui.getTree, treeTip, folderDisabled);
        tipFor(ui.export_, exportTip, folderDisabled);
        tipFor(ui.link, linkTip,
               loading ? loadingLocked : (multiSelect ? singleOnly : linkTip));
        if (remoteDaemon) {
          // These start rclone on this computer, which can't see the remote
          // rclone's remotes or disks.
          for (QAction *action : {ui.mount, ui.stream, ui.getSize, ui.getTree,
                                  ui.export_, ui.link}) {
            action->setEnabled(false);
            setActionTooltip(action, RemoteDaemon::LocalOnlyReason());
          }
        }
      });

  QObject::connect(ui.refresh, &QAction::triggered, this, [=]() {
    auto settings = GetSettings();


    QModelIndex index = selectedIndex();
    if (!index.isValid()) {
      return;
    }
    model->refresh(index);
  });

  QObject::connect(ui.mkdir, &QAction::triggered, this, [=]() {
    auto settings = GetSettings();


    QModelIndex index = selectedIndex();
    if (!index.isValid()) {
      return;
    }

    if (!model->isFolder(index)) {
      index = index.parent();
    }
    QDir path = model->path(index);
    QString pathMsg =
        isLocal ? QDir::toNativeSeparators(path.path()) : path.path();
    QString name = QInputDialog::getText(
        this, "New Folder", QString("Folder name for:\n%1").arg(pathMsg));
    if (!name.isEmpty()) {
      QString folder = isLocal ? path.filePath(name)
                               : JoinRemotePath(path.path(), name);
      QString folderMsg = isLocal ? QDir::toNativeSeparators(folder) : folder;

      if (remoteDaemon) {
        const QPersistentModelIndex refreshIndex(index);
        RunOnRemoteDaemon(this, "New Folder",
                          RemoteDaemon::Mkdir(remote, folder), [=]() {
                            if (refreshIndex.isValid()) {
                              model->refresh(refreshIndex);
                            }
                          });
        return;
      }

      QProcess process;
      UseRclonePassword(&process);
      process.setProgram(GetRclone());
      process.setArguments(QStringList() << "mkdir" << GetRcloneConf()
                                         << getDriveSharedArgs()
                                         << GetDefaultRcloneOptionsList()
                                         << remote + ":" + folder);
      process.setProcessChannelMode(QProcess::MergedChannels);

      ProgressDialog progress("New Folder", "Creating...", folderMsg, &process,
                              this);
      // A cancelled or failed mkdir may still have made the folder, so the
      // listing is read again whatever happened.
      progress.exec();
      model->refresh(index);
    }
  });

  QObject::connect(ui.rename, &QAction::triggered, this, [=]() {
    auto settings = GetSettings();


    QModelIndex index = selectedIndex();
    if (!index.isValid()) {
      return;
    }
    if (!confirmUnambiguousDestructiveAction(index, "Rename")) {
      return;
    }

    QString path = model->path(index).path();
    QString pathMsg = isLocal ? QDir::toNativeSeparators(path) : path;

    QString name = model->data(index, Qt::DisplayRole).toString();
    name = QInputDialog::getText(this, "Rename",
                                 QString("Rename:\n%1\n\nto").arg(pathMsg),
                                 QLineEdit::Normal, name);
    if (!name.isEmpty()) {
      const QString targetPath =
          isLocal ? model->path(index.parent()).filePath(name)
                  : JoinRemotePath(model->path(index.parent()).path(), name);

      if (remoteDaemon) {
        const QPersistentModelIndex renamed(index);
        MoveOnRemoteDaemon(
            this, "Rename", remote, path, targetPath, model->isFolder(index),
            [=]() {
              if (renamed.isValid()) {
                model->rename(renamed, name);
              }
            });
        return;
      }

      QProcess process;
      UseRclonePassword(&process);
      process.setProgram(GetRclone());
      process.setArguments(
          QStringList() << "moveto" << GetRcloneConf() << getDriveSharedArgs()
                        << GetDefaultRcloneOptionsList() << remote + ":" + path
                        << remote + ":" + targetPath);
      process.setProcessChannelMode(QProcess::MergedChannels);

      ProgressDialog progress("Rename", "Renaming...", pathMsg, &process, this);
      if (progress.exec() == QDialog::Accepted) {
        model->rename(index, name);
      } else if (index.parent().isValid()) {
        // Cancelled or failed partway: show what's really there.
        model->refresh(index.parent());
      }
    }
  });

  QObject::connect(ui.move, &QAction::triggered, this, [=]() {
    auto settings = GetSettings();


    QModelIndex index = selectedIndex();
    if (!index.isValid()) {
      return;
    }
    if (!confirmUnambiguousDestructiveAction(index, "Move")) {
      return;
    }

    QString path = model->path(index).path();
    QString pathMsg = isLocal ? QDir::toNativeSeparators(path) : path;

    QString name = path;
    name = QInputDialog::getText(
        this, "Move", QString("Move:\n%1\n\nto remote path").arg(pathMsg),
        QLineEdit::Normal, name);
    if (!name.isEmpty()) {
      if (remoteDaemon) {
        const QPersistentModelIndex moved(index);
        MoveOnRemoteDaemon(
            this, "Move", remote, path, name, model->isFolder(index),
            [=]() {
              if (moved.isValid()) {
                model->refresh(moved);
              }
            });
        return;
      }

      QProcess process;
      UseRclonePassword(&process);
      process.setProgram(GetRclone());
      process.setArguments(
          QStringList() << "moveto" << GetRcloneConf() << getDriveSharedArgs()
                        << GetDefaultRcloneOptionsList() << remote + ":" + path
                        << remote + ":" + name);
      process.setProcessChannelMode(QProcess::MergedChannels);

      ProgressDialog progress("Move", "Moving...", pathMsg, &process, this);
      // A cancelled move can leave some files moved, so refresh either way.
      progress.exec();
      model->refresh(index);
    }
  });

  QObject::connect(ui.purge, &QAction::triggered, this, [=]() {
    auto settings = GetSettings();

    auto rows = ui.tree->selectionModel()->selectedRows();
    if (rows.isEmpty()) {
      return;
    }

    // A Drive file that shares its name with another in the folder goes by
    // the ID rclone listed for it, since its path names both. Shared with
    // me isn't a folder anything can be moved into, so it keeps the path.
    auto deletesById = [=](const QModelIndex &idx) {
      return isGoogle && !ui.checkBoxShared->isChecked() &&
             !model->isFolder(idx) && model->hasDuplicateSiblingName(idx) &&
             !model->objectId(idx).isEmpty();
    };

    for (const auto &idx : rows) {
      if (!deletesById(idx) &&
          !confirmUnambiguousDestructiveAction(idx, "Delete")) {
        return;
      }
    }

    QString confirmMsg;
    if (rows.size() == 1) {
      QString path = model->path(rows.front()).path();
      QString pathMsg = isLocal ? QDir::toNativeSeparators(path) : path;
      confirmMsg = QString("Delete %1?").arg(pathMsg);
      if (deletesById(rows.front())) {
        confirmMsg += " Only the selected copy goes. The other file with "
                      "this name stays.";
      }
    } else {
      confirmMsg = QString("Delete %1 items?").arg(rows.size());
    }

    int button = QMessageBox::question(
        this, "Delete",
        confirmMsg +
            "\n\nThis starts rclone delete jobs. Recovery "
            "depends on the remote backend's trash or versioning support.",
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (button == QMessageBox::Yes) {
      QList<QPersistentModelIndex> persistentRows;
      for (const auto &idx : rows) {
        persistentRows.append(QPersistentModelIndex(idx));
      }

      RcDeleteBatch::Plan plan;
      plan.backendFlags << getDriveSharedArgs();
      if (!mFeatures.trashFlag.isEmpty()) {
        plan.backendFlags << mFeatures.trashFlag;
      } else if (isGoogle) {
        plan.backendFlags << "--drive-use-trash";
      }
      plan.extraOptions = GetDefaultRcloneOptionsList();

      bool anyById = false;
      for (const auto &pidx : persistentRows) {
        if (!pidx.isValid()) {
          continue;
        }
        auto idx = QModelIndex(pidx);
        QString path = model->path(idx).path();
        QString pathMsg = isLocal ? QDir::toNativeSeparators(path) : path;

        RcDeleteBatch::Item item;
        if (deletesById(idx)) {
          item.objectId = model->objectId(idx);
          anyById = true;
        }
        item.folder = model->isFolder(idx);
        item.label = pathMsg;
        item.message = QString("Delete %1").arg(pathMsg);
        item.target = remote + ":" + path;
        item.args << (item.folder ? "purge" : "delete");
        item.args << plan.backendFlags;
        item.args << plan.extraOptions;
        item.args << "--verbose";
        item.args << "--use-json-log";
        item.args << "--stats" << "1s";
        item.args << item.target;
        plan.items.append(item);
      }

      // A delete by ID is two calls, which only the batch can run.
      if (plan.items.size() > 1 || anyById) {
        emit deleteItems(plan);
      } else {
        for (const RcDeleteBatch::Item &item : plan.items) {
          emit addTransfer(item.message, item.target, QString(), item.args);
        }
      }

      for (qsizetype i = persistentRows.size() - 1; i >= 0; i--) {
        if (persistentRows[i].isValid()) {
          auto idx = QModelIndex(persistentRows[i]);
          model->removeRow(idx.row(), idx.parent());
        }
      }
    }
  });

  QObject::connect(ui.mount, &QAction::triggered, this, [=]() {
    auto settings = GetSettings();

    QModelIndex index = selectedIndex();
    if (!index.isValid()) {
      return;
    }

    QString path = model->path(index).path();
    const QString target = remote + ":" + path;
    // What this path was mounted with last time, or the global defaults when
    // it was never mounted.
    const MountProfile saved = LoadMountProfile(*settings, target);

    QDialog dlg(this);
    dlg.setWindowTitle(QString("Mount %1").arg(remote));
    UiPolish::SetWindowDefaults(&dlg, QSize(540, 360));
    auto *layout = new QFormLayout(&dlg);
    layout->setSpacing(10);
    layout->setContentsMargins(12, 12, 12, 12);

    auto *mountPoint = new QLineEdit(&dlg);
#if defined(Q_OS_WIN32)
    mountPoint->setText(saved.mountPoint.isEmpty() ? QString("Z:")
                                                   : saved.mountPoint);
    mountPoint->setPlaceholderText("Drive letter (Z:) or folder path");
#else
    mountPoint->setText(saved.mountPoint);
    mountPoint->setPlaceholderText("/mnt/remote");
#endif
    mountPoint->setAccessibleName("Mount point");
    UiPolish::SetPathField(mountPoint, "Mount point");
    layout->addRow("Mount point:", mountPoint);

#if defined(Q_OS_WIN32)
    // Windows-only rclone mount flags: a drive letter nothing holds yet, a
    // network drive (--network-mode) and the drive's label (--volname).
    auto *driveLetter = new QComboBox(&dlg);
    driveLetter->addItem("Pick a free drive letter");
    driveLetter->addItems(
        FreeDriveLetters(static_cast<quint32>(GetLogicalDrives())));
    driveLetter->setAccessibleName("Free drive letter");
    driveLetter->setToolTip(
        "Drive letters no disk or share is using right now.");
    QObject::connect(driveLetter, &QComboBox::activated, &dlg,
                     [mountPoint, driveLetter](int picked) {
                       if (picked > 0) {
                         mountPoint->setText(driveLetter->itemText(picked));
                       }
                     });
    layout->addRow("Drive letter:", driveLetter);
    auto *networkMode = new QCheckBox("Mount as a network drive", &dlg);
    networkMode->setChecked(saved.networkMode);
    networkMode->setAccessibleName("Mount as a network drive");
    networkMode->setToolTip(
        "rclone --network-mode. Some programs only treat a drive as a share "
        "when it's a network drive. It needs a drive letter.");
    layout->addRow("", networkMode);
    auto *volumeLabel = new QLineEdit(&dlg);
    volumeLabel->setText(saved.volumeLabel);
    volumeLabel->setPlaceholderText("rclone's default");
    volumeLabel->setAccessibleName("Volume label");
    volumeLabel->setToolTip(
        "rclone --volname: the name Explorer shows for the drive.");
    layout->addRow("Volume label:", volumeLabel);
#endif

#if !defined(Q_OS_WIN32)
    auto *browseBtn = new QPushButton("Browse...", &dlg);
    QObject::connect(browseBtn, &QPushButton::clicked, &dlg, [&]() {
      QString dir = QFileDialog::getExistingDirectory(
          &dlg, "Select mount point", mountPoint->text());
      if (!dir.isEmpty())
        mountPoint->setText(dir);
    });
    layout->addRow("", browseBtn);
#endif

    auto *preset = new QComboBox(&dlg);
    for (const MountPreset &mountPreset : MountPresets()) {
      preset->addItem(mountPreset.label, mountPreset.id);
    }
    const int presetIndex = preset->findData(saved.presetId);
    if (presetIndex >= 0) {
      preset->setCurrentIndex(presetIndex);
    }
    preset->setAccessibleName("Mount preset");
    preset->setToolTip("Choose a tested group of VFS and directory-cache flags.");
    layout->addRow("Preset:", preset);

    auto *presetFlags = new QLabel(&dlg);
    presetFlags->setWordWrap(true);
    presetFlags->setAccessibleName("Mount preset flags");
    auto updatePresetFlags = [=]() {
      const QString flags = MountPresetFlags(preset->currentData().toString());
      presetFlags->setText(
          QString("Exact flags: %1")
              .arg(flags.isEmpty() ? QStringLiteral("(none)") : flags));
      presetFlags->setToolTip(presetFlags->text());
    };
    QObject::connect(preset, &QComboBox::currentTextChanged, &dlg,
                     [updatePresetFlags](const QString &) {
                       updatePresetFlags();
                     });
    updatePresetFlags();
    layout->addRow("Preset flags:", presetFlags);

    auto *expertOptions = new QLineEdit(&dlg);
    expertOptions->setText(saved.expertOptions);
    expertOptions->setPlaceholderText(
        "Additional flags, for example --dir-cache-time 1h");
    expertOptions->setAccessibleName("Expert mount options");
    expertOptions->setToolTip(
        "Additional rclone mount flags appended after the selected preset.");
    UiPolish::SetPathField(expertOptions, "Expert mount options");
    layout->addRow("Expert options:", expertOptions);

    auto *readOnly = new QCheckBox("Read-only mount", &dlg);
    readOnly->setChecked(saved.readOnly);
    readOnly->setAccessibleName("Read-only mount");
    layout->addRow("", readOnly);

    auto *buttons =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel,
                             &dlg);
    UiPolish::SetDialogButtonBox(buttons);
    if (auto ok = buttons->button(QDialogButtonBox::Ok)) {
      UiPolish::SetPrimaryButton(ok);
    }
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, [&]() {
      const QString presetId = preset->currentData().toString();
      const MountOptionValidation validation = ValidateMountOptions(
          presetId, expertOptions->text(), readOnly->isChecked(),
          ui.checkBoxShared->isChecked());
      if (!validation.valid) {
        QMessageBox::warning(&dlg, "Invalid mount options", validation.error);
        expertOptions->setFocus();
        return;
      }
#if defined(Q_OS_WIN32)
      const MountOptionValidation network = ValidateNetworkDrive(
          mountPoint->text(), networkMode->isChecked(), expertOptions->text());
      if (!network.valid) {
        QMessageBox::warning(&dlg, "Invalid mount options", network.error);
        mountPoint->setFocus();
        return;
      }
#endif
      dlg.accept();
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg,
                     &QDialog::reject);
    layout->addRow(buttons);

    if (dlg.exec() != QDialog::Accepted || mountPoint->text().isEmpty())
      return;

    QString folder = mountPoint->text();
    const QString presetId = preset->currentData().toString();
    // The path keeps its own copy. The global values stay the starting
    // point for a path that was never mounted.
    MountProfile chosen;
    chosen.mountPoint = folder;
    chosen.presetId = presetId;
    chosen.expertOptions = expertOptions->text().trimmed();
    chosen.readOnly = readOnly->isChecked();
    chosen.driveShared = ui.checkBoxShared->isChecked();
#if defined(Q_OS_WIN32)
    chosen.networkMode = networkMode->isChecked();
    chosen.volumeLabel = volumeLabel->text().trimmed();
#endif
    SaveMountProfile(*settings, target, chosen);
    settings->setValue("Settings/lastMountPoint", folder);
    settings->setValue("Settings/mountReadOnly", readOnly->isChecked());
    settings->setValue("Settings/driveShared", ui.checkBoxShared->isChecked());
    settings->setValue("Settings/mountPreset", presetId);
    settings->setValue("Settings/mount", expertOptions->text().trimmed());

    emit addMount(target, folder);
  });

  QObject::connect(ui.stream, &QAction::triggered, this, [=]() {
    auto settings = GetSettings();


    QModelIndex index = selectedIndex();
    if (!index.isValid()) {
      return;
    }
    QString path = model->path(index).path();

    bool streamConfirmed =
        settings->value("Settings/streamConfirmed", false).toBool();
    QString stream = settings->value("Settings/stream", "mpv -").toString();
    if (!streamConfirmed) {
      QString result = QInputDialog::getText(
          this, "Stream",
          "Player command. Rclone will stream the file to the command's stdin:",
          QLineEdit::Normal, stream);
      if (result.isEmpty()) {
        return;
      }

      stream = result;

      settings->setValue("Settings/stream", stream);
      settings->setValue("Settings/streamConfirmed", true);
    }

    emit addStream(remote + ":" + path, stream);
  });

  QObject::connect(ui.checkBoxShared, &QCheckBox::toggled, ui.shared,
                   &QAction::toggled);

  QObject::connect(ui.shared, &QAction::toggled, this, [=](const bool checked) {
    ui.checkBoxShared->setChecked(checked);

    QModelIndex index = selectedIndex();
    if (!index.isValid()) {
      return;
    }
    QModelIndex top = index;
    while (!model->isTopLevel(top)) {
      top = top.parent();
    }
    ui.tree->selectionModel()->clear();
    ui.tree->selectionModel()->select(top, QItemSelectionModel::Select |
                                               QItemSelectionModel::Rows);
    model->refresh(top);
  });

  QObject::connect(ui.link, &QAction::triggered, this, [=]() {
    auto settings = GetSettings();


    QModelIndex index = selectedIndex();
    if (!index.isValid()) {
      return;
    }

    QString path = model->path(index).path();
    QString pathMsg = isLocal ? QDir::toNativeSeparators(path) : path;

    QProcess process;
    UseRclonePassword(&process);
    process.setProgram(GetRclone());
    process.setArguments(
        QStringList() << "link" << GetRcloneConf() << getDriveSharedArgs()
                      << GetDefaultRcloneOptionsList() << remote + ":" + path);
    process.setProcessChannelMode(QProcess::MergedChannels);
    ProgressDialog progress("Fetch Public Link", "Fetching link for...",
                            pathMsg, &process, this, false, true);
    progress.expand();
    progress.allowToClose();
    progress.exec();
  });

  QObject::connect(ui.upload, &QAction::triggered, this, [=]() {
    auto settings = GetSettings();


    QModelIndex index = selectedIndex();
    if (!index.isValid()) {
      return;
    }

    if (!model->isFolder(index)) {
      index = index.parent();
    }
    QDir path = model->path(index);

    {auto s = GetSettings(); s->setValue("Settings/driveShared", ui.checkBoxShared->isChecked());}
    TransferDialog t(false, false, remote, path, true, this);
    if (t.exec() == QDialog::Accepted) {
      QString src = t.getSource();
      QString dst = t.getDest();
      JobOptions *opts = t.getJobOptions();
      // Files picked together in the file chooser go up as one transfer.
      QStringList args = t.selectionArguments() + opts->getOptions();
      const QString backupDirTemplate = opts->backupDir;
      const int backupRetainCount =
          opts->dryRun ? 0 : opts->backupRetainCount;
      const bool verifyAfterTransfer =
          opts->verifyAfterTransfer && !opts->dryRun;
      const bool vssSnapshot = opts->snapshotApplies() && !opts->dryRun;
      QString msg = QString("%1 from %2").arg(t.getMode()).arg(src);
      if (t.wasEnqueued()) {
        emit enqueueTransfer(msg, src, dst, args, backupDirTemplate,
                             backupRetainCount, opts->heartbeatUrl,
                             opts->preCommand, opts->postCommand,
                             opts->webhookUrl, opts->description,
                             verifyAfterTransfer, opts->hooksTrusted,
                             vssSnapshot);
      } else {
        emit addTransfer(msg, src, dst, args, backupDirTemplate,
                         backupRetainCount, verifyAfterTransfer,
                         vssSnapshot);
      }
    }
  });

  QObject::connect(ui.download, &QAction::triggered, this, [=]() {
    auto settings = GetSettings();

    auto rows = ui.tree->selectionModel()->selectedRows();
    if (rows.isEmpty()) {
      return;
    }

    {auto s = GetSettings(); s->setValue("Settings/driveShared", ui.checkBoxShared->isChecked());}

    if (rows.size() > 1) {
      QModelIndex parentIdx = rows.front().parent();
      QDir parentPath = model->path(parentIdx);
      QVector<SelectionArguments::SelectionEntry> entries;
      entries.reserve(rows.size());
      for (const auto &idx : rows) {
        QString name = model->data(idx, Qt::DisplayRole).toString();
        if (!name.isEmpty()) {
          entries.append({name, model->isFolder(idx)});
        }
      }
      const SelectionArguments::FilterRules selectionFilter =
          SelectionArguments::BuildSelectionFilter(entries);
      if (!selectionFilter.valid) {
        QMessageBox::warning(this, "Download", selectionFilter.error);
        return;
      }
      TransferDialog t(true, false, remote, parentPath, true, this);
      if (t.exec() == QDialog::Accepted) {
        JobOptions *opts = t.getJobOptions();
        QStringList args = opts->getOptions();
        const QString backupDirTemplate = opts->backupDir;
        const int backupRetainCount =
            opts->dryRun ? 0 : opts->backupRetainCount;
        const bool verifyAfterTransfer =
            opts->verifyAfterTransfer && !opts->dryRun;
        for (qsizetype i = selectionFilter.arguments.size() - 1; i >= 0; --i) {
          args.prepend(selectionFilter.arguments.at(i));
        }
        QString src = t.getSource();
        QString dst = t.getDest();
        QString msg = QString("%1 %2 (%3 items)").arg(t.getMode(), src).arg(rows.size());
        if (t.wasEnqueued()) {
          emit enqueueTransfer(msg, src, dst, args, backupDirTemplate,
                               backupRetainCount, opts->heartbeatUrl,
                               opts->preCommand, opts->postCommand,
                               opts->webhookUrl, opts->description,
                               verifyAfterTransfer, opts->hooksTrusted);
        } else {
          emit addTransfer(msg, src, dst, args, backupDirTemplate,
                           backupRetainCount, verifyAfterTransfer);
        }
      }
    } else {
      QModelIndex index = rows.front();
      QDir path = model->path(index);
      TransferDialog t(true, false, remote, path, model->isFolder(index), this);
      if (t.exec() == QDialog::Accepted) {
        QString src = t.getSource();
        QString dst = t.getDest();
        JobOptions *opts = t.getJobOptions();
        QStringList args = opts->getOptions();
        const QString backupDirTemplate = opts->backupDir;
        const int backupRetainCount =
            opts->dryRun ? 0 : opts->backupRetainCount;
        const bool verifyAfterTransfer =
            opts->verifyAfterTransfer && !opts->dryRun;
        QString msg = QString("%1 %2").arg(t.getMode()).arg(src);
        if (t.wasEnqueued()) {
          emit enqueueTransfer(msg, src, dst, args, backupDirTemplate,
                               backupRetainCount, opts->heartbeatUrl,
                               opts->preCommand, opts->postCommand,
                               opts->webhookUrl, opts->description,
                               verifyAfterTransfer, opts->hooksTrusted);
        } else {
          emit addTransfer(msg, src, dst, args, backupDirTemplate,
                           backupRetainCount, verifyAfterTransfer);
        }
      }
    }
  });

  QObject::connect(ui.getTree, &QAction::triggered, this, [=]() {
    auto settings = GetSettings();

    QModelIndex index = selectedIndex();
    if (!index.isValid()) {
      return;
    }

    QString path = model->path(index).path();
    QString pathMsg = isLocal ? QDir::toNativeSeparators(path) : path;

    QProcess process;
    UseRclonePassword(&process);
    process.setProgram(GetRclone());
    process.setArguments(
        QStringList() << "tree"
                      << "-d" << GetRcloneConf() << getDriveSharedArgs()
                      << GetDefaultRcloneOptionsList() << remote + ":" + path);
    process.setProcessChannelMode(QProcess::MergedChannels);
    ProgressDialog progress("Show directories tree", "Processing...", pathMsg,
                            &process, this, false);
    progress.expand();
    progress.allowToClose();
    progress.resize(1000, 600);
    progress.exec();
  });

  QObject::connect(ui.getSize, &QAction::triggered, this, [=]() {
    auto settings = GetSettings();

    QModelIndex index = selectedIndex();
    if (!index.isValid()) {
      return;
    }

    QString path = model->path(index).path();
    QString pathMsg = isLocal ? QDir::toNativeSeparators(path) : path;

    QProcess process;
    UseRclonePassword(&process);
    process.setProgram(GetRclone());
    process.setArguments(
        QStringList() << "size" << GetRcloneConf() << getDriveSharedArgs()
                      << GetDefaultRcloneOptionsList() << remote + ":" + path);
    process.setProcessChannelMode(QProcess::MergedChannels);
    ProgressDialog progress("Get Size", "Calculating...", pathMsg, &process,
                            this, false);
    progress.expand();
    progress.allowToClose();
    progress.exec();
  });

  QObject::connect(ui.export_, &QAction::triggered, this, [=]() {
    auto settings = GetSettings();


    QModelIndex index = selectedIndex();
    if (!index.isValid()) {
      return;
    }
    QDir path = model->path(index);
    ExportDialog e(remote, path, this);
    if (e.exec() == QDialog::Accepted) {
      QString dst = e.getDestination();
      bool txt = e.onlyFilenames();

      QSaveFile file(dst);
      if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QMessageBox::warning(
            this, "Error",
            QString("Cannot open file '%1' for writing!").arg(dst));
        return;
      }

      QProcess process;
      UseRclonePassword(&process);
      process.setProgram(GetRclone());
      process.setArguments(QStringList()
                           << GetRcloneConf() << getDriveSharedArgs()
                           << GetDefaultRcloneOptionsList() << e.getOptions());
      process.setProcessChannelMode(QProcess::MergedChannels);

      ProgressDialog progress("Export", "Exporting...", dst, &process, this);
      QByteArray exportOutput;

      QObject::connect(&progress, &ProgressDialog::outputAvailable, &progress,
                       [&exportOutput](const QString &output) {
                         exportOutput.append(output.toUtf8());
                       });

      if (progress.exec() != QDialog::Accepted ||
          process.exitStatus() != QProcess::NormalExit ||
          process.exitCode() != 0) {
        return;
      }

      QString error;
      const auto format = txt ? ExportListFormat::Text : ExportListFormat::Csv;
      if (!WriteExportListFromLsjson(&file, exportOutput, format, &error)) {
        QMessageBox::warning(this, "Error", error);
        return;
      }
      if (!file.commit()) {
        QMessageBox::warning(
            this, "Error",
            QString("Cannot save file '%1': %2").arg(dst, file.errorString()));
      }
    }
  });

  // One dropped item, or several from one folder (`selection`), which go up
  // as one filtered copy of that folder.
  const auto uploadDropped = [=](const QString &dest, const QString &source,
                                 const QStringList &selection) {
        activateWindow();
        {auto s = GetSettings(); s->setValue("Settings/driveShared", ui.checkBoxShared->isChecked());}
        TransferDialog t(false, true, remote, dest, true, this);
        if (selection.isEmpty()) {
          t.setSource(source);
        } else if (!t.setSourceSelection(selection)) {
          return;
        }

        if (t.exec() == QDialog::Accepted) {
          QString src = t.getSource();
          QString dst = t.getDest();

          JobOptions *opts = t.getJobOptions();
          QStringList args = t.selectionArguments() + opts->getOptions();
          const QString backupDirTemplate = opts->backupDir;
          const int backupRetainCount =
              opts->dryRun ? 0 : opts->backupRetainCount;
          const bool verifyAfterTransfer =
              opts->verifyAfterTransfer && !opts->dryRun;
          const bool vssSnapshot =
              opts->snapshotApplies() && !opts->dryRun;
          const QString msg =
              selection.isEmpty()
                  ? QString("%1 from %2").arg(t.getMode()).arg(src)
                  : QString("%1 from %2 (%3 items)")
                        .arg(t.getMode(), src)
                        .arg(selection.size());
          if (t.wasEnqueued()) {
            emit enqueueTransfer(msg, src, dst, args, backupDirTemplate,
                                 backupRetainCount, opts->heartbeatUrl,
                                 opts->preCommand, opts->postCommand,
                                 opts->webhookUrl, opts->description,
                                 verifyAfterTransfer, opts->hooksTrusted,
                                 vssSnapshot);
          } else {
            emit addTransfer(msg, src, dst, args, backupDirTemplate,
                             backupRetainCount, verifyAfterTransfer,
                             vssSnapshot);
          }
        }
  };
  QObject::connect(
      model, &ItemModel::drop, this,
      [=](const QDir &path, const QModelIndex &parent) {
        const QDir destPath = model->path(parent);
        uploadDropped(QFileInfo(path.path()).isDir()
                          ? destPath.filePath(path.dirName())
                          : destPath.path(),
                      path.path(), {});
      });
  QObject::connect(model, &ItemModel::dropMany, this,
                   [=](const QStringList &paths, const QModelIndex &parent) {
                     uploadDropped(model->path(parent).path(), QString(),
                                   paths);
                   });
  QObject::connect(model, &ItemModel::moveRequested, this,
                   &RemoteWidget::moveWithin);

  ui.tree->setContextMenuPolicy(Qt::CustomContextMenu);
  QObject::connect(
      ui.tree, &QWidget::customContextMenuRequested, this,
      [=](const QPoint &pos) {
        QModelIndex index = ui.tree->indexAt(pos);
        if (!index.isValid()) {
          return;
        }
        ui.tree->selectionModel()->select(
            index, QItemSelectionModel::ClearAndSelect |
                       QItemSelectionModel::Rows);

        QMenu menu;
        menu.addAction(ui.refresh);
        menu.addAction(ui.getSize);
        menu.addAction(ui.getTree);
        menu.addAction(ui.export_);
        menu.addSeparator();
        menu.addAction(ui.mkdir);
        menu.addAction(ui.rename);
        menu.addAction(ui.move);
        menu.addAction(ui.purge);
        menu.addSeparator();
        menu.addAction(ui.mount);
        menu.addAction(ui.stream);
        menu.addAction(ui.upload);
        menu.addAction(ui.download);
        menu.addAction(ui.link);

        QAction *editAction = nullptr;
        QAction *archiveAction = nullptr;
        QAction *compareAction = nullptr;
        QAction *speedAction = nullptr;
        QAction *copyUrlAction = nullptr;
        QAction *dedupeAction = nullptr;
        QAction *bookmarkAction = menu.addAction("Bookmark this path");
        bookmarkAction->setToolTip(
            "Save this path as a bookmark for quick access.");
        QAction *copyToRemote = nullptr;
        copyToRemote = menu.addAction("Copy to Remote...");
        copyToRemote->setToolTip(
            "Copy this item directly to another remote without downloading locally.");
        if (model->isFolder(index)) {
          menu.addSeparator();
          compareAction = menu.addAction("Compare Folders...");
          compareAction->setToolTip(
              "Run rclone check --combined against another folder.");
          dedupeAction = menu.addAction("Dedupe...");
          dedupeAction->setToolTip(
              "Find and remove duplicate files in this folder.");
          archiveAction = menu.addAction("Archive...");
          archiveAction->setToolTip(
              "Move files older than a threshold to a dated archive folder.");
          speedAction = menu.addAction("Speed Test...");
          speedAction->setToolTip(
              "Run upload/download speed probes against this remote.");
          copyUrlAction = menu.addAction("Download URL here...");
          copyUrlAction->setToolTip(
              "Download a file from a URL directly to this remote folder.");
        }

        QAction *serveAction = nullptr;
        if (model->isFolder(index)) {
          serveAction = menu.addAction("Serve...");
          serveAction->setToolTip(
              "Serve this folder over HTTP, WebDAV, FTP, or other protocols.");
        }

        QAction *propsAction = nullptr;
        QAction *previewAction = nullptr;
        QAction *versionsAction = nullptr;
        if (!model->isFolder(index)) {
          menu.addSeparator();
          editAction = menu.addAction("Open/Edit...");
          editAction->setToolTip(
              "Download, open with the default app, and re-upload on save.");
          previewAction = menu.addAction("Preview...");
          previewAction->setToolTip(
              "Download and preview this file inline (images, text, audio, video up to 50 MB).");
          propsAction = menu.addAction("Properties...");
          propsAction->setToolTip(
              "Show file size, modification time, and available hashes.");
          versionsAction = menu.addAction("Versions...");
          versionsAction->setToolTip(
              "Browse prior versions of this file (requires backend versioning support).");
        }

        if (remoteDaemon) {
          // rclone 1.76.0 and later send a small file over the API.
          const bool daemonPreviews = RemoteDaemon::SupportsGetFile(
              GetSettings()->value("Settings/remoteDaemonVersion").toString());
          if (previewAction && daemonPreviews) {
            previewAction->setToolTip(
                "Preview this file inline (images and text up to 2 MB).");
          }
          for (QAction *action :
               {editAction, previewAction, propsAction, versionsAction,
                compareAction, dedupeAction, archiveAction, speedAction,
                copyUrlAction, serveAction}) {
            if (action && !(action == previewAction && daemonPreviews)) {
              action->setEnabled(false);
              action->setToolTip(RemoteDaemon::LocalOnlyReason());
            }
          }
          menu.setToolTipsVisible(true);
        }

        QAction *chosen = menu.exec(ui.tree->viewport()->mapToGlobal(pos));
        if (!chosen || (chosen != editAction && chosen != compareAction &&
                        chosen != archiveAction && chosen != speedAction &&
                        chosen != copyUrlAction && chosen != dedupeAction &&
                        chosen != copyToRemote && chosen != serveAction &&
                        chosen != propsAction && chosen != bookmarkAction &&
                        chosen != previewAction && chosen != versionsAction)) {
          return;
        }

        QString path = model->path(index).path();
        QString target = remote + ":" + path;

        if (chosen == bookmarkAction) {
          auto settings = GetSettings();
          QStringList bookmarks =
              settings->value("Settings/bookmarks").toStringList();
          if (!bookmarks.contains(target)) {
            bookmarks.append(target);
            settings->setValue("Settings/bookmarks", bookmarks);
          }
        } else if (chosen == editAction) {
          auto *session = new RemoteEditSession(
              target, QFileInfo(path).fileName(), getDriveSharedArgs(), this,
              this);
          if (!session->downloadAndOpen()) {
            session->deleteLater();
          }
        } else if (chosen == compareAction) {
          auto compareSettings = GetSettings();
          QString lastCompare =
              compareSettings->value("Settings/lastCompareTarget").toString();
          FolderCompareDialog dialog(
              target, lastCompare, getDriveSharedArgs(),
              [this](const QString &message, const QString &source,
                     const QString &dest, const QStringList &args) {
                emit addTransfer(message, source, dest, args);
              },
              this);
          dialog.exec();
          if (!dialog.destinationPath().isEmpty()) {
            compareSettings->setValue("Settings/lastCompareTarget",
                                      dialog.destinationPath());
          }
        } else if (chosen == archiveAction) {
          bool ok = false;
          QString age = QInputDialog::getText(
              this, "Archive", "Move files older than:", QLineEdit::Normal,
              "30d", &ok);
          if (!ok || age.trimmed().isEmpty()) {
            return;
          }
          QProcess process;
          UseRclonePassword(&process);
          process.setProgram(GetRclone());
          process.setArguments(QStringList()
                               << "archive" << GetRcloneConf()
                               << "--min-age" << age.trimmed()
                               << GetDefaultRcloneOptionsList() << target);
          process.setProcessChannelMode(QProcess::MergedChannels);
          ProgressDialog progress("Archive", "Archiving...", target, &process,
                                  this, false);
          progress.expand();
          progress.allowToClose();
          progress.exec();
        } else if (chosen == speedAction) {
          QProcess process;
          UseRclonePassword(&process);
          process.setProgram(GetRclone());
          process.setArguments(QStringList()
                               << "test" << "speed" << GetRcloneConf()
                               << GetDefaultRcloneOptionsList() << target);
          process.setProcessChannelMode(QProcess::MergedChannels);
          ProgressDialog progress("Speed Test", "Testing...", target, &process,
                                  this, false);
          progress.expand();
          progress.allowToClose();
          progress.exec();
        } else if (chosen == copyUrlAction) {
          bool ok = false;
          QString url = QInputDialog::getText(
              this, "Download URL",
              "HTTP/HTTPS URL to download to this remote folder:",
              QLineEdit::Normal, QString(), &ok);
          if (!ok || url.trimmed().isEmpty()) {
            return;
          }
          QString urlError;
          if (!ParseHttpUrl(url, nullptr, &urlError)) {
            QMessageBox::warning(this, "Invalid URL", urlError);
            return;
          }
          QProcess process;
          UseRclonePassword(&process);
          process.setProgram(GetRclone());
          process.setArguments(QStringList()
                               << "copyurl" << GetRcloneConf()
                               << url.trimmed() << target
                               << GetDefaultRcloneOptionsList());
          process.setProcessChannelMode(QProcess::MergedChannels);
          ProgressDialog progress("Download URL", "Downloading...",
                                  url.trimmed() + " -> " + target, &process,
                                  this, false);
          progress.expand();
          progress.allowToClose();
          progress.exec();
          if (process.exitCode() == 0) {
            refreshCurrentDir();
          }
        } else if (chosen == dedupeAction) {
          QStringList modes;
          modes << "interactive" << "skip" << "first" << "newest" << "oldest"
                << "largest" << "smallest" << "rename";
          bool ok = false;
          QString mode = QInputDialog::getItem(
              this, "Dedupe",
              "Dedupe mode (how to resolve duplicates):", modes, 1,
              false, &ok);
          if (!ok) {
            return;
          }
          QProcess process;
          UseRclonePassword(&process);
          process.setProgram(GetRclone());
          process.setArguments(QStringList()
                               << "dedupe" << GetRcloneConf() << "--dedupe-mode"
                               << mode << getDriveSharedArgs()
                               << GetDefaultRcloneOptionsList() << "--verbose"
                               << target);
          process.setProcessChannelMode(QProcess::MergedChannels);
          ProgressDialog progress("Dedupe", "Deduplicating...", target,
                                  &process, this, false);
          progress.expand();
          progress.allowToClose();
          progress.exec();
          if (process.exitCode() == 0) {
            refreshCurrentDir();
          }
        } else if (chosen == copyToRemote) {
          auto copySettings = GetSettings();
          QString lastDest =
              copySettings->value("Settings/lastRemoteToRemoteDest").toString();
          bool ok = false;
          QString dest = QInputDialog::getText(
              this, "Copy to Remote",
              "Destination remote:path (e.g. backupremote:folder):",
              QLineEdit::Normal, lastDest, &ok);
          if (!ok || dest.trimmed().isEmpty()) {
            return;
          }
          copySettings->setValue("Settings/lastRemoteToRemoteDest",
                                dest.trimmed());
          QStringList args;
          args << "copy" << getDriveSharedArgs()
               << GetDefaultRcloneOptionsList() << "--verbose"
               << "--use-json-log" << "--stats" << "1s"
               << "--stats-file-name-length" << "0"
               << target << dest.trimmed();
          emit addTransfer(
              QString("Copy %1 -> %2").arg(target, dest.trimmed()),
              target, dest.trimmed(), args);
        } else if (chosen == propsAction) {
          showFileProperties(path, target);
        } else if (chosen == serveAction) {
          bool ok = false;
          const QString protocol = QInputDialog::getItem(
              this, "Serve", "Protocol:", ServeArgs::Protocols(), 0, false,
              &ok);
          if (!ok)
            return;
          const QString address = QInputDialog::getText(
              this, "Serve",
              QString("Listen address for %1 serve:").arg(protocol),
              QLineEdit::Normal, ServeArgs::DefaultAddress(protocol), &ok);
          if (!ok)
            return;
          bool allowWrites = false;
          if (ServeArgs::TakesWrites(protocol)) {
            const QStringList access{"Read-only", "Read and write"};
            allowWrites = QInputDialog::getItem(this, "Serve", "Access:",
                                                access, 0, false,
                                                &ok) == access.last();
            if (!ok)
              return;
          }
          ServeArgs::Plan plan =
              ServeArgs::Build(protocol, address.trimmed(), allowWrites);
          plan.args << GetRcloneConf() << getDriveSharedArgs()
                    << GetDefaultRcloneOptionsList() << target;
          emit addServe(target, plan);
        } else if (chosen == previewAction) {
          Item *item = model->get(index);
          if (!item)
            return;
          quint64 size = item->size;
          constexpr quint64 kMaxPreviewBytes = 50ULL * 1024 * 1024;
          if (size > kMaxPreviewBytes) {
            QMessageBox::information(
                this, "Preview",
                QString("File is too large for preview (%1).\nMaximum: 50 MB.")
                    .arg(GetNiceSize(size)));
            return;
          }

          QString name = QFileInfo(path).fileName();
          QString suffix = QFileInfo(name).suffix().toLower();
          static const QSet<QString> textExts = {
              "txt", "log", "csv", "json", "xml", "yaml", "yml",
              "ini", "cfg", "conf", "md", "rst", "html", "htm",
              "css", "js", "ts", "py", "c", "cpp", "h", "hpp",
              "java", "sh", "bat", "ps1", "toml"};
          static const QSet<QString> imageExts = {
              "jpg", "jpeg", "png", "gif", "bmp", "webp", "svg", "ico"};
          static const QSet<QString> audioExts = {
              "mp3", "wav", "flac", "ogg", "aac", "m4a"};
          static const QSet<QString> videoExts = {
              "mp4", "mkv", "avi", "mov", "webm"};

          bool isText = textExts.contains(suffix);
          bool isImage = imageExts.contains(suffix);
          bool isMedia = audioExts.contains(suffix) || videoExts.contains(suffix);

          if (!isText && !isImage && !isMedia && size > 0) {
            QMessageBox::information(
                this, "Preview",
                QString("No preview available for .%1 files.\n"
                        "Supported: text, images, audio, video.")
                    .arg(suffix));
            return;
          }

          QString safeName = QFileInfo(name).fileName();
          if (safeName.isEmpty())
            safeName = "preview";
          auto tempDir = std::make_shared<QTemporaryDir>(
              QDir::tempPath() + "/rclonebrowserng-preview-XXXXXX");
          if (!tempDir->isValid()) {
            showPlainPreviewWarning(
                this, "Could not create a temporary folder for preview.");
            return;
          }
          QString tempFile = QDir(tempDir->path()).filePath(safeName);

          // Shows the downloaded copy. tempDir lives as long as this does.
          const auto showPreviewDialog = [this, tempDir, name, isText,
                                          isImage](const QString &shown) {
            QFileInfo fi(shown);
            if (fi.size() == 0) {
              QMessageBox::information(this, "Preview",
                                       "File is empty (0 bytes).");
              return;
            }

            QDialog dlg(this);
            dlg.setWindowTitle(QString("Preview: %1").arg(name));
            dlg.resize(800, 600);
            UiPolish::SetWindowDefaults(&dlg, QSize(600, 400));
            auto *layout = new QVBoxLayout(&dlg);

            if (isImage) {
              auto *label = new QLabel(&dlg);
              QPixmap pix(shown);
              if (!pix.isNull()) {
                label->setPixmap(
                    pix.scaled(780, 560, Qt::KeepAspectRatio,
                               Qt::SmoothTransformation));
              } else {
                label->setText("Could not load image.");
              }
              label->setAlignment(Qt::AlignCenter);
              layout->addWidget(label);
            } else if (isText) {
              auto *text = new QPlainTextEdit(&dlg);
              text->setReadOnly(true);
              QFile f(shown);
              if (f.open(QIODevice::ReadOnly)) {
                text->setPlainText(
                    QString::fromUtf8(f.read(qint64{2} * 1024 * 1024)));
              }
              UiPolish::SetOutputView(text, "File preview");
              layout->addWidget(text);
            } else {
              auto *label = new QLabel(&dlg);
              label->setText(
                  QString("Media file downloaded to:\n%1\n\n"
                          "Use your system media player to play.")
                      .arg(shown));
              label->setTextFormat(Qt::PlainText);
              label->setTextInteractionFlags(
                  Qt::TextSelectableByMouse);
              layout->addWidget(label);
              QDesktopServices::openUrl(
                  QUrl::fromLocalFile(shown));
            }

            auto *close = new QPushButton("Close", &dlg);
            QObject::connect(close, &QPushButton::clicked, &dlg,
                             &QDialog::accept);
            layout->addWidget(close);
            dlg.exec();
          };

          // A remote rclone sends the file in its answer (rclone 1.76.0).
          if (remoteDaemon) {
            if (size > static_cast<quint64>(RemoteDaemon::kGetFileMaxBytes)) {
              QMessageBox::information(
                  this, "Preview",
                  QString("%1 is over the 2 MB a remote rclone sends for "
                          "preview.")
                      .arg(GetNiceSize(size)));
              return;
            }
            showPathMessage("Loading preview...");
            const RemoteDaemon::Request request =
                RemoteDaemon::GetFile(remote, path);
            RemoteDaemon::Call(
                request.endpoint, request.payload, this,
                [this, tempFile, showPreviewDialog](const QJsonObject &answer,
                                                    const QString &error) {
                  showPathMessage(QString());
                  QByteArray bytes;
                  if (!error.isEmpty() ||
                      !RemoteDaemon::DecodeGetFile(answer, &bytes)) {
                    showPlainPreviewWarning(
                        this, "Could not download file:\n" +
                                  (error.isEmpty() ? QString("no file in the answer")
                                                   : error.left(500)));
                    return;
                  }
                  QFile file(tempFile);
                  if (!file.open(QIODevice::WriteOnly) ||
                      file.write(bytes) != bytes.size()) {
                    showPlainPreviewWarning(this, "Could not save the preview.");
                    return;
                  }
                  file.close();
                  showPreviewDialog(tempFile);
                },
                60000);
            return;
          }

          auto *proc = new QProcess(this);
          UseRclonePassword(proc);
          proc->setProgram(GetRclone());
          proc->setArguments(QStringList()
                            << "copyto" << GetRcloneConf()
                            << getDriveSharedArgs()
                            << target
                            << tempFile);
          proc->setProcessChannelMode(QProcess::SeparateChannels);

          auto *progress = new QProgressDialog("Downloading preview...",
                                               "Cancel", 0, 0, this);
          progress->setWindowTitle("Preview");
          progress->setWindowModality(Qt::WindowModal);
          progress->setMinimumDuration(500);
          progress->setAutoClose(false);
          progress->setAutoReset(false);
          progress->setAttribute(Qt::WA_DeleteOnClose);
          UiPolish::SetWindowDefaults(progress, QSize(420, 120));
          QPointer<QProgressDialog> safeProgress(progress);
          auto completed = std::make_shared<bool>(false);
          auto cancelled = std::make_shared<bool>(false);
          auto timedOut = std::make_shared<bool>(false);

          QObject::connect(progress, &QProgressDialog::canceled, this,
                           [this, proc, completed, cancelled]() {
                             if (*completed) {
                               return;
                             }
                             *cancelled = true;
                             if (proc->state() != QProcess::NotRunning) {
                               proc->kill();
                             }
                             showPathMessage("Preview download cancelled.");
                           });
          QObject::connect(
              proc, &QProcess::errorOccurred, this,
              [this, proc, safeProgress, completed](
                  QProcess::ProcessError processError) {
                if (*completed ||
                    processError != QProcess::FailedToStart) {
                  return;
                }
                *completed = true;
                if (safeProgress) {
                  safeProgress->close();
                }
                showPlainPreviewWarning(
                    this, "Failed to start rclone:\n" + proc->errorString());
                proc->deleteLater();
              });

          QObject::connect(
              proc,
              static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
                  &QProcess::finished),
              this, [this, proc, tempFile, showPreviewDialog,
                     safeProgress, completed, cancelled, timedOut](
                        int code, QProcess::ExitStatus) {
                if (*completed) {
                  return;
                }
                *completed = true;
                if (safeProgress) {
                  safeProgress->close();
                }
                proc->deleteLater();
                if (*cancelled) {
                  return;
                }
                if (*timedOut) {
                  showPlainPreviewWarning(
                      this, "Timed out while downloading preview.");
                  return;
                }
                if (code != 0) {
                  QString err =
                      QString::fromUtf8(proc->readAllStandardError()).trimmed();
                  showPlainPreviewWarning(
                      this, "Could not download file:\n" + err.left(500));
                  return;
                }

                showPreviewDialog(tempFile);
              });
          QTimer::singleShot(60000, proc, [proc, timedOut]() {
            if (proc->state() != QProcess::NotRunning) {
              *timedOut = true;
              proc->kill();
            }
          });
          proc->start();
          progress->show();
        } else if (chosen == versionsAction) {
          auto *proc = new QProcess(this);
          UseRclonePassword(proc);
          proc->setProgram(GetRclone());
          proc->setArguments(QStringList()
                            << "lsjson" << GetRcloneConf()
                            << getDriveSharedArgs()
                            << "--versions" << "--no-mimetype"
                            << target);
          proc->setProcessChannelMode(QProcess::SeparateChannels);
          QObject::connect(
              proc,
              static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
                  &QProcess::finished),
              this, [this, proc, remote, path, target](int code, QProcess::ExitStatus) {
                proc->deleteLater();
                if (code != 0) {
                  QString err =
                      QString::fromUtf8(proc->readAllStandardError()).trimmed();
                  if (err.contains("not supported") || err.contains("unknown flag")) {
                    QMessageBox::information(
                        this, "Versions",
                        "This backend does not support file versioning.");
                  } else {
                    QMessageBox::warning(
                        this, "Versions",
                        "Could not list versions:\n" + err.left(500));
                  }
                  return;
                }

                QJsonDocument doc =
                    QJsonDocument::fromJson(proc->readAllStandardOutput());
                QJsonArray arr = doc.array();
                if (arr.isEmpty()) {
                  QMessageBox::information(this, "Versions",
                                           "No versions found for this file.");
                  return;
                }

                QDialog dlg(this);
                dlg.setWindowTitle(
                    QString("Versions: %1").arg(QFileInfo(path).fileName()));
                dlg.resize(700, 400);
                UiPolish::SetWindowDefaults(&dlg, QSize(560, 320));
                auto *layout = new QVBoxLayout(&dlg);

                auto *table = new QTableWidget(&dlg);
                table->setColumnCount(4);
                table->setHorizontalHeaderLabels(
                    QStringList() << "Modified" << "Size" << "Version ID" << "");
                UiPolish::SetTableView(table, "File versions");
                table->setEditTriggers(QAbstractItemView::NoEditTriggers);
                table->horizontalHeader()->setSectionResizeMode(
                    0, QHeaderView::Stretch);
                table->setRowCount(static_cast<int>(arr.size()));

                for (int i = 0; i < arr.size(); ++i) {
                  QJsonObject obj = arr[i].toObject();
                  QString modTime = obj.value("ModTime").toString();
                  QDateTime dt =
                      QDateTime::fromString(modTime, Qt::ISODateWithMs);
                  QString displayTime = dt.isValid()
                      ? dt.toLocalTime().toString("yyyy-MM-dd HH:mm:ss")
                      : modTime;
                  qint64 size = obj.value("Size").toVariant().toLongLong();
                  QString versionId = obj.value("ID").toString();
                  if (versionId.isEmpty())
                    versionId = obj.value("VersionID").toString();

                  table->setItem(i, 0, new QTableWidgetItem(displayTime));
                  table->setItem(i, 1, new QTableWidgetItem(
                      size < 0 ? QString()
                               : GetNiceSize(static_cast<quint64>(size))));
                  table->setItem(i, 2, new QTableWidgetItem(
                      versionId.isEmpty() ? "(current)" : versionId));

                  auto *restoreBtn = new QPushButton(
                      i == 0 ? "Current" : "Restore", &dlg);
                  restoreBtn->setEnabled(i > 0);
                  table->setCellWidget(i, 3, restoreBtn);

                  QString vPath = obj.value("Path").toString();
                  if (vPath.isEmpty())
                    vPath = path;
                  QObject::connect(restoreBtn, &QPushButton::clicked, &dlg,
                      [this, remote, vPath, target, &dlg]() {
                        QString src = remote + ":" + vPath;
                        QStringList args;
                        args << "copyto" << "--verbose" << "--use-json-log"
                             << "--stats" << "1s"
                             << GetDefaultRcloneOptionsList()
                             << src << target;
                        emit addTransfer(
                            QString("Restore %1").arg(vPath), src, target, args);
                        dlg.accept();
                      });
                }

                layout->addWidget(table);

                auto *hint = new QLabel(
                    QString("%1 version(s). Select Restore to copy an older "
                            "version back to the current path.")
                        .arg(arr.size()),
                    &dlg);
                UiPolish::SetMuted(hint);
                layout->addWidget(hint);

                auto *close = new QPushButton("Close", &dlg);
                QObject::connect(close, &QPushButton::clicked, &dlg,
                                 &QDialog::accept);
                layout->addWidget(close);
                dlg.exec();
              });
          QTimer::singleShot(30000, proc, [proc]() {
            if (proc->state() != QProcess::NotRunning)
              proc->kill();
          });
          proc->start();
        }
      });

  if (isLocal) {
    QHash<QString, QPersistentModelIndex> drives;

    // QDir::drives is fast
    for (const auto &drive : QDir::drives()) {
      QString path = drive.path();
      QModelIndex index = model->addRoot(QDir::toNativeSeparators(path), path);
      drives.insert(path, index);
    }

#if !(defined Q_OS_WIN)
    QThread *thread = new QThread(this);
    thread->start();

    QObject *worker = new QObject();
    worker->moveToThread(thread);

    QTimer::singleShot(0, worker, [=]() {
      QStorageInfo info;
      info.refresh();

      // QStorageInfo::mountedVolumes is slow :(
      for (const auto &volume : info.mountedVolumes()) {
        QString name = volume.name();
        if (!name.isEmpty()) {
          QString path = volume.rootPath();
          QString item =
              QString("%1 (%2)").arg(QDir::toNativeSeparators(path)).arg(name);
          QTimer::singleShot(0, this,
                             [=]() { model->rename(drives[path], item); });
        }
      }

      thread->quit();
      thread->deleteLater();
      worker->deleteLater();
    });
#endif

    ui.tree->selectionModel()->selectionChanged(QItemSelection(),
                                                QItemSelection());
  } else {
    QModelIndex index = model->addRoot("/", root);
    ui.tree->selectionModel()->select(
        index, QItemSelectionModel::SelectCurrent | QItemSelectionModel::Rows);
    ui.tree->expand(index);
  }

}

void RemoteWidget::refreshCurrentDir() { ui.refresh->trigger(); }

void RemoteWidget::focusPathBar() { showPathEditor(); }

void RemoteWidget::showFileProperties(const QString &path,
                                      const QString &target) {
  showPathMessage("Loading properties...");

  auto *progress = new QProgressDialog("Loading file properties...", "Cancel",
                                       0, 0, this);
  progress->setWindowTitle("Properties");
  progress->setWindowModality(Qt::WindowModal);
  progress->setMinimumDuration(0);
  progress->setAutoClose(false);
  progress->setAutoReset(false);
  progress->setAttribute(Qt::WA_DeleteOnClose);
  UiPolish::SetWindowDefaults(progress, QSize(420, 120));

  auto *proc = new QProcess(this);
  proc->setProcessChannelMode(QProcess::SeparateChannels);
  auto *timeout = new QTimer(proc);
  timeout->setSingleShot(true);
  auto completed = std::make_shared<bool>(false);
  QPointer<QProgressDialog> safeProgress(progress);

  auto finish = [=](bool ok, const QByteArray &stdoutData,
                    const QByteArray &stderrData,
                    const QString &fallbackError) {
    if (*completed) {
      return;
    }
    *completed = true;
    timeout->stop();
    if (safeProgress) {
      safeProgress->close();
    }

    const bool displayOk = ok && hasFilePropertiesObject(stdoutData);
    showPathMessage(displayOk ? "Properties loaded."
                              : "Could not retrieve properties.");

    QMessageBox box(this);
    box.setIcon(displayOk ? QMessageBox::Information : QMessageBox::Warning);
    box.setWindowTitle("Properties");
    box.setTextFormat(Qt::RichText);
    box.setText(formatFilePropertiesHtml(path, stdoutData, stderrData,
                                         fallbackError));
    box.exec();

    proc->deleteLater();
  };

  QObject::connect(timeout, &QTimer::timeout, this, [=]() {
    proc->kill();
    finish(false, QByteArray(), QByteArray(),
           "Timed out while reading file properties.");
  });
  QObject::connect(progress, &QProgressDialog::canceled, this, [=]() {
    if (*completed) {
      return;
    }
    *completed = true;
    timeout->stop();
    proc->kill();
    proc->deleteLater();
    showPathMessage("Properties request cancelled.");
  });
  QObject::connect(proc, &QProcess::errorOccurred, this,
                   [=](QProcess::ProcessError error) {
                     if (error == QProcess::FailedToStart) {
                       finish(false, QByteArray(), QByteArray(),
                              "Failed to start rclone.");
                     }
                   });
  QObject::connect(
      proc,
      static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(
          &QProcess::finished),
      this, [=](int code, QProcess::ExitStatus status) {
        if (*completed) {
          return;
        }
        const QByteArray stdoutData = proc->readAllStandardOutput();
        const QByteArray stderrData = proc->readAllStandardError();
        finish(status == QProcess::NormalExit && code == 0, stdoutData,
               stderrData, QString());
      });

  UseRclonePassword(proc);
  proc->start(GetRclone(), QStringList()
                               << "lsjson" << GetRcloneConf() << "--stat"
                               << "--hash" << getDriveSharedArgs() << "-M"
                               << target,
              QIODevice::ReadOnly);
  timeout->start(15000);
  progress->show();
}

bool RemoteWidget::eventFilter(QObject *obj, QEvent *event) {
  if (obj == mBreadcrumbBar && event->type() == QEvent::MouseButtonPress) {
    showPathEditor();
    return true;
  }

  if (obj == ui.path && event->type() == QEvent::KeyPress) {
    auto *key = static_cast<QKeyEvent *>(event);
    if (key->key() == Qt::Key_Escape) {
      hidePathEditor();
      return true;
    }
  }

  if (event->type() == QEvent::KeyPress) {
    auto *key = static_cast<QKeyEvent *>(event);
    if (key->modifiers() == Qt::AltModifier) {
      if (key->key() == Qt::Key_Left) {
        goBack();
        return true;
      }
      if (key->key() == Qt::Key_Right) {
        goForward();
        return true;
      }
    }
  }

  return QWidget::eventFilter(obj, event);
}

void RemoteWidget::showBreadcrumbForIndex(const QModelIndex &index) {
  if (!index.isValid() || !mModel || !mBreadcrumbLayout) {
    showPathMessage(QString());
    return;
  }

  while (QLayoutItem *item = mBreadcrumbLayout->takeAt(0)) {
    if (QWidget *widget = item->widget()) {
      widget->deleteLater();
    }
    delete item;
  }

  QVector<QPersistentModelIndex> chain;
  QModelIndex current = index;
  while (current.isValid()) {
    chain.prepend(QPersistentModelIndex(current));
    current = mModel->parent(current);
  }

  for (int i = 0; i < chain.size(); ++i) {
    if (i > 0) {
      auto *separator = new QLabel("/", mBreadcrumbBar);
      separator->setAlignment(Qt::AlignCenter);
      mBreadcrumbLayout->addWidget(separator);
    }

    const QPersistentModelIndex &persistent = chain.at(i);
    auto *button = new QToolButton(mBreadcrumbBar);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    button->setAutoRaise(true);
    QString text = mModel->data(persistent, Qt::DisplayRole).toString();
    if (text.isEmpty()) {
      text = "/";
    }
    button->setText(text);
    button->setToolTip(displayPath(mModel->path(persistent).path()));

    auto *menu = new QMenu(button);
    QModelIndex parentIndex = mModel->parent(persistent);
    const int rows = mModel->rowCount(parentIndex);
    for (int row = 0; row < rows; ++row) {
      QModelIndex sibling = mModel->index(row, 0, parentIndex);
      if (!sibling.isValid() || !mModel->isFolder(sibling)) {
        continue;
      }
      QPersistentModelIndex siblingIndex(sibling);
      QAction *action =
          menu->addAction(mModel->data(sibling, Qt::DisplayRole).toString());
      QObject::connect(action, &QAction::triggered, this,
                       [this, siblingIndex]() {
                         selectIndex(QModelIndex(siblingIndex));
                       });
    }
    if (!menu->isEmpty()) {
      button->setMenu(menu);
      button->setPopupMode(QToolButton::MenuButtonPopup);
    }

    QObject::connect(button, &QToolButton::clicked, this,
                     [this, persistent]() {
                       selectIndex(QModelIndex(persistent));
                     });
    mBreadcrumbLayout->addWidget(button);
  }
  mBreadcrumbLayout->addStretch(1);

  ui.path->setReadOnly(true);
  ui.path->hide();
  mBreadcrumbBar->show();
}

void RemoteWidget::showPathMessage(const QString &message) {
  if (mBreadcrumbBar) {
    mBreadcrumbBar->hide();
  }
  ui.path->setReadOnly(true);
  ui.path->setText(message);
  ui.path->show();
}

void RemoteWidget::showPathEditor(const QString &text) {
  QString value = text;
  if (value.isEmpty() && mModel) {
    const QModelIndexList rows = ui.tree->selectionModel()->selectedRows();
    if (!rows.isEmpty()) {
      value = displayPath(mModel->path(rows.front()).path());
    } else {
      value = ui.path->text();
    }
  }

  if (mBreadcrumbBar) {
    mBreadcrumbBar->hide();
  }
  ui.path->setReadOnly(false);
  ui.path->setText(value);
  ui.path->show();
  ui.path->setFocus(Qt::ShortcutFocusReason);
  ui.path->selectAll();
}

void RemoteWidget::hidePathEditor() {
  ui.path->setReadOnly(true);
  const QModelIndexList rows = ui.tree->selectionModel()->selectedRows();
  if (rows.size() == 1) {
    showBreadcrumbForIndex(rows.front());
  } else if (rows.size() > 1) {
    showPathMessage(QString("%1 items selected").arg(rows.size()));
  } else {
    showPathMessage(QString());
  }
}

void RemoteWidget::selectIndex(const QModelIndex &index) {
  if (!index.isValid()) {
    return;
  }
  ui.tree->selectionModel()->select(index, QItemSelectionModel::ClearAndSelect |
                                               QItemSelectionModel::Rows);
  ui.tree->setCurrentIndex(index);
  ui.tree->scrollTo(index);
  if (mModel && mModel->isFolder(index)) {
    ui.tree->expand(index);
  }
  if (!mNavInProgress) {
    pushNavHistory(index);
  }
}

void RemoteWidget::navigateTo(const QModelIndex &index) {
  mNavInProgress = true;
  selectIndex(index);
  mNavInProgress = false;
}

void RemoteWidget::pushNavHistory(const QModelIndex &index) {
  if (!index.isValid())
    return;
  if (mNavPos >= 0 && mNavPos < mNavHistory.size() &&
      mNavHistory[mNavPos] == index)
    return;
  while (mNavHistory.size() > mNavPos + 1)
    mNavHistory.removeLast();
  mNavHistory.append(QPersistentModelIndex(index));
  mNavPos = static_cast<int>(mNavHistory.size()) - 1;
  updateNavButtons();
}

void RemoteWidget::goBack() {
  if (mNavPos <= 0)
    return;
  --mNavPos;
  if (mNavHistory[mNavPos].isValid()) {
    navigateTo(QModelIndex(mNavHistory[mNavPos]));
  }
  updateNavButtons();
}

void RemoteWidget::goForward() {
  if (mNavPos >= mNavHistory.size() - 1)
    return;
  ++mNavPos;
  if (mNavHistory[mNavPos].isValid()) {
    navigateTo(QModelIndex(mNavHistory[mNavPos]));
  }
  updateNavButtons();
}

void RemoteWidget::updateNavButtons() {
  if (mBackButton)
    mBackButton->setEnabled(mNavPos > 0);
  if (mForwardButton)
    mForwardButton->setEnabled(mNavPos < mNavHistory.size() - 1);
}

void RemoteWidget::openPath(const QString &path) {
  if (!mModel) {
    return;
  }
  mWalkText = path;
  // Spaces count: a folder can be named "x " (with the space).
  QString text = path;
  text.remove(QLatin1Char('\r'));
  text.remove(QLatin1Char('\n'));
  if (mIsLocal) {
    text = QDir::fromNativeSeparators(text);
  }

  QModelIndex start;
  QString rest;
  const int roots = mModel->rowCount(QModelIndex());
  if (mIsLocal) {
    // The roots are the drives, "C:/" and so on.
    for (int row = 0; row < roots && !start.isValid(); ++row) {
      const QModelIndex root = mModel->index(row, 0, QModelIndex());
      QString prefix = QDir::fromNativeSeparators(mModel->path(root).path());
      if (!prefix.endsWith('/')) {
        prefix += '/';
      }
      if (text.startsWith(prefix, Qt::CaseInsensitive) ||
          text.compare(prefix.chopped(1), Qt::CaseInsensitive) == 0) {
        start = root;
        rest = text.mid(prefix.size());
      }
    }
    if (!start.isValid()) {
      // Somewhere outside the drives, a network share for one, opens as a
      // root of its own.
      start = mModel->addRoot(QDir::toNativeSeparators(text), text);
    }
  } else {
    const QModelIndex home = mModel->index(0, 0, QModelIndex());
    if (mLeadingSlashIsAbsolute && text.startsWith('/')) {
      for (int row = 1; row < roots && !start.isValid(); ++row) {
        const QModelIndex root = mModel->index(row, 0, QModelIndex());
        if (mModel->path(root).path() == QLatin1String("/")) {
          start = root;
        }
      }
      if (!start.isValid()) {
        start = mModel->addRoot("/", "/");
      }
      rest = text.mid(1);
    } else {
      // Elsewhere a leading "/" means the same as none.
      start = home;
      rest = text;
      if (mLeadingSlashIsAbsolute && rest.startsWith('~')) {
        rest = rest.mid(1);
      }
    }
  }

  mWalkAt = QPersistentModelIndex(start);
  mWalkRest = rest.split('/', Qt::SkipEmptyParts);
  mWalking = true;
  continueWalk();
}

void RemoteWidget::continueWalk() {
  while (mWalking) {
    const QModelIndex at(mWalkAt);
    if (!at.isValid()) {
      stopWalk("That folder went away while it was opening.");
      return;
    }
    if (mWalkRest.isEmpty()) {
      mWalking = false;
      selectIndex(at);
      hidePathEditor();
      return;
    }
    const Item *item = mModel->get(at);
    if (item->state != Item::Ready) {
      // Lists the folder if nobody has yet. The model's loaded signal
      // carries on from here.
      ui.tree->expand(at);
      mModel->rowCount(at);
      return;
    }
    const QString name = mWalkRest.first();
    QModelIndex next;
    const int rows = mModel->rowCount(at);
    for (int row = 0; row < rows; ++row) {
      const QModelIndex child = mModel->index(row, 0, at);
      const Item *candidate = mModel->get(child);
      if (candidate->state == Item::Special || candidate->name != name) {
        continue;
      }
      next = child;
      if (candidate->isFolder) {
        break;
      }
    }
    if (!next.isValid()) {
      stopWalk(QString("There's nothing named \"%1\" in %2.")
                   .arg(name, displayPath(item->path.path())));
      return;
    }
    if (!mModel->isFolder(next) && mWalkRest.size() > 1) {
      stopWalk(QString("\"%1\" is a file, not a folder.").arg(name));
      return;
    }
    mWalkAt = QPersistentModelIndex(next);
    mWalkRest.removeFirst();
  }
}

void RemoteWidget::moveWithin(const QStringList &paths,
                              const QModelIndex &target) {
  if (!mModel || !target.isValid()) {
    return;
  }
  const Item *targetItem = mModel->get(target);
  const QString dest = targetItem->path.path();
  QStringList taken;
  const bool listed = mModel->childNamesIfListed(target, &taken);

  QVector<MoveStep> steps;
  for (const QString &path : paths) {
    const QModelIndex index = mModel->indexOfLoadedPath(path);
    if (!index.isValid()) {
      continue;
    }
    for (QModelIndex at = target; at.isValid(); at = at.parent()) {
      if (at == index) {
        showMoveNotice(
            QString("Can't move %1 into itself.").arg(displayPath(path)),
            false);
        return;
      }
    }
    if (index.parent() == target) {
      continue;
    }
    const Item *item = mModel->get(index);
    if (!listed) {
      // Its contents decide whether a name is taken, so list it first.
      ui.tree->expand(target);
      mModel->rowCount(target);
      showMoveNotice(QString("Checking what's in %1 first. Drop again once "
                             "it's listed.")
                         .arg(displayPath(dest)),
                     false);
      return;
    }
    if (taken.contains(item->name)) {
      showMoveNotice(QString("%1 already has something named \"%2\".")
                         .arg(displayPath(dest), item->name),
                     false);
      return;
    }
    MoveStep step;
    step.from = path;
    step.fromFolder = mModel->path(index.parent()).path();
    step.toFolder = dest;
    step.name = item->name;
    step.to = mIsLocal ? QDir(dest).filePath(item->name)
                       : JoinRemotePath(dest, item->name);
    step.folder = item->isFolder;
    steps << step;
  }
  if (steps.isEmpty()) {
    return;
  }

  runMoves(steps, 0, [this, steps, dest](int done) {
    QStringList folders{dest};
    for (int i = 0; i < done; ++i) {
      if (!folders.contains(steps.at(i).fromFolder)) {
        folders << steps.at(i).fromFolder;
      }
    }
    refreshFolders(folders);
    mLastMove = steps.mid(0, done);
    if (done > 0) {
      showMoveNotice(done == 1 ? QString("Moved %1 to %2.")
                                     .arg(steps.first().name,
                                          displayPath(dest))
                               : QString("Moved %1 items to %2.")
                                     .arg(done)
                                     .arg(displayPath(dest)),
                     true);
    }
  });
}

void RemoteWidget::undoLastMove() {
  const QVector<MoveStep> last = mLastMove;
  mLastMove.clear();
  if (mMoveNotice) {
    mMoveNotice->hide();
  }
  if (last.isEmpty()) {
    return;
  }
  QVector<MoveStep> back;
  for (auto it = last.crbegin(); it != last.crend(); ++it) {
    QStringList taken;
    const QModelIndex folder = mModel->indexOfLoadedPath(it->fromFolder);
    if (folder.isValid() && mModel->childNamesIfListed(folder, &taken) &&
        taken.contains(it->name)) {
      showMoveNotice(QString("Can't move \"%1\" back, %2 has something by "
                             "that name now.")
                         .arg(it->name, displayPath(it->fromFolder)),
                     false);
      return;
    }
    MoveStep step = *it;
    std::swap(step.from, step.to);
    std::swap(step.fromFolder, step.toFolder);
    back << step;
  }
  runMoves(back, 0, [this, back](int done) {
    QStringList folders;
    for (int i = 0; i < done; ++i) {
      for (const QString &folder : {back.at(i).fromFolder, back.at(i).toFolder}) {
        if (!folders.contains(folder)) {
          folders << folder;
        }
      }
    }
    refreshFolders(folders);
    if (done > 0) {
      showMoveNotice(done == 1 ? QString("Moved %1 back.").arg(back.first().name)
                               : QString("Moved %1 items back.").arg(done),
                     false);
    }
  });
}

void RemoteWidget::runMoves(const QVector<MoveStep> &steps, int at,
                            const std::function<void(int)> &finished) {
  if (RemoteDaemon::IsEnabled()) {
    // One call at a time, each started when the one before it worked.
    if (at == steps.size()) {
      finished(at);
      return;
    }
    const MoveStep &step = steps.at(at);
    RemoteDaemon::Move(
        mRemote, step.from, step.to, step.folder, this,
        [this, steps, at, finished](const QJsonObject &, const QString &error) {
          if (!error.isEmpty()) {
            QMessageBox::warning(this, "Move", error);
            finished(at);
            return;
          }
          runMoves(steps, at + 1, finished);
        });
    return;
  }

  int done = at;
  for (; done < steps.size(); ++done) {
    const MoveStep &step = steps.at(done);
    QProcess process;
    UseRclonePassword(&process);
    process.setProgram(GetRclone());
    process.setArguments(QStringList()
                         << "moveto" << GetRcloneConf() << getDriveSharedArgs()
                         << GetDefaultRcloneOptionsList()
                         << mRemote + ":" + step.from
                         << mRemote + ":" + step.to);
    process.setProcessChannelMode(QProcess::MergedChannels);
    ProgressDialog progress("Move", "Moving...", displayPath(step.from),
                            &process, this);
    if (progress.exec() != QDialog::Accepted) {
      break;
    }
  }
  finished(done);
}

void RemoteWidget::refreshFolders(const QStringList &folders) {
  for (const QString &folder : folders) {
    const QModelIndex index = mModel->indexOfLoadedPath(folder);
    if (index.isValid()) {
      mModel->refresh(index);
    }
  }
}

void RemoteWidget::showMoveNotice(const QString &text, bool canUndo) {
  if (!mMoveNotice) {
    mMoveNotice = new QWidget(this);
    mMoveNotice->setObjectName("moveNotice");
    auto *row = new QHBoxLayout(mMoveNotice);
    row->setContentsMargins(10, 0, 10, 0);
    mMoveNoticeText = new QLabel(mMoveNotice);
    mMoveNoticeText->setObjectName("moveNoticeText");
    mMoveNoticeText->setWordWrap(true);
    auto *undo = new QPushButton("Undo", mMoveNotice);
    undo->setObjectName("undoMove");
    row->addWidget(mMoveNoticeText, 1);
    row->addWidget(undo);
    ui.verticalLayout->addWidget(mMoveNotice);
    QObject::connect(undo, &QPushButton::clicked, this,
                     &RemoteWidget::undoLastMove);
    mMoveNoticeTimer = new QTimer(this);
    mMoveNoticeTimer->setSingleShot(true);
    QObject::connect(mMoveNoticeTimer, &QTimer::timeout, this, [this]() {
      mMoveNotice->hide();
      mLastMove.clear();
    });
  }
  mMoveNoticeText->setText(text);
  mMoveNotice->findChild<QPushButton *>("undoMove")->setVisible(canUndo);
  mMoveNotice->show();
  mMoveNoticeTimer->start(canUndo ? 20000 : 8000);
}

void RemoteWidget::stopWalk(const QString &problem) {
  mWalking = false;
  mWalkRest.clear();
  showPathEditor(mWalkText);
  ui.path->setAccessibleDescription(problem);
  if (!problem.isEmpty()) {
    QToolTip::showText(ui.path->mapToGlobal(QPoint(0, ui.path->height())),
                       problem, ui.path);
  }
}

QString RemoteWidget::currentFolderTarget() const {
  QModelIndex index;
  if (mModel) {
    const QModelIndexList rows = ui.tree->selectionModel()->selectedRows();
    index = rows.isEmpty() ? ui.tree->currentIndex() : rows.front();
    if (index.isValid() && !mModel->isFolder(index)) {
      index = mModel->parent(index);
    }
  }
  if (!index.isValid() && mModel) {
    index = mModel->index(0, 0, QModelIndex());
  }
  const QString path = index.isValid() ? mModel->path(index).path() : QString();
  return mRemote + ":" + path;
}

void RemoteWidget::setLeadingSlashIsAbsolute(bool absolute) {
  mLeadingSlashIsAbsolute = absolute;
  if (absolute && mModel && !mIsLocal) {
    const QModelIndex home = mModel->index(0, 0, QModelIndex());
    if (home.isValid() && mModel->path(home).path().isEmpty()) {
      mModel->setLabel(home, "~");
    }
  }
}

QString RemoteWidget::displayPath(const QString &path) const {
  if (mIsLocal) {
    return QDir::toNativeSeparators(path);
  }
  if (path.isEmpty()) {
    return mLeadingSlashIsAbsolute ? "~" : "/";
  }
  return path;
}

RemoteWidget::~RemoteWidget() {}

void RemoteWidget::applyBackendFeatures(const BackendFeatures &features) {
  mFeatures = features;

  if (!features.publicLink) {
    ui.link->setEnabled(false);
    ui.link->setToolTip("This backend does not support public links.");
    ui.link->setStatusTip(ui.link->toolTip());
  }
  if (!features.about) {
    ui.getSize->setToolTip(
        ui.getSize->toolTip() +
        " (Quota unavailable for this backend.)");
  }
  if (mTrashButton && (features.trashSupported || features.cleanUp)) {
    mTrashButton->show();
    if (features.cleanUp && !features.trashSupported) {
      mTrashButton->setText("Clean Up");
      mTrashButton->setToolTip(
          "Clean up old versions and backend garbage (rclone cleanup).");
    }
  }
}
