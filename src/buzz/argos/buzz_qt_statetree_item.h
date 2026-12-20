#ifndef BUZZ_QT_STATETREE_ITEM_H
#define BUZZ_QT_STATETREE_ITEM_H

/**
 * @file buzz_qt_statetree_item.h
 * @brief Item of the tree that shows the state of a robot.
 */

class CBuzzQTStateTreeItem;

#include <QList>
#include <QVariant>

/**
 * An item of the tree that shows the state of a robot.
 * It has a value for each column and a list of children. It owns its
 * children: the destructor deletes them.
 */
class CBuzzQTStateTreeItem {

public:

   /**
    * Creates an item with no data.
    * The item does not add itself to the children of its parent: call
    * AddChild() on the parent.
    * @param pc_parent The parent item, or NULL for the root.
    */
   CBuzzQTStateTreeItem(CBuzzQTStateTreeItem* pc_parent = 0);

   /**
    * Creates an item with data.
    * The item does not add itself to the children of its parent: call
    * AddChild() on the parent.
    * @param list_data The value of each column.
    * @param pc_parent The parent item, or NULL for the root.
    */
   CBuzzQTStateTreeItem(QList<QVariant>& list_data,
                        CBuzzQTStateTreeItem* pc_parent = 0);
   ~CBuzzQTStateTreeItem();

   /**
    * Returns the parent item.
    * @return The parent item, or NULL for the root.
    */
   CBuzzQTStateTreeItem* GetParent();

   /**
    * Returns a child.
    * @param un_idx The position of the child.
    * @return The child, or NULL if there is no child at that position.
    */
   CBuzzQTStateTreeItem* GetChild(size_t un_idx);

   /**
    * Adds a child at the end of the list.
    * The item becomes the owner of the child.
    * @param pc_child The child.
    */
   void AddChild(CBuzzQTStateTreeItem* pc_child);

   /**
    * Removes a child from the list.
    * The child is not deleted.
    * @param pc_child The child.
    */
   void RemoveChild(CBuzzQTStateTreeItem* pc_child);

   /**
    * Returns the number of children.
    * @return The number of children.
    */
   size_t GetNumChildren() const;

   /**
    * Sorts the children by the value of their first column, recursively.
    * Two numbers are compared by value; other values are compared as
    * strings, ignoring case.
    */
   void SortChildren();

   /**
    * Returns the value of a column.
    * @param n_col The column.
    * @return The value, or an invalid QVariant if there is no such column.
    */
   QVariant GetData(int n_col) const;

   /**
    * Returns the position of this item among the children of its parent.
    * @return The position, or 0 for the root.
    */
   int GetRow();

private:

   QList<QVariant> m_listData;
   CBuzzQTStateTreeItem* m_pcParent;
   QList<CBuzzQTStateTreeItem*> m_listChildren;

};

#endif
