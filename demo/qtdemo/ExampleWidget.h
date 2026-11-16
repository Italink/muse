#pragma once

#include <QWidget>
#include <QJsonObject>
#include <memory>
#include <spectrum/Analysis.h>

class ExampleWidget : public QWidget {
public:
    explicit ExampleWidget(QWidget* parent = nullptr);
    ~ExampleWidget();
    void openFile(const QString& path);
    void selectOutput(const QString& id);
    void selectMicrophone(const QString& id = {});
    void setSilent(bool silent);
    void setAnalysisConfig(const spectrum::AnalysisConfig& config);
    void enableStems(bool enabled);
    void setStemLatency(int milliseconds);
    void setStemProfile(int hops);
    void setStemProvider(const QString& name);
    void setStemModelPath(const QString& path);
    void setStemRuntimeDirectory(const QString& path);
    void setStemGpuDevice(int index);
    void recordStems(const QString& directory);
    QJsonObject stemState() const;
    bool saveSnapshot(const QString& path);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
