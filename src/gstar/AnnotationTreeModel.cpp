/*-----------------------------------------------------------------------------
 * Copyright (c) 2013, UChicago Argonne, LLC
 * See LICENSE file.
 *---------------------------------------------------------------------------*/

#include "gstar/AnnotationTreeModel.h"

#include "gstar/Annotation/AbstractGraphicsItem.h"
#include "gstar/Annotation/EmptyGraphicsItem.h"
#include "AnnotationProperty.h"

#include <QFont>
#include <QItemSelectionModel>
#include <QPointF>
#include <QStringList>

using namespace gstar;

//---------------------------------------------------------------------------

AnnotationTreeModel::AnnotationTreeModel(QObject* parent) : QAbstractItemModel(parent)
{

   m_root = new EmptyGraphicsItem();
   m_root->appendProperty(new AnnotationProperty("", "Items"));

}

//---------------------------------------------------------------------------

AnnotationTreeModel::~AnnotationTreeModel()
{  
   if (m_root != nullptr)
   {
      delete m_root;
      m_root = nullptr;
   }

}

//---------------------------------------------------------------------------

QModelIndex AnnotationTreeModel::appendNode(AbstractGraphicsItem* item)
{

   QString displayName = item->displayName();
   if (m_groups.contains(item->classId()) == false)
   {
      createGroup(item);
   }
   AbstractGraphicsItem* groupRoot = m_groups[item->classId()];

   int row;

   m_groupsCnt[item->classId()]++;
   if (false == item->propertyValue(DEF_STR_DISPLAY_NAME).isValid())
   {
       QString dName = QString("%1_%2")
           .arg(displayName)
           .arg(m_groupsCnt[item->classId()]);
       item->prependProperty(new AnnotationProperty(DEF_STR_DISPLAY_NAME, dName));
   }

   item->setParent(groupRoot);

   row = groupRoot->childCount();
  // QModelIndex rIndex = index(0, 0, QModelIndex());
   QModelIndex gIndex = index(groupRoot->row(), 0, QModelIndex());

   beginInsertRows(gIndex, row, row);

   connect(item, &AbstractGraphicsItem::viewUpdated, this, &AnnotationTreeModel::refreshModel);

   groupRoot->appendChild(item);

   endInsertRows();

   return gIndex;

}

//---------------------------------------------------------------------------

void AnnotationTreeModel::calculate()
{

   recursiveCalculate(m_root);

}

//---------------------------------------------------------------------------

int AnnotationTreeModel::columnCount(const QModelIndex& parent) const
{

   AbstractGraphicsItem* pItem;

   if(parent.isValid())
   {
      pItem = static_cast<AbstractGraphicsItem*>(parent.internalPointer());
   }
   else
   {
      pItem = m_root;
   }

   return pItem->columnCount();

}

//---------------------------------------------------------------------------

AbstractGraphicsItem* AnnotationTreeModel::createGroup(AbstractGraphicsItem* item)
{

   QList<AnnotationProperty*> pList = item->properties();

   AbstractGraphicsItem* groupRoot = new EmptyGraphicsItem();
   groupRoot->setParent(m_root);
   groupRoot->appendProperty(new AnnotationProperty("", item->displayName()));

   foreach (AnnotationProperty* prop, pList)
   {
      groupRoot->appendProperty(new AnnotationProperty("", prop->getName()));
   }

   //root index
   int row = m_root->childCount();
   //QModelIndex rIndex = index(0, 0, QModelIndex());
   beginInsertRows(QModelIndex(), row, row);
   
   m_groupsCnt[item->classId()] = 0;
   m_groups[item->classId()] = groupRoot;
   m_root->appendChild(groupRoot);

   endInsertRows();

   int rootCount = m_root->properties().count();
   int pCount = pList.count() + 1;
   if (pCount > rootCount)
   {
      int nDiff = pCount - rootCount;
      beginInsertColumns(QModelIndex(), 0, nDiff - 1);
      for (int i = 0; i < nDiff; i++)
      {
         m_root->appendProperty(new AnnotationProperty("",""));
      }
      endInsertColumns();
   }

   return groupRoot;

}

//---------------------------------------------------------------------------

QVariant AnnotationTreeModel::data(const QModelIndex& index, int role) const
{

    if (!index.isValid())
    {
        return QVariant();
    }

    AbstractGraphicsItem* item = static_cast<AbstractGraphicsItem*>(index.internalPointer());

    // Same guards flags() and parent() carry. A view or selection model can
    // still hold an index whose internalPointer() was freed by a removal, and
    // data() is reached from the next repaint.
    if (item == nullptr)
    {
        return QVariant();
    }

    if (m_root->hasChild(item) == false)
    {
        return QVariant();
    }

    QVariant var = item->data(index.row(), index.column());

    if(role == Qt::FontRole)
    {
        if (item->parent() == m_root)
        {
            QFont font;
            font.setBold(true);
            return font;
        }
    }
    else if (role == Qt::DecorationRole)
    {
        if (var.typeId() == QMetaType::QColor)
        {
            return QColor(var.toString());
        }
        else if (var.typeId() == QMetaType::QIcon)
        {
            return var.value<QIcon>();
        } 
    }
    else if ( role == Qt::CheckStateRole  )
    {
        if (var.typeId() == QMetaType::Bool)
        {
            Qt::CheckState eChkState = ( item->data(index.row(), index.column() ).toBool() ) ? Qt::Checked : Qt::Unchecked;
            return eChkState;
        }
    }
    else if (role == Qt::DisplayRole || role == Qt::EditRole)
    {
        //this stops the color variants from displaying the color as
        // a hex value in the tree
        QVariant var = item->data(index.row(), index.column());
        if (var.typeId() == QMetaType::QColor || var.typeId() == QMetaType::Bool || var.typeId() == QMetaType::QIcon )
        {
            return QVariant();
        }
        return var;
    }

    return QVariant();

}

//---------------------------------------------------------------------------

 bool AnnotationTreeModel::setData(const QModelIndex& index, const QVariant& value, int role)
 {
    bool changed  = false;
   if (value.typeId() == QMetaType::QString)
   {
      QString sValue = value.toString();
      if (sValue.length() < 1)
      {
         return false;
      }
   }

   if (!index.isValid())
   {
      return false;
   }

   AbstractGraphicsItem* item = static_cast<AbstractGraphicsItem*>(index.internalPointer());

   QVariant var = item->data(index.row(), index.column());

   if (item->parent() == m_root)
   {
      return false;
   }

    if ( role == Qt::CheckStateRole && var.typeId() == QMetaType::Bool)
    {
        Qt::CheckState eChecked = static_cast< Qt::CheckState >( value.toInt() );
        bool bNewValue = eChecked == Qt::Checked;
        changed = item->setData( index, bNewValue );
    }
    else if(role == Qt::EditRole)
    {
        changed = item->setData(index, value);
    }
    if (changed)
        emit dataChanged(index, index);

    return changed;

}

//---------------------------------------------------------------------------

QModelIndex AnnotationTreeModel::duplicateNode(const QModelIndex& index)
{

   if (index.isValid() == false)
      return QModelIndex();

   AbstractGraphicsItem* item = static_cast<AbstractGraphicsItem*>
         (index.internalPointer());

   if (item == nullptr)
      return QModelIndex();

   AbstractGraphicsItem* pItem = item->parent();

   if (pItem == m_root)
   {
      return QModelIndex();
   }


   AbstractGraphicsItem* newItem = item->duplicate();
   newItem->updateView();
   QModelIndex pIndex = appendNode(newItem);
   if (pIndex.isValid())
   {
       const QAbstractItemModel* mmodel = pIndex.model();
       if (mmodel != nullptr)
       {
           // newItem->row() is its row inside the group that appendNode()
           // returned, so it has to be resolved against pIndex. Resolving it
           // against the implicit root parent returned whatever top level group
           // happened to sit at that row, and the caller then selected it.
           QModelIndex cIndex = mmodel->index(newItem->row(), 0, pIndex);

           return cIndex;
       }
   }

   return QModelIndex();
}

//---------------------------------------------------------------------------

Qt::ItemFlags AnnotationTreeModel::flags(const QModelIndex& index) const
{

   // Check for valid index
   if (!index.isValid())
      return Qt::NoItemFlags;

   // Get desired index
   int c = index.column();

   // Invalid column
   if (c < 0 || c >= columnCount(QModelIndex()))
   {
      return Qt::NoItemFlags;
   }

   if (m_root->childCount() == 0)
   {
        return Qt::NoItemFlags;
   }

   AbstractGraphicsItem* item = static_cast<AbstractGraphicsItem*>(index.internalPointer());

   if (item == nullptr)
   {
       return Qt::NoItemFlags;
   }

   if (m_root->hasChild(item) == false)
   {
       return Qt::NoItemFlags;
   }

   if (item->parent() == m_root || item == m_root)
   {
      return Qt::ItemIsSelectable | Qt::ItemIsEnabled;
   }

   return item->displayFlags(index.row(), index.column());

}

//---------------------------------------------------------------------------

QVariant AnnotationTreeModel::headerData(int section,
                                   Qt::Orientation orientation,
                                   int role) const
{

   Q_UNUSED(section);

   // Check this is DisplayRole
   if (role != Qt::DisplayRole)
      return QVariant();

   // Horizontal headers
   if (orientation == Qt::Horizontal)
   {
      /*
      // Headers
      switch (section)
      {
      case AbstractGraphicsItem::NAME:
         return "Dispaly Name";
         break;
      case AbstractGraphicsItem::VALUE:
         return "Value";
         break;
      default:
         return "";
         break;
      }
      */
      return "";
   }

   // Return empty variant
   return QVariant();

}

//---------------------------------------------------------------------------

QModelIndex AnnotationTreeModel::index(int row,
                                 int column,
                                 const QModelIndex& parent) const
{

   //if (!hasIndex(row, column, parent))
   //   return QModelIndex();

   AbstractGraphicsItem* parentItem = nullptr;

   if (!hasIndex(row, column, parent))
   {
       return QModelIndex();
   }
   if (m_root->childCount() < 1)
   {
      return QModelIndex();
   }

   if(!parent.isValid())
   {
      parentItem = m_root;
   }
   else
   {
      parentItem = static_cast<AbstractGraphicsItem*>(parent.internalPointer());
   }

   if (parentItem == nullptr)
   {
      return QModelIndex();
   }

   if (parentItem->childCount() < row)
   {
      return QModelIndex();
   }

   AbstractGraphicsItem* childItem = parentItem->child(row);

   if (childItem)
   {
      return createIndex(row, column, childItem);
   }
   else
   {
      return QModelIndex();
   }

}

//---------------------------------------------------------------------------

bool AnnotationTreeModel::insertRows(int row,
                               int count,
                               const QModelIndex& parent)
{

   // Mark unused
   Q_UNUSED(row);
   Q_UNUSED(parent);
   Q_UNUSED(count);

   // Check bounds

   // Indicate beginning of insert
//   beginInsertRows(QModelIndex(), row, row + count - 1);

//   AbstractGraphicsItem* newItem = new AbstractGraphicsItem(m_root);
//   m_root->appendChild(newItem);

   // Indicate end of insert
//   endInsertRows();

   // Return true
   return true;

}

//---------------------------------------------------------------------------

QModelIndex AnnotationTreeModel::getRootModelIndex()const
{
    return createIndex(0, 0, m_root);
}

//---------------------------------------------------------------------------

QModelIndex AnnotationTreeModel::parent(const QModelIndex& index)const
{

    AbstractGraphicsItem* childItem = nullptr;

    if (index.isValid())
    {
        childItem = static_cast<AbstractGraphicsItem*>(index.internalPointer());
    }

   if (childItem == m_root || childItem == nullptr)
   {
       return QModelIndex();
   }

   if (m_root->hasChild(childItem) == false)
   {
      return QModelIndex();
   }

   AbstractGraphicsItem* parentItem = childItem->parent();

   if (parentItem == m_root || parentItem == nullptr)
   {
      return QModelIndex();
   }

   return createIndex(parentItem->row(), 0, parentItem);

}

//---------------------------------------------------------------------------

void AnnotationTreeModel::recursiveCalculate(AbstractGraphicsItem* pItem)
{

   foreach(AbstractGraphicsItem* item , pItem->childList())
   {
      item->calculate();
      recursiveCalculate(item);
   }

}

//---------------------------------------------------------------------------

void AnnotationTreeModel::refreshModel(AbstractGraphicsItem* item)
{

   QModelIndex left = createIndex(item->row(), 0, item);
   QModelIndex right = createIndex(item->row(), item->columnCount(), item);
   emit dataChanged(left, right);

}

//---------------------------------------------------------------------------

void AnnotationTreeModel::clearAll()
{
    // Wiping the whole tree invalidates every index at once, so announce it as
    // a reset. A sequence of removeRows() calls leaves any index a view or
    // selection model still holds pointing at freed nodes; beginResetModel()
    // makes Qt drop even persistent indexes.
    beginResetModel();
    while (m_root->childCount() > 0)
    {
        AbstractGraphicsItem* item = m_root->child(0);
        m_root->removeChildAt(0);
        delete item;
    }
    m_groups.clear();
    m_groupsCnt.clear();
    endResetModel();
}

//---------------------------------------------------------------------------

bool AnnotationTreeModel::removeRow(int row,
                              const QModelIndex& parent)
{

   int count = 1;

   if (m_root->childCount() < 1)
      return false;

   if (parent.isValid() == false)
      return false;

   AbstractGraphicsItem* item =
           static_cast<AbstractGraphicsItem*>(parent.internalPointer());

   if (item == nullptr)
   {
       return false;
   }

   if (m_root->hasChild(item) == false)
      return false;

   AbstractGraphicsItem* pItem = item->parent();

   if (pItem == nullptr)
   {
       return false;
   }

    //check if group is being deleted
   
    if (pItem == m_root)
    {
        // Removing a whole group is two structural changes under two different parents: the
        // children go away under the group, then the group row goes away under the root. They
        // need separate begin/endRemoveRows pairs. Announcing only the first one left the views
        // and the selection model holding persistent indexes to the freed group node, which they
        // later dereference through QModelIndex::internalPointer().
        const int groupRow = item->row();
        if (groupRow < 0)
        {
            return false;
        }

        // The group node is an EmptyGraphicsItem, so its own classId() is not the roi classId
        // that keys m_groups. Look the key up by value instead of reading it off a child, which
        // leaves a stale m_groups entry pointing at freed memory when the group is already empty.
        QString classIdName = m_groups.key(item);

        count = item->childCount();
        if (count > 0)
        {
            const QModelIndex groupIndex = index(groupRow, 0, QModelIndex());
            beginRemoveRows(groupIndex, 0, count - 1);
            for (int i = count - 1; i >= 0; i--)
            {
                AbstractGraphicsItem* cItem = item->child(0);
                if (cItem != nullptr)
                {
                    if (classIdName.isEmpty())
                    {
                        classIdName = cItem->classId();
                    }
                    item->removeChildAt(0);
                    delete cItem;
                }
            }
            endRemoveRows();
        }

        beginRemoveRows(QModelIndex(), groupRow, groupRow);
        m_root->removeChildAt(groupRow);
        m_groups.remove(classIdName);
        delete item;
        endRemoveRows();

        emit deleteAll(classIdName);
    }
    else
    {
        row = item->row();

        if(row < 0 || row > (pItem->childCount() - 1))
        {
            return false;
        }

        // Indicate beginning of removal
        const int groupRow = pItem->row();
        QModelIndex parentIndex = index(groupRow, 0, QModelIndex());
        beginRemoveRows(parentIndex, row, row + count - 1);

        pItem->removeChildAt(row);
        QString classIdName = item->classId();

        QVariant name_var = item->propertyValue(DEF_STR_DISPLAY_NAME);
        if (name_var.isValid())
        {
            emit deletedNode(classIdName, name_var.toString());
        }
        delete item;
        // Indicate end of removal
        endRemoveRows();

        // Dropping the group that just went empty is a second structural change, this time under
        // the root, so it needs its own pair. Folding it into the one above left the views with
        // persistent indexes to the freed group node.
        if (pItem->childCount() == 0 && groupRow > -1)
        {
            beginRemoveRows(QModelIndex(), groupRow, groupRow);
            m_root->removeChildAt(groupRow);
            m_groups.remove(classIdName);
            delete pItem;
            endRemoveRows();
        }
    }
    return true;

}

//---------------------------------------------------------------------------

bool AnnotationTreeModel::removeRows(int row,
                               int count,
                               const QModelIndex& parent)
{
   if (parent.isValid() == false)
      return false;

   AbstractGraphicsItem* pItem =
           static_cast<AbstractGraphicsItem*>(parent.internalPointer());

   if (pItem == nullptr)
   {
       return false;
   }
   if (row < 0 || (row + count) > pItem->childCount())
   {
      return false;
   }

   // Each row being dropped may itself be a group with children. Deleting it
   // runs ~AbstractGraphicsItem -> clearChildren(), which frees those children
   // too, so they need their own begin/endRemoveRows pair under the group -
   // otherwise views and the selection model keep persistent indexes to freed
   // nodes and dereference them through internalPointer() on the next repaint.
   // This mirrors what removeRow() does for the same case.
   for (int i = row + count - 1; i >= row; i--)
   {
       AbstractGraphicsItem* dItem = pItem->child(i);
       if (dItem == nullptr)
       {
           continue;
       }
       const int childCount = dItem->childCount();
       if (childCount > 0)
       {
           const QModelIndex groupIndex = index(i, 0, parent);
           beginRemoveRows(groupIndex, 0, childCount - 1);
           for (int c = childCount - 1; c >= 0; c--)
           {
               AbstractGraphicsItem* cItem = dItem->child(0);
               if (cItem != nullptr)
               {
                   dItem->removeChildAt(0);
                   delete cItem;
               }
           }
           endRemoveRows();
       }
   }

   // Indicate beginning of removal, under the real parent rather than the root.
   beginRemoveRows(parent, row, row + count - 1);

   for (int i = row + count - 1; i >= row; i--)
   {
       AbstractGraphicsItem* dItem = pItem->child(row);
       pItem->removeChildAt(row);
       delete dItem;
   }

   // Indicate end of removal
   endRemoveRows();

   return true;

}

//---------------------------------------------------------------------------

int AnnotationTreeModel::rowCount(const QModelIndex& parent) const
{

   AbstractGraphicsItem *parentItem;
   if (parent.column() > 0)
      return 0;

   if (!parent.isValid())
   {
      parentItem = m_root;
   }
   else
   {
      parentItem = static_cast<AbstractGraphicsItem*>(parent.internalPointer());
   }

   return parentItem->childCount();

}

//---------------------------------------------------------------------------
//---------------------------------------------------------------------------
