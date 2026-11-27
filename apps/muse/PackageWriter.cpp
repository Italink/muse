#include "PackageWriter.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QSet>
#include <QTemporaryDir>
#include <QUuid>
#include <stdexcept>

namespace {
QByteArray bytesAt(const files::path& path)
{
    QFile file(qpath(path));
    if (!plainPath(path) || !file.open(QIODevice::ReadOnly)) throw std::runtime_error("Cannot read package file");
    if (file.size() > 6 * 1024 * 1024) throw std::runtime_error("Package file exceeds 6 MiB");
    return file.readAll();
}
void safeTree(const files::path& root)
{
    if (!plainPath(root)) throw std::runtime_error("Package directory must not be a link or junction");
    for (const auto& item : files::recursive_directory_iterator(root))
        if (!plainPath(item.path())) throw std::runtime_error("Package contains a link or junction");
}
}

Json PackageWriter::describe(const Package& package, bool widget)
{
    safeTree(package.directory);
    const auto bytes = bytesAt(package.directory / (widget ? "widget.json" : "wallpaper.json"));
    Json list = Json::array();
    for (const auto& item : files::recursive_directory_iterator(package.directory)) {
        if (!item.is_regular_file()) continue;
        list.push_back({{"path", item.path().lexically_relative(package.directory).generic_string()}, {"bytes", item.file_size()}});
    }
    return {{"manifest", Json::parse(bytes.toStdString())}, {"files", list}, {"directory", qpath(package.directory).toStdString()}};
}

Json PackageWriter::readFile(const Package& package, const std::string& name, const std::string& encoding)
{
    if (!portablePath(name)) throw std::runtime_error("Expected a portable package-relative path");
    safeTree(package.directory);
    const auto bytes = bytesAt(package.directory / name);
    const auto value = encoding == "base64" ? bytes.toBase64().toStdString() : QString::fromUtf8(bytes).toStdString();
    return {{"path", name}, {"encoding", encoding}, {"content", value}, {"bytes", bytes.size()},
        {"sha256", QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex().toStdString()}};
}

Json PackageWriter::install(const Json& arguments, const std::function<void(const Package&)>& authorize) const
{
    const bool widget = arguments.at("kind") == "widget";
    const auto root = data / (widget ? "widgets" : "wallpapers");
    if (!QDir().mkpath(qpath(root)) || !plainPath(data) || !plainPath(root)) throw std::runtime_error("Unsafe or unavailable user package directory");
    QTemporaryDir stage(qpath(data / "mcp-stage-XXXXXX"));
    if (!stage.isValid()) throw std::runtime_error("Cannot create package staging directory");
    const auto stageRoot = nativePath(stage.path());
    const auto content = stageRoot / "package";
    files::create_directory(content);
    QSet<QString> seen;
    qsizetype total = 0;
    const auto& inputs = arguments.at("files");
    if (inputs.empty()) throw std::runtime_error("A complete package is required");
    for (const auto& item : inputs) {
        const auto name = item.at("path").get<std::string>();
        const auto folded = QString::fromStdString(name).toCaseFolded();
        if (!portablePath(name) || name.size() > 200 || seen.contains(folded)) throw std::runtime_error("Unsafe or duplicate package path: " + name);
        seen.insert(folded);
        if (item.contains("text") == item.contains("base64")) throw std::runtime_error("Each file requires exactly one of text or base64");
        QByteArray bytes;
        if (item.contains("text")) bytes = QByteArray::fromStdString(item.at("text").get<std::string>());
        else {
            const auto decoded = QByteArray::fromBase64Encoding(QByteArray::fromStdString(item.at("base64").get<std::string>()), QByteArray::AbortOnBase64DecodingErrors);
            if (!decoded) throw std::runtime_error("Invalid base64: " + name);
            bytes = decoded.decoded;
        }
        total += bytes.size();
        if (total > 6 * 1024 * 1024) throw std::runtime_error("Decoded package exceeds 6 MiB");
        const auto path = content / name;
        files::create_directories(path.parent_path());
        QFile file(qpath(path));
        if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly) || file.write(bytes) != bytes.size()) throw std::runtime_error("Cannot stage package file: " + name);
    }
    std::vector<Package> parsed;
    scanPackages(stageRoot, parsed, widget);
    if (parsed.size() != 1) throw std::runtime_error("Package validation failed: check manifest schema/bridge versions, ID, name, HTML entry, settings and widget size");
    if (authorize) authorize(parsed.front());
    const auto id = parsed.front().card.at("id").get<std::string>();
    const auto target = root / id;
    if (arguments.value("validateOnly", false)) return {{"id", id}, {"valid", true}, {"installed", false}, {"bytes", total}};
    files::path backup;
    if (files::exists(target)) {
        if (!arguments.value("replace", false)) throw std::runtime_error("Package already exists; use replace=true with a complete package");
        safeTree(target);
        backup = data / "package-backups" / (id + "-" + QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString());
        const auto backupRoot = backup.parent_path();
        files::create_directories(backupRoot);
        if (!plainPath(backupRoot)) throw std::runtime_error("Unsafe backup directory");
        files::rename(target, backup);
    }
    try { files::rename(content, target); }
    catch (...) { if (!backup.empty()) files::rename(backup, target); throw; }
    return {{"id", id}, {"valid", true}, {"installed", true}, {"bytes", total},
        {"directory", qpath(target).toStdString()}, {"backup", backup.empty() ? "" : qpath(backup).toStdString()}};
}
