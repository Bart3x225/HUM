#pragma once

#include <QAbstractListModel>

// What the card lists: your playlists, or the tracks of one. It is a model of its
// own because Backend's state is copied to QML with every audio frame.
class Library final : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QString title READ title NOTIFY changed)
    Q_PROPERTY(bool inside READ inside NOTIFY changed)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(bool more READ more NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
public:
    struct Row {
        QString id, name, detail;
        int position = 0; // In the playlist, which may hold entries HUM cannot list.
    };
    struct Page {
        QString id, title; // Empty for the list of playlists.
        QList<Row> rows;
        int offset = 0;
        bool more = false;
    };
    using QAbstractListModel::QAbstractListModel;

    Page page;
    QString title() const { return page.title; }
    bool inside() const { return !page.id.isEmpty(); }
    bool more() const { return page.more; }
    bool loading() const { return busy; }
    QString error() const { return problem; }

    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : int(page.rows.size()); }
    QHash<int, QByteArray> roleNames() const override { return {{Qt::UserRole, "name"}, {Qt::UserRole + 1, "detail"}}; }
    QVariant data(const QModelIndex &index, int role) const override
    {
        if (!checkIndex(index, CheckIndexOption::IndexIsValid))
            return {};
        const auto &row = page.rows.at(index.row());
        return role == Qt::UserRole ? row.name : role == Qt::UserRole + 1 ? row.detail : QVariant();
    }
    void show(const Page &next)
    {
        beginResetModel();
        page = next;
        endResetModel();
        emit changed();
    }
    void append(const QList<Row> &rows, int offset, bool more)
    {
        if (!rows.isEmpty()) {
            beginInsertRows({}, int(page.rows.size()), int(page.rows.size() + rows.size()) - 1);
            page.rows += rows;
            endInsertRows();
        }
        page.offset = offset;
        page.more = more;
        emit changed();
    }
    void report(bool loading, const QString &error = {})
    {
        busy = loading;
        problem = error;
        emit changed();
    }
    Q_INVOKABLE void ask(const QString &verb, int index = -1, const QString &text = {}) { emit asked(verb, index, text); }

signals:
    void changed();
    void asked(const QString &verb, int index, const QString &text);

private:
    bool busy = false;
    QString problem;
};
