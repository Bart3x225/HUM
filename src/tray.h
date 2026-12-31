#pragma once
#include "backend.h"
#include "remote.h"
#include "translator.h"
#include <KStatusNotifierItem>
#include <QMenu>

// The tray belongs to the single HUD process, not to the settings window.
struct Tray {
    KStatusNotifierItem item;
    Tray(Backend &b, Remote &remote, Translator &translator)
    {
        item.setStandardActionsEnabled(false);
        item.setTitle("HUM");
        item.setCategory(KStatusNotifierItem::ApplicationStatus);
        item.setIconByName("hum");
        item.setToolTip("hum", "HUM", "Heads Up Music");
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
        QObject::connect(&item, &KStatusNotifierItem::activateRequested, &b, [&b] { b.command("toggle"); });
        item.setContextMenu(menu);
        item.setStatus(KStatusNotifierItem::Active);
    }
};
