#include "McpServer.h"
#include "PackageWriter.h"
#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QTemporaryDir>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>
#include <iostream>

namespace {
int failures = 0;
void check(bool ok, const char* label) { std::cout << (ok ? "PASS " : "FAIL ") << label << '\n'; if (!ok) ++failures; }
Json readJson(const QString& path) { QFile file(path); if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("Missing test JSON"); return Json::parse(file.readAll().toStdString()); }
QByteArray exchange(const QUrl& url, const QByteArray& request, bool split = false)
{
    QTcpSocket socket;
    QEventLoop loop;
    QTimer deadline;
    deadline.setSingleShot(true);
    QObject::connect(&deadline, &QTimer::timeout, &loop, &QEventLoop::quit);
    QObject::connect(&socket, &QTcpSocket::disconnected, &loop, &QEventLoop::quit);
    QObject::connect(&socket, &QTcpSocket::connected, &socket, [&] {
        if (!split) socket.write(request);
        else {
            socket.write(request.left(request.size()/2));
            QTimer::singleShot(15, &socket, [&] { socket.write(request.mid(request.size()/2)); });
        }
    });
    socket.connectToHost(url.host(), static_cast<quint16>(url.port()));
    deadline.start(3000);
    loop.exec();
    return socket.readAll();
}
struct Reply { int status; Json body; };
Reply request(const Json& connection, const QByteArray& body, QMap<QByteArray,QByteArray> extra = {}, const QByteArray& method = "POST", bool split = false)
{
    const QUrl url(QString::fromStdString(connection.at("url")));
    QMap<QByteArray,QByteArray> headers{{"Host", "127.0.0.1:" + QByteArray::number(url.port())},
        {"Authorization", "Bearer " + QByteArray::fromStdString(connection.at("token"))},
        {"Accept", "application/json, text/event-stream"}, {"Content-Type", "application/json"},
        {"Content-Length", QByteArray::number(body.size())}};
    for (auto i = extra.begin(); i != extra.end(); ++i) headers[i.key()] = i.value();
    QByteArray raw = method + " /mcp HTTP/1.1\r\n";
    for (auto i = headers.begin(); i != headers.end(); ++i) raw += i.key() + ": " + i.value() + "\r\n";
    const auto response = exchange(url, raw + "\r\n" + body, split);
    const auto parts = response.left(response.indexOf("\r\n")).split(' ');
    const auto payload = response.mid(response.indexOf("\r\n\r\n") + 4);
    return {parts.size() > 1 ? parts[1].toInt() : 0, payload.isEmpty() ? Json() : Json::parse(payload.toStdString())};
}
Json rpc(const char* method, Json params = Json::object()) { return {{"jsonrpc", "2.0"}, {"id", 1}, {"method", method}, {"params", params}}; }
bool rejected(const PackageWriter& writer, const Json& args)
{
    try { writer.install(args); return false; } catch (const std::exception&) { return true; }
}
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    QTemporaryDir temp;
    McpServer server;
    server.addTool({{"name", "echo"}, {"description", "Echo"}, {"inputSchema", {{"type", "object"}, {"properties", {{"text", {{"type", "string"}}}}},
        {"required", {"text"}}, {"additionalProperties", false}}}}, [](const Json& args) { return McpServer::result(args); });
    server.addTool({{"name", "fail"}, {"description", "Fail"}, {"inputSchema", {{"type", "object"}}}}, [](const Json&) -> Json { throw std::runtime_error("Expected failure"); });
    server.addResource("muse://test", "test", "text/plain", [] { return QString("resource data"); });
    check(server.start(temp.path(), 0), "server starts on loopback and writes private discovery");
    const auto descriptor = readJson(temp.path() + "/mcp.json");
    auto send = [&](const Json& value) { return request(descriptor, QByteArray::fromStdString(value.dump())); };
    auto result = send(rpc("initialize", {{"protocolVersion", "2025-11-25"}, {"capabilities", Json::object()}, {"clientInfo", {{"name", "test"}, {"version", "1"}}}}));
    check(result.status == 200 && result.body["result"]["protocolVersion"] == "2025-11-25", "initialize negotiates protocol");
    check(send(rpc("initialize" )).body["error"]["code"] == -32602, "invalid initialize is rejected");
    check(send(rpc("tools/list")).body["result"]["tools"].size() == 2, "tools/list exposes schemas");
    const auto call = rpc("tools/call", {{"name", "echo"}, {"arguments", {{"text", "hello"}}}});
    check(request(descriptor, QByteArray::fromStdString(call.dump()), {}, "POST", true).body["result"]["structuredContent"]["text"] == "hello", "fragmented HTTP body executes tool");
    check(send(rpc("tools/call", {{"name", "echo"}, {"arguments", {{"text", false}}}})).body["error"]["code"] == -32602, "schema rejects wrong argument type");
    check(send(rpc("tools/call", {{"name", "echo"}, {"arguments", {{"text", "ok"}, {"extra", 1}}}})).body["error"]["code"] == -32602, "schema rejects extra arguments");
    check(send(rpc("tools/call", {{"name", "echo"}})).body["error"]["code"] == -32602, "schema rejects missing required argument");
    check(send(rpc("tools/call", {{"name", "missing"}})).body["error"]["code"] == -32602, "unknown tool is protocol error");
    check(send(rpc("tools/call", {{"name", "fail"}})).body["result"]["isError"] == true, "execution failure is tool error");
    check(send(rpc("resources/list")).body["result"]["resources"].size() == 1, "resources/list");
    check(send(rpc("resources/read", {{"uri", "muse://test"}})).body["result"]["contents"][0]["text"] == "resource data", "resources/read");
    check(send(rpc("resources/read", {{"uri", "muse://missing"}})).body["error"]["code"] == -32002, "unknown resource");
    check(send({{"jsonrpc", "2.0"}, {"method", "notifications/initialized"}}).status == 202, "notification accepted without response body");
    check(send(Json::array({call})).body["error"]["code"] == -32600, "JSON-RPC batch rejected");
    check(request(descriptor, "{").body["error"]["code"] == -32700, "parse error returned");
    check(request(descriptor, "{}", {{"Authorization", "Bearer wrong"}}).status == 401, "wrong bearer token rejected");
    check(request(descriptor, "{}", {{"Origin", "https://example.org"}}).status == 403, "browser origin rejected");
    check(request(descriptor, "{}", {{"Host", "attacker.example"}}).status == 403, "DNS rebinding Host rejected");
    check(request(descriptor, "", {}, "GET").status == 405, "GET returns 405 instead of SSE");
    check(request(descriptor, "{}", {{"MCP-Protocol-Version", "invalid"}}).status == 400, "unsupported protocol header rejected");
    check(request(descriptor, "{}", {{"Accept", "application/json"}}).status == 406, "missing streamable HTTP accept types rejected");
    check(request(descriptor, "{}", {{"Transfer-Encoding", "chunked"}}).status == 400, "ambiguous HTTP framing rejected");
    check(request(descriptor, "{}", {{"Content-Type", "application/json-not-json"}}).status == 415, "invalid content type rejected");
    check(request(descriptor, "", {{"Content-Length", "8388609"}}).status == 413, "oversized request rejected before reading body");
    server.stop();
    check(!QFileInfo::exists(temp.path() + "/mcp.json"), "discovery removed on shutdown");
    check(server.start(temp.path(), 0) && readJson(temp.path() + "/mcp.json")["token"] == descriptor["token"], "token stable across restart");
    QTemporaryDir alternate;
    McpServer secondServer;
    const auto activePort = static_cast<quint16>(QUrl(server.url()).port());
    check(secondServer.start(alternate.path(), activePort) && secondServer.url() != server.url(), "occupied preferred port falls back to another loopback port");

    QTemporaryDir packages;
    PackageWriter writer(nativePath(packages.path()));
    Json manifest{{"schemaVersion", 1}, {"bridgeVersion", 1}, {"id", "io.muse.test"}, {"name", "Test"}, {"entry", "index.html"}, {"settings", Json::array()}};
    Json install{{"kind", "wallpaper"}, {"files", Json::array({{{"path", "wallpaper.json"}, {"text", manifest.dump()}}, {{"path", "index.html"}, {"text", "original"}}})}};
    auto validateOnly = install;
    validateOnly["validateOnly"] = true;
    check(writer.install(validateOnly)["valid"] == true && !QDir(packages.path()).exists("wallpapers/io.muse.test"), "validateOnly leaves package uninstalled");
    const auto first = writer.install(install);
    check(first["installed"] == true, "valid package installed");
    bool authorized = false;
    try { writer.install(install, [&](const Package&) { authorized = true; throw std::runtime_error("Built-in ID"); }); }
    catch (const std::exception&) {}
    check(authorized, "validated manifest identity authorized before filesystem commit");
    check(rejected(writer, install), "replace must be explicit");
    auto update = install;
    update["replace"] = true;
    update["files"][1]["text"] = "modified";
    const auto second = writer.install(update);
    const auto backup = nativePath(QString::fromStdString(second["backup"]));
    Package old{backup, "index.html", manifest, {}};
    check(PackageWriter::readFile(old,"index.html","text")["content"] == "original", "replacement preserves original bytes in backup");
    auto invalid = update;
    invalid["files"][0]["text"] = "{}";
    check(rejected(writer, invalid), "invalid manifest rejected before replacement");
    Package current{nativePath(QString::fromStdString(first["directory"])), "index.html", manifest, {}};
    check(PackageWriter::readFile(current,"index.html","text")["content"] == "modified", "invalid update leaves installed package intact");
    auto traversal = install;
    traversal["files"].push_back({{"path", "../outside.txt"}, {"text", "bad"}});
    check(rejected(writer,traversal) && !QFileInfo::exists(packages.path()+"/outside.txt"), "path traversal cannot escape user package root");
    auto duplicate = install;
    duplicate["files"].push_back({{"path", "INDEX.HTML"}, {"text", "bad"}});
    check(rejected(writer,duplicate), "case-insensitive duplicate filenames rejected");
    auto badBase64 = install;
    badBase64["files"].push_back({{"path", "asset.png"}, {"base64", "not base64!"}});
    check(rejected(writer,badBase64), "invalid base64 rejected");
    bool denied = false;
    try { PackageWriter::readFile(current,"../settings.json","text"); } catch (const std::exception&) { denied = true; }
    check(denied, "read is confined to package-relative files");
    update["files"][1]["text"] = PackageWriter::readFile(old,"index.html","text")["content"];
    writer.install(update);
    check(PackageWriter::readFile(current,"index.html","text")["content"] == "original", "backup can restore original on an additional replacement");
    std::cout << failures << " failures\n";
    return failures ? 1 : 0;
}
