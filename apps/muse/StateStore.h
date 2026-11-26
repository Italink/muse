#pragma once

#include <QPoint>
#include <QSize>
#include <json.hpp>
#include <filesystem>
#include <optional>
#include <string>

struct WindowState {
    QPoint position;
    std::optional<QSize> size;
    bool maximized = false;
};

class StateStore {
public:
    explicit StateStore(std::filesystem::path file);

    void load();
    bool save() const;

    const nlohmann::json& value(const char* key) const;
    nlohmann::json& value(const char* key);
    std::optional<WindowState> window(const std::string& key) const;
    void rememberWindow(const std::string& key, const WindowState& placement);

private:
    std::filesystem::path file;
    nlohmann::json entries = nlohmann::json::object();
};
