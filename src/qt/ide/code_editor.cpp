#include "code_editor.hpp"
#include "code_syntax.hpp"
#include "../source_map.hpp"
#include "../window_theme.hpp"

#include <QAbstractItemView>
#include <QCompleter>
#include <QContextMenuEvent>
#include <QCursor>
#include <QFontDatabase>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QFocusEvent>
#include <QMenu>
#include <QPainter>
#include <QPaintEvent>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QSyntaxHighlighter>
#include <QTextBlock>
#include <QToolTip>
#include <algorithm>
#include <memory>

namespace picoide {
namespace {
constexpr int foldWidth = 53;
class Gutter : public QWidget {
public:
    explicit Gutter(CodeEditor* editor) : QWidget(editor), editor_(editor) { setObjectName("ideEditorGutter"); }
protected:
    void paintEvent(QPaintEvent* event) override { editor_->paintGutter(event); }
    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && event->x() >= width() - foldWidth) editor_->toggleFoldAt(event->y());
    }
    bool event(QEvent* event) override {
        if (event->type() == QEvent::ToolTip) {
            const auto* help = static_cast<QHelpEvent*>(event);
            const auto message = editor_->gutterToolTip(help->pos().x(), help->pos().y());
            if (!message.isEmpty()) {
                QToolTip::showText(help->globalPos(), message, this);
                return true;
            }
        }
        return QWidget::event(event);
    }
private:
    CodeEditor* editor_;
};

int positionIn(const QTextBlock& block, int column) {
    return block.position() + std::max(0, std::min(column, block.length() - 1));
}

constexpr int indentWidth = 4;

QColor diagnosticColor(int severity) {
    switch (severity) {
    case 1: return picoThemeColor("#ff9490");
    case 2: return picoThemeColor("#f1ce80");
    case 3: return picoThemeColor("#83cbde");
    default: return picoThemeColor("#a8afb5");
    }
}

QString diagnosticText(const Problem& problem) {
    const auto origin = (problem.source + " " + problem.code).trimmed();
    return origin.isEmpty() ? problem.message : problem.message + " [" + origin + "]";
}
QString diagnosticDetails(const Problem& problem) {
    return (QStringList{diagnosticText(problem)} + problem.related).join('\n');
}

int indentLength(const QString& line) {
    int length = 0;
    while (length < line.size() && (line[length] == ' ' || line[length] == '\t')) ++length;
    return length;
}

int columnWidth(const QString& text) {
    int column = 0;
    for (const auto ch : text) column += ch == '\t' ? indentWidth - column % indentWidth : 1;
    return column;
}

class CIndentation {
public:
    QString prefix(const QString& line) {
        const bool continues = line.endsWith('\\');
        if (continued_ || continues) {
            continued_ = continues;
            logicalLine_ += continues ? line.left(line.size() - 1) : line;
            if (!continues) {
                scan(logicalLine_);
                logicalLine_.clear();
            }
            return line.left(indentLength(line));
        }
        return scan(line);
    }

private:
    std::vector<QChar> delimiters_;
    QString logicalLine_;
    QString rawEnd_;
    bool comment_ = false, continued_ = false;

    QString scan(const QString& line) {
        int offset = indentLength(line);
        const auto content = line.mid(offset);
        if (!comment_ && rawEnd_.isEmpty() && content.startsWith('#')) return QString();

        const bool insideRaw = !rawEnd_.isEmpty();
        const bool insideComment = comment_;
        if (insideRaw) {
            const auto end = line.indexOf(rawEnd_);
            if (end < 0) return line.left(offset);
            offset = end + rawEnd_.size();
            rawEnd_.clear();
        } else if (insideComment) {
            const auto end = line.indexOf("*/");
            offset = end < 0 ? line.size() : end + 2;
            comment_ = end < 0;
        } else {
            // Closing delimiters align with the line that opened their scope.
            while (offset < line.size()) {
                const auto ch = line[offset];
                if (close(ch)) pop(ch);
                else if (!ch.isSpace()) break;
                ++offset;
            }
        }

        static const QRegularExpression caseLabel(R"(^(?:case\b.*:|default\s*:))");
        int indent = static_cast<int>(delimiters_.size()) * indentWidth;
        if (insideComment && content.startsWith('*')) ++indent;
        if (!insideComment && caseLabel.match(content).hasMatch()) indent = qMax(0, indent - indentWidth);

        static const QRegularExpression tokens(R"c(\b(?:u8|[uUL])?R"([^()\s\\]{0,16})\(|//.*|/\*|"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|["'{}()\[\]])c");
        while (!comment_ && offset < line.size()) {
            const auto match = tokens.match(line, offset);
            if (!match.hasMatch()) break;
            offset = match.capturedEnd();
            const auto token = match.captured();
            if (match.capturedStart(1) >= 0) {
                rawEnd_ = ')' + match.captured(1) + '"';
                const int end = line.indexOf(rawEnd_, offset);
                if (end < 0) break;
                offset = end + rawEnd_.size();
                rawEnd_.clear();
                continue;
            }
            if (token.startsWith("//")) break;
            if (token == "/*") {
                const auto end = line.indexOf("*/", offset);
                if (end < 0) comment_ = true;
                else offset = end + 2;
                continue;
            }
            const auto ch = token.front();
            if (close(ch)) pop(ch);
            else if (ch == '{' || ch == '(' || ch == '[') delimiters_.push_back(ch);
            else if (token.size() == 1) break;
        }
        return insideRaw ? line.left(indentLength(line)) : content.isEmpty() ? QString() : QString(indent, ' ');
    }

    static bool close(QChar ch) { return ch == '}' || ch == ')' || ch == ']'; }
    void pop(QChar ch) {
        const auto opening = ch == '}' ? '{' : ch == ')' ? '(' : '[';
        if (!delimiters_.empty() && delimiters_.back() == opening) delimiters_.pop_back();
    }
};
}

CodeEditor::CodeEditor(const Language& language, QWidget* parent)
    : QPlainTextEdit(parent), gutter_(new Gutter(this)), completer_(new QCompleter(this)),
      suggestions_(new QStandardItemModel(this)), folding_(*document()), syntax_(language.highlight) {
    setObjectName("ideEditor");
    if (syntax_ != Highlight::Plain) {
        highlighter_ = new CodeSyntax(language.highlight, document());
        foldingUpdate_.setSingleShot(true);
        connect(&foldingUpdate_, &QTimer::timeout, this, [this] {
            folding_.rebuild();
            gutter_->update();
            viewport()->update();
        });
        connect(this, &QPlainTextEdit::textChanged, this, [this] {
            showSemanticTokens({});
            foldingUpdate_.start(0);
        });
    }
    auto codingFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    codingFont.setStyleHint(QFont::Monospace);
    codingFont.setFixedPitch(true);
    setFont(codingFont);
    setLineWrapMode(QPlainTextEdit::NoWrap);
    setTabStopDistance(QFontMetricsF(font()).horizontalAdvance(' ') * indentWidth);
    viewport()->setMouseTracking(true);
    completer_->setWidget(this);
    completer_->setModel(suggestions_);
    completer_->setCompletionMode(QCompleter::UnfilteredPopupCompletion);
    connect(completer_, QOverload<const QModelIndex&>::of(&QCompleter::activated), this, [this](const QModelIndex& index) {
        applyCompletion(index.data(Qt::UserRole).toJsonObject());
    });
    connect(this, &QPlainTextEdit::blockCountChanged, this, [this] { updateGutter(); });
    connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect& rect, int dy) {
        if (dy) gutter_->scroll(0, dy);
        else gutter_->update(0, rect.y(), gutter_->width(), rect.height());
        if (rect.contains(viewport()->rect())) updateGutter();
        if (dy && !searchHighlights_.empty()) decorate();
    });
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, [this] {
        if (!textCursor().block().isVisible()) folding_.reveal(textCursor().blockNumber());
        decorate(); gutter_->update();
    });
    connect(this, &QPlainTextEdit::selectionChanged, this, [this] {
        if (textCursor().hasSelection()) completer_->popup()->hide();
    });
    connect(this, &QPlainTextEdit::textChanged, this, [this] {
        if (clickedDefinition_.isNull() && hoveredDefinition_.isNull()) return;
        definitionFeedback_.stop();
        clickedDefinition_ = {};
        setHoveredDefinition({});
        decorate();
    });
    definitionFeedback_.setSingleShot(true);
    connect(&definitionFeedback_, &QTimer::timeout, this, [this] {
        auto symbol = clickedDefinition_;
        clickedDefinition_ = {};
        decorate();
        symbol.setPosition(symbol.selectionStart());
        if (symbolRequested) symbolRequested(SymbolAction::Definition, symbol.blockNumber(), symbol.positionInBlock());
    });
    updateGutter();
    decorate();
}

int CodeEditor::gutterWidth() const {
    return 37 + (highlighter_ ? foldWidth : 0) +
        fontMetrics().horizontalAdvance('9') * QString::number(qMax(10, blockCount())).size();
}

int CodeEditor::foldColumn() const { return gutterWidth() - (highlighter_ ? foldWidth : 0); }

void CodeEditor::updateGutter() {
    if (viewportMargins().left() != gutterWidth()) setViewportMargins(gutterWidth(), 0, 0, 0);
}

void CodeEditor::resizeEvent(QResizeEvent* event) {
    QPlainTextEdit::resizeEvent(event);
    const QRect area = contentsRect();
    gutter_->setGeometry(area.left(), area.top(), gutterWidth(), area.height());
    if (!searchHighlights_.empty()) decorate();
}

void CodeEditor::changeEvent(QEvent* event) {
    QPlainTextEdit::changeEvent(event);
    if (event->type() != QEvent::PaletteChange) return;
    if (highlighter_) {
        const QSignalBlocker redraw(this);
        highlighter_->rehighlight();
        viewport()->update();
    }
    decorate();
    gutter_->update();
}

void CodeEditor::paintGutter(QPaintEvent* event) {
    QPainter painter(gutter_);
    painter.fillRect(event->rect(), palette().color(QPalette::AlternateBase));
    auto block = firstVisibleBlock();
    const int activeLine = textCursor().blockNumber();
    int top = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
    while (block.isValid() && top <= event->rect().bottom()) {
        if (!block.isVisible()) { block = block.next(); continue; }
        const int height = qRound(blockBoundingRect(block).height());
        if (block.isVisible() && top + height >= event->rect().top()) {
            const int line = block.blockNumber() + 1;
            if (line == executionLine_) {
                const int center = top + height / 2;
                painter.setPen(Qt::NoPen);
                painter.setBrush(picoThemeColor("#8ce4d6"));
                painter.drawPolygon(QPolygon({{5, center - 5}, {14, center}, {5, center + 5}}));
            }
            const auto diagnostic = firstDiagnostic_.constFind(line - 1);
            if (diagnostic != firstDiagnostic_.cend()) {
                painter.setPen(Qt::NoPen);
                painter.setBrush(diagnosticColor(problems_[*diagnostic].severity));
                painter.drawEllipse(QPoint(22, top + height / 2), 3, 3);
            }
            const int column = foldColumn();
            painter.setPen(line == executionLine_ ? picoThemeColor("#8ce4d6") :
                block.blockNumber() == activeLine ? palette().color(QPalette::Text) : picoThemeColor("#a8afb5"));
            painter.drawText(30, top, column - 35, fontMetrics().height(), Qt::AlignRight, QString::number(line));
            const int hidden = folding_.hiddenLines(line - 1);
            if (hidden >= 0) {
                painter.setPen(picoThemeColor(hidden ? "#8ce4d6" : "#a8afb5"));
                const auto badge = hidden ? QString("▸ %1").arg(hidden) : QString("⌄");
                painter.drawText(column + 3, top, foldWidth - 4, fontMetrics().height(), Qt::AlignVCenter,
                                 fontMetrics().elidedText(badge, Qt::ElideRight, foldWidth - 4));
            }
        }
        block = block.next();
        top += height;
    }
}

int CodeEditor::gutterLine(int y) const {
    return cursorForPosition(QPoint(0, y)).blockNumber();
}

QString CodeEditor::gutterToolTip(int x, int y) const {
    const int line = gutterLine(y);
    if (x >= foldColumn()) {
        const int hidden = folding_.hiddenLines(line);
        if (hidden == 1) return "1 ligne masquée · cliquer pour déplier";
        if (hidden > 1) return QString("%1 lignes masquées · cliquer pour déplier").arg(hidden);
        if (!hidden) return "Replier ce bloc";
    }
    const auto problem = firstDiagnostic_.constFind(line);
    return problem == firstDiagnostic_.cend() ? QString() :
        "<p>" + diagnosticDetails(problems_[*problem]).toHtmlEscaped().replace("\n", "<br>") + "</p>";
}

void CodeEditor::toggleFoldAt(int y) {
    if (highlighter_) toggleFold(gutterLine(y));
}

void CodeEditor::toggleCurrentFold() {
    toggleFold(folding_.headerFor(textCursor().blockNumber()));
}

void CodeEditor::toggleFold(int header) {
    const int state = folding_.hiddenLines(header);
    if (state < 0) return;
    if (!state && folding_.covers(header, textCursor().blockNumber())) {
        auto cursor = QTextCursor(document()->findBlockByNumber(header));
        cursor.movePosition(QTextCursor::EndOfBlock);
        setTextCursor(cursor);
    }
    folding_.toggle(header);
    gutter_->update();
    viewport()->update();
}

void CodeEditor::expandAllFolds() {
    folding_.expandAll();
    gutter_->update();
    viewport()->update();
}

void CodeEditor::paintEvent(QPaintEvent* event) {
    QPlainTextEdit::paintEvent(event);
    const auto block = textCursor().block();
    const auto item = firstDiagnostic_.constFind(block.blockNumber());
    if (item == firstDiagnostic_.cend() || !block.isVisible()) return;
    QTextCursor end(block);
    end.movePosition(QTextCursor::EndOfBlock);
    const auto rect = cursorRect(end).translated(16, 0);
    if (rect.left() + 50 >= viewport()->width() || !viewport()->rect().intersects(rect)) return;
    const auto& problem = problems_[*item];
    QPainter painter(viewport());
    painter.setPen(diagnosticColor(problem.severity));
    const auto label = diagnosticText(problem).simplified();
    painter.drawText(QRect(rect.left(), rect.top(), viewport()->width() - rect.left() - 6, rect.height()),
                     Qt::AlignVCenter, fontMetrics().elidedText(label, Qt::ElideRight, viewport()->width() - rect.left() - 6));
}

void CodeEditor::contextMenuEvent(QContextMenuEvent* event) {
    if (event->reason() == QContextMenuEvent::Mouse && !textCursor().hasSelection())
        setTextCursor(cursorForPosition(event->pos()));
    std::unique_ptr<QMenu> menu(createStandardContextMenu(event->pos()));
    if (symbolRequested || highlighter_) {
        menu->addSeparator();
        if (symbolRequested) {
            menu->addAction("Suivre le symbole", this, [this] { navigateSymbol(SymbolAction::Definition); });
            menu->addAction("Aller à la déclaration", this, [this] { navigateSymbol(SymbolAction::Declaration); });
            menu->addAction("Rechercher les références", this, [this] { navigateSymbol(SymbolAction::References); });
            menu->addAction("Rechercher les appels entrants", this, [this] { navigateSymbol(SymbolAction::IncomingCalls); });
        }
        if (counterpartRequested) menu->addAction("Basculer entre source et en-tête", this, [this] { counterpartRequested(); });
        if (highlighter_) {
            menu->addAction("Replier ou déplier le bloc", this, &CodeEditor::toggleCurrentFold);
            menu->addAction("Tout déplier", this, &CodeEditor::expandAllFolds);
        }
    }
    menu->exec(event->globalPos());
}

void CodeEditor::navigateSymbol(SymbolAction action) {
    if (!symbolRequested) return;
    auto cursor = textCursor();
    cursor.setPosition(cursor.selectionStart());
    symbolRequested(action, cursor.blockNumber(), cursor.positionInBlock());
}

void CodeEditor::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Control) setHoveredDefinition(symbolAt(viewport()->mapFromGlobal(QCursor::pos())));
    else if (event->modifiers() != Qt::ControlModifier) setHoveredDefinition({});
    if (isReadOnly()) {
        QPlainTextEdit::keyPressEvent(event);
        return;
    }
    const auto key = event->key();
    if ((event->modifiers() & Qt::ControlModifier) &&
        (key == Qt::Key_Slash || (key == Qt::Key_C && event->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier)))) {
        toggleLineComment();
        return;
    }
    if (completer_->popup()->isVisible()) {
        switch (key) {
        case Qt::Key_Enter: case Qt::Key_Return: case Qt::Key_Escape: case Qt::Key_Tab:
        case Qt::Key_Backtab: event->ignore(); return;
        default: completer_->popup()->hide(); break;
        }
    }
    if (event->modifiers() == Qt::ControlModifier && key == Qt::Key_Space) {
        if (completionRequested) completionRequested();
        return;
    }
    if (event->modifiers() == Qt::NoModifier && (key == Qt::Key_Return || key == Qt::Key_Enter)) {
        auto cursor = textCursor();
        const auto before = cursor.block().text().left(cursor.positionInBlock());
        const auto indentation = before.left(indentLength(before));
        cursor.insertText("\n" + indentation + (before.trimmed().endsWith('{') ? QString(indentWidth, ' ') : QString()));
        setTextCursor(cursor);
        return;
    }
    if (event->modifiers() == Qt::NoModifier && key == Qt::Key_Tab) {
        if (textCursor().hasSelection()) shiftIndentation(false);
        else {
            const auto cursor = textCursor();
            const int column = columnWidth(cursor.block().text().left(cursor.positionInBlock()));
            insertPlainText(QString(indentWidth - column % indentWidth, ' '));
        }
        return;
    }
    if ((key == Qt::Key_Backtab && event->modifiers() == Qt::NoModifier) ||
        ((key == Qt::Key_Backtab || key == Qt::Key_Tab) && event->modifiers() == Qt::ShiftModifier)) {
        shiftIndentation(true);
        return;
    }
    QPlainTextEdit::keyPressEvent(event);
    if (completionRequested && (event->text() == "." || event->text() == ">" || event->text() == ":")) {
        const auto cursor = textCursor();
        const auto prefix = cursor.block().text().left(cursor.positionInBlock());
        if (prefix.endsWith("->") || prefix.endsWith("::") || event->text() == ".")
            completionRequested();
    }
}

void CodeEditor::shiftIndentation(bool outdent) {
    const auto cursor = textCursor();
    const auto first = document()->findBlock(cursor.selectionStart());
    const auto last = document()->findBlock(cursor.hasSelection() ? cursor.selectionEnd() - 1 : cursor.position());
    std::vector<QString> prefixes;
    for (auto block = first; block.isValid(); block = block.next()) {
        const auto line = block.text();
        auto prefix = line.left(indentLength(line));
        if (outdent) {
            const auto tab = prefix.indexOf('\t');
            prefix.remove(0, tab >= 0 && tab < indentWidth ? tab + 1 : indentWidth);
        } else {
            prefix.prepend(QString(indentWidth, ' '));
        }
        prefixes.push_back(prefix);
        if (block == last) break;
    }
    applyIndentation(first, prefixes);
}

void CodeEditor::autoIndent() {
    if (!canAutoIndent()) return;
    const auto cursor = textCursor();
    const auto first = cursor.hasSelection() ? document()->findBlock(cursor.selectionStart()) : document()->firstBlock();
    const auto last = cursor.hasSelection() ? document()->findBlock(cursor.selectionEnd() - 1) : document()->lastBlock();
    CIndentation indentation;
    std::vector<QString> prefixes;
    for (auto block = document()->firstBlock(); block.isValid(); block = block.next()) {
        const auto prefix = indentation.prefix(block.text());
        if (block.position() >= first.position()) prefixes.push_back(prefix);
        if (block == last) break;
    }
    applyIndentation(first, prefixes);
}

void CodeEditor::applyIndentation(QTextBlock block, const std::vector<QString>& prefixes) {
    const auto selection = textCursor();
    QTextCursor start(document()), end(document()), edit(document());
    start.setPosition(selection.selectionStart());
    end.setPosition(selection.selectionEnd());
    start.setKeepPositionOnInsert(start.positionInBlock() == 0);
    edit.beginEditBlock();
    for (const auto& prefix : prefixes) {
        const auto line = block.text();
        const auto current = line.left(indentLength(line));
        if (current != prefix) {
            int common = 0;
            while (common < current.size() && common < prefix.size() && current[common] == prefix[common]) ++common;
            edit.setPosition(block.position() + common);
            edit.setPosition(block.position() + current.size(), QTextCursor::KeepAnchor);
            edit.insertText(prefix.mid(common));
        }
        block = block.next();
    }
    edit.endEditBlock();
    if (selection.hasSelection()) {
        const bool backwards = selection.position() < selection.anchor();
        edit.setPosition(backwards ? end.position() : start.position());
        edit.setPosition(backwards ? start.position() : end.position(), QTextCursor::KeepAnchor);
    } else {
        edit.setPosition(end.position());
    }
    setTextCursor(edit);
}

void CodeEditor::keyReleaseEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Control) setHoveredDefinition({});
    QPlainTextEdit::keyReleaseEvent(event);
}

void CodeEditor::showCompletions(const QJsonArray& items) {
    if (textCursor().hasSelection()) return;
    suggestions_->clear();
    for (const auto& value : items) {
        auto item = value.toObject();
        if (item.value("insertTextFormat").toInt(1) != 1) continue;
        const auto label = item.value("label").toString();
        if (label.isEmpty()) continue;
        auto* row = new QStandardItem(label);
        row->setData(item, Qt::UserRole);
        row->setToolTip(item.value("detail").toString());
        suggestions_->appendRow(row);
    }
    if (!suggestions_->rowCount()) return;
    completer_->setCompletionPrefix(QString());
    auto area = cursorRect();
    area.setWidth(qBound(230, completer_->popup()->sizeHintForColumn(0) + 30, 520));
    completer_->complete(area);
    completer_->popup()->setCurrentIndex(completer_->completionModel()->index(0, 0));
}

QTextCursor CodeEditor::rangeCursor(int line, int column, int endLine, int endColumn) const {
    const auto start = document()->findBlockByNumber(line);
    const auto end = document()->findBlockByNumber(endLine);
    if (!start.isValid() || !end.isValid()) return {};
    QTextCursor cursor(start);
    cursor.setPosition(positionIn(start, column));
    cursor.setPosition(qMax(cursor.position(), positionIn(end, endColumn)), QTextCursor::KeepAnchor);
    return cursor;
}

void CodeEditor::applyCompletion(const QJsonObject& item) {
    const auto edit = item.value("textEdit").toObject();
    const auto range = edit.value("range").toObject();
    auto cursor = textCursor();
    if (!range.isEmpty()) {
        const auto start = range.value("start").toObject(), end = range.value("end").toObject();
        cursor = rangeCursor(start.value("line").toInt(-1), start.value("character").toInt(),
                             end.value("line").toInt(-1), end.value("character").toInt());
        if (cursor.isNull()) return;
    } else {
        const auto prefix = cursor.block().text().left(cursor.positionInBlock());
        const auto identifier = QRegularExpression("[A-Za-z0-9_]+$").match(prefix);
        if (identifier.hasMatch())
            cursor.movePosition(QTextCursor::Left, QTextCursor::KeepAnchor, identifier.capturedLength());
    }
    const auto text = edit.value("newText").toString(item.value("insertText").toString(item.value("label").toString().trimmed()));
    cursor.insertText(text);
    setTextCursor(cursor);
}

void CodeEditor::showProblems(const std::vector<Problem>& problems) {
    problems_ = problems;
    firstDiagnostic_.clear();
    for (int i = 0; i < static_cast<int>(problems_.size()); ++i) {
        const auto& item = problems_[i];
        const int old = firstDiagnostic_.value(item.line, -1);
        if (old < 0 || problems_[old].severity > item.severity) firstDiagnostic_[item.line] = i;
    }
    decorate();
    viewport()->update();
    gutter_->update();
}

void CodeEditor::showSemanticTokens(SemanticLines lines) {
    if (!highlighter_) return;
    // Qt emits textChanged during rehighlightBlock, even for format-only changes.
    const QSignalBlocker redraw(this);
    highlighter_->setSemanticTokens(std::move(lines));
    viewport()->update();
}

QString CodeEditor::sourceText() const {
    auto text = document()->toRawText();
    text.replace(QChar::ParagraphSeparator, '\n');
    text.replace(QChar::LineSeparator, '\n');
    return text;
}

void CodeEditor::setSearchHighlights(std::vector<TextRange> ranges) {
    searchHighlights_ = std::move(ranges);
    decorate();
}

void CodeEditor::applySearchEdit(const TextEdit& edit) {
    if (edit.before == edit.after) return;
    const int beforeSize = static_cast<int>(edit.before.size());
    const int afterSize = static_cast<int>(edit.after.size());
    const int common = std::min(beforeSize, afterSize);
    int start = 0;
    while (start < common && edit.before.at(start) == edit.after.at(start)) ++start;
    if (start && edit.before.at(start - 1).isHighSurrogate()) --start;
    int beforeEnd = beforeSize;
    int afterEnd = afterSize;
    while (beforeEnd > start && afterEnd > start &&
           edit.before.at(beforeEnd - 1) == edit.after.at(afterEnd - 1)) {
        --beforeEnd;
        --afterEnd;
    }
    if (beforeEnd < beforeSize && edit.before.at(beforeEnd).isLowSurrogate()) {
        ++beforeEnd;
        ++afterEnd;
    }
    QTextCursor cursor(document());
    cursor.beginEditBlock();
    cursor.setPosition(start);
    cursor.setPosition(beforeEnd, QTextCursor::KeepAnchor);
    cursor.insertText(edit.after.mid(start, afterEnd - start));
    cursor.endEditBlock();
}

void CodeEditor::decorate() {
    QList<QTextEdit::ExtraSelection> selections;
    QTextEdit::ExtraSelection active;
    active.cursor = textCursor();
    active.cursor.clearSelection();
    active.format.setBackground(palette().color(QPalette::AlternateBase));
    active.format.setProperty(QTextFormat::FullWidthSelection, true);
    selections.push_back(active);
    const auto debugLine = [&](int line, const QString& color) {
        if (line <= 0) return;
        const auto block = document()->findBlockByNumber(line - 1);
        if (!block.isValid()) return;
        QTextEdit::ExtraSelection highlight;
        highlight.cursor = QTextCursor(block);
        highlight.format.setBackground(QColor(color));
        highlight.format.setProperty(QTextFormat::FullWidthSelection, true);
        selections.push_back(highlight);
    };
    debugLine(selectionLine_, picosource::selectionColor());
    debugLine(executionLine_, picosource::executionColor());
    if (!searchHighlights_.empty()) {
        const int start = firstVisibleBlock().position();
        const auto bottom = cursorForPosition(QPoint(0, viewport()->height())).block();
        const int end = bottom.position() + bottom.length();
        const auto first = std::lower_bound(searchHighlights_.begin(), searchHighlights_.end(), start,
            [](const TextRange& range, int position) { return range.end() < position; });
        const int documentEnd = document()->characterCount() - 1;
        for (auto it = first; it != searchHighlights_.end() && it->start <= end; ++it) {
            if (it->end() > documentEnd) break;
            QTextEdit::ExtraSelection highlight;
            highlight.cursor = QTextCursor(document());
            highlight.cursor.setPosition(it->start);
            highlight.cursor.setPosition(it->end(), QTextCursor::KeepAnchor);
            if (!it->length) {
                if (highlight.cursor.atBlockEnd()) highlight.cursor.movePosition(QTextCursor::PreviousCharacter, QTextCursor::KeepAnchor);
                else highlight.cursor.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
            }
            highlight.format.setBackground(picoThemeColor("#655021"));
            selections.push_back(highlight);
        }
    }
    for (const auto& problem : problems_) {
        QTextEdit::ExtraSelection issue;
        issue.cursor = rangeCursor(problem.line, problem.column, problem.endLine, problem.endColumn);
        if (issue.cursor.isNull()) continue;
        if (!issue.cursor.hasSelection()) issue.cursor.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
        issue.format.setUnderlineStyle(problem.severity <= 2 ? QTextCharFormat::WaveUnderline : QTextCharFormat::DotLine);
        issue.format.setUnderlineColor(diagnosticColor(problem.severity));
        selections.push_back(issue);
    }
    const bool clicked = !clickedDefinition_.isNull();
    const auto& link = clicked ? clickedDefinition_ : hoveredDefinition_;
    if (!link.isNull()) {
        QTextEdit::ExtraSelection selection;
        selection.cursor = link;
        const auto color = picoThemeColor(clicked ? "#8ce4d6" : "#83cbde");
        selection.format.setForeground(color);
        selection.format.setUnderlineColor(color);
        selection.format.setUnderlineStyle(QTextCharFormat::SingleUnderline);
        if (clicked) selection.format.setBackground(picoThemeColor("#285168"));
        selections.push_back(selection);
    }
    setExtraSelections(selections);
}

bool CodeEditor::viewportEvent(QEvent* event) {
    if (event->type() == QEvent::Leave) setHoveredDefinition({});
    if (event->type() == QEvent::ToolTip) {
        const auto* help = static_cast<QHelpEvent*>(event);
        const int line = cursorForPosition(help->pos()).blockNumber();
        QStringList messages;
        for (const auto& issue : problems_)
            if (line >= issue.line && line <= issue.endLine) messages << diagnosticDetails(issue);
        if (!messages.isEmpty()) {
            QToolTip::showText(help->globalPos(), "<p>" + messages.join("\n").toHtmlEscaped().replace("\n", "<br>") + "</p>", this);
            return true;
        }
    }
    return QPlainTextEdit::viewportEvent(event);
}

void CodeEditor::goTo(int line, int column) {
    folding_.reveal(line);
    const auto cursor = rangeCursor(line, column, line, column);
    if (!cursor.isNull()) {
        setTextCursor(cursor);
        centerCursor();
    }
    setFocus();
}

void CodeEditor::focusInEvent(QFocusEvent* event) {
    QPlainTextEdit::focusInEvent(event);
    if (focused) focused();
}

void CodeEditor::focusOutEvent(QFocusEvent* event) {
    setHoveredDefinition({});
    QPlainTextEdit::focusOutEvent(event);
}

QTextCursor CodeEditor::symbolAt(const QPoint& position) const {
    if (!symbolRequested || !viewport()->rect().contains(position)) return {};
    const auto point = cursorForPosition(position);
    const auto block = point.block();
    static const QRegularExpression identifier(R"([\p{L}_][\p{L}\p{N}_]*)");
    auto matches = identifier.globalMatch(block.text());
    while (matches.hasNext()) {
        const auto match = matches.next();
        if (point.positionInBlock() < match.capturedStart()) break;
        if (point.positionInBlock() > match.capturedEnd()) continue;
        QTextCursor symbol(block);
        symbol.setPosition(block.position() + match.capturedStart());
        const auto start = cursorRect(symbol);
        symbol.setPosition(block.position() + match.capturedEnd(), QTextCursor::KeepAnchor);
        if (position.y() >= start.top() && position.y() <= start.bottom() &&
            position.x() >= start.left() && position.x() < cursorRect(symbol).left()) return symbol;
    }
    return {};
}

void CodeEditor::setHoveredDefinition(const QTextCursor& symbol) {
    if (hoveredDefinition_ == symbol && hoveredDefinition_.anchor() == symbol.anchor()) return;
    hoveredDefinition_ = symbol;
    viewport()->setCursor(symbol.isNull() ? Qt::IBeamCursor : Qt::PointingHandCursor);
    decorate();
}

void CodeEditor::mouseMoveEvent(QMouseEvent* event) {
    QPlainTextEdit::mouseMoveEvent(event);
    setHoveredDefinition(event->modifiers() == Qt::ControlModifier && event->buttons() == Qt::NoButton
        ? symbolAt(event->pos()) : QTextCursor());
}

void CodeEditor::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton && event->modifiers() == Qt::ControlModifier) {
        const auto symbol = symbolAt(event->pos());
        if (!symbol.isNull()) {
            clickedDefinition_ = symbol;
            setHoveredDefinition(symbol);
            decorate();
            definitionFeedback_.start(120);
            event->accept();
            return;
        }
    }
    QPlainTextEdit::mousePressEvent(event);
}

void CodeEditor::toggleLineComment() {
    if (isReadOnly() || syntax_ == Highlight::Plain) return;
    const auto selection = textCursor();
    const auto first = document()->findBlock(selection.selectionStart());
    const auto last = document()->findBlock(selection.hasSelection() ? selection.selectionEnd() - 1 : selection.position());
    QVector<int> positions;
    bool allCommented = true;
    static const QRegularExpression indent("^[ \\t]*");
    for (auto block = first; block.isValid(); block = block.next()) {
        const auto line = block.text();
        const auto start = indent.match(line).capturedLength();
        if (start < line.size() || !selection.hasSelection()) {
            positions.push_back(block.position() + start);
            allCommented = allCommented && line.mid(start).startsWith("//");
        }
        if (block == last) break;
    }
    QTextCursor edit(document());
    edit.beginEditBlock();
    for (auto it = positions.crbegin(); it != positions.crend(); ++it) {
        edit.setPosition(*it);
        if (allCommented) {
            edit.setPosition(*it + (document()->characterAt(*it + 2) == ' ' ? 3 : 2), QTextCursor::KeepAnchor);
            edit.removeSelectedText();
        } else {
            edit.insertText("// ");
        }
    }
    edit.endEditBlock();
    if (!selection.hasSelection() && !positions.isEmpty()) {
        edit.setPosition(positions.front() + (allCommented ? 0 : 3));
        setTextCursor(edit);
    }
}

void CodeEditor::revealDebugLine(int line) {
    if (line <= 0) return;
    folding_.reveal(line - 1);
    const int visibleLines = qMax(1, viewport()->height() / fontMetrics().lineSpacing());
    auto* bar = verticalScrollBar();
    if (line - 1 < bar->value() || line - 1 >= bar->value() + visibleLines)
        bar->setValue(qMax(0, line - 1 - visibleLines / 2));
}

void CodeEditor::setDebugLines(int executionLine, int selectionLine) {
    if (executionLine_ == executionLine && selectionLine_ == selectionLine) return;
    executionLine_ = executionLine;
    selectionLine_ = selectionLine;
    decorate();
    gutter_->update();
}
}
