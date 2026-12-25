#include "provider_form.h"

#include "interface_polish.h"
#include "shell_quote.h"

namespace {

QString firstLine(const QString &text) {
  return text.trimmed().section(QChar('\n'), 0, 0).trimmed();
}

// Options a backend's setup stops without, though rclone doesn't mark them
// Required. Measured on rclone 1.76.1: Zoho's ends at "no region set".
bool neededAnyway(const QString &prefix, const QString &option) {
  return prefix == QLatin1String("zoho") && option == QLatin1String("region");
}

} // namespace

bool MatchesProvider(const QString &providerList, const QString &provider) {
  if (providerList.isEmpty() || provider.isEmpty()) {
    return true;
  }
  QString list = providerList;
  const bool negate = list.startsWith(QChar('!'));
  if (negate) {
    list.remove(0, 1);
  }
  const bool matched = list.split(QChar(',')).contains(provider);
  return negate ? !matched : matched;
}

bool ProviderFormSupported(const QString &prefix) {
  // Measured on rclone 1.76.1: config/create with nonInteractive makes each
  // of the first eleven in one call. The rest answer with questions, which
  // the setup window asks one at a time. Each starts on rclone's shared
  // sign-in steps: the browser question first (Google Photos asks about its
  // shared client ID before it, as Drive does), then a pasted token or, for
  // HiDrive, a pasted code when the answer is No. With No and a made-up
  // token, Dropbox, Box, pCloud, Huawei Drive, kDrive, premiumize.me,
  // Put.io, ShareFile, Yandex and Google Cloud Storage finished. Drive,
  // OneDrive and Google Photos asked one more question, and Zoho called its
  // API. Jottacloud (its own login choices) and Mail.ru (no sign-in step)
  // still go to the terminal.
  static const QStringList kSupported{
      "alias", "azureblob", "b2", "crypt", "ftp", "http", "local", "s3",
      "sftp", "smb", "webdav",
      "drive", "onedrive", "dropbox", "box", "pcloud", "gphotos", "hidrive",
      "huaweidrive", "kdrive", "premiumizeme", "putio", "sharefile",
      "yandex", "gcs", "zoho"};
  return kSupported.contains(prefix);
}

ProviderForm::ProviderForm(const RemoteProvider &provider, QWidget *parent)
    : QWidget(parent), mProviderPrefix(provider.prefix) {
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  auto *tabs = new QTabWidget(this);
  tabs->setObjectName("providerTabs");
  layout->addWidget(tabs);

  auto addPage = [tabs](const QString &title) {
    auto *scroll = new QScrollArea(tabs);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *page = new QWidget(scroll);
    auto *form = new QFormLayout(page);
    form->setLabelAlignment(Qt::AlignRight);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setHorizontalSpacing(10);
    form->setVerticalSpacing(8);
    scroll->setWidget(page);
    tabs->addTab(scroll, title);
    return form;
  };
  QFormLayout *basic = addPage("Options");
  QFormLayout *advanced = nullptr;

  for (ProviderOption option : provider.options) {
    option.required = option.required || neededAnyway(provider.prefix,
                                                      option.name);
    // rclone's own configurator skips the first, and rclone after 1.76
    // refuses the second over config/create.
    if ((option.hide & 2) != 0 || option.exec) {
      continue;
    }
    if (option.advanced && advanced == nullptr) {
      advanced = addPage("Advanced");
    }
    QFormLayout *form = option.advanced ? advanced : basic;

    QWidget *field = nullptr;
    if (option.type == QLatin1String("bool")) {
      auto *check = new QCheckBox(this);
      check->setChecked(option.defaultStr == QLatin1String("true"));
      field = check;
    } else if (!option.examples.isEmpty()) {
      auto *combo = new QComboBox(this);
      combo->setEditable(!option.exclusive);
      if (combo->isEditable()) {
        combo->setInsertPolicy(QComboBox::NoInsert);
        combo->lineEdit()->setPlaceholderText(option.defaultStr);
      }
      field = combo;
    } else {
      auto *line = new QLineEdit(this);
      if (option.isPassword || option.sensitive) {
        line->setEchoMode(QLineEdit::Password);
      }
      line->setPlaceholderText(option.defaultStr);
      field = line;
    }
    field->setObjectName(option.name);
    field->setAccessibleName(option.name);
    field->setToolTip(option.help.trimmed());
    form->addRow(option.required ? QString("%1 (required):").arg(option.name)
                                 : QString("%1:").arg(option.name),
                 field);
    mRows.append({option, field, form});

    auto refresh = [this]() { refreshCommand(); };
    if (auto *check = qobject_cast<QCheckBox *>(field)) {
      QObject::connect(check, &QCheckBox::toggled, this, refresh);
    } else if (auto *combo = qobject_cast<QComboBox *>(field)) {
      QObject::connect(combo, &QComboBox::currentIndexChanged, this, refresh);
      QObject::connect(combo, &QComboBox::editTextChanged, this, refresh);
    } else if (auto *line = qobject_cast<QLineEdit *>(field)) {
      QObject::connect(line, &QLineEdit::textChanged, this, refresh);
    }
  }

  // rclone marks hosts, user names and account names Sensitive as well as
  // keys, so a masked field needs a way to check what was typed.
  QList<QLineEdit *> masked;
  for (const Row &row : std::as_const(mRows)) {
    auto *line = qobject_cast<QLineEdit *>(row.field);
    if (line != nullptr && line->echoMode() == QLineEdit::Password) {
      masked.append(line);
    }
  }
  if (!masked.isEmpty()) {
    auto *reveal =
        new QCheckBox("Show passwords and other hidden values", this);
    reveal->setObjectName("showHiddenValues");
    QObject::connect(reveal, &QCheckBox::toggled, this,
                     [masked](bool shown) {
                       for (QLineEdit *line : masked) {
                         line->setEchoMode(shown ? QLineEdit::Normal
                                                 : QLineEdit::Password);
                       }
                     });
    layout->addWidget(reveal);
  }

  mCommandRow = new QWidget(this);
  auto *commandRow = new QHBoxLayout(mCommandRow);
  commandRow->setContentsMargins(0, 0, 0, 0);
  commandRow->setSpacing(6);
  auto *commandLabel = new QLabel("Command:", mCommandRow);
  mCommand = new QLineEdit(mCommandRow);
  mCommand->setObjectName("configCommand");
  UiPolish::SetReadOnlyValue(mCommand, "rclone command");
  commandLabel->setBuddy(mCommand);
  auto *copy = new QToolButton(mCommandRow);
  copy->setObjectName("copyConfigCommand");
  copy->setIcon(UiPolish::CopyIcon());
  UiPolish::SetCompactToolButton(
      copy, "Copy rclone command",
      QString("Copy the rclone config create command for these settings, "
              "quoted for %1. Passwords and other private values stay "
              "placeholders for you to fill in.")
          .arg(ShellQuote::Name(ShellQuote::Native())));
  QObject::connect(copy, &QToolButton::clicked, this, [this]() {
    QGuiApplication::clipboard()->setText(command());
  });
  commandRow->addWidget(commandLabel);
  commandRow->addWidget(mCommand, 1);
  commandRow->addWidget(copy);
  layout->addWidget(mCommandRow);

  for (const Row &row : std::as_const(mRows)) {
    if (qobject_cast<QComboBox *>(row.field) != nullptr) {
      fillExamples(row);
    }
    if (row.option.name == QLatin1String("provider")) {
      if (auto *combo = qobject_cast<QComboBox *>(row.field)) {
        QObject::connect(combo, &QComboBox::currentTextChanged, this,
                         [this]() { applyProvider(); });
      } else if (auto *line = qobject_cast<QLineEdit *>(row.field)) {
        QObject::connect(line, &QLineEdit::textChanged, this,
                         [this]() { applyProvider(); });
      }
    }
  }
  applyProvider();
}

QString ProviderForm::chosenProvider() const {
  for (const Row &row : mRows) {
    if (row.option.name == QLatin1String("provider")) {
      return valueOf(row);
    }
  }
  return QString();
}

QString ProviderForm::valueOf(const Row &row) const {
  if (auto *check = qobject_cast<QCheckBox *>(row.field)) {
    return check->isChecked() ? QStringLiteral("true") : QStringLiteral("false");
  }
  if (auto *combo = qobject_cast<QComboBox *>(row.field)) {
    if (!combo->isEditable()) {
      return combo->currentData().toString();
    }
    // A picked example shows its text, which isn't always its value.
    const QString text = combo->currentText().trimmed();
    const int picked = combo->findText(text, Qt::MatchExactly);
    return picked >= 0 ? combo->itemData(picked).toString() : text;
  }
  if (auto *line = qobject_cast<QLineEdit *>(row.field)) {
    // A password keeps its spaces, shown or not.
    return row.option.isPassword ? line->text() : line->text().trimmed();
  }
  return QString();
}

bool ProviderForm::rowShown(const Row &row) const {
  return MatchesProvider(row.option.provider, chosenProvider());
}

void ProviderForm::fillExamples(const Row &row) {
  auto *combo = qobject_cast<QComboBox *>(row.field);
  if (combo == nullptr) {
    return;
  }
  // Text the user typed stays. A picked example goes back to the default,
  // since the new list may not have it.
  QString typed;
  if (combo->isEditable() &&
      combo->findText(combo->currentText(), Qt::MatchExactly) < 0) {
    typed = combo->currentText();
  }
  const QString provider = row.option.name == QLatin1String("provider")
                               ? QString()
                               : chosenProvider();
  const QSignalBlocker blocker(combo);
  combo->clear();
  int defaultIndex = -1;
  for (const ProviderExample &example : row.option.examples) {
    if (!MatchesProvider(example.provider, provider)) {
      continue;
    }
    const QString label =
        example.value.isEmpty() ? firstLine(example.help) : example.value;
    combo->addItem(label, example.value);
    combo->setItemData(combo->count() - 1, example.help.trimmed(),
                       Qt::ToolTipRole);
    if (defaultIndex < 0 && example.value == row.option.defaultStr) {
      defaultIndex = combo->count() - 1;
    }
  }
  if (!combo->isEditable()) {
    combo->setCurrentIndex(defaultIndex >= 0 ? defaultIndex : 0);
  } else if (!typed.isEmpty()) {
    combo->setEditText(typed);
  } else if (defaultIndex >= 0 && !row.option.defaultStr.isEmpty()) {
    combo->setCurrentIndex(defaultIndex);
  } else {
    combo->setCurrentIndex(-1);
    combo->setEditText(QString());
  }
}

void ProviderForm::applyProvider() {
  for (const Row &row : std::as_const(mRows)) {
    const bool shown = rowShown(row);
    row.layout->setRowVisible(row.field, shown);
    if (shown && row.option.name != QLatin1String("provider")) {
      fillExamples(row);
    }
  }
  refreshCommand();
}

QVector<QPair<const ProviderForm::Row *, QString>>
ProviderForm::chosen() const {
  QVector<QPair<const Row *, QString>> result;
  for (const Row &row : mRows) {
    if (!rowShown(row)) {
      continue;
    }
    const QString value = valueOf(row);
    if (row.option.type == QLatin1String("bool")) {
      const QString defaultValue =
          row.option.defaultStr == QLatin1String("true") ? "true" : "false";
      if (value != defaultValue) {
        result.append({&row, value});
      }
      continue;
    }
    if (!value.isEmpty() && value != row.option.defaultStr) {
      result.append({&row, value});
    }
  }
  return result;
}

QJsonObject ProviderForm::parameters() const {
  QJsonObject result;
  for (const auto &[row, value] : chosen()) {
    result.insert(row->option.name, value);
  }
  return result;
}

void ProviderForm::setRemoteName(const QString &name) {
  mRemoteName = name;
  refreshCommand();
}

void ProviderForm::setRcloneCommand(const QStringList &rclone) {
  if (!rclone.isEmpty()) {
    mRclone = rclone;
  }
  refreshCommand();
}

QString ProviderForm::command() const {
  QStringList args = mRclone;
  args << "config"
       << "create"
       << (mRemoteName.isEmpty() ? QStringLiteral("<name>") : mRemoteName)
       << mProviderPrefix;
  bool password = false;
  for (const auto &[row, value] : chosen()) {
    // rclone counts hosts and user names as Sensitive too. None of them is
    // put where a pasted line, a shell history or a log would keep it.
    if (row->option.isPassword || row->option.sensitive) {
      args << QString("%1=<%1>").arg(row->option.name);
      password = password || row->option.isPassword;
    } else {
      args << QString("%1=%2").arg(row->option.name, value);
    }
  }
  // What replaces a password placeholder is typed in plain, so rclone has
  // to obscure it rather than guess whether it already is.
  if (password) {
    args << "--obscure";
  }
  return ShellQuote::CommandLine(args, ShellQuote::Native());
}

void ProviderForm::setCommandShown(bool shown) {
  mCommandRow->setVisible(shown);
}

void ProviderForm::refreshCommand() {
  if (mCommand == nullptr) {
    return;
  }
  const QString line = command();
  mCommand->setText(line);
  mCommand->setToolTip(line);
  mCommand->setCursorPosition(0);
}

QString ProviderForm::missingRequired() const {
  for (const Row &row : mRows) {
    if (row.option.required && rowShown(row) && valueOf(row).isEmpty() &&
        row.option.defaultStr.isEmpty()) {
      return row.option.name;
    }
  }
  return QString();
}

QWidget *ProviderForm::field(const QString &option) const {
  for (const Row &row : mRows) {
    if (row.option.name == option) {
      return row.field;
    }
  }
  return nullptr;
}

RemoteQuestion::RemoteQuestion(QWidget *parent) : QWidget(parent) {
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(10);
  mNote = new QLabel(this);
  mNote->setObjectName("questionNote");
  mNote->setWordWrap(true);
  mNote->setTextFormat(Qt::PlainText);
  mNote->setTextInteractionFlags(Qt::TextSelectableByMouse);
  mNote->hide();
  layout->addWidget(mNote);
  // rclone's wording can hold a link or a command to copy.
  mText = new QLabel(this);
  mText->setObjectName("questionText");
  mText->setWordWrap(true);
  mText->setTextFormat(Qt::PlainText);
  mText->setTextInteractionFlags(Qt::TextSelectableByMouse |
                                 Qt::TextSelectableByKeyboard);
  layout->addWidget(mText);
  mForm = new QFormLayout();
  mForm->setLabelAlignment(Qt::AlignRight);
  mForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  layout->addLayout(mForm);
  layout->addStretch(1);
}

void RemoteQuestion::setQuestion(const ProviderOption &option,
                                 const QString &note) {
  mOption = option;
  mNote->setText(note.trimmed());
  mNote->setVisible(!mNote->text().isEmpty());
  mText->setText(option.help.trimmed());
  mText->setVisible(!mText->text().isEmpty());
  while (mForm->rowCount() > 0) {
    mForm->removeRow(0);
  }
  mField = nullptr;
  if (option.name.isEmpty()) {
    return;
  }

  QWidget *field = nullptr;
  if (!option.examples.isEmpty()) {
    auto *combo = new QComboBox(this);
    combo->setEditable(!option.exclusive);
    if (combo->isEditable()) {
      combo->setInsertPolicy(QComboBox::NoInsert);
    }
    int defaultIndex = -1;
    for (const ProviderExample &example : option.examples) {
      const QString help = firstLine(example.help);
      combo->addItem(help.isEmpty() ? example.value : help, example.value);
      combo->setItemData(combo->count() - 1, example.help.trimmed(),
                         Qt::ToolTipRole);
      if (defaultIndex < 0 && example.value == option.defaultStr) {
        defaultIndex = combo->count() - 1;
      }
    }
    if (defaultIndex >= 0) {
      combo->setCurrentIndex(defaultIndex);
    } else if (combo->isEditable()) {
      combo->setCurrentIndex(-1);
      combo->setEditText(QString());
    }
    field = combo;
  } else if (option.type == QLatin1String("bool")) {
    auto *check = new QCheckBox("Yes", this);
    check->setChecked(option.defaultStr == QLatin1String("true"));
    field = check;
  } else {
    auto *line = new QLineEdit(this);
    if (option.isPassword || option.sensitive) {
      line->setEchoMode(QLineEdit::Password);
    }
    line->setPlaceholderText(option.defaultStr);
    field = line;
  }
  field->setObjectName(option.name);
  field->setAccessibleName(option.name);
  field->setAccessibleDescription(option.help.trimmed());
  mForm->addRow(option.required ? "Answer (required):" : "Answer:", field);
  mField = field;
}

QString RemoteQuestion::answer() const {
  QString value;
  if (auto *combo = qobject_cast<QComboBox *>(mField)) {
    if (!combo->isEditable()) {
      value = combo->currentData().toString();
    } else {
      // A picked example shows its help, not its value.
      const QString text = combo->currentText().trimmed();
      const int picked = combo->findText(text, Qt::MatchExactly);
      value = picked >= 0 ? combo->itemData(picked).toString() : text;
    }
  } else if (auto *check = qobject_cast<QCheckBox *>(mField)) {
    return check->isChecked() ? QStringLiteral("true")
                              : QStringLiteral("false");
  } else if (auto *line = qobject_cast<QLineEdit *>(mField)) {
    value = mOption.isPassword ? line->text() : line->text().trimmed();
  } else {
    return QString();
  }
  return value.isEmpty() ? mOption.defaultStr : value;
}

bool RemoteQuestion::missing() const {
  return mField != nullptr && mOption.required && answer().isEmpty();
}

void RemoteQuestion::setStep(const ProviderOption &option,
                             const QString &note, const QString &state) {
  const bool tryAgain = option.name.isEmpty() && !note.trimmed().isEmpty() &&
                        !mOption.name.isEmpty() && state == mState;
  const ProviderOption asked = tryAgain ? mOption : option;
  setQuestion(asked, note);
  mState = state;
}

bool RemoteQuestion::asksForBrowserSignIn() const {
  return mOption.name == QLatin1String("config_is_local");
}

bool RemoteQuestion::asksForPastedSignIn() const {
  return mOption.name == QLatin1String("config_token") ||
         mOption.name == QLatin1String("config_verification_code");
}
