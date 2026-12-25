#pragma once

#include "pch.h"
#include "remote_provider.h"

// rclone's MatchProvider (fs/backend_config.go): an empty list or an empty
// provider matches, a comma separated list matches the names in it, and a
// leading ! matches every name the list leaves out.
bool MatchesProvider(const QString &providerList, const QString &provider);

// Backends the form creates in full: everything they need is an option
// config/providers lists, with no sign-in in a browser or follow-up
// question. The rest still go to rclone's setup in a terminal.
bool ProviderFormSupported(const QString &prefix);

// The options of one backend as a form, built from config/providers. The
// widget follows the option: a check box for a bool, a fixed list for an
// Exclusive one, a list to pick from or type over when it has examples, a
// masked line for a password or a Sensitive value (with a check box that
// shows them) and a plain line for the rest. Advanced options are on a
// second tab. Options hidden from rclone's
// own configurator, and those that run a program, are left out. When the
// backend has a "provider" option (S3), the options and examples another
// provider uses are hidden until it's picked.
class ProviderForm : public QWidget {
  Q_OBJECT
public:
  explicit ProviderForm(const RemoteProvider &provider,
                        QWidget *parent = nullptr);

  // The options set to something other than rclone's default, for
  // config/create's parameters. Hidden ones are left out.
  QJsonObject parameters() const;
  // The first required option that's still empty, or an empty string.
  QString missingRequired() const;
  // The field for an option, or null when the form doesn't show it.
  QWidget *field(const QString &option) const;

  // The name and the rclone the command below the form uses: the program
  // first, then any --config.
  void setRemoteName(const QString &name);
  void setRcloneCommand(const QStringList &rclone);
  // `rclone config create` for what's filled in, quoted for this platform's
  // shell, the way the Copy button puts it on the clipboard. A password or a
  // Sensitive value is never in it: it shows as <name> for the person to
  // fill in.
  QString command() const;

private:
  struct Row {
    ProviderOption option;
    QWidget *field = nullptr;
    QFormLayout *layout = nullptr;
  };
  QVector<Row> mRows;
  QString mProviderPrefix;
  QString mRemoteName;
  QStringList mRclone{QStringLiteral("rclone")};
  QLineEdit *mCommand = nullptr;

  // The shown options whose value differs from rclone's default, in the
  // order rclone lists them.
  QVector<QPair<const Row *, QString>> chosen() const;
  QString chosenProvider() const;
  QString valueOf(const Row &row) const;
  bool rowShown(const Row &row) const;
  void fillExamples(const Row &row);
  void applyProvider();
  void refreshCommand();
};
