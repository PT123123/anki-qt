#pragma once

#include <QString>

/// Reviewer keyboard shortcuts ported from anki-gpui (`-` bury card, `=` bury
/// note, `!` suspend note, `@` suspend card, `*` mark note, `M` actions menu).
///
/// The card lives in a WebView2, so the shell cannot see plain symbol keys: the
/// accelerator bridge only forwards a tiny safe set (1-4, space, R ...). Instead
/// the page installs a capture-phase keydown listener that ignores text inputs
/// and posts {type:'anki-review-shortcut', action:'...'} back to the host. This
/// keeps type-in-the-answer fields working and stays layout correct
/// (`event.key` is the character the user actually typed).
QString reviewShortcutScript();

/// Decodes one `anki-review-shortcut` message. Returns false for any other
/// message (audio/links) or an unknown action, so the host only acts on the six
/// documented shortcuts.
bool decodeReviewShortcutMessage(const QString &json, QString *action);
