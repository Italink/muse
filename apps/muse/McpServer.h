#pragma once

#include <QObject>
#include <QTcpServer>
#include <functional>
#include <json.hpp>
#include <vector>

class McpServer final : public QObject {
public:
    using Json = nlohmann::json;
    using Handler = std::function<Json(const Json&)>;
    explicit McpServer(QObject* parent = nullptr);
    ~McpServer() override;
    void addTool(Json definition, Handler handler);
    void addResource(QString uri, QString name, QString mimeType, std::function<QString()> read);
    bool start(const QString& dataDirectory, quint16 preferredPort = 38684);
    void stop();
    QString url() const;
    QString error() const { return errorText; }
    static Json result(const Json& value);
private:
    struct Tool { Json definition; Handler handler; };
    struct Resource { QString uri, name, mimeType; std::function<QString()> read; };
    Json dispatch(const Json& request);
    void acceptConnection();
    QTcpServer server;
    std::vector<Tool> tools;
    std::vector<Resource> resources;
    QString discoveryPath, errorText;
    QByteArray token;
    int connections = 0;
};
