#include "code_syntax.hpp"
#include "text_search.hpp"
#include "../window_theme.hpp"

#include <QRegularExpression>
#include <QSet>
#include <QTextBlock>
#include <QTextDocument>

namespace picoide {
namespace {
struct LineSyntax : QTextBlockUserData {
    QVector<int> braces;
    QString terminator;
    int commentDepth = 0;
    bool documentation = false, directive = false, lineComment = false, quoted = false, header = false;
    bool sameState(const LineSyntax& other) const {
        return commentDepth == other.commentDepth && terminator == other.terminator &&
            documentation == other.documentation && directive == other.directive &&
            lineComment == other.lineComment && quoted == other.quoted && header == other.header;
    }
};

const QSet<QString>& keywords(Highlight language) {
    static const auto c = QString("auto break case char const continue default do double else enum extern float for goto if inline int long "
        "register restrict return short signed sizeof static struct switch typedef union unsigned void volatile while "
        "_Alignas _Alignof _Atomic _Bool _Generic _Noreturn _Static_assert _Thread_local bool true false NULL").split(' ');
    static const auto cpp = c + QString("alignas alignof and and_eq asm bitand bitor catch char8_t char16_t char32_t class compl concept "
        "consteval constexpr constinit const_cast co_await co_return co_yield decltype delete dynamic_cast explicit export friend import "
        "module mutable namespace new noexcept not not_eq nullptr operator or or_eq private protected public reinterpret_cast "
        "requires static_assert static_cast template this thread_local throw try typeid typename using virtual wchar_t xor xor_eq "
        "override final").split(' ');
    static const auto rust = QString("as async await break const continue crate dyn else enum extern false fn for if impl in let loop match "
        "mod move mut pub ref return self Self static struct super trait true type unsafe use where while").split(' ');
    static const QSet<QString> cSet(c.begin(), c.end()), cppSet(cpp.begin(), cpp.end()), rustSet(rust.begin(), rust.end());
    return language == Highlight::Rust ? rustSet : language == Highlight::Cpp ? cppSet : cSet;
}

int closingQuote(const QString& text, int offset, QChar quote) {
    for (int i = offset; i < text.size(); ++i) {
        if (text[i] == quote) return i + 1;
        if (text[i] == '\\') ++i;
    }
    return -1;
}
constexpr const char* typeColor = "#a8c7ff";
constexpr const char* macroColor = "#d4b989";
constexpr const char* directiveColor = "#99aec6";
constexpr const char* headerColor = "#9ac5b2";

bool identifier(const QString& token) {
    return token.front().isLetter() || token.startsWith('_');
}
}

CodeSyntax::CodeSyntax(Highlight language, QTextDocument* document)
    : QSyntaxHighlighter(document), language_(language) {}

QVector<int> CodeSyntax::braces(const QTextBlock& block) {
    const auto* syntax = static_cast<const LineSyntax*>(block.userData());
    return syntax ? syntax->braces : QVector<int>();
}

void CodeSyntax::setSemanticTokens(SemanticLines lines) {
    QSet<int> changed;
    for (auto line = semantic_.cbegin(); line != semantic_.cend(); ++line) {
        if (lines.value(line.key()) != line.value()) changed.insert(line.key());
        // A text edit can move a previously decorated block to a different line.
        const auto oldBlock = semanticBlocks_.value(line.key());
        if (oldBlock.isValid() && oldBlock.blockNumber() != line.key()) changed.insert(oldBlock.blockNumber());
    }
    semanticBlocks_.clear();
    for (auto line = lines.cbegin(); line != lines.cend(); ++line) {
        if (semantic_.value(line.key()) != line.value()) changed.insert(line.key());
        const auto block = document()->findBlockByNumber(line.key());
        if (block.isValid()) semanticBlocks_.insert(line.key(), block);
    }
    semantic_.swap(lines);
    for (int line : changed) {
        const auto block = document()->findBlockByNumber(line);
        if (block.isValid()) rehighlightBlock(block);
    }
}

void CodeSyntax::highlightBlock(const QString& text) {
    const bool rust = language_ == Highlight::Rust;
    const bool cpp = language_ == Highlight::Cpp;
    auto* state = new LineSyntax;
    if (const auto* previous = static_cast<const LineSyntax*>(currentBlock().previous().userData())) {
        state->terminator = previous->terminator;
        state->commentDepth = previous->commentDepth;
        state->documentation = previous->documentation;
        state->directive = previous->directive;
        state->lineComment = previous->lineComment;
        state->quoted = previous->quoted;
        state->header = previous->header;
    }
    const auto finish = [&] {
        const auto* old = static_cast<const LineSyntax*>(currentBlockUserData());
        setCurrentBlockState(old && old->sameState(*state) ? currentBlockState() : ++nextState_);
        setCurrentBlockUserData(state);
    };
    const bool continued = !rust && text.endsWith('\\');
    if (state->lineComment) {
        highlightComment(text, 0, text.size(), state->documentation);
        state->lineComment = continued;
        finish();
        return;
    }
    static const QRegularExpression directive(R"(^\s*(#\s*(\w+)))");
    const auto preprocessor = directive.match(text);
    const bool directiveStart = !state->directive && !rust && state->commentDepth == 0 &&
        state->terminator.isEmpty() && preprocessor.hasMatch();
    const bool macro = state->directive || directiveStart;
    state->directive = macro && continued;
    const auto directiveName = directiveStart ? preprocessor.captured(2) : QString();
    bool expectHeader = state->header || directiveName == "include" || directiveName == "include_next" || directiveName == "import";
    bool expectMacro = directiveName == "define" || directiveName == "undef" || directiveName == "ifdef" ||
                       directiveName == "ifndef" || directiveName == "elifdef" || directiveName == "elifndef";
    const bool condition = directiveName == "if" || directiveName == "elif";
    bool expectType = false, usingAlias = false, typedefName = false;
    if (directiveStart)
        setFormat(preprocessor.capturedStart(1), preprocessor.capturedLength(1), picoThemeColor(directiveColor));

    static const QRegularExpression common(QStringLiteral(
        R"lex((//|/\*|")|('(?:\\.|[^'\\\r\n])+')|(\b(?:[0-9][0-9a-zA-Z_.']*|\.[0-9][0-9a-zA-Z_.']*))|([\p{L}_][\p{L}\p{N}_]*)|([{}]))lex"));
    static const QRegularExpression cppTokens(QStringLiteral(R"lex(\b(?:u8|[uUL])?R"([^()\s\\]{0,16})\(|)lex") + common.pattern());
    static const QRegularExpression rustTokens(QStringLiteral(R"lex(\b(?:br|cr|r)(#{0,255})"|)lex") + common.pattern());
    const auto& tokens = rust ? rustTokens : cpp ? cppTokens : common;
    const auto semantic = semantic_.value(currentBlock().blockNumber());
    auto semanticToken = semantic.cbegin();
    int offset = directiveStart ? preprocessor.capturedEnd() : 0;
    while (offset < text.size()) {
        if (state->commentDepth) {
            const int start = offset;
            while (offset < text.size() && state->commentDepth) {
                if (text[offset] == '*' && offset + 1 < text.size() && text[offset + 1] == '/') {
                    --state->commentDepth;
                    offset += 2;
                } else if (rust && text[offset] == '/' && offset + 1 < text.size() && text[offset + 1] == '*') {
                    ++state->commentDepth;
                    offset += 2;
                } else ++offset;
            }
            highlightComment(text, start, offset, state->documentation);
            continue;
        }
        if (!state->terminator.isEmpty()) {
            const int end = state->quoted ? closingQuote(text, offset, '"') : text.indexOf(state->terminator, offset);
            const int next = end < 0 ? text.size() : end + (state->quoted ? 0 : int(state->terminator.size()));
            setFormat(offset, next - offset, picoThemeColor("#add7a2"));
            if (end >= 0 || (state->quoted && !rust && !continued)) {
                state->terminator.clear();
                state->quoted = false;
            }
            offset = next;
            continue;
        }
        if (expectHeader) {
            while (offset < text.size() && text[offset].isSpace()) ++offset;
            if (offset >= text.size()) break;
            const auto open = text[offset];
            if (open == '<' || open == '"') {
                const int close = text.indexOf(open == '<' ? '>' : '"', offset + 1);
                const int end = close < 0 ? text.size() : close + 1;
                setFormat(offset, end - offset, picoThemeColor(headerColor));
                expectHeader = false;
                offset = end;
                continue;
            }
        }
        const auto match = tokens.match(text, offset);
        if (!match.hasMatch()) break;
        const int start = match.capturedStart();
        if (typedefName) {
            const int separator = text.indexOf(';', offset);
            if (separator >= 0 && separator < start) typedefName = false;
        }
        offset = match.capturedEnd();
        const auto token = match.captured();
        if ((cpp || rust) && match.capturedStart(1) >= 0) {
            state->terminator = rust ? '"' + match.captured(1) : ')' + match.captured(1) + '"';
            setFormat(start, offset - start, picoThemeColor("#add7a2"));
        } else if (token == "//") {
            state->documentation = isDoxygenComment(text.mid(start));
            state->lineComment = continued;
            highlightComment(text, start, text.size(), state->documentation);
            break;
        } else if (token == "/*") {
            state->documentation = isDoxygenComment(text.mid(start));
            state->commentDepth = 1;
            highlightComment(text, start, offset, state->documentation);
        } else if (token == "\"") {
            state->terminator = "\"";
            state->quoted = true;
            setFormat(start, 1, picoThemeColor("#add7a2"));
            if (offset == text.size() && !rust) {
                state->terminator.clear();
                state->quoted = false;
            }
        } else if (token.startsWith('\'')) {
            setFormat(start, offset - start, picoThemeColor("#add7a2"));
        } else if (token.front().isDigit() || token.startsWith('.')) {
            setFormat(start, offset - start, picoThemeColor("#f5c47e"));
        } else if (identifier(token)) {
            while (semanticToken != semantic.cend() && semanticToken->column < start) ++semanticToken;
            const auto* role = semanticToken != semantic.cend() && semanticToken->column == start &&
                semanticToken->length == offset - start ? &semanticToken->role : nullptr;
            if (expectMacro || (expectHeader && macro) || (role && *role == SemanticRole::Macro)) {
                setFormat(start, offset - start, picoThemeColor(macroColor));
                expectMacro = expectHeader = false;
            } else if (condition && token == "defined") {
                setFormat(start, offset - start, picoThemeColor(directiveColor));
                expectMacro = true;
            } else if (keywords(language_).contains(token)) {
                setFormat(start, offset - start, picoThemeColor("#d5adf4"));
                expectType = !macro && (token == "class" || token == "struct" || token == "union" || token == "enum" ||
                                         (rust && token == "trait"));
                usingAlias = !macro && (token == "using" || (rust && token == "type"));
                typedefName |= !macro && token == "typedef";
                if (cpp && !macro && token == "import") {
                    const auto tail = text.mid(offset).trimmed();
                    expectHeader = tail.startsWith('<') || tail.startsWith('"');
                }
            } else {
                if (expectType || (role && *role == SemanticRole::Type) ||
                    (usingAlias && text.mid(offset).trimmed().startsWith('=')) ||
                    (typedefName && text.mid(offset).trimmed().startsWith(';')))
                    setFormat(start, offset - start, picoThemeColor(typeColor));
                expectType = usingAlias = false;
                if (typedefName && text.mid(offset).trimmed().startsWith(';')) typedefName = false;
            }
        } else if (!macro && (token == "{" || token == "}")) {
            state->braces.push_back(token == "{" ? 1 : -1);
            expectType = false;
        }
    }
    if (state->quoted && !rust && !continued) {
        state->terminator.clear();
        state->quoted = false;
    }
    state->header = macro && continued && expectHeader;
    finish();
}

void CodeSyntax::highlightComment(const QString& text, int start, int end, bool documentation) {
    setFormat(start, end - start, picoThemeColor("#8b9db1"));
    if (!documentation) return;
    auto tags = doxygenCommand().globalMatch(text.mid(start, end - start));
    while (tags.hasNext()) {
        const auto tag = tags.next();
        QTextCharFormat format;
        format.setForeground(picoThemeColor("#83cbde"));
        format.setFontWeight(QFont::DemiBold);
        setFormat(start + tag.capturedStart(), tag.capturedLength(), format);
    }
}

}
