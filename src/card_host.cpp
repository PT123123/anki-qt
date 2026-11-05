#include "card_host.h"

#include <QDir>
#include <QEventLoop>
#include <QHideEvent>
#include <QRect>
#include <QResizeEvent>
#include <QShowEvent>
#include <QStandardPaths>
#include <QTimer>

#include <WebView2.h>
#include <objbase.h>
#include <windows.h>
// Callback<> lives in wrl/event.h, so take the umbrella header rather than
// wrl/client.h alone.
#include <wrl.h>

#include <memory>
#include <string>

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

namespace {

QString hresultMessage(HRESULT hr)
{
    return QStringLiteral("WebView2 初始化失败 (0x%1)")
        .arg(static_cast<quint32>(hr), 8, 16, QChar('0'));
}

} // namespace

struct CardHost::Private
{
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> webview;
    EventRegistrationToken acceleratorToken{};

    // WebView2 can deliver the ExecuteScript callback long after evalJs gave up
    // waiting, so the callback owns a heap slot instead of a stack frame.
    struct Slot
    {
        QEventLoop *loop = nullptr;
        bool finished = false;
        bool rejected = false;
        QString json;
    };
    std::shared_ptr<Slot> pendingSlot;
};

CardHost::CardHost(QWidget *parent)
    : QWidget(parent), d(std::make_unique<Private>())
{
    setAttribute(Qt::WA_NativeWindow);
    setAttribute(Qt::WA_DontCreateNativeAncestors);
}

CardHost::~CardHost()
{
    if (d->controller) {
        d->controller->Close();
    }
}

void CardHost::initialize()
{
    if (m_initializing || m_ready) {
        return;
    }
    m_initializing = true;

    // Qt's windows backend usually has COM up already; these codes just mean
    // "someone got there first", which is fine.
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Q_UNUSED(com)

    QString base = qEnvironmentVariable("ANKI_QT_DATA_DIR");
    if (base.isEmpty()) {
        base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/anki-qt");
    }
    QDir().mkpath(base);
    const std::wstring userDataFolder = (base + QStringLiteral("/webview2")).toStdWString();

    const HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(
        nullptr, userDataFolder.c_str(), nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [this](HRESULT result, ICoreWebView2Environment *environment) -> HRESULT {
                if (FAILED(result) || environment == nullptr) {
                    m_initializing = false;
                    emit failedToInitialize(hresultMessage(result));
                    return result;
                }
                const HWND parent = reinterpret_cast<HWND>(winId());
                return environment->CreateCoreWebView2Controller(
                    parent,
                    Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                        [this](HRESULT created, ICoreWebView2Controller *controller) -> HRESULT {
                            if (FAILED(created) || controller == nullptr) {
                                m_initializing = false;
                                emit failedToInitialize(hresultMessage(created));
                                return created;
                            }
                            d->controller = controller;
                            d->controller->get_CoreWebView2(&d->webview);
                            mapMediaFolder();
                            registerAcceleratorBridge();
                            m_ready = true;
                            applyBounds();
                            flushPendingHtml();
                            emit ready();
                            return S_OK;
                        })
                        .Get());
            })
        .Get());

    if (FAILED(hr)) {
        m_initializing = false;
        emit failedToInitialize(hresultMessage(hr));
    }
}

void CardHost::mapMediaFolder()
{
    if (m_mediaDir.isEmpty() || !d->webview) {
        return;
    }
    ComPtr<ICoreWebView2_3> webview3;
    if (FAILED(d->webview.As(&webview3)) || !webview3) {
        return;
    }
    const std::wstring dir = QDir::toNativeSeparators(m_mediaDir).toStdWString();
    webview3->SetVirtualHostNameToFolderMapping(
        // mediaVirtualHost() as a wide string; keep both in sync.
        L"anki-media.local", dir.c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_ALLOW);
}

void CardHost::registerAcceleratorBridge()
{
    if (!d->controller) {
        return;
    }
    d->controller->add_AcceleratorKeyPressed(
        Callback<ICoreWebView2AcceleratorKeyPressedEventHandler>(
            [this](ICoreWebView2Controller *sender, ICoreWebView2AcceleratorKeyPressedEventArgs *args) -> HRESULT {
                Q_UNUSED(sender)
                COREWEBVIEW2_KEY_EVENT_KIND kind;
                if (FAILED(args->get_KeyEventKind(&kind))
                    || kind != COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN) {
                    return S_OK;
                }
                UINT key = 0;
                if (FAILED(args->get_VirtualKey(&key))) {
                    return S_OK;
                }
                // Shell study shortcuts, claimed before the web content acts on
                // them: 1–4 (main row + numpad), space, return, escape, and
                // Ctrl+Z (plain z keeps reaching the web page for typing).
                const bool ctrlZ = key == 'Z' && (::GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
                const bool consumed = (key >= '1' && key <= '4') || (key >= 0x61 && key <= 0x64)
                    || key == 0x20 || key == 0x0D || key == 0x1B || ctrlZ;
                if (consumed) {
                    args->put_Handled(TRUE);
                    emit acceleratorKeyPressed(static_cast<int>(key));
                }
                return S_OK;
            })
            .Get(),
        &d->acceleratorToken);
}

void CardHost::setHtml(const QString &html)
{
    m_pendingHtml = html;
    initialize();
    flushPendingHtml();
}

void CardHost::flushPendingHtml()
{
    if (!m_ready || m_pendingHtml.isEmpty()) {
        return;
    }
    const std::wstring document = m_pendingHtml.toStdWString();
    const HRESULT hr = d->webview->NavigateToString(document.c_str());
    if (SUCCEEDED(hr)) {
        m_pendingHtml.clear();
    }
}

bool CardHost::waitUntilReady(int timeoutMs)
{
    initialize();
    if (m_ready) {
        return true;
    }

    QEventLoop loop;
    bool ready = false;
    QMetaObject::Connection onReady = connect(this, &CardHost::ready, &loop, [&]() {
        ready = true;
        loop.quit();
    });
    QMetaObject::Connection onFailed = connect(this, &CardHost::failedToInitialize, &loop, [&]() {
        loop.quit();
    });
    QTimer timer;
    timer.setSingleShot(true);
    connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    timer.start(timeoutMs);
    loop.exec();
    QObject::disconnect(onReady);
    QObject::disconnect(onFailed);
    return ready;
}

bool CardHost::evalJs(const QString &script, QString *result, QString *error, int timeoutMs)
{
    if (!m_ready) {
        if (error) {
            *error = QStringLiteral("WebView2 尚未就绪");
        }
        return false;
    }

    auto slot = std::make_shared<Private::Slot>();
    d->pendingSlot = slot;
    const std::wstring wscript = script.toStdWString();

    // Plain ExecuteScript reports a throwing script as S_OK with the result
    // "null", which cannot be told apart from a script that legitimately
    // returns null. ExecuteScriptWithResult (ICoreWebView2_21) carries the
    // exception instead.
    ComPtr<ICoreWebView2_21> webview21;
    const HRESULT qi = d->webview.As(&webview21);
    if (FAILED(qi) || !webview21) {
        if (error) {
            *error = QStringLiteral("WebView2 运行时过旧，缺少 ICoreWebView2_21");
        }
        return false;
    }

    QEventLoop loop;
    slot->loop = &loop;
    const HRESULT submitted = webview21->ExecuteScriptWithResult(
        wscript.c_str(),
        Callback<ICoreWebView2ExecuteScriptWithResultCompletedHandler>(
            [slot](HRESULT code, ICoreWebView2ExecuteScriptResult *result) -> HRESULT {
                slot->finished = true;
                BOOL succeeded = FALSE;
                if (SUCCEEDED(code) && result != nullptr && SUCCEEDED(result->get_Succeeded(&succeeded)) && succeeded) {
                    LPWSTR json = nullptr;
                    if (SUCCEEDED(result->get_ResultAsJson(&json)) && json != nullptr) {
                        slot->json = QString::fromWCharArray(json);
                        CoTaskMemFree(json);
                    }
                } else {
                    slot->rejected = true;
                    ComPtr<ICoreWebView2ScriptException> exception;
                    if (result != nullptr && SUCCEEDED(result->get_Exception(&exception)) && exception) {
                        LPWSTR name = nullptr;
                        LPWSTR message = nullptr;
                        if (SUCCEEDED(exception->get_Name(&name)) && name) {
                            slot->json = QString::fromWCharArray(name);
                            CoTaskMemFree(name);
                        }
                        if (SUCCEEDED(exception->get_Message(&message)) && message) {
                            slot->json += QStringLiteral(": ") + QString::fromWCharArray(message);
                            CoTaskMemFree(message);
                        }
                    }
                    if (slot->json.isEmpty()) {
                        slot->json = hresultMessage(code);
                    }
                }
                if (slot->loop != nullptr) {
                    slot->loop->quit();
                }
                return S_OK;
            })
            .Get());
    if (FAILED(submitted)) {
        slot->loop = nullptr;
        if (error) {
            *error = hresultMessage(submitted);
        }
        return false;
    }

    QTimer timer;
    timer.setSingleShot(true);
    connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    timer.start(timeoutMs);
    loop.exec();
    // Nothing may call back into this frame once we leave it.
    slot->loop = nullptr;

    if (!slot->finished) {
        if (error) {
            *error = QStringLiteral("脚本执行超时");
        }
        return false;
    }
    if (slot->rejected) {
        if (error) {
            *error = slot->json.isEmpty() ? QStringLiteral("脚本执行失败") : slot->json;
        }
        return false;
    }
    if (result) {
        *result = slot->json;
    }
    return true;
}

void CardHost::applyBounds()
{
    if (!d->controller) {
        return;
    }
    const QRect r = rect();
    RECT bounds{ LONG(r.left()), LONG(r.top()), LONG(r.right() + 1), LONG(r.bottom() + 1) };
    d->controller->put_Bounds(bounds);
    d->controller->put_IsVisible(isVisible() ? TRUE : FALSE);
}

void CardHost::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    applyBounds();
}

void CardHost::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    initialize();
    applyBounds();
}

void CardHost::hideEvent(QHideEvent *event)
{
    QWidget::hideEvent(event);
    applyBounds();
}
