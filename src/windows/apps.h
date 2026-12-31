#pragma once

#include <QImage>
#include <QSet>
#include <QString>

// What Windows knows about a media session's app, looked up by its
// AppUserModelID ("Spotify.exe", "Chrome", "SpotifyAB...!Spotify").
struct App {
    QString name;
    QString exe;     // Lower case file name; empty for a packaged app.
    QString package; // Package family name of a Store app.
    QImage icon;
};

// Cached and safe to call from any thread.
App appFor(const QString &id);

struct Processes {
    quint32 root = 0;    // Parent of the app's process tree, or 0 when unclear.
    QSet<quint32> all;
};
// "audible" lists processes with an audio session; it settles which of several
// running copies is meant.
Processes processesFor(const App &app, const QSet<quint32> &audible);

// Lower case executable name of a process, empty when it can't be read.
QString executable(quint32 pid);
