#include "apps.h"

#include <QFileInfo>
#include <QHash>
#include <QMutex>

// clang-format off
#include <windows.h>
#include <appmodel.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <tlhelp32.h>
// clang-format on

namespace {
constexpr UINT32 familyLength = 64; // PACKAGE_FAMILY_NAME_MAX_LENGTH, missing in mingw-w64.

template <class T> struct Com {
    T *p = nullptr;
    ~Com() { if (p) p->Release(); }
    T *operator->() const { return p; }
    void **out() { return reinterpret_cast<void **>(&p); }
};

QImage image(HBITMAP bitmap)
{
    BITMAP info {};
    if (!GetObjectW(bitmap, sizeof(info), &info) || info.bmWidth <= 0 || info.bmHeight <= 0 || info.bmWidth > 512)
        return {};
    QImage result(info.bmWidth, info.bmHeight, QImage::Format_ARGB32_Premultiplied);
    BITMAPINFO format {};
    format.bmiHeader = {sizeof(BITMAPINFOHEADER), info.bmWidth, -info.bmHeight, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    const auto dc = GetDC(nullptr);
    const bool ok = GetDIBits(dc, bitmap, 0, info.bmHeight, result.bits(), &format, DIB_RGB_COLORS);
    ReleaseDC(nullptr, dc);
    return ok ? result.copy() : QImage();
}

QImage iconOf(IShellItem *item)
{
    Com<IShellItemImageFactory> factory;
    HBITMAP bitmap = nullptr;
    if (FAILED(item->QueryInterface(IID_IShellItemImageFactory, factory.out()))
        || FAILED(factory->GetImage({64, 64}, SIIGBF_ICONONLY, &bitmap)))
        return {};
    const auto result = image(bitmap);
    DeleteObject(bitmap);
    return result;
}

QString path(quint32 pid)
{
    const auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process)
        return {};
    wchar_t buffer[1024];
    DWORD size = 1024;
    const bool ok = QueryFullProcessImageNameW(process, 0, buffer, &size);
    CloseHandle(process);
    return ok ? QString::fromWCharArray(buffer, size) : QString();
}

QString packageOf(quint32 pid)
{
    const auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process)
        return {};
    wchar_t buffer[familyLength + 1];
    UINT32 size = familyLength + 1;
    const auto result = GetPackageFamilyName(process, &size, buffer);
    CloseHandle(process);
    return result == ERROR_SUCCESS && size ? QString::fromWCharArray(buffer, size - 1) : QString();
}

struct Entry { quint32 pid, parent; QString exe; };

QList<Entry> running()
{
    QList<Entry> list;
    const auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
        return list;
    PROCESSENTRY32W entry {};
    entry.dwSize = sizeof(entry);
    for (bool more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry))
        list << Entry {entry.th32ProcessID, entry.th32ParentProcessID, QString::fromWCharArray(entry.szExeFile).toLower()};
    CloseHandle(snapshot);
    return list;
}

App look(const QString &id)
{
    App app;
    app.name = id.section('!', -1).section('.', 0, 0);
    if (id.contains('!'))
        app.package = id.section('!', 0, 0);
    else if (id.endsWith(".exe", Qt::CaseInsensitive))
        app.exe = QFileInfo(QString(id).replace('\\', '/')).fileName().toLower();

    // The Apps folder knows the name, icon and, for desktop apps, the shortcut's target.
    Com<IShellItem2> item;
    if (SUCCEEDED(SHCreateItemInKnownFolder(FOLDERID_AppsFolder, 0, reinterpret_cast<const wchar_t *>(id.utf16()),
                                            IID_IShellItem2, item.out()))) {
        wchar_t *text = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &text))) {
            app.name = QString::fromWCharArray(text);
            CoTaskMemFree(text);
        }
        // System.Link.TargetParsingPath
        const PROPERTYKEY target {{0xb9b4b3fc, 0x2b51, 0x4a42, {0xb5, 0xd8, 0x32, 0x41, 0x46, 0xaf, 0xcf, 0x25}}, 2};
        if (app.package.isEmpty() && SUCCEEDED(item->GetString(target, &text))) {
            const auto file = QString::fromWCharArray(text).replace('\\', '/');
            if (file.endsWith(".exe", Qt::CaseInsensitive))
                app.exe = QFileInfo(file).fileName().toLower();
            CoTaskMemFree(text);
        }
        app.icon = iconOf(item.p);
    }
    // Installed by Squirrel, as Tidal is: "com.squirrel.TIDAL.TIDAL". The shortcut may
    // point to the installer's Update.exe.
    if (id.startsWith("com.squirrel.") && (app.exe.isEmpty() || app.exe == "update.exe"))
        app.exe = id.section('.', -1).toLower() + ".exe";
    if (app.exe.isEmpty() && app.package.isEmpty()) {
        // "Chrome", "MSEdge", "Brave.Profile1": match a running program exactly.
        // Firefox registers a hash of its install folder instead.
        const auto name = id == "308046B0AF4A39CB" ? QString("firefox") : id.section('.', 0, 0).toLower();
        for (const auto &entry : running())
            if (entry.exe == name + ".exe")
                app.exe = entry.exe;
    }
    if (app.icon.isNull() && !app.exe.isEmpty()) {
        for (const auto &entry : running()) {
            if (entry.exe != app.exe)
                continue;
            SHFILEINFOW info {};
            const auto file = path(entry.pid);
            if (file.isEmpty() || !SHGetFileInfoW(reinterpret_cast<const wchar_t *>(file.utf16()), 0, &info, sizeof(info),
                                                  SHGFI_ICON | SHGFI_LARGEICON))
                continue;
            app.icon = QImage::fromHICON(info.hIcon);
            DestroyIcon(info.hIcon);
            break;
        }
    }
    return app;
}
}

App appFor(const QString &session)
{
    const auto id = session.section('#', 0, 0); // Several sessions of one app are numbered.
    static QMutex mutex;
    static QHash<QString, App> known;
    if (id.isEmpty())
        return {};
    QMutexLocker lock(&mutex);
    if (known.contains(id))
        return known.value(id);
    const auto app = look(id);
    // Keep only a complete answer: the program may still be starting.
    if (!app.icon.isNull() && !(app.exe.isEmpty() && app.package.isEmpty()))
        known.insert(id, app);
    return app;
}

QString executable(quint32 pid)
{
    return QFileInfo(path(pid).replace('\\', '/')).fileName().toLower();
}

Processes processesFor(const App &app, const QSet<quint32> &audible)
{
    Processes result;
    // Tidal plays through a program of its own.
    const QString helper = app.exe == "tidal.exe" ? "tidalplayer.exe" : app.exe;
    QHash<quint32, quint32> parents;
    for (const auto &entry : running()) {
        parents.insert(entry.pid, entry.parent);
        if (app.package.isEmpty() ? !app.exe.isEmpty() && (entry.exe == app.exe || entry.exe == helper) : packageOf(entry.pid) == app.package)
            result.all.insert(entry.pid);
    }
    QHash<quint32, bool> roots; // Root process, and whether its tree makes sound.
    for (const auto pid : std::as_const(result.all)) {
        auto top = pid;
        for (int depth = 0; depth < 32 && result.all.contains(parents.value(top)) && parents.value(top) != top; ++depth)
            top = parents.value(top);
        roots[top] = roots.value(top) || audible.contains(pid);
    }
    QList<quint32> loud;
    for (auto i = roots.cbegin(); i != roots.cend(); ++i)
        if (i.value())
            loud << i.key();
    result.root = roots.size() == 1 ? roots.cbegin().key() : loud.size() == 1 ? loud.first() : 0;
    return result;
}
