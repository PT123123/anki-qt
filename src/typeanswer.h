#pragma once

#include <QString>

/// B55 · `{{type:Field}}` / `{{type:cloze:Field}}` / `{{type:nc:Field}}`.
/// rslib leaves a literal `[[type:...]]` marker in the rendered question and
/// answer HTML for the shell to resolve (rslib/template_filters.rs).
struct TypeAnswerSpec
{
    bool present = false;
    bool cloze = false;
    /// false for `nc:` — compare_answer then only ignores combining marks.
    bool combining = true;
    /// Bare field name, prefixes stripped.
    QString fieldName;
};

/// Finds the first marker in `html`. `present` is false when there is none.
TypeAnswerSpec parseTypeAnswerMarker(const QString &html);

/// Replaces the marker with the typing input, mirroring aqt's
/// typeAnsQuestionFilter: a centred `<input id=typeans>` inheriting the
/// note-type field's font. An empty font name drops the font-family rule.
QString typeAnswerQuestionHtml(const QString &html, const QString &fontName, uint32_t fontSize);

/// Drops every marker. Used when the field is missing or empty, where aqt
/// removes the placeholder instead of offering an input.
QString removeTypeAnswerMarker(const QString &html);

/// Replaces the marker with compare_answer's `<code id=typeans>` diff. Mirrors
/// aqt's typeAnsAnswerFilter, including the `<hr id=answer>` placement rule:
/// when the answer face contains the separator, it moves in front of the diff,
/// and if the marker itself did not survive into the answer face the original
/// HTML is kept untouched.
QString typeAnswerAnswerHtml(const QString &answerHtml, const QString &comparisonHtml,
                             const QString &fontName, uint32_t fontSize);

/// Page hooks for the typing input: focus/blur keep the host informed so shell
/// shortcuts (digits, space, r) stop eating keystrokes while the user types;
/// input updates the typed value; Enter submits without a round trip through
/// the accelerator bridge.
QString typeAnswerScript();

/// Click-to-reveal for Anki's `<span class="cloze" data-cloze="…">[...]</span>`.
QString clozeRevealScript();

/// Decodes {"type":"anki-type-answer","action":"focus|blur|input|submit",
/// "value":"…"}. False for any other message the page may post.
bool decodeTypeAnswerMessage(const QString &json, QString *action, QString *value);
