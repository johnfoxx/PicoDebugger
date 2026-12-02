#include "code_folding.hpp"
#include "code_syntax.hpp"

#include <QSet>
#include <QTextDocument>

namespace picoide {

void CodeFolding::rebuild() {
    QSet<int> collapsed;
    bool hadCollapsed = false;
    for (const auto& range : ranges_) {
        if (!range.collapsed) continue;
        hadCollapsed = true;
        if (range.first.isValid()) collapsed.insert(range.first.position());
    }

    QMap<int, Range> ranges;
    QVector<QTextBlock> opened;
    for (auto block = document_.firstBlock(); block.isValid(); block = block.next()) {
        for (const auto brace : CodeSyntax::braces(block)) {
            if (brace > 0) {
                opened.push_back(block);
            } else if (!opened.isEmpty()) {
                const auto first = opened.takeLast();
                if (first != block)
                    ranges.insert(first.blockNumber(), {first, block, collapsed.contains(first.position())});
            }
        }
    }
    ranges_.swap(ranges);
    if (hadCollapsed) applyVisibility();
}

int CodeFolding::headerFor(int line) const {
    auto range = ranges_.upperBound(line);
    while (range != ranges_.cbegin()) {
        --range;
        if (range->last.blockNumber() >= line && range->first.isVisible()) return range.key();
    }
    return -1;
}

int CodeFolding::hiddenLines(int header) const {
    const auto range = ranges_.constFind(header);
    if (range == ranges_.cend()) return -1;
    return range->collapsed ? range->last.blockNumber() - header : 0;
}
bool CodeFolding::covers(int header, int line) const {
    const auto range = ranges_.constFind(header);
    return range != ranges_.cend() && line > header && line <= range->last.blockNumber();
}

bool CodeFolding::toggle(int header) {
    auto range = ranges_.find(header);
    if (range == ranges_.end()) return false;
    range->collapsed = !range->collapsed;
    applyVisibility();
    return true;
}

void CodeFolding::reveal(int line) {
    bool changed = false;
    for (auto range = ranges_.begin(); range != ranges_.end() && range.key() < line; ++range) {
        if (range->collapsed && range->last.blockNumber() >= line) {
            range->collapsed = false;
            changed = true;
        }
    }
    if (changed) applyVisibility();
}

void CodeFolding::expandAll() {
    for (auto& range : ranges_) range.collapsed = false;
    applyVisibility();
}

void CodeFolding::applyVisibility() {
    int hiddenThrough = -1;
    int start = -1, end = 0;
    auto range = ranges_.cbegin();
    for (auto block = document_.firstBlock(); block.isValid(); block = block.next()) {
        const int line = block.blockNumber();
        const bool visible = line > hiddenThrough;
        if (visible != block.isVisible()) {
            block.setVisible(visible);
            block.setLineCount(visible ? 1 : 0);
            if (start < 0) start = block.position();
            end = block.position() + block.length();
        }
        if (range != ranges_.cend() && range.key() == line) {
            if (range->collapsed) hiddenThrough = qMax(hiddenThrough, range->last.blockNumber());
            ++range;
        }
    }
    if (start >= 0) document_.markContentsDirty(start, end - start);
}

}
