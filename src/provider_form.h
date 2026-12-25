#pragma once

#include "pch.h"
#include "remote_provider.h"

// rclone's MatchProvider (fs/backend_config.go): an empty list or an empty
// provider matches, a comma separated list matches the names in it, and a
// leading ! matches every name the list leaves out.
bool MatchesProvider(const QString &providerList, const QString &provider);

// Backends the form sets up: their options are in config/providers, and
// any follow-up question rclone asks (the sign-in of Drive, OneDrive,
// Dropbox, Box and the others on rclone's shared sign-in steps included) is
// answered in the same window. The rest still go to rclone's setup in a
// terminal.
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
  // Hides the command, for a remote rclone: the line would run on this
  // computer's config, not that one's.
  void setCommandShown(bool shown);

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
  QWidget *mCommandRow = nullptr;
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

// A follow-up question from rclone partway through a remote's setup: the
// Option config/create or config/update answers with. It shows rclone's own
// wording and a field for the answer: a list for the examples (labelled
// with their help, so a Yes/No question reads Yes and No), a check box for
// a bool and a line for the rest, masked for a password or a Sensitive
// value such as a client secret or a pasted token.
class RemoteQuestion : public QWidget {
  Q_OBJECT
public:
  explicit RemoteQuestion(QWidget *parent = nullptr);

  // A note is rclone's message for this step (ConfigOut.Error), such as
  // why a pasted token didn't work. A step can carry a note and no
  // question, and then there's no field.
  void setQuestion(const ProviderOption &option, const QString &note);
  // Shows one step of the setup. A step that brings only a note and the
  // state of the question just asked is rclone's "try again", after a
  // pasted token it couldn't read say, so that question is asked again
  // under the note.
  void setStep(const ProviderOption &option, const QString &note,
               const QString &state);
  bool hasQuestion() const { return mField != nullptr; }
  // What to send back: the field's value, or rclone's default for a field
  // left empty.
  QString answer() const;
  // The question needs an answer and the field is empty.
  bool missing() const;
  // rclone obscures the answer to a password question itself only in its
  // own terminal setup, so it has to be obscured before it's sent.
  bool isPassword() const { return mOption.isPassword; }
  // rclone's "Use web browser to automatically authenticate" question.
  // Answering yes makes rclone open a browser for the sign-in and wait.
  bool asksForBrowserSignIn() const;
  // The sign-in done somewhere else: the token `rclone authorize` prints,
  // or the code a sign-in page shows (HiDrive).
  bool asksForPastedSignIn() const;
  QWidget *field() const { return mField; }

private:
  ProviderOption mOption;
  QString mState;
  QLabel *mText = nullptr;
  QLabel *mNote = nullptr;
  QFormLayout *mForm = nullptr;
  QWidget *mField = nullptr;
};
