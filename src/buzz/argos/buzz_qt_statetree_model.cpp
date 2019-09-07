#include "buzz_qt_statetree_model.h"
#include "buzz_controller.h"

using namespace argos;

/****************************************/
/****************************************/

CBuzzQTStateTreeModel::CBuzzQTStateTreeModel(CBuzzController* pc_controller,
                                             QObject* pc_parent) :
   QAbstractItemModel(pc_parent),
   m_pcController(pc_controller) {
}

/****************************************/
/****************************************/

CBuzzQTStateTreeModel::~CBuzzQTStateTreeModel() {
   delete m_pcDataRoot;
}

/****************************************/
/****************************************/

QModelIndex CBuzzQTStateTreeModel::index(int n_row,
                                         int n_column,
                                         const QModelIndex& c_parent) const {
   /* Make sure index is valid */
   if(!hasIndex(n_row, n_column, c_parent)) return QModelIndex();
   /* Get item corresponding to the given parent */
   // TODO
   /* Return child at index n_row */
   // TODO
}

/****************************************/
/****************************************/

QModelIndex CBuzzQTStateTreeModel::parent(const QModelIndex& c_index) const {
   /* Make sure index is valid */
   if (!c_index.isValid()) return QModelIndex();
   /* Get current item */
   // TODO
   /* Return its parent */
   // TODO
}

/****************************************/
/****************************************/

int CBuzzQTStateTreeModel::rowCount(const QModelIndex& c_parent) const {
   /* Only first column has children */
   if(c_parent.column() > 0) return 0;
   /* Return number of children */
   // TODO
}

/****************************************/
/****************************************/

int CBuzzQTStateTreeModel::columnCount(const QModelIndex& c_parent) const {
   return 2;
}

/****************************************/
/****************************************/

QVariant CBuzzQTStateTreeModel::data(const QModelIndex& c_index,
                                     int n_role) const {
   /* Make sure the index is valid */
   if(!c_index.isValid()) return QVariant();
   /* Only display role is supported */
   if(n_role != Qt::DisplayRole) return QVariant();
   /* Return data corresponding to the item */
   // TODO
}

/****************************************/
/****************************************/

bool CBuzzQTStateTreeModel::hasChildren(const QModelIndex& c_parent) const {
   /* Make sure the index is valid */
   if(!c_index.isValid()) return QVariant();
   /* Return true or false depending on whether the item has children */
}

/****************************************/
/****************************************/

Qt::ItemFlags CBuzzQTStateTreeModel::flags(const QModelIndex& c_index) const {
   /* Make sure the index is valid */
   if (!c_index.isValid()) return 0;
   /* The only thing you can do with an item is display it */
   return Qt::ItemIsEnabled;
}

/****************************************/
/****************************************/

CBuzzQTStateTreeVariableModel::CBuzzQTStateTreeVariableModel(CBuzzController* pc_controller,
                                                             QObject* pc_parent) :
   CBuzzQTStateTreeModel(pc_controller,
                         pc_parent) {
}

/****************************************/
/****************************************/

QVariant CBuzzQTStateTreeVariableModel::headerData(int n_section,
                                                   Qt::Orientation e_orientation,
                                                   int n_role) const {
   if(e_orientation != Qt::Horizontal ||
      n_role != Qt::DisplayRole ||
      n_section > 1) {
      return QVariant();
   }
   else {
      return n_section == 0 ? tr("Variable") : tr("Value");
   }
}

/****************************************/
/****************************************/

int CBuzzQTStateTreeVariableModel::columnCount(const QModelIndex&) const {
   return 2;
}

/****************************************/
/****************************************/

CBuzzQTStateTreeFunctionModel::CBuzzQTStateTreeFunctionModel(CBuzzController* pc_controller,
                                                             QObject* pc_parent) :
   CBuzzQTStateTreeModel(pc_controller,
                         pc_parent) {}

/****************************************/
/****************************************/

QVariant CBuzzQTStateTreeFunctionModel::headerData(int n_section,
                                                   Qt::Orientation e_orientation,
                                                   int n_role) const {
   if(e_orientation != Qt::Horizontal ||
      n_role != Qt::DisplayRole ||
      n_section > 1) {
      return QVariant();
   }
   else {
      return n_section == 0 ? tr("Function") : tr("Documentation");
   }
}

/****************************************/
/****************************************/

int CBuzzQTStateTreeFunctionModel::columnCount(const QModelIndex&) const {
   return 2;
}

/****************************************/
/****************************************/
