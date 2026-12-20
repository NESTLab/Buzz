#ifndef BUZZ_QT_SYNTAX_HIGHLIGHTER_H
#define BUZZ_QT_SYNTAX_HIGHLIGHTER_H

/**
 * @file buzz_qt_syntax_highlighter.h
 * @brief Syntax highlighter of the Buzz editor.
 */

class CBuzzQTSyntaxHighlighter;

#include <QHash>
#include <QRegularExpression>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>

class QTextDocument;

/**
 * Syntax highlighter for Buzz scripts.
 */
class CBuzzQTSyntaxHighlighter : public QSyntaxHighlighter {

   Q_OBJECT

public:

   /**
    * Creates the highlighter for a document.
    * @param pc_text The document to highlight.
    */
   CBuzzQTSyntaxHighlighter(QTextDocument* pc_text);
   virtual ~CBuzzQTSyntaxHighlighter() {}

protected:

   /**
    * Highlights one line of a script.
    * Qt calls it for each line that changes. It colors the keywords, the
    * function calls, the table names (before a dot), the strings in single
    * or double quotes, and the comments (from # to the end of the line).
    * @param str_text The text of the line.
    */
   virtual void highlightBlock(const QString& str_text);

   /**
    * Finds the first quote (single or double) at or after a position.
    * @param str_text The text.
    * @param pn_start_idx In: the position where to start. Out: the
    * position of the quote, if one is found.
    * @param pc_delim Out: the quote character, or '\0' if none is found.
    * @return false if the start position is past the end of the text;
    * true otherwise, also when no quote is found.
    */
   bool StringStart(const QString& str_text,
                    int* pn_start_idx,
                    QChar* pc_delim);

private:
      
   struct SHighlightingRule
   {
      QRegularExpression Pattern;
      QTextCharFormat Format;
   };
   QVector<SHighlightingRule> m_vecHighlightingRules;

   QTextCharFormat m_cKeywordFormat;
   QTextCharFormat m_cCommentFormat;
   QTextCharFormat m_cStringFormat;
   QTextCharFormat m_cFunctionFormat;
   QTextCharFormat m_cTableFormat;
};

#endif
