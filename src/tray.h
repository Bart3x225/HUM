#pragma once
#include "backend.h"
#include "remote.h"
#include "translator.h"
#ifdef Q_OS_WIN
#include <QSystemTrayIcon>
#else
#include <KStatusNotifierItem>
#endif
#include <QIcon>
#include <QMenu>

// The tray belongs to the single HUD process, not to the settings window.
struct Tray {
#ifdef Q_OS_WIN
    QSystemTrayIcon item;
    ~Tray() { delete item.contextMenu(); }
#else
    KStatusNotifierItem item;
#endif
    Tray(Backend &b, Remote &remote, Translator &translator)
    {
#ifdef Q_OS_WIN
        item.setIcon(QIcon(":/hum.svg"));
        item.setToolTip("HUM");
#else
        item.setStandardActionsEnabled(false);
        item.setTitle("HUM");
        item.setCategory(KStatusNotifierItem::ApplicationStatus);
        item.setIconByName("hum");
        item.setToolTip("hum", "HUM", "Heads Up Music");
#endif
        auto *menu = new QMenu;
        auto button = [menu](const QString &name) {
            auto *action = new QAction(menu);
            action->setObjectName(name);
            menu->addAction(action);
            return action;
        };
        auto *toggle = button("toggle");
        auto *expand = button("expand");
        auto *safe = button("toggleSafe");
        safe->setCheckable(true);
        safe->setChecked(b.data.value("safe").toBool());
        QObject::connect(&b, &Backend::safeChanged, safe, &QAction::setChecked);
        auto *settings = button("settings");
        menu->addSeparator();
        auto *quit = button("quit");
        auto translate = [=] {
            toggle->setText(QObject::tr("Show / hide"));
            expand->setText(QObject::tr("Expand / collapse"));
            safe->setText(QObject::tr("Safe mode"));
            settings->setText(QObject::tr("Settings"));
            quit->setText(QObject::tr("Quit HUM"));
        };
        translate();
        QObject::connect(&translator, &Translator::changed, menu, translate);
        for (auto *action : {toggle, expand, safe, settings})
            QObject::connect(action, &QAction::triggered, &b, [action, &b] { b.command(action->objectName()); });
        QObject::connect(quit, &QAction::triggered, &remote, [&remote] { remote.Send("quit"); });
#ifdef Q_OS_WIN
        QObject::connect(&item, &QSystemTrayIcon::activated, &b, [&b](QSystemTrayIcon::ActivationReason reason) {
            if (reason == QSystemTrayIcon::Trigger)
                b.command("toggle");
        });
        item.setContextMenu(menu);
        item.show();
#else
        QObject::connect(&item, &KStatusNotifierItem::activateRequested, &b, [&b] { b.command("toggle"); });
        item.setContextMenu(menu);
        item.setStatus(KStatusNotifierItem::Active);
#endif
    }
};
