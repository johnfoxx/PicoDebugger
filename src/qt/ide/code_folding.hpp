#pragma once

#include <QMap>
#include <QTextBlock>

namespace picoide {

class CodeFolding {
public:
    explicit CodeFolding(QTextDocument& document) : document_(document) {}
    void rebuild();
    int headerFor(int line) const;
    int hiddenLines(int header) const;
    bool covers(int header, int line) const;
    bool toggle(int header);
    void reveal(int line);
    void expandAll();
private:
    struct Range { QTextBlock first, last; bool collapsed; };
    QTextDocument& document_;
    QMap<int, Range> ranges_;
    void applyVisibility();
};

}
