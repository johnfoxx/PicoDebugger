#pragma once

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QProcess>
#include <QSet>
#include <QTimer>
#include <QVector>
#include <functional>
#include <vector>

namespace picoide {

enum class Highlight { Plain, C, Cpp, Rust };
enum class ServerKind { None, Clangd, RustAnalyzer };
struct Language {
    Language(QString name = {}, Highlight syntax = Highlight::Plain, ServerKind service = ServerKind::None)
        : id(std::move(name)), highlight(syntax), server(service) {}
    QString id;
    Highlight highlight;
    ServerKind server;
};
Language languageForFile(const QString& path);
bool isCHeader(const QString& path);

enum class SemanticRole { Type, Macro };
struct SemanticToken {
    int column, length;
    SemanticRole role;
    bool operator==(const SemanticToken& other) const {
        return column == other.column && length == other.length && role == other.role;
    }
};
using SemanticLines = QHash<int, QVector<SemanticToken>>;

enum class SymbolAction { Definition, Declaration, References, IncomingCalls };
struct SymbolLocation {
    SymbolLocation(QString file, QString label, int row, int col, int lastRow = -1, int lastCol = -1)
        : path(std::move(file)), name(std::move(label)), line(row), column(col), endLine(lastRow), endColumn(lastCol) {}
    QString path, name;
    int line, column, endLine, endColumn;
};

struct LanguageServer {
    QString name, executable;
    QStringList arguments;
};
LanguageServer clangdServer(const QString& executable, const QString& buildDirectory, const QString& compiler);

class LanguageService : public QObject {
public:
    explicit LanguageService(QObject* parent);
    ~LanguageService() override;
    void start(const LanguageServer& server, const QString& root);
    void open(const QString& path, const Language& language, const QString& text);
    void change(const QString& path, const QString& text, bool force = false);
    void save(const QString& path);
    void close(const QString& path);
    void complete(const QString& path, const QString& text, int line, int column,
                  std::function<void(const QJsonArray&)> receive);
    using Locations = std::function<void(std::vector<SymbolLocation>)>;
    void symbol(SymbolAction action, const QString& path, const QString& text, int line, int column,
                Locations receive);
    void switchSourceHeader(const QString& path, std::function<void(const QString&)> receive);
    bool supports(SymbolAction action) const;
    bool ready() const { return ready_; }
    std::function<void(const QString&)> status;
    std::function<void(const QString&, const QJsonArray&)> diagnostics;
    std::function<void(const QString&, SemanticLines)> semanticTokens;

private:
    struct Document {
        Language language;
        QString text;
        int version = 1;
        bool opened = false;
    };
    using Reply = std::function<void(const QJsonObject&)>;
    QProcess process_;
    QTimer initializeDeadline_;
    QHash<QString, Document> documents_;
    QHash<int, Reply> pending_;
    QJsonObject capabilities_;
    QStringList semanticLegend_;
    QSet<QString> semanticQueue_, semanticInFlight_;
    QByteArray buffer_;
    QString root_, name_;
    int nextId_ = 0;
    int nextDocumentVersion_ = 0;
    bool ready_ = false;
    void stop();
    void initialize();
    void send(const QJsonObject& message);
    void notify(const QString& method, const QJsonObject& params);
    void request(const QString& method, const QJsonObject& params, Reply receive);
    void didOpen(const QString& path, Document& document);
    void queueSemanticTokens(const QString& path);
    void requestSemanticTokens();
    void consume();
    void dispatch(const QJsonObject& message);
    void fail(const QString& message);
};

}
