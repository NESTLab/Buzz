#ifndef BUZZ_QT_STATETREE_ITEM_H
#define BUZZ_QT_STATETREE_ITEM_H

#include <buzz/buzzvm.h>

#include <QAbstractItemModel>
#include <QModelIndex>
#include <QVariant>

class CBuzzQTStateTreeItem {

public:

   /**
    * Class constructor.
    */
   CBuzzQTStateTreeItem(QList<QVariant>& list_data = QList<QVariant>(),
                        CBuzzQTStateTreeItem* pc_parent = 0);

   /**
    * Class destructor.
    */
   ~CBuzzQTStateTreeItem();

   /**
    * Returns the parent item.
    */
   CBuzzQTStateTreeItem* GetParent();

   /**
    * Returns a child.
    * Returns null if this item has no children.
    */
   CBuzzQTStateTreeItem* GetChild(size_t un_idx);

   /**
    * Adds a child to this item.
    */
   void AddChild(CBuzzQTStateTreeItem* pc_child);

   /**
    * Removes a child from this item.
    */
   void RemoveChild(CBuzzQTStateTreeItem* pc_child);

   /**
    * Returns the number of children in this item.
    */
   size_t GetNumChildren() const;

   /**
    * Sorts the children by symbol name.
    */
   void SortChildren();

   /**
    * Returns the data associated to this item.
    */
   QVariant GetData(int n_col) const;

   /**
    * Returns the row associated to this item.
    */
   int GetRow();

private:

   /** Data in format wanted by Qt */
   QList<QVariant> m_listData;

   /** Parent item */
   CBuzzQTStateTreeItem* m_pcParent;

   /** Children items */
   QList<CBuzzQTStateTreeItem*> m_listChildren;

};

#endif
