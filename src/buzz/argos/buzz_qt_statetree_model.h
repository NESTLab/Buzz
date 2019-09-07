#ifndef BUZZ_QT_STATETREE_MODEL_H
#define BUZZ_QT_STATETREE_MODEL_H

class CBuzzQTStateTreeModel;
class CBuzzQTStateTreeVariableModel;
class CBuzzQTStateTreeFunctionModel;
class CBuzzController;   

#include <buzz/buzzvm.h>
#include <QAbstractItemModel>
#include <QModelIndex>
#include <QVariant>

/****************************************/
/****************************************/

class CBuzzQTStateTreeModel : public QAbstractItemModel {

   Q_OBJECT

public:

   /**
    * Class constructor.
    */
   CBuzzQTStateTreeModel(CBuzzController* pc_controller,
                         QObject* pc_parent = 0);

   /**
    * Class destructor.
    */
   virtual ~CBuzzQTStateTreeModel();

   /**
    * Returns the index of the item in the model specified by the given row, column and parent index.
    */
   virtual QModelIndex index(int n_row,
                             int n_column,
                             const QModelIndex& c_parent = QModelIndex()) const;

   /**
    * Returns the parent of the model item with the given index.
    * If the item has no parent, an invalid QModelIndex is returned.
    */
   virtual QModelIndex parent(const QModelIndex& c_index) const;

   /**
    * Returns the number of rows under the given parent.
    * When the parent is valid it means that rowCount is returning the number of children of parent.
    */
   virtual int rowCount(const QModelIndex& c_parent = QModelIndex()) const;

   /**
    * Returns the data stored under the given role for the item referred to by the index.
    */
   virtual QVariant data(const QModelIndex& c_index,
                         int n_role) const;

   /**
    * Returns true if parent has any children; otherwise returns false.
    * Implemented here because rowCount() is expensive.
    */
   virtual bool hasChildren(const QModelIndex& c_parent = QModelIndex()) const;

   /**
    * Returns the item flags for the given index.
    */
   virtual Qt::ItemFlags flags(const QModelIndex& c_index) const;

private:

   /** The Buzz controller */
   CBuzzController* m_pcController;
};

/****************************************/
/****************************************/

class CBuzzQTStateTreeVariableModel : public CBuzzQTStateTreeModel {

   Q_OBJECT

public:

   /**
    * Class constructor.
    */
   CBuzzQTStateTreeVariableModel(CBuzzController* pc_controller,
                                 QObject* pc_parent = 0);

   /**
    * Class destructor.
    */
   virtual ~CBuzzQTStateTreeVariableModel() {}

   /**
    * Returns the data for the given role and section in the header with the specified orientation.
    *
    * For horizontal headers, the section number corresponds to the column
    * number. Similarly, for vertical headers, the section number corresponds to
    * the row number.
    */
   virtual QVariant headerData(int n_section,
                               Qt::Orientation e_orientation,
                               int n_role = Qt::DisplayRole) const;

   /**
    * Returns the number of columns for the children of the given parent.
    */
   virtual int columnCount(const QModelIndex& c_parent = QModelIndex()) const;

};

/****************************************/
/****************************************/

class CBuzzQTStateTreeFunctionModel : public CBuzzQTStateTreeModel {

   Q_OBJECT

public:

   /**
    * Class constructor.
    */
   CBuzzQTStateTreeFunctionModel(CBuzzController* pc_controller,
                                 QObject* pc_parent = 0);

   /**
    * Class destructor.
    */
   virtual ~CBuzzQTStateTreeFunctionModel() {}

   /**
    * Returns the data for the given role and section in the header with the specified orientation.
    *
    * For horizontal headers, the section number corresponds to the column
    * number. Similarly, for vertical headers, the section number corresponds to
    * the row number.
    */
   virtual QVariant headerData(int n_section,
                               Qt::Orientation e_orientation,
                               int n_role = Qt::DisplayRole) const;

   /**
    * Returns the number of columns for the children of the given parent.
    */
   virtual int columnCount(const QModelIndex& c_parent = QModelIndex()) const;

};

/****************************************/
/****************************************/

#endif
