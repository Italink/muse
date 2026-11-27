#pragma once

#include "Packages.h"
#include <functional>

class PackageWriter {
public:
    explicit PackageWriter(files::path dataDirectory) : data(std::move(dataDirectory)) {}
    Json install(const Json& arguments, const std::function<void(const Package&)>& authorize = {}) const;
    static Json describe(const Package& package, bool widget);
    static Json readFile(const Package& package, const std::string& path, const std::string& encoding);
private:
    files::path data;
};
