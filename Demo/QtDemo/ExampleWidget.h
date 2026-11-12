#pragma once

#include <QWidget>
#include <memory>
#include <Spectrum/Analysis.h>

class ExampleWidget : public QWidget {
public:
    explicit ExampleWidget(QWidget* parent = nullptr);
    ~ExampleWidget();
    void openFile(const QString& path);
    void selectOutput(const QString& id);
    void selectMicrophone(const QString& id = {});
    void setSilent(bool silent);
    void setAnalysisConfig(const spectrum::AnalysisConfig& config);
    bool saveSnapshot(const QString& path);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
