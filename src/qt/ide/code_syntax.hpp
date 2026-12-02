#pragma once

#include "language_service.hpp"
#include <QSyntaxHighlighter>
#include <QTextBlock>
#include <QVector>

namespace picoide {

class CodeSyntax : public QSyntaxHighlighter {
public:
    CodeSyntax(Highlight language, QTextDocument* document);
    static QVector<int> braces(const QTextBlock& block);
    void setSemanticTokens(SemanticLines lines);
protected:
    void highlightBlock(const QString& text) override;
private:
    Highlight language_;
    SemanticLines semantic_;
    QHash<int, QTextBlock> semanticBlocks_;
    int nextState_ = 0;
    void highlightComment(const QString& text, int start, int end, bool documentation);
};

}
