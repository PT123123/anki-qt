#include "reviewshortcut.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QStringList>

QString reviewShortcutScript()
{
    static const char *const kScript = R"JS(
;(function () {
  var actions = {
    '=': 'bury-note',
    '!': 'suspend-note',
    '@': 'suspend-card',
    '-': 'bury-card',
    '*': 'mark-note',
    'm': 'more',
    'M': 'more',
    '5': 'pause-audio',
    '6': 'seek-back',
    '7': 'seek-forward',
    'i': 'card-info',
    'I': 'card-info',
    'o': 'deck-options',
    'O': 'deck-options',
    'e': 'edit-note',
    'E': 'edit-note',
    'A': 'toggle-auto-advance',
    'v': 'replay-voice',
    'V': 'record-voice'
  };
  function editing(target) {
    if (!target) {
      return false;
    }
    var tag = target.tagName;
    return tag === 'INPUT' || tag === 'TEXTAREA' || tag === 'SELECT'
      || target.isContentEditable === true;
  }
  document.addEventListener('keydown', function (event) {
    if (event.ctrlKey && event.altKey && !event.shiftKey && !event.metaKey) {
      var combo = null;
      var comboKey = event.key.toLowerCase();
      if (comboKey === 'n') {
        combo = 'forget-card';
      } else if (comboKey === 'e') {
        combo = 'copy-note';
      } else if (comboKey === 'i') {
        combo = 'previous-card-info';
      }
      if (combo && !editing(event.target)) {
        event.preventDefault();
        event.stopPropagation();
        if (window.chrome && window.chrome.webview) {
          // Post the object, not a serialised string: WebView2 hands the host
          // a JSON string for the latter, which decodeReviewShortcutMessage
          // (object-shaped) rejects.
          window.chrome.webview.postMessage({
            type: 'anki-review-shortcut',
            action: combo
          });
        }
      }
      return;
    }
    if (event.ctrlKey && !event.altKey && !event.shiftKey && !event.metaKey
        && event.key === 'Delete') {
      if (!editing(event.target)) {
        event.preventDefault();
        event.stopPropagation();
        if (window.chrome && window.chrome.webview) {
          window.chrome.webview.postMessage({
            type: 'anki-review-shortcut',
            action: 'delete-note'
          });
        }
      }
      return;
    }
    if (event.ctrlKey || event.altKey || event.metaKey) {
      return;
    }
    if (editing(event.target)) {
      return;
    }
    var action = actions[event.key];
    if (!action) {
      return;
    }
    event.preventDefault();
    event.stopPropagation();
    if (window.chrome && window.chrome.webview) {
      window.chrome.webview.postMessage({
        type: 'anki-review-shortcut',
        action: action
      });
    }
  }, true);
})();
)JS";
    return QString::fromUtf8(kScript);
}

bool decodeReviewShortcutMessage(const QString &json, QString *action)
{
    QJsonParseError error{};
    const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject()) {
        return false;
    }
    const QJsonObject message = doc.object();
    if (message.value(QStringLiteral("type")).toString()
        != QStringLiteral("anki-review-shortcut")) {
        return false;
    }
    const QString name = message.value(QStringLiteral("action")).toString();
    static const QStringList known = {
        QStringLiteral("bury-card"),
        QStringLiteral("bury-note"),
        QStringLiteral("suspend-card"),
        QStringLiteral("suspend-note"),
        QStringLiteral("mark-note"),
        QStringLiteral("more"),
        QStringLiteral("pause-audio"),
        QStringLiteral("seek-back"),
        QStringLiteral("seek-forward"),
        QStringLiteral("card-info"),
        QStringLiteral("deck-options"),
        QStringLiteral("forget-card"),
        QStringLiteral("copy-note"),
        QStringLiteral("delete-note"),
        QStringLiteral("previous-card-info"),
        QStringLiteral("edit-note"),
        QStringLiteral("toggle-auto-advance"),
        QStringLiteral("record-voice"),
        QStringLiteral("replay-voice"),
    };
    if (!known.contains(name)) {
        return false;
    }
    if (action) {
        *action = name;
    }
    return true;
}
