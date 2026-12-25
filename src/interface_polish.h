#pragma once

#include "pch.h"

namespace UiPolish {

void ApplyApplicationStyle(bool dark);

void Repolish(QWidget *widget);
void SetCard(QWidget *widget);
void SetToolbarSurface(QWidget *widget);
void SetActionBar(QWidget *widget);
void SetContentSurface(QWidget *widget);
void SetEmptyState(QLabel *label, const QString &title,
                   const QString &detail = QString());
void SetNotice(QLabel *label, const QString &text);
void SetValidationMessage(QLabel *label, const QString &state,
                          const QString &text);
void SetMuted(QWidget *widget);
void SetFieldState(QWidget *widget, const QString &state);
void SetNavigationView(QAbstractItemView *view,
                       const QString &accessibleName = QString());
void SetCompactToolButton(QAbstractButton *button,
                          const QString &accessibleName,
                          const QString &toolTip = QString());
void SetDisclosureButton(QToolButton *button, const QString &accessibleName,
                         const QString &toolTip = QString());
void SetPrimaryButton(QAbstractButton *button);
void SetDestructiveButton(QAbstractButton *button);
// A button with an "announceAs" property (a job card's status) also tells
// screen readers "<announceAs>: <text>" whenever its text changes.
void SetStatus(QAbstractButton *button, const QString &status,
               const QString &text);
// Says text to a screen reader without moving focus: a polite announcement
// on Qt 6.8 and newer, the source's accessible description before that.
void Announce(QWidget *source, const QString &text);
// Announces a job's progress at 25, 50 and 75 percent, each once, for a
// status button that has "announceAs". Steps it jumps over aren't said.
void AnnounceProgress(QAbstractButton *status, int percent);
void SetPathField(QLineEdit *lineEdit, const QString &accessibleName);
void SetReadOnlyValue(QLineEdit *lineEdit,
                      const QString &accessibleName = QString());
void SetOutputView(QPlainTextEdit *output,
                   const QString &accessibleName = QString());
void SetTableView(QTableView *view,
                  const QString &accessibleName = QString());
void SetDialogButtonBox(QDialogButtonBox *buttons);
void SetWindowDefaults(QWidget *widget, QSize minimumSize = QSize());
// Wraps every page in a scroll area that scrolls vertically only, so a tall
// tab never pushes its dialog past the screen.
void MakeTabPagesScrollable(QTabWidget *tabs);
// Shows the tab that holds the widget (pages wrapped by
// MakeTabPagesScrollable included) and scrolls it into view.
bool ShowTabContaining(QTabWidget *tabs, QWidget *widget);

void SetAccessibleFormField(QWidget *widget, const QString &name,
                            const QString &description = QString());
bool IsHighContrastActive();
// A file glyph in the accent color, for buttons. The style's own file icon
// is a white page with a pale outline that nearly vanishes on a light button.
QIcon FileIcon();
// Two pages in the accent color, for Copy buttons.
QIcon CopyIcon();
// The remote browser's button icons, drawn in the accent color like
// FileIcon so they match each other and read on both themes.
enum class ActionGlyph {
  Refresh,
  NewFolder,
  Move,
  Delete,
  Mount,
  Stream,
  Upload,
  Download,
  Size,
  Tree,
  Export,
  Link,
  Filter,
  Path,
  Back,
  Forward,
};
QIcon ActionIcon(ActionGlyph glyph);
QColor BestContrastingColor(const QColor &background,
                            const QList<QColor> &candidates);

} // namespace UiPolish
