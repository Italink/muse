#pragma once

#include <QWidget>
#include <memory>

class ExampleWidget : public QWidget {
public:
    explicit ExampleWidget(QWidget* parent = nullptr);
    ~ExampleWidget();
    void openFile(const QString& path);
    void selectOutput(const QString& id);
    void setSilent(bool silent);
    bool saveSnapshot(const QString& path);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
