#ifndef BUZZ_QT_STATETREE_MODEL_H
#define BUZZ_QT_STATETREE_MODEL_H

/**
 * @file buzz_qt_statetree_model.h
 * @brief Model of the tree that shows the state of a robot.
 */

class CBuzzQTStateTreeModel;
class CBuzzQTStateTreeVariableModel;
class CBuzzQTStateTreeFunctionModel;
class CBuzzQTStateTreeItem;   
class CBuzzController;   

#include <buzz/buzzvm.h>

#include <QAbstractItemModel>
#include <QModelIndex>
#include <QVariant>

/****************************************/
/****************************************/

/**
 * Qt model of a tree that shows part of the state of a robot.
 * Each refresh rebuilds the tree from the global variables of the VM of
 * the robot. The derived classes choose what to show by implementing
 * ProcessBuzzState().
 */
class CBuzzQTStateTreeModel : public QAbstractItemModel {

   Q_OBJECT

public:

   /**
    * Creates the model.
    * The tree is empty until Refresh() is called.
    * @param pc_controller The controller of the robot.
    * @param b_remove_empty_tables If true, tables with nothing to show are
    * left out of the tree.
    * @param pc_parent The parent Qt object.
    */
   CBuzzQTStateTreeModel(CBuzzController* pc_controller,
                         bool b_remove_empty_tables,
                         QObject* pc_parent = 0);

   virtual ~CBuzzQTStateTreeModel();

   /**
    * Returns the value shown for an item.
    * @param c_index The index of the item.
    * @param n_role The role.
    * @return The value, or an invalid QVariant if the index is not valid or
    * the role is not Qt::DisplayRole.
    */
   virtual QVariant data(const QModelIndex& c_index,
                         int n_role) const;

   /**
    * Returns the flags of an item.
    * The items can't be selected or edited.
    * @param c_index The index of the item.
    * @return Qt::ItemIsEnabled if the index is valid, Qt::NoItemFlags otherwise.
    */
   virtual Qt::ItemFlags flags(const QModelIndex& c_index) const;

   /**
    * Returns the index of a child item.
    * @param n_row The row of the child.
    * @param n_column The column of the child.
    * @param c_parent The index of the parent item; an invalid index means the root.
    * @return The index, or an invalid index if there is no such item.
    */
   virtual QModelIndex index(int n_row,
                             int n_column,
                             const QModelIndex& c_parent = QModelIndex()) const;
      
   /**
    * Returns the index of the parent of an item.
    * @param c_index The index of the item.
    * @return The index, or an invalid index if the parent is the root.
    */
   virtual QModelIndex parent(const QModelIndex& c_index) const;

   /**
    * Returns the number of children of an item.
    * @param c_parent The index of the item; an invalid index means the root.
    * @return The number of children, or 0 if the column of @p c_parent is not 0.
    */
   virtual int rowCount(const QModelIndex& c_parent = QModelIndex()) const;

public slots:

   /**
    * Rebuilds the tree from the current state of the VM, and sorts it.
    */
   void Refresh();

   /**
    * Same as Refresh(). This version can be connected to signals that pass
    * an integer, such as the StepDone(int) signal of ARGoS; the integer is
    * ignored.
    */
   void Refresh(int);

protected:

   /**
    * Adds the items to show to the tree.
    * @param pt_state The VM of the robot.
    * @param pc_item The root item of the tree.
    */
   virtual void ProcessBuzzState(buzzvm_t pt_state,
                                 CBuzzQTStateTreeItem* pc_item) = 0;

protected:

   /** If true, tables with nothing to show are left out of the tree */
   bool m_bRemoveEmptyTables;

private:

   CBuzzController* m_pcController;
   buzzvm_t m_ptState;
   CBuzzQTStateTreeItem* m_pcDataRoot;

};

/****************************************/
/****************************************/

/**
 * Tree model of the global variables of a robot and their values.
 */
class CBuzzQTStateTreeVariableModel : public CBuzzQTStateTreeModel {

   Q_OBJECT

public:

   /**
    * Creates the model.
    * The tree is empty until Refresh() is called.
    * @param pc_controller The controller of the robot.
    * @param b_remove_empty_tables If true, tables with nothing to show are
    * left out of the tree.
    * @param pc_parent The parent Qt object.
    */
   CBuzzQTStateTreeVariableModel(CBuzzController* pc_controller,
                                 bool b_remove_empty_tables,
                                 QObject* pc_parent = 0);

   virtual ~CBuzzQTStateTreeVariableModel() {}

   /**
    * Returns the titles of the columns: "Variable" and "Value".
    * @param n_section The column.
    * @param e_orientation The orientation of the header.
    * @param n_role The role.
    * @return The title, or an invalid QVariant for any other column,
    * orientation or role.
    */
   virtual QVariant headerData(int n_section,
                               Qt::Orientation e_orientation,
                               int n_role = Qt::DisplayRole) const;

   /**
    * Returns the number of columns.
    * @param c_parent Not used.
    * @return 2.
    */
   virtual int columnCount(const QModelIndex& c_parent = QModelIndex()) const;

   /**
    * Adds the global variables of the VM to the tree.
    * Each variable is an item with its name and value. A table is a
    * subtree with an item for each entry. Strings are shown in quotes and
    * user data as "[userdata]". Variables that are nil or closures are not
    * shown, and neither are table entries whose key is not a number or a
    * string.
    * @param pt_state The VM of the robot.
    * @param pc_item The root item of the tree.
    */
   virtual void ProcessBuzzState(buzzvm_t pt_state,
                                 CBuzzQTStateTreeItem* pc_item);
};

/****************************************/
/****************************************/

/**
 * Tree model of the functions of a robot.
 */
class CBuzzQTStateTreeFunctionModel : public CBuzzQTStateTreeModel {

   Q_OBJECT

public:

   /**
    * Creates the model.
    * The tree is empty until Refresh() is called.
    * @param pc_controller The controller of the robot.
    * @param b_remove_empty_tables If true, tables with nothing to show are
    * left out of the tree.
    * @param pc_parent The parent Qt object.
    */
   CBuzzQTStateTreeFunctionModel(CBuzzController* pc_controller,
                                 bool b_remove_empty_tables,
                                 QObject* pc_parent = 0);

   virtual ~CBuzzQTStateTreeFunctionModel() {}

   /**
    * Returns no column titles.
    * @param n_section Not used.
    * @param e_orientation Not used.
    * @param n_role Not used.
    * @return An invalid QVariant.
    */
   virtual QVariant headerData(int n_section,
                               Qt::Orientation e_orientation,
                               int n_role = Qt::DisplayRole) const;

   /**
    * Returns the number of columns.
    * @param c_parent Not used.
    * @return 1.
    */
   virtual int columnCount(const QModelIndex& c_parent = QModelIndex()) const;

   /**
    * Adds the functions of the VM to the tree.
    * Each global closure is an item with its name followed by "()". A
    * global table is a subtree with the closures and tables it holds under
    * string keys.
    * @param pt_state The VM of the robot.
    * @param pc_item The root item of the tree.
    */
   virtual void ProcessBuzzState(buzzvm_t pt_state,
                                 CBuzzQTStateTreeItem* pc_item);
};

/****************************************/
/****************************************/

#endif
