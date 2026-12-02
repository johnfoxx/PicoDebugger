#!/usr/bin/env python3
"""Exercise the IDE's LSP client without requiring an LLVM installation."""
import json
import re
import sys

source, sink = sys.stdin.buffer, sys.stdout.buffer
languages = {}
texts = {}


def location(uri, line, start, end):
    return {"uri": uri, "range": {
        "start": {"line": line, "character": start},
        "end": {"line": line, "character": end},
    }}


def send(message):
    payload = json.dumps({"jsonrpc": "2.0", **message}).encode()
    sink.write(f"Content-Length: {len(payload)}\r\n\r\n".encode())
    sink.flush()
    sink.write(payload)
    sink.flush()


while True:
    headers = {}
    line = source.readline()
    while line not in (b"\r\n", b""):
        key, value = line.split(b":", 1)
        headers[key] = value.strip()
        line = source.readline()
    if not headers:
        break
    message = json.loads(source.read(int(headers[b"Content-Length"])))
    method = message.get("method", "")
    params = message.get("params", {})
    if method == "initialize":
        send({"id": message["id"], "result": {"capabilities": {
            "textDocumentSync": 2, "completionProvider": {}, "definitionProvider": True,
            "declarationProvider": True, "referencesProvider": True, "callHierarchyProvider": True,
            "semanticTokensProvider": {"full": True, "legend": {
                "tokenTypes": ["function", "macro", "class", "type"], "tokenModifiers": []
            }}}}})
    elif method in ("textDocument/didOpen", "textDocument/didChange"):
        document = params["textDocument"]
        uri = document["uri"]
        if "languageId" in document:
            languages[uri] = document["languageId"]
        text = document["text"] if "text" in document else params["contentChanges"][0]["text"]
        texts[uri] = text
        diagnostics = []
        for line, text_line in enumerate(text.splitlines()):
            for marker, severity, language in (("PICO_IDE_BAD", 1, None), ("PICO_CPP_WARNING", 2, "cpp"),
                                                ("PICO_CPP_HINT", 4, "cpp"), ("PICO_RUST_WARNING", 2, "rust")):
                if marker not in text_line or (language and languages.get(uri) != language):
                    continue
                start = text_line.index(marker)
                diagnostics.append({
                    "message": marker, "severity": severity, "source": "fixture", "code": "test",
                    "range": location(uri, line, start, start + len(marker))["range"]
                })
        send({"method": "textDocument/publishDiagnostics", "params": {
            "uri": document["uri"], "version": document["version"], "diagnostics": diagnostics}})
    elif method == "textDocument/completion":
        send({"id": message["id"], "result": {"isIncomplete": False, "items": [
            {"label": "PICO_IDE_AUTOCOMPLETE", "insertText": "PICO_IDE_AUTOCOMPLETE"}
        ]}})
    elif method == "textDocument/semanticTokens/full":
        uri = params["textDocument"]["uri"]
        data = []
        last_line, last_column = 0, 0
        kinds = {"make_value": 0, "HEADER_FLAG": 1, "ForeignType": 2, "int": 3}
        for line, text_line in enumerate(texts.get(uri, "").splitlines()):
            for match in re.finditer(r"\b(make_value|HEADER_FLAG|ForeignType|int)\b", text_line):
                column = len(text_line[:match.start()].encode("utf-16-le")) // 2
                data += [line - last_line, column - (last_column if line == last_line else 0),
                         len(match.group()), kinds[match.group()], 0]
                last_line, last_column = line, column
        send({"id": message["id"], "result": {"data": data}})
    elif method == "textDocument/definition":
        send({"id": message["id"], "result": [location(params["textDocument"]["uri"], 0, 4, 23)]})
    elif method == "textDocument/declaration":
        uri = params["textDocument"]["uri"].rsplit(".", 1)[0] + ".hpp"
        span = location(uri, 1, 4, 10)["range"]
        send({"id": message["id"], "result": [{"targetUri": uri, "targetRange": span, "targetSelectionRange": span}]})
    elif method == "textDocument/references":
        assert params["context"]["includeDeclaration"] is False
        uri = params["textDocument"]["uri"]
        send({"id": message["id"], "result": [location(uri, 5, 8, 14), location(uri, 8, 12, 18)]})
    elif method == "textDocument/prepareCallHierarchy":
        uri = params["textDocument"]["uri"]
        span = location(uri, 0, 4, 10)["range"]
        send({"id": message["id"], "result": [{
            "name": "target", "kind": 12, "uri": uri, "range": span, "selectionRange": span, "data": "fixture"
        }]})
    elif method == "callHierarchy/incomingCalls":
        item = params["item"]
        assert item["data"] == "fixture"
        span = location(item["uri"], 4, 4, 11)["range"]
        send({"id": message["id"], "result": [{
            "from": {"name": "Fixture::method", "kind": 6, "uri": item["uri"], "range": span, "selectionRange": span},
            "fromRanges": [location(item["uri"], 5, 8, 14)["range"], location(item["uri"], 8, 12, 18)["range"]],
        }]})
    elif method == "textDocument/switchSourceHeader":
        uri, suffix = params["uri"].rsplit(".", 1)
        send({"id": message["id"], "result": uri + (".cpp" if suffix == "hpp" else ".hpp")})
