#ifndef BUZZ_QT_FIND_DIALOG_H
#define BUZZ_QT_FIND_DIALOG_H

/**
 * @file buzz_qt_find_dialog.h
 * @brief Find and replace dialog of the Buzz editor.
 */

class CBuzzQTFindDialog;

#include <QDialog>

class QCheckBox;
class QDialogButtonBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QPushButton;

/**
 * Dialog to find text in a script.
 * It has a text field and the options "Match case" and "Search from start".
 * The "More" button shows the options "Whole words", "Search backward" and
 * "Search selection".
 */
class CBuzzQTFindDialog : public QDialog {

   Q_OBJECT

public:

   /**
    * Creates the dialog.
    * @param parent The parent widget.
    */
   CBuzzQTFindDialog(QWidget *parent = 0);

private:

   QLabel* m_pcLabel;
   QLineEdit* m_pcLineEdit;
   QCheckBox* m_pcCaseCheckBox;
   QCheckBox* m_pcFromStartCheckBox;
   QCheckBox* m_pcWholeWordsCheckBox;
   QCheckBox* m_pcSearchSelectionCheckBox;
   QCheckBox* m_pcBackwardCheckBox;
   QDialogButtonBox* m_pcButtonBox;
   QPushButton* m_pcFindButton;
   QPushButton* m_pcMoreButton;
   QWidget* m_pcExtension;

};

#endif
