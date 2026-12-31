#pragma once

#include "../remote.h"
#include <QDir>
#include <QLocalServer>
#include <QLocalSocket>
#include <windows.h>
#include <tlhelp32.h>

// One HUD per login session. `hum <command>` talks to it over a local pipe that
// only the same user can open.
class Ipc {
    QLocalServer server;
    HANDLE mutex = nullptr;
    static QString pipe()
    {
        DWORD session = 0;
        ProcessIdToSessionId(GetCurrentProcessId(), &session);
        return "eu.bartserver.HUM-" + qEnvironmentVariable("USERNAME") + '-' + QString::number(session);
    }

    static bool sameProgram(DWORD pid)
    {
        wchar_t file[1024];
        DWORD size = 1024;
        const auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        const bool ok = process && QueryFullProcessImageNameW(process, 0, file, &size);
        if (process)
            CloseHandle(process);
        return ok && !QString::fromWCharArray(file, size).compare(
            QDir::toNativeSeparators(QCoreApplication::applicationFilePath()), Qt::CaseInsensitive);
    }

public:
    ~Ipc() { if (mutex) CloseHandle(mutex); }

    // False when another HUD already runs.
    bool own(Remote &remote)
    {
        mutex = CreateMutexW(nullptr, TRUE, L"Local\\eu.bartserver.HUM");
        if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS)
            return false;
        server.setSocketOptions(QLocalServer::UserAccessOption);
        QObject::connect(&server, &QLocalServer::newConnection, &server, [this, &remote] {
            while (auto *client = server.nextPendingConnection()) {
                QObject::connect(client, &QLocalSocket::disconnected, client, &QObject::deleteLater);
                QObject::connect(client, &QLocalSocket::readyRead, client, [client, &remote] {
                    if (!client->canReadLine())
                        return;
                    const auto command = QString::fromUtf8(client->readLine(64)).trimmed();
                    const bool ok = command == "mode" || remote.Send(command);
                    client->write(ok ? remote.mode().toUtf8() + '\n' : "error\n");
                    client->flush();
                });
            }
        });
        return server.listen(pipe());
    }

    // Settings run in their own process and would keep files open during an update.
    // A window may still be loading, so keep asking until every copy has gone.
    static bool closeAll()
    {
        send("quit");
        for (int i = 0; i < 50; ++i) {
            bool others = false;
            const auto snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
            PROCESSENTRY32W entry {};
            entry.dwSize = sizeof(entry);
            for (bool more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry))
                others |= entry.th32ProcessID != GetCurrentProcessId() && sameProgram(entry.th32ProcessID);
            CloseHandle(snapshot);
            if (!others)
                return true;
            EnumWindows([](HWND window, LPARAM) -> BOOL {
                DWORD pid = 0;
                GetWindowThreadProcessId(window, &pid);
                if (pid != GetCurrentProcessId() && IsWindowVisible(window) && sameProgram(pid))
                    PostMessageW(window, WM_CLOSE, 0, 0);
                return TRUE;
            }, 0);
            Sleep(200);
        }
        return false;
    }

    // The mode after the command, or empty when it failed.
    static QString send(const QString &command)
    {
        QLocalSocket socket;
        socket.connectToServer(pipe());
        if (!socket.waitForConnected(1500))
            return {};
        socket.write(command.toUtf8() + '\n');
        while (!socket.canReadLine())
            if (!socket.waitForReadyRead(2500))
                return {};
        const auto reply = QString::fromUtf8(socket.readLine()).trimmed();
        return reply == "error" ? QString() : reply;
    }
};
