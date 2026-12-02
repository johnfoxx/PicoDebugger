#pragma once

#include "language_service.hpp"
#include "text_search.hpp"
#include "code_folding.hpp"
#include <QPlainTextEdit>
#include <QTimer>
#include <vector>

class QCompleter;
class QStandardItemModel;

namespace picoide {

class CodeSyntax;
struct Problem {
    QString path;
    int line = 0;
    int column = 0;
    int endLine = 0;
    int endColumn = 0;
    int severity = 1;
    QString message, source, code;
    QStringList related;
};

class CodeEditor : public QPlainTextEdit {
public:
    CodeEditor(const Language& language, QWidget* parent);
    void showCompletions(const QJsonArray& items);
    void showProblems(const std::vector<Problem>& problems);
    void showSemanticTokens(SemanticLines lines);
    void goTo(int line, int column);
    void revealDebugLine(int line);
    void setDebugLines(int executionLine, int selectionLine);
    QString sourceText() const;
    void setSearchHighlights(std::vector<TextRange> ranges);
    void applySearchEdit(const TextEdit& edit);
    void toggleLineComment();
    bool canAutoIndent() const { return (syntax_ == Highlight::C || syntax_ == Highlight::Cpp) && !isReadOnly(); }
    void autoIndent();
    void navigateSymbol(SymbolAction action);
    void toggleCurrentFold();
    void expandAllFolds();
    void toggleFoldAt(int y);
    QString gutterToolTip(int x, int y) const;
    std::function<void()> completionRequested;
    std::function<void(SymbolAction, int, int)> symbolRequested;
    std::function<void()> counterpartRequested;
    std::function<void()> focused;
    int gutterWidth() const;
    void paintGutter(QPaintEvent* event);

protected:
    void changeEvent(QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    bool viewportEvent(QEvent* event) override;

private:
    QWidget* gutter_;
    QCompleter* completer_;
    QStandardItemModel* suggestions_;
    CodeSyntax* highlighter_ = nullptr;
    CodeFolding folding_;
    QTimer foldingUpdate_;
    std::vector<Problem> problems_;
    QHash<int, int> firstDiagnostic_;
    std::vector<TextRange> searchHighlights_;
    QTextCursor hoveredDefinition_, clickedDefinition_;
    QTimer definitionFeedback_;
    int executionLine_ = 0;
    int selectionLine_ = 0;
    Highlight syntax_;
    void updateGutter();
    int foldColumn() const;
    int gutterLine(int y) const;
    void toggleFold(int header);
    void shiftIndentation(bool outdent);
    void applyIndentation(QTextBlock first, const std::vector<QString>& prefixes);
    void applyCompletion(const QJsonObject& item);
    void decorate();
    QTextCursor symbolAt(const QPoint& position) const;
    void setHoveredDefinition(const QTextCursor& symbol);
    QTextCursor rangeCursor(int line, int column, int endLine, int endColumn) const;
};

}
