#include "typeanswer.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QRegularExpression>

namespace {

const QRegularExpression &typeMarker()
{
    static const QRegularExpression marker(QStringLiteral(R"(\[\[type:(.+?)\]\])"));
    return marker;
}

QString fontRule(const QString &fontName, uint32_t fontSize)
{
    QString style;
    if (!fontName.isEmpty()) {
        style += QStringLiteral("font-family:'%1';").arg(fontName.toHtmlEscaped());
    }
    if (fontSize > 0) {
        style += QStringLiteral("font-size:%1px;").arg(fontSize);
    }
    return style;
}

} // namespace

TypeAnswerSpec parseTypeAnswerMarker(const QString &html)
{
    TypeAnswerSpec spec;
    const auto match = typeMarker().match(html);
    if (!match.hasMatch()) {
        return spec;
    }
    spec.present = true;
    QString field = match.captured(1);
    if (field.startsWith(QStringLiteral("cloze:"))) {
        spec.cloze = true;
        field = field.mid(6);
    }
    if (field.startsWith(QStringLiteral("nc:"))) {
        spec.combining = false;
        field = field.mid(3);
    }
    spec.fieldName = field;
    return spec;
}

QString typeAnswerQuestionHtml(const QString &html, const QString &fontName, uint32_t fontSize)
{
    const QString input = QStringLiteral(
                              "<center><input type=\"text\" id=\"typeans\" autocomplete=\"off\" "
                              "autocorrect=\"off\" autocapitalize=\"off\" spellcheck=\"false\" "
                              "style=\"%1\"></center>")
                              .arg(fontRule(fontName, fontSize));
    QString out = html;
    out.replace(typeMarker(), input);
    return out;
}

QString removeTypeAnswerMarker(const QString &html)
{
    QString out = html;
    out.replace(typeMarker(), QString());
    return out;
}

QString typeAnswerAnswerHtml(const QString &answerHtml, const QString &comparisonHtml,
                             const QString &fontName, uint32_t fontSize)
{
    QString buffer = answerHtml;
    const QString separator = QStringLiteral("<hr id=answer>");
    const int before = buffer.size();
    buffer.remove(separator);
    const bool hadSeparator = buffer.size() != before;

    const QString replacement = QStringLiteral("<div style=\"%1\">%2</div>")
                                    .arg(fontRule(fontName, fontSize), comparisonHtml);
    if (typeMarker().match(buffer).hasMatch()) {
        buffer.replace(typeMarker(),
                       hadSeparator ? separator + replacement : replacement);
        return buffer;
    }
    // aqt: the marker only lived in {{FrontSide}}, which already moved past the
    // separator. Replacing nothing would lose the diff, so keep the original.
    return hadSeparator ? answerHtml : removeTypeAnswerMarker(answerHtml);
}

QString typeAnswerScript()
{
    static const char *const kScript = R"JS(
;(function () {
  function post(message) {
    if (window.chrome && window.chrome.webview) {
      // Post the object itself: WebView2's get_WebMessageAsJson re-serialises
      // it. Passing JSON.stringify(message) yields a JSON *string*, which the
      // host's object decoder rejects.
      window.chrome.webview.postMessage(message);
    }
  }
  function isTypeAns(target) {
    return !!target && target.id === 'typeans';
  }
  document.addEventListener('focusin', function (event) {
    if (isTypeAns(event.target)) {
      post({ type: 'anki-type-answer', action: 'focus' });
    }
  }, true);
  document.addEventListener('focusout', function (event) {
    if (isTypeAns(event.target)) {
      post({ type: 'anki-type-answer', action: 'blur' });
    }
  }, true);
  document.addEventListener('input', function (event) {
    if (isTypeAns(event.target)) {
      post({ type: 'anki-type-answer', action: 'input', value: event.target.value });
    }
  }, true);
  document.addEventListener('keydown', function (event) {
    if (!isTypeAns(event.target)) {
      return;
    }
    if (event.key === 'Enter') {
      // While an IME is composing, Enter confirms the candidate (or ends the
      // composition) instead of submitting the answer. keyCode 229 is the
      // legacy signal browsers use for exactly that state.
      if (event.isComposing || event.keyCode === 229) {
        return;
      }
      event.preventDefault();
      event.stopPropagation();
      post({ type: 'anki-type-answer', action: 'submit', value: event.target.value });
    } else if (event.key === 'Escape') {
      // Hand the keyboard back to the shell: focusout re-enables the
      // accelerator bridge, so a second Escape leaves the reviewer.
      event.preventDefault();
      event.stopPropagation();
      event.target.blur();
    }
  }, true);
})();
)JS";
    return QString::fromUtf8(kScript);
}

QString clozeRevealScript()
{
    static const char *const kScript = R"JS(
;(function () {
  document.addEventListener('click', function (event) {
    var target = event.target;
    var node = target && target.closest ? target.closest('.cloze[data-cloze]') : null;
    if (!node) {
      return;
    }
    var text = node.getAttribute('data-cloze');
    node.removeAttribute('data-cloze');
    node.classList.add('cloze-revealed');
    node.innerHTML = text;
  }, true);
})();
)JS";
    return QString::fromUtf8(kScript);
}

bool decodeTypeAnswerMessage(const QString &json, QString *action, QString *value)
{
    QJsonParseError error{};
    const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject()) {
        return false;
    }
    const QJsonObject message = doc.object();
    if (message.value(QStringLiteral("type")).toString()
        != QStringLiteral("anki-type-answer")) {
        return false;
    }
    const QString name = message.value(QStringLiteral("action")).toString();
    if (name != QStringLiteral("focus") && name != QStringLiteral("blur")
        && name != QStringLiteral("input") && name != QStringLiteral("submit")) {
        return false;
    }
    if (action) {
        *action = name;
    }
    if (value) {
        *value = message.value(QStringLiteral("value")).toString();
    }
    return true;
}
