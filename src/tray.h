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
    void tell(const QString &title, const QString &text)
    {
#ifdef Q_OS_WIN
        item.showMessage(title, text);
#else
        item.showMessage(title, text, "hum");
#endif
    }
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
        auto *update = button("update");
        menu->addSeparator();
        auto *quit = button("quit");
        auto translate = [=, &b] {
            toggle->setText(QObject::tr("Show / hide"));
            expand->setText(QObject::tr("Expand / collapse"));
            safe->setText(QObject::tr("Safe mode"));
            settings->setText(QObject::tr("Settings"));
            quit->setText(QObject::tr("Quit HUM"));
            const auto next = b.data.value("update").toMap();
            const auto state = next.value("state");
            update->setText(QObject::tr("Update to %1").arg(next.value("version").toString()));
            update->setVisible(state == "ready" || state == "page");
        };
        translate();
        QObject::connect(&translator, &Translator::changed, menu, translate);
        QObject::connect(&b, &Backend::changed, menu, [translate, &b, last = QVariant()]() mutable {
            if (const auto next = b.data.value("update"); next != last) {
                last = next;
                translate();
            }
        });
        for (auto *action : {toggle, expand, safe, settings, update})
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
