#pragma once

#include <QWidget>
#include <QJsonObject>
#include <memory>
#include <spectrum/Analysis.h>
#include <spectrum/Stems.h>

class ExampleWidget : public QWidget {
public:
    explicit ExampleWidget(QWidget *parent = nullptr);
    ~ExampleWidget();
    void openFile(const QString &path);
    void selectOutput(const QString &id);
    void selectMicrophone(const QString &id = {});
    void selectMixed(const QString &outputId, const QString &inputId);
    void setSilent(bool silent);
    void setAnalysisConfig(const spectrum::AnalysisConfig &config);
    void enableStems(bool enabled);
    void setStemPerformance(spectrum::StemPerformance value);
    void setStemProvider(const QString &name);
    void setStemModelBundle(const QString &path);
    void setStemRuntimeDirectory(const QString &path);
    void setStemGpuDevice(int index);
    void recordStems(const QString &directory);
    QJsonObject stemState() const;
    bool saveSnapshot(const QString &path);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
