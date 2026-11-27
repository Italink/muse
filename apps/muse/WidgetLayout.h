#pragma once
#include <QSize>
#include <QRect>
#include <json.hpp>
#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <optional>
#include <vector>
#include <limits>

inline constexpr int widgetMinimumWidth = 180, widgetMaximumWidth = 640;
inline constexpr int widgetMinimumHeight = 64, widgetMaximumHeight = 600;

inline std::optional<int> widgetRenderPaddingRequest(const nlohmann::json& message)
{
    if (!message.is_object() || message.value("type", nlohmann::json()) != "renderPadding"
        || message.value("version", nlohmann::json()) != 1 || !message.contains("padding")
        || !message.at("padding").is_number()) return std::nullopt;
    const auto value = message.at("padding").get<double>();
    if (!std::isfinite(value) || value < 0 || value > 256) return std::nullopt;
    return static_cast<int>(std::ceil(value));
}

inline QRect widgetContentBounds(QRect renderBounds, int padding)
{
    return renderBounds.adjusted(padding,padding,-padding,-padding);
}

inline QRect widgetRenderBounds(QRect contentBounds, int padding)
{
    return contentBounds.adjusted(-padding,-padding,padding,padding);
}

struct WidgetScreenArea {
    QRect geometry, available;
};

inline qint64 widgetVisibleArea(QRect content, const std::vector<WidgetScreenArea>& screens)
{
    std::vector<QRect> intersections;
    std::vector<qint64> coordinates;
    for (const auto& screen : screens) {
        const auto rect = content.intersected(screen.geometry);
        if (rect.isEmpty()) continue;
        intersections.push_back(rect);
        coordinates.push_back(rect.left());
        coordinates.push_back(qint64(rect.right())+1);
    }
    std::sort(coordinates.begin(),coordinates.end());
    coordinates.erase(std::unique(coordinates.begin(),coordinates.end()),coordinates.end());
    qint64 area = 0;
    for (size_t i=1;i<coordinates.size();++i) {
        std::vector<std::pair<qint64,qint64>> intervals;
        for (const auto& rect : intersections)
            if (rect.left() < coordinates[i] && qint64(rect.right())+1 > coordinates[i-1])
                intervals.emplace_back(rect.top(),qint64(rect.bottom())+1);
        std::sort(intervals.begin(),intervals.end());
        qint64 height = 0, end = std::numeric_limits<qint64>::lowest();
        for (const auto& interval : intervals) {
            const auto start = std::max(interval.first,end);
            height += std::max(qint64(0),interval.second-start);
            end = std::max(end,interval.second);
        }
        area += (coordinates[i]-coordinates[i-1])*height;
    }
    return area;
}

inline QRect widgetRecoveredContentBounds(QRect content, const std::vector<WidgetScreenArea>& screens)
{
    const auto total = qint64(content.width())*content.height();
    if (content.isEmpty() || screens.empty() || widgetVisibleArea(content,screens) >= (total+9)/10) return content;
    const WidgetScreenArea* target = nullptr;
    qint64 bestOverlap = -1;
    double bestDistance = std::numeric_limits<double>::infinity();
    for (const auto& screen : screens) {
        if (screen.geometry.isEmpty()) continue;
        const auto overlap = content.intersected(screen.geometry);
        const auto area = overlap.isEmpty() ? qint64(0) : qint64(overlap.width())*overlap.height();
        const auto dx = std::max({qint64(0),qint64(screen.geometry.left())-content.right(),qint64(content.left())-screen.geometry.right()});
        const auto dy = std::max({qint64(0),qint64(screen.geometry.top())-content.bottom(),qint64(content.top())-screen.geometry.bottom()});
        const auto distance = std::hypot(double(dx),double(dy));
        if (area > bestOverlap || (area == bestOverlap && distance < bestDistance)) {
            target = &screen; bestOverlap = area; bestDistance = distance;
        }
    }
    if (!target) return content;
    const auto area = target->available.isEmpty() ? target->geometry : target->available;
    content.moveLeft(std::clamp(content.left(),area.left(),std::max(area.left(),area.right()-content.width()+1)));
    content.moveTop(std::clamp(content.top(),area.top(),std::max(area.top(),area.bottom()-content.height()+1)));
    return content;
}

inline bool validWidgetSizeProfiles(const nlohmann::json& profiles, const nlohmann::json& settings)
{
    using Json = nlohmann::json;
    if (!profiles.is_object() || !profiles.contains("selector") || !profiles["selector"].is_string()
        || !profiles.contains("profiles") || !profiles["profiles"].is_object()) return false;
    const auto find = [&](const std::string& key) -> const Json* {
        const auto item = std::find_if(settings.begin(), settings.end(), [&](const Json& item) { return item.at("key") == key; });
        return item == settings.end() ? nullptr : &*item;
    };
    const auto* selector = find(profiles["selector"].get<std::string>());
    if (!selector || selector->at("type") != "select" || profiles["profiles"].size() != selector->at("options").size()) return false;
    for (const auto& option : selector->at("options")) {
        const auto entry = profiles["profiles"].find(option.at("value").get<std::string>());
        if (entry == profiles["profiles"].end() || !entry->is_object()) return false;
        for (const auto* axis : {"width", "height"}) {
            if (!entry->contains(axis) || !entry->at(axis).is_string()) return false;
            const auto* field = find(entry->at(axis).get<std::string>());
            const bool width = std::string(axis) == "width";
            if (!field || field->at("type") != "number" || field->at("min").get<double>() < (width ? 180 : 64)
                || field->at("max").get<double>() > (width ? widgetMaximumWidth : widgetMaximumHeight)) return false;
        }
    }
    return true;
}

inline std::pair<std::string,std::string> widgetDimensionKeys(const nlohmann::json& card, const nlohmann::json& values)
{
    std::string width = "windowWidth", height = "windowHeight";
    if (card.contains("sizeProfiles")) {
        const auto& profiles = card.at("sizeProfiles");
        const auto selector = profiles.at("selector").get<std::string>();
        const auto value = values.find(selector);
        if (value != values.end() && value->is_string()) {
            const auto entry = profiles.at("profiles").find(value->get<std::string>());
            if (entry != profiles.at("profiles").end()) {
                width = entry->at("width").get<std::string>(); height = entry->at("height").get<std::string>();
            }
        }
    }
    return {width,height};
}

struct WidgetSizeLimits {
    QSize minimum{widgetMinimumWidth,widgetMinimumHeight}, maximum{widgetMaximumWidth,widgetMaximumHeight}, step{1,1};
};

inline WidgetSizeLimits widgetSizeLimits(const nlohmann::json& card, const nlohmann::json& values)
{
    WidgetSizeLimits result;
    const auto keys = widgetDimensionKeys(card,values);
    for (const auto& item : card.at("settings")) {
        const auto key = item.at("key").get<std::string>();
        const bool width = key == keys.first;
        if ((!width && key != keys.second) || item.at("type") != "number") continue;
        const auto lower = width ? double(widgetMinimumWidth) : double(widgetMinimumHeight);
        const auto upper = width ? double(widgetMaximumWidth) : double(widgetMaximumHeight);
        const auto low = static_cast<int>(std::ceil(std::clamp(item.at("min").get<double>(),lower,upper)));
        const auto high = static_cast<int>(std::floor(std::clamp(item.at("max").get<double>(),double(low),upper)));
        const auto step = std::max(1,static_cast<int>(std::lround(std::clamp(item.at("step").get<double>(),1.0,upper-lower+1))));
        if (width) { result.minimum.setWidth(std::clamp(low,180,640)); result.maximum.setWidth(std::clamp(high,result.minimum.width(),640)); result.step.setWidth(step); }
        else { result.minimum.setHeight(std::clamp(low,widgetMinimumHeight,widgetMaximumHeight)); result.maximum.setHeight(std::clamp(high,result.minimum.height(),widgetMaximumHeight)); result.step.setHeight(step); }
    }
    return result;
}

inline QSize widgetSizeFromSettings(const nlohmann::json& card, QSize fallback, const nlohmann::json& values)
{
    const auto [width,height] = widgetDimensionKeys(card,values);
    const auto dimension = [&](const std::string& key, int initial, int low, int high) {
        const auto value = values.find(key);
        return value != values.end() && value->is_number() && std::isfinite(value->get<double>())
            ? static_cast<int>(std::lround(std::clamp(value->get<double>(), double(low), double(high)))) : std::clamp(initial,low,high);
    };
    return {dimension(width,fallback.width(),widgetMinimumWidth,widgetMaximumWidth),
            dimension(height,fallback.height(),widgetMinimumHeight,widgetMaximumHeight)};
}

inline bool widgetSizeSetting(const nlohmann::json& card, const std::string& key)
{
    if (key == "windowWidth" || key == "windowHeight") return true;
    if (!card.contains("sizeProfiles")) return false;
    const auto& profiles = card.at("sizeProfiles");
    if (profiles.at("selector") == key) return true;
    for (const auto& entry : profiles.at("profiles"))
        if (entry.at("width") == key || entry.at("height") == key) return true;
    return false;
}
