#include "itemmodel.h"

ItemModel::ItemModel(QObject* parent) : QAbstractListModel(parent) {}

int ItemModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : m_items.size();
}

QHash<int, QByteArray> ItemModel::roleNames() const
{
    return {
        {TitleRole, "title"},
        {CountRole, "count"},
        {DoneRole, "done"},
        {RatioRole, "ratio"},
        {LabelRole, "label"},
    };
}

QVariant ItemModel::data(const QModelIndex& index, int role) const
{
    const Item& item = m_items.at(index.row());
    switch (role) {
    case TitleRole: return item.title;
    case CountRole: return item.count;
    case DoneRole: return item.done;
    case RatioRole: return item.ratio;
    case LabelRole: return QStringLiteral("%1 (%2)").arg(item.title).arg(item.count);
    }
    return {};
}
