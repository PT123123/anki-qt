#include "anki_backend.h"
#include "api.h"

bool AnkiBackend::load(const QString &dllPath, QString *error)
{
    m_library.setFileName(dllPath);
    if (!m_library.load()) {
        if (error) {
            *error = QStringLiteral("%1 加载失败：%2").arg(dllPath, m_library.errorString());
        }
        return false;
    }

    m_init = reinterpret_cast<InitFn>(m_library.resolve("anki_backend_init"));
    m_run = reinterpret_cast<RunFn>(m_library.resolve("anki_backend_run"));
    m_close = reinterpret_cast<CloseFn>(m_library.resolve("anki_backend_close"));
    m_buildhashFn = reinterpret_cast<BuildhashFn>(m_library.resolve("anki_buildhash"));
    m_freeBytes = reinterpret_cast<FreeBytesFn>(m_library.resolve("anki_free_bytes"));
    m_freeString = reinterpret_cast<FreeStringFn>(m_library.resolve("anki_free_string"));

    if (!m_init || !m_run || !m_close || !m_buildhashFn || !m_freeBytes || !m_freeString) {
        if (error) {
            *error = QStringLiteral("%1 缺少 anki_* 导出符号").arg(dllPath);
        }
        return false;
    }

    char *raw = nullptr;
    if (m_buildhashFn(&raw) == 0) {
        m_buildhash = raw ? QString::fromUtf8(raw) : QString();
        m_freeString(raw);
    }
    return true;
}

AnkiBackend::~AnkiBackend()
{
    shutdown();
}

bool AnkiBackend::run(uint32_t service, uint32_t method, const QByteArray &input, QByteArray *output, QString *error)
{
    if (error) {
        error->clear();
    }
    if (output) {
        output->clear();
    }
    if (!m_run) {
        if (error) {
            *error = QStringLiteral("backend 未加载");
        }
        return false;
    }

    uint8_t *out = nullptr;
    uint32_t outLen = 0;
    char *outErr = nullptr;
    const int code = m_run(m_handle, service, method,
                           reinterpret_cast<const uint8_t *>(input.constData()),
                           static_cast<uint32_t>(input.size()), &out, &outLen, &outErr);
    if (code != 0) {
        if (error) {
            *error = outErr ? QString::fromUtf8(outErr) : QStringLiteral("backend error（无消息）");
        }
        m_freeString(outErr);
        return false;
    }
    if (out) {
        if (output) {
            const auto *first = reinterpret_cast<const char *>(out);
            output->assign(first, first + outLen);
        }
        m_freeBytes(out, outLen);
    }
    return true;
}

bool AnkiBackend::start(const QString &collectionPath, const QString &mediaDir, const QString &mediaDb, QString *error)
{
    const QByteArray init = ankodec::encodeBackendInit({QStringLiteral("zh-CN"), QStringLiteral("en")});

    uint64_t handle = 0;
    char *outErr = nullptr;
    const int code = m_init(reinterpret_cast<const uint8_t *>(init.constData()),
                            static_cast<uint32_t>(init.size()), &handle, &outErr);
    if (code != 0) {
        if (error) {
            *error = outErr ? QString::fromUtf8(outErr) : QStringLiteral("init 失败（无消息）");
        }
        m_freeString(outErr);
        return false;
    }
    m_handle = handle;

    const QByteArray open = ankodec::encodeOpenCollection(collectionPath, mediaDir, mediaDb);
    QByteArray ignored;
    if (!run(ankiapi::kServiceCollection, ankiapi::kCollectionOpen, open, &ignored, error)) {
        m_close(m_handle);
        m_handle = 0;
        return false;
    }
    return true;
}

void AnkiBackend::shutdown()
{
    if (!m_handle || !m_run) {
        return;
    }
    const QByteArray close = ankodec::encodeCloseCollection(false);
    QByteArray ignored;
    QString ignoredError;
    run(ankiapi::kServiceCollection, ankiapi::kCollectionClose, close, &ignored, &ignoredError);
    m_close(m_handle);
    m_handle = 0;
}

QVector<DeckEntry> AnkiBackend::deckNames(QString *error)
{
    const QByteArray request = ankodec::encodeGetDeckNames(true);
    QByteArray reply;
    if (!run(ankiapi::kServiceDecks, ankiapi::kDecksGetNames, request, &reply, error)) {
        return {};
    }
    return ankodec::decodeDeckNames(reply, error);
}

qint64 AnkiBackend::addDeck(const QString &name, QString *error)
{
    const QByteArray deck = ankodec::encodeAddDeck(name);
    QByteArray reply;
    if (!run(ankiapi::kServiceDecks, ankiapi::kDecksAdd, deck, &reply, error)) {
        return -1;
    }
    return ankodec::decodeOpChangesWithId(reply, error);
}

bool AnkiBackend::removeDeck(qint64 id, QString *error)
{
    const QByteArray request = ankodec::encodeRemoveDecks(id);
    QByteArray ignored;
    return run(ankiapi::kServiceDecks, ankiapi::kDecksRemove, request, &ignored, error);
}
