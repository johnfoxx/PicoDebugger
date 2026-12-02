#include "language_service.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QUrl>
#include <limits>
#include <memory>

namespace picoide {
namespace {
QString uri(const QString& path) { return QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded); }
QJsonObject textDocument(const QString& path) { return {{"uri", uri(path)}}; }
constexpr int maxMessageBytes = 16 * 1024 * 1024;
const char* provider(SymbolAction action) {
    switch (action) {
    case SymbolAction::Definition: return "definitionProvider";
    case SymbolAction::Declaration: return "declarationProvider";
    case SymbolAction::References: return "referencesProvider";
    case SymbolAction::IncomingCalls: return "callHierarchyProvider";
    }
    return "";
}
void appendLocation(std::vector<SymbolLocation>& locations, const QString& documentUri,
                    const QJsonObject& range, const QString& name = {}) {
    const auto path = QUrl(documentUri).toLocalFile();
    const auto start = range.value("start").toObject();
    const auto end = range.value("end").toObject();
    const int line = start.value("line").toInt(-1), column = start.value("character").toInt(-1);
    if (!path.isEmpty() && line >= 0 && column >= 0)
        locations.emplace_back(path, name, line, column, end.value("line").toInt(-1), end.value("character").toInt(-1));
}
SemanticLines decodeSemanticTokens(const QJsonArray& data, const QStringList& legend) {
    if (data.size() % 5 != 0) return {};
    static const QSet<QString> types{"type", "class", "enum", "interface", "struct", "typeParameter", "concept"};
    SemanticLines lines;
    int line = 0, column = 0;
    for (int i = 0; i < data.size(); i += 5) {
        const int rows = data[i].toInt(-1), columns = data[i + 1].toInt(-1);
        const int length = data[i + 2].toInt(-1), kind = data[i + 3].toInt(-1);
        if (rows < 0 || columns < 0 || length <= 0 || kind < 0 || kind >= legend.size() ||
            rows > std::numeric_limits<int>::max() - line) return {};
        if (rows != 0) column = 0;
        if (columns > std::numeric_limits<int>::max() - column) return {};
        line += rows;
        column += columns;
        const auto& type = legend[kind];
        if (type == "macro" || types.contains(type))
            lines[line].push_back({column, length, type == "macro" ? SemanticRole::Macro : SemanticRole::Type});
    }
    return lines;
}
}

bool isCHeader(const QString& path) {
    const auto extension = QFileInfo(path).suffix().toLower();
    return extension == "h" || extension == "hh" || extension == "hpp" || extension == "hxx" || extension == "h++";
}

Language languageForFile(const QString& path) {
    const auto extension = QFileInfo(path).suffix();
    if (extension == "c") return {"c", Highlight::C, ServerKind::Clangd};
    const auto lower = extension.toLower();
    if (isCHeader(path) || extension == "C" || lower == "cc" || lower == "cpp" ||
        lower == "cxx" || lower == "c++" || lower == "ixx" || lower == "cppm" ||
        lower == "inl" || lower == "ipp" || lower == "tpp")
        return {"cpp", Highlight::Cpp, ServerKind::Clangd};
    if (lower == "rs") return {"rust", Highlight::Rust, ServerKind::RustAnalyzer};
    return {};
}

LanguageServer clangdServer(const QString& executable, const QString& buildDirectory, const QString& compiler) {
    LanguageServer server{"clangd", executable, {"--clang-tidy", "--background-index", "--enable-config",
                                                   "--log=error", "--header-insertion=never"}};
    if (QFileInfo(QDir(buildDirectory).filePath("compile_commands.json")).isFile())
        server.arguments << "--compile-commands-dir=" + buildDirectory;
    const QRegularExpression pattern("[,*?\\[\\]]");
    QStringList allowedDrivers;
    const auto allow = [&](const QString& path) {
        const QFileInfo file(path);
        if (!file.isExecutable() || path.contains(pattern)) return;
        allowedDrivers << path;
        const auto canonical = file.canonicalFilePath();
        if (!canonical.isEmpty() && canonical != path && !canonical.contains(pattern)) allowedDrivers << canonical;
    };
    if (!compiler.isEmpty()) {
        allow(compiler);
        const QFileInfo file(compiler);
        auto name = file.fileName();
        const auto gcc = name.lastIndexOf("gcc");
        if (gcc >= 0) allow(QDir(file.absolutePath()).filePath(name.replace(gcc, 3, "g++")));
    }
    allowedDrivers.removeDuplicates();
    if (!allowedDrivers.isEmpty()) server.arguments << "--query-driver=" + allowedDrivers.join(',');
    return server;
}

LanguageService::LanguageService(QObject* parent) : QObject(parent) {
    initializeDeadline_.setSingleShot(true);
    connect(&initializeDeadline_, &QTimer::timeout, this, [this] { fail("Délai de démarrage dépassé · " + name_); });
    connect(&process_, &QProcess::started, this, [this] { initialize(); });
    connect(&process_, &QProcess::readyReadStandardOutput, this, [this] { consume(); });
    connect(&process_, &QProcess::readyReadStandardError, this, [this] { process_.readAllStandardError(); });
    connect(&process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) fail("Impossible de démarrer " + name_ + " · " + process_.errorString());
    });
    connect(&process_, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this](int, QProcess::ExitStatus) { fail(name_ + " s'est arrêté."); });
}

LanguageService::~LanguageService() {
    process_.disconnect(this);
    stop();
}

void LanguageService::stop() {
    initializeDeadline_.stop();
    ready_ = false;
    capabilities_ = {};
    semanticLegend_.clear();
    semanticQueue_.clear();
    semanticInFlight_.clear();
    pending_.clear();
    buffer_.clear();
    for (auto& document : documents_) document.opened = false;
    if (process_.state() != QProcess::NotRunning) {
        const QSignalBlocker blocker(&process_);
        process_.kill();
        process_.waitForFinished(1000);
        process_.readAllStandardOutput();
        process_.readAllStandardError();
    }
}

void LanguageService::start(const LanguageServer& server, const QString& root) {
    stop();
    root_ = root;
    name_ = server.name;
    if (server.executable.isEmpty()) {
        if (status) status(name_.isEmpty() ? QString() : name_ + " introuvable · Outils du projet");
        return;
    }
    if (status) status("Démarrage · " + name_);
    process_.setWorkingDirectory(root);
    initializeDeadline_.start(10000);
    process_.start(server.executable, server.arguments);
}

void LanguageService::initialize() {
    const QJsonObject completionItem{{"snippetSupport", false}, {"insertReplaceSupport", false}};
    const QJsonObject semantic{
        {"requests", QJsonObject{{"range", false}, {"full", true}}},
        {"tokenTypes", QJsonArray{"namespace", "type", "class", "enum", "interface", "struct",
                                  "typeParameter", "parameter", "variable", "property", "enumMember", "event",
                                  "function", "method", "macro", "keyword", "modifier", "comment", "string",
                                  "number", "regexp", "operator", "decorator", "concept"}},
        {"tokenModifiers", QJsonArray{"declaration", "definition", "readonly", "static", "deprecated", "abstract",
                                      "async", "modification", "documentation", "defaultLibrary"}},
        {"formats", QJsonArray{"relative"}}, {"overlappingTokenSupport", false}, {"multilineTokenSupport", false},
        {"augmentsSyntaxTokens", true}
    };
    const QJsonObject capabilities{
        {"general", QJsonObject{{"positionEncodings", QJsonArray{"utf-16"}}}},
        {"workspace", QJsonObject{{"configuration", true}, {"workspaceFolders", true},
                                  {"semanticTokens", QJsonObject{{"refreshSupport", true}}}}},
        {"textDocument", QJsonObject{{"completion", QJsonObject{{"completionItem", completionItem}}},
                                     {"definition", QJsonObject{{"linkSupport", true}}},
                                     {"declaration", QJsonObject{{"linkSupport", true}}},
                                     {"semanticTokens", semantic},
                                     {"publishDiagnostics", QJsonObject{{"versionSupport", true}, {"relatedInformation", true}}}}}
    };
    request("initialize", {{"processId", double(QCoreApplication::applicationPid())},
                           {"rootUri", uri(root_)}, {"capabilities", capabilities},
                           {"workspaceFolders", QJsonArray{QJsonObject{{"uri", uri(root_)}, {"name", QFileInfo(root_).fileName()}}}}},
        [this](const QJsonObject& response) {
            if (!response.value("result").isObject()) {
                fail(name_ + " n'a pas accepté l'initialisation.");
                return;
            }
            initializeDeadline_.stop();
            capabilities_ = response.value("result").toObject().value("capabilities").toObject();
            const auto provider = capabilities_.value("semanticTokensProvider").toObject();
            const auto full = provider.value("full");
            if (full.toBool() || full.isObject()) {
                for (const auto& kind : provider.value("legend").toObject().value("tokenTypes").toArray())
                    semanticLegend_ << kind.toString();
            }
            ready_ = true;
            notify("initialized", {});
            for (auto it = documents_.begin(); it != documents_.end(); ++it) didOpen(it.key(), it.value());
            if (status) status(name_ + " prêt");
        });
}

void LanguageService::open(const QString& path, const Language& language, const QString& text) {
    if (language.id.isEmpty()) return;
    close(path);
    auto& document = documents_[path];
    document.language = language;
    document.text = text;
    document.version = ++nextDocumentVersion_;
    if (ready_) didOpen(path, document);
}

void LanguageService::didOpen(const QString& path, Document& document) {
    auto item = textDocument(path);
    item["languageId"] = document.language.id;
    item["version"] = document.version;
    item["text"] = document.text;
    notify("textDocument/didOpen", {{"textDocument", item}});
    document.opened = true;
    queueSemanticTokens(path);
}

void LanguageService::change(const QString& path, const QString& text, bool force) {
    auto it = documents_.find(path);
    if (it == documents_.end() || (!force && it->text == text)) return;
    it->text = text;
    auto item = textDocument(path);
    it->version = ++nextDocumentVersion_;
    item["version"] = it->version;
    if (it->opened) {
        notify("textDocument/didChange", {{"textDocument", item},
                                         {"contentChanges", QJsonArray{QJsonObject{{"text", text}}}}});
        queueSemanticTokens(path);
    }
}

void LanguageService::save(const QString& path) {
    if (documents_.value(path).opened) notify("textDocument/didSave", {{"textDocument", textDocument(path)}});
}

void LanguageService::close(const QString& path) {
    semanticQueue_.remove(path);
    if (documents_.take(path).opened) notify("textDocument/didClose", {{"textDocument", textDocument(path)}});
}

void LanguageService::queueSemanticTokens(const QString& path) {
    if (semanticLegend_.isEmpty() || !semanticTokens) return;
    semanticQueue_.insert(path);
    requestSemanticTokens();
}

void LanguageService::requestSemanticTokens() {
    while (!semanticQueue_.isEmpty() && semanticInFlight_.size() < 2) {
        auto next = semanticQueue_.cbegin();
        while (next != semanticQueue_.cend() && semanticInFlight_.contains(*next)) ++next;
        if (next == semanticQueue_.cend()) return;
        const auto path = *next;
        semanticQueue_.remove(path);
        const auto document = documents_.constFind(path);
        if (document == documents_.cend() || !document->opened) continue;
        const int version = document->version;
        semanticInFlight_.insert(path);
        request("textDocument/semanticTokens/full", {{"textDocument", textDocument(path)}},
            [this, path, version](const QJsonObject& response) {
                semanticInFlight_.remove(path);
                const auto document = documents_.constFind(path);
                if (semanticTokens && document != documents_.cend() && document->version == version &&
                    !response.contains("error")) {
                    const auto data = response.value("result").toObject().value("data").toArray();
                    semanticTokens(path, decodeSemanticTokens(data, semanticLegend_));
                }
                requestSemanticTokens();
            });
    }
}

void LanguageService::complete(const QString& path, const QString& text, int line, int column,
                               std::function<void(const QJsonArray&)> receive) {
    if (!documents_.value(path).opened || pending_.size() >= 32) return;
    change(path, text);
    request("textDocument/completion", {{"textDocument", textDocument(path)},
                {"position", QJsonObject{{"line", line}, {"character", column}}},
                {"context", QJsonObject{{"triggerKind", 1}}}},
        [receive](const QJsonObject& response) {
            const auto result = response.value("result");
            receive(result.isArray() ? result.toArray() : result.toObject().value("items").toArray());
        });
}

void LanguageService::notify(const QString& method, const QJsonObject& params) {
    send({{"method", method}, {"params", params}});
}
bool LanguageService::supports(SymbolAction action) const {
    const auto value = capabilities_.value(provider(action));
    return ready_ && (value.toBool() || value.isObject());
}

void LanguageService::symbol(SymbolAction action, const QString& path, const QString& text, int line, int column,
                             Locations receive) {
    if (!documents_.value(path).opened || pending_.size() >= 32) { receive({}); return; }
    change(path, text);
    QJsonObject params{{"textDocument", textDocument(path)},
                       {"position", QJsonObject{{"line", line}, {"character", column}}}};
    if (action == SymbolAction::IncomingCalls) {
        request("textDocument/prepareCallHierarchy", params, [this, receive](const QJsonObject& response) {
            const auto items = response.value("result").toArray();
            if (items.isEmpty()) { receive({}); return; }
            auto locations = std::make_shared<std::vector<SymbolLocation>>();
            auto remaining = std::make_shared<int>(items.size());
            for (const auto& item : items) {
                request("callHierarchy/incomingCalls", {{"item", item}}, [locations, remaining, receive](const QJsonObject& reply) {
                    for (const auto& value : reply.value("result").toArray()) {
                        const auto incoming = value.toObject();
                        const auto caller = incoming.value("from").toObject();
                        for (const auto& range : incoming.value("fromRanges").toArray())
                            appendLocation(*locations, caller.value("uri").toString(), range.toObject(), caller.value("name").toString());
                    }
                    if (--*remaining == 0) receive(std::move(*locations));
                });
            }
        });
        return;
    }
    if (action == SymbolAction::References) params["context"] = QJsonObject{{"includeDeclaration", false}};
    const auto method = action == SymbolAction::Declaration ? "textDocument/declaration" :
                        action == SymbolAction::References ? "textDocument/references" : "textDocument/definition";
    request(method, params, [receive](const QJsonObject& response) {
            const auto result = response.value("result");
            const auto entries = result.isArray() ? result.toArray() : QJsonArray{result};
            std::vector<SymbolLocation> locations;
            for (const auto& entry : entries) {
                const auto item = entry.toObject();
                const bool link = item.contains("targetUri");
                appendLocation(locations, item.value(link ? "targetUri" : "uri").toString(),
                               item.value(link ? "targetSelectionRange" : "range").toObject());
            }
            receive(std::move(locations));
        });
}

void LanguageService::switchSourceHeader(const QString& path, std::function<void(const QString&)> receive) {
    if (!documents_.value(path).opened || pending_.size() >= 32) { receive({}); return; }
    request("textDocument/switchSourceHeader", textDocument(path), [receive](const QJsonObject& response) {
        receive(QUrl(response.value("result").toString()).toLocalFile());
    });
}

void LanguageService::request(const QString& method, const QJsonObject& params, Reply receive) {
    const int id = ++nextId_;
    pending_.insert(id, std::move(receive));
    send({{"id", id}, {"method", method}, {"params", params}});
}

void LanguageService::send(const QJsonObject& value) {
    auto message = value;
    message["jsonrpc"] = "2.0";
    const auto body = QJsonDocument(message).toJson(QJsonDocument::Compact);
    process_.write("Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
}

void LanguageService::consume() {
    buffer_ += process_.readAllStandardOutput();
    while (!buffer_.isEmpty()) {
        const int end = buffer_.indexOf("\r\n\r\n");
        if (end < 0) {
            if (buffer_.size() > 4096) fail("En-tête LSP invalide.");
            return;
        }
        int length = -1;
        for (const auto& line : buffer_.left(end).split('\n')) {
            if (!line.toLower().startsWith("content-length:")) continue;
            bool valid;
            length = line.mid(15).trimmed().toInt(&valid);
            if (!valid) length = -1;
            break;
        }
        if (length < 0 || length > maxMessageBytes) {
            fail("Taille de message LSP invalide.");
            return;
        }
        if (buffer_.size() - end - 4 < length) return;
        auto message = QJsonDocument::fromJson(buffer_.mid(end + 4, length));
        buffer_.remove(0, end + length + 4);
        if (!message.isObject()) {
            fail("Message JSON LSP invalide.");
            return;
        }
        dispatch(message.object());
    }
}

void LanguageService::dispatch(const QJsonObject& message) {
    const auto method = message.value("method").toString();
    if (method.isEmpty()) {
        const auto reply = pending_.take(message.value("id").toInt());
        if (reply) reply(message);
    } else if (message.contains("id")) {
        const auto id = message.value("id");
        if (method == "workspace/configuration") {
            QJsonArray settings;
            const auto items = message.value("params").toObject().value("items").toArray();
            for (int i = 0; i < items.size(); ++i) settings.append(QJsonValue::Null);
            send({{"id", id}, {"result", settings}});
        } else if (method == "workspace/semanticTokens/refresh") {
            send({{"id", id}, {"result", QJsonValue::Null}});
            if (!semanticLegend_.isEmpty() && semanticTokens) {
                for (auto document = documents_.cbegin(); document != documents_.cend(); ++document)
                    if (document->opened) semanticQueue_.insert(document.key());
                requestSemanticTokens();
            }
        } else if (method == "workspace/workspaceFolders") {
            send({{"id", id}, {"result", QJsonArray{QJsonObject{{"uri", uri(root_)}, {"name", QFileInfo(root_).fileName()}}}}});
        } else {
            send({{"id", id}, {"error", QJsonObject{{"code", -32601}, {"message", "Method not supported"}}}});
        }
    } else if (method == "textDocument/publishDiagnostics") {
        const auto params = message.value("params").toObject();
        const auto path = QUrl(params.value("uri").toString()).toLocalFile();
        const auto document = documents_.constFind(path);
        if (document != documents_.end() && document->opened && diagnostics &&
            params.value("version").toInt(document->version) == document->version)
            diagnostics(path, params.value("diagnostics").toArray());
    }
}

void LanguageService::fail(const QString& message) {
    stop();
    if (status) status(message);
}

}
