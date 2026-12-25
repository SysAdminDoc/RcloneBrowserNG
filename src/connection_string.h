#pragma once

#include "pch.h"

// A path the way rclone's fs/fspath.Parse reads it (v1.76.1):
// "remote:path", "remote,a=1,b:path", ":backend,a='x:y':path" or a local
// folder. A key with no value is "true", and a doubled quote inside quotes
// is one quote.
namespace ConnectionString {

struct Option {
  QString key;
  QString value;
  // Where the value's text stands, its quotes included, and where the key
  // starts. valueAt is -1 for a key with no value.
  qsizetype keyAt = 0;
  qsizetype valueAt = -1;
  qsizetype valueSize = 0;
};

struct Parsed {
  bool valid = false; // false for text rclone refuses
  QString name;       // empty for a local path, ":backend" for one on the fly
  QList<Option> options;
  QString path; // what comes after the remote and its options
};

inline bool IsConfigParam(QChar c) {
  const char16_t u = c.unicode();
  return (u >= u'a' && u <= u'z') || (u >= u'A' && u <= u'Z') ||
         (u >= u'0' && u <= u'9') || u == u'_' || u == u'.';
}

inline Parsed Parse(const QString &text) {
  Parsed parsed;
  Parsed local;
  local.valid = !text.isEmpty();
  local.path = text;
  if (!text.contains(QLatin1Char(':'))) {
    return local;
  }
  enum class State { Name, Param, Value, Quoted, AfterQuote };
  State state = State::Name;
  qsizetype prev = 0;
  Option option;
  QChar quote;
  bool doubled = false;
  const auto finish = [&](qsizetype colon) {
    parsed.valid = true;
    parsed.path = text.mid(colon + 1);
    return parsed;
  };
  for (qsizetype i = 0; i < text.size(); i++) {
    const QChar c = text.at(i);
    const bool ends = c == QLatin1Char(':') || c == QLatin1Char(',');
    switch (state) {
    case State::Name:
      if (i == 0 && c == QLatin1Char(':')) {
        break; // an on-the-fly backend
      }
      if (c == QLatin1Char('/') || c == QLatin1Char('\\')) {
        return text.at(0) == QLatin1Char(':') ? Parsed() : local;
      }
      if (ends) {
        parsed.name = text.left(i);
        if (parsed.name.isEmpty() || parsed.name == QLatin1String(":")) {
          return Parsed();
        }
        if (c == QLatin1Char(':')) {
#ifdef Q_OS_WIN
          const char16_t letter = parsed.name.at(0).unicode();
          if (i == 1 && ((letter >= u'a' && letter <= u'z') ||
                         (letter >= u'A' && letter <= u'Z'))) {
            return local; // a drive
          }
#endif
          return finish(i);
        }
        prev = i + 1;
        state = State::Param;
      }
      break;
    case State::Param:
      if (ends || c == QLatin1Char('=')) {
        option = Option();
        option.key = text.mid(prev, i - prev);
        option.keyAt = prev;
        if (option.key.isEmpty()) {
          return Parsed();
        }
        prev = i + 1;
        if (c == QLatin1Char('=')) {
          state = State::Value;
          break;
        }
        option.value = QStringLiteral("true");
        parsed.options.append(option);
        if (c == QLatin1Char(':')) {
          return finish(i);
        }
      } else if (!IsConfigParam(c)) {
        return Parsed();
      }
      break;
    case State::Value:
      if ((c == QLatin1Char('\'') || c == QLatin1Char('"')) && i == prev) {
        quote = c;
        state = State::Quoted;
        prev = i + 1;
        doubled = false;
      } else if (ends) {
        option.value = text.mid(prev, i - prev);
        option.valueAt = prev;
        option.valueSize = i - prev;
        parsed.options.append(option);
        prev = i + 1;
        if (c == QLatin1Char(':')) {
          return finish(i);
        }
        state = State::Param;
      }
      break;
    case State::Quoted:
      if (c == quote) {
        state = State::AfterQuote;
      }
      break;
    case State::AfterQuote:
      if (ends) {
        option.value = text.mid(prev, i - 1 - prev);
        option.valueAt = prev - 1;
        option.valueSize = i - option.valueAt;
        if (doubled) {
          option.value.replace(QString(2, quote), QString(quote));
        }
        parsed.options.append(option);
        prev = i + 1;
        if (c == QLatin1Char(':')) {
          return finish(i);
        }
        state = State::Param;
      } else if (c == quote) {
        state = State::Quoted; // a doubled quote
        doubled = true;
      } else {
        return Parsed();
      }
      break;
    }
  }
  return Parsed(); // it ended before its path
}

// The fields of a list rclone reads with Go's encoding/csv: a SpaceSepList
// like a union's upstreams (fs/config_list.go), a []string option such as
// global.compare_dest (fs/config/configstruct), or a stringArray flag's
// environment variable, split on commas (fs/config/flags). A field can be
// quoted, with a doubled quote for one. Every one of those reads only the
// first record, so an unquoted line feed ends the list, and Go skips blank
// lines before it. Empty when Go would refuse it.
inline QStringList ListFields(const QString &text, QChar separator) {
  const auto at = [&text](qsizetype i, char c) {
    return i < text.size() && text.at(i) == QLatin1Char(c);
  };
  // Go's csv ends a line at "\n" or "\r\n", and drops a "\r" at the end.
  const auto lineEnd = [&](qsizetype i) {
    return i >= text.size() || at(i, '\n') ||
           (at(i, '\r') && (i + 1 == text.size() || at(i + 1, '\n')));
  };
  qsizetype i = 0;
  while (i < text.size() && lineEnd(i)) {
    i++; // a blank line
  }
  QStringList fields;
  if (i >= text.size()) {
    return fields;
  }
  for (;;) {
    QString field;
    if (at(i, '"')) {
      for (i++;; i++) {
        if (i >= text.size()) {
          return QStringList(); // no closing quote
        }
        if (at(i, '"')) {
          if (at(i + 1, '"')) {
            i++;
          } else {
            break;
          }
        } else if (at(i, '\r') && at(i + 1, '\n')) {
          continue; // Go reads a quoted "\r\n" as "\n"
        }
        field += text.at(i);
      }
      i++; // the closing quote
      if (!lineEnd(i) && text.at(i) != separator) {
        return QStringList();
      }
    } else {
      for (; !lineEnd(i) && text.at(i) != separator; i++) {
        if (at(i, '"')) {
          return QStringList(); // a bare quote
        }
        field += text.at(i);
      }
    }
    fields << field;
    if (lineEnd(i)) {
      return fields;
    }
    i++; // the separator, which leaves an empty field when the line ends
  }
}

// How the option or variable called name splits its value when it's a list
// of paths, or a null QChar when it holds one path at most. Works on
// "upstreams", "global.compare_dest", "RCLONE_COPY_DEST" and
// "RCLONE_CONFIG_BK_REMOTES" alike.
inline QChar ListSeparator(const QString &name) {
  const QString lower = name.toLower();
  if (lower.endsWith(QLatin1String("upstreams")) ||
      lower.endsWith(QLatin1String("remotes"))) {
    return QLatin1Char(' ');
  }
  if (lower.endsWith(QLatin1String("compare_dest")) ||
      lower.endsWith(QLatin1String("copy_dest"))) {
    return QLatin1Char(',');
  }
  return QChar();
}

inline QString IgnoreOptions(const QString &path, const QStringList &keys,
                             int depth = 0);

// An alias or a union puts its own path after its remote's and reads the two
// as one, so a ':' in it can end what stood as a folder's name, and
// ":alias,remote='dst,a=b':x,c=d:y" opens remote dst with both options
// (measured on v1.76.1). Whether that happens to text with below after it.
inline bool JoinsIntoOptions(const QString &text, const QString &below,
                             int depth = 0) {
  if (depth >= 16) {
    return true;
  }
  const Parsed parsed = Parse(text);
  if (depth > 0 && parsed.name.isEmpty() &&
      !Parse(text + QLatin1Char('/') + below).name.isEmpty()) {
    return true;
  }
  const QString under = below.isEmpty()
                            ? parsed.path
                            : parsed.path + QLatin1Char('/') + below;
  if (!under.contains(QLatin1Char(':'))) {
    return false;
  }
  for (const Option &option : parsed.options) {
    if (option.valueAt < 0 || option.key == QLatin1String("description")) {
      continue;
    }
    const QChar separator = ListSeparator(option.key);
    const QStringList remotes = separator.isNull()
                                    ? QStringList{option.value}
                                    : ListFields(option.value, separator);
    for (const QString &remote : remotes) {
      const qsizetype equals = remote.indexOf(QLatin1Char('='));
      if (JoinsIntoOptions(remote, under, depth + 1) ||
          (equals > 0 &&
           JoinsIntoOptions(remote.mid(equals + 1), under, depth + 1))) {
        return true;
      }
    }
  }
  return false;
}

// The value of the option or variable called name with every option in keys
// renamed in each path it holds.
inline QString IgnoreOptionsInValue(const QString &name, const QString &value,
                                    const QStringList &keys, int depth = 0) {
  const QChar separator = ListSeparator(name);
  if (separator.isNull()) {
    return IgnoreOptions(value, keys, depth);
  }
  bool changed = false;
  QStringList fields = ListFields(value, separator);
  for (QString &field : fields) {
    QString renamed = IgnoreOptions(field, keys, depth);
    const qsizetype equals = field.indexOf(QLatin1Char('='));
    if (renamed == field && equals > 0) {
      // A combine's entry is dir=remote.
      renamed = field.left(equals + 1) +
                IgnoreOptions(field.mid(equals + 1), keys, depth);
    }
    changed = changed || renamed != field;
    field = renamed;
    if (field.contains(separator) || field.contains(QLatin1Char('"')) ||
        field.contains(QLatin1Char('\n'))) {
      field = QLatin1Char('"') +
              field.replace(QLatin1Char('"'), QLatin1String("\"\"")) +
              QLatin1Char('"');
    }
  }
  return changed ? fields.join(separator) : value;
}

// path with each option in keys renamed from "global.x" to
// "ignored.global.x", in the remotes its options name too. rclone ignores a
// key it doesn't know (measured on v1.76.1), so the renamed option does
// nothing. Text that isn't an option, like a folder called
// "dst,global.dry_run=1", stays as it is.
inline QString IgnoreOptions(const QString &path, const QStringList &keys,
                             int depth) {
  if (depth >= 16) {
    return path;
  }
  if (depth == 0 && JoinsIntoOptions(path, QString())) {
    // Which part rclone reads as options depends on how it joins them, so
    // each one that has a ':' after it is renamed.
    QString text = path;
    for (const QString &key : keys) {
      const QString needle = QLatin1Char(',') + key;
      for (qsizetype at = text.indexOf(needle); at >= 0;
           at = text.indexOf(needle, at + 1)) {
        const qsizetype end = at + needle.size();
        if (end < text.size() &&
            (text.at(end) == QLatin1Char('=') ||
             text.at(end) == QLatin1Char(',') ||
             text.at(end) == QLatin1Char(':')) &&
            text.indexOf(QLatin1Char(':'), end) >= 0) {
          text.insert(at + 1, QLatin1String("ignored."));
        }
      }
    }
    return text;
  }
  QString text;
  qsizetype from = 0;
  for (const Option &option : Parse(path).options) {
    text += path.mid(from, option.keyAt - from);
    from = option.keyAt;
    if (keys.contains(option.key)) {
      text += QLatin1String("ignored.");
    }
    // A description is the one text option every backend has. No other value
    // is worth telling apart from a remote here.
    if (option.valueAt < 0 || option.key == QLatin1String("description")) {
      continue;
    }
    QString value =
        IgnoreOptionsInValue(option.key, option.value, keys, depth + 1);
    if (value == option.value) {
      continue;
    }
    const QChar quote = path.at(option.valueAt);
    if (quote == QLatin1Char('\'') || quote == QLatin1Char('"')) {
      value = quote + value.replace(QString(quote), QString(2, quote)) + quote;
    }
    text += path.mid(from, option.valueAt - from) + value;
    from = option.valueAt + option.valueSize;
  }
  return text + path.mid(from);
}

} // namespace ConnectionString
