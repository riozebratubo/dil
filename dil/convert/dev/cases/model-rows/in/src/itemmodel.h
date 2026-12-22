#pragma once
#include <QAbstractListModel>
#include <QList>
#include "item.h"

class ItemModel : public QAbstractListModel {
    Q_OBJECT
public:
    enum Roles { TitleRole = Qt::UserRole + 1, CountRole, DoneRole, RatioRole, LabelRole };
    explicit ItemModel(QObject* parent = nullptr);
    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
private:
    QList<Item> m_items;
};
