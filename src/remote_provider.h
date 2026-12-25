#pragma once

#include "pch.h"

// One entry of an option's Examples in config/providers.
struct ProviderExample {
  QString value;
  QString help;
  // The provider variants it applies to, in MatchProvider's form.
  QString provider;
};

// One backend option as config/providers describes it (fs.Option).
struct ProviderOption {
  QString name;
  QString help;
  // rclone's type name: "string", "bool", "int", "SizeSuffix" and so on.
  QString type;
  QString defaultStr;
  // The provider variants it applies to, in MatchProvider's form. Empty for
  // all of them.
  QString provider;
  bool required = false;
  bool advanced = false;
  // The value has to be one of the examples.
  bool exclusive = false;
  // Shown masked. Sensitive values (keys, tokens) are kept as typed, and
  // rclone obscures an IsPassword one in the config file.
  bool sensitive = false;
  bool isPassword = false;
  // Runs a program. rclone after 1.76 marks these and refuses them over
  // config/create.
  bool exec = false;
  // fs.OptionVisibility: 1 hides it from the command line, 2 from the
  // configurator.
  int hide = 0;
  QVector<ProviderExample> examples;
};

struct RemoteProvider {
  QString name;
  QString prefix;
  QString description;
  QVector<ProviderOption> options;
};

QVector<RemoteProvider> ParseRemoteProviders(const QByteArray &json,
                                             QString *error);
// One fs.Option object: an entry of a backend's Options, or the question
// config/create and config/update answer with during a remote's setup.
ProviderOption ParseProviderOption(const QJsonObject &object);
QString RemoteProviderDisplayName(const RemoteProvider &provider);
