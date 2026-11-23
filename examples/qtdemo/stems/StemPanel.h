#pragma once
#include <QWidget>
#include <QJsonObject>
#include <functional>
#include <memory>
#include <spectrum/Session.h>
#include <spectrum/Stems.h>

class StemPanel : public QWidget {
public:
    StemPanel(spectrum::AudioSession &session,
              std::function<void(bool)> monitorChanged,
              std::function<void()> updateRequested,
              QWidget *parent = nullptr);
    ~StemPanel();
    void enableSeparation(bool enabled);
    void setPerformance(spectrum::StemPerformance value);
    void setProvider(const QString &name);
    void setModelBundle(const QString &path);
    void setRuntimeDirectory(const QString &path);
    void setGpuDevice(int index);
    void setAnalysisConfig(const spectrum::AnalysisConfig &config);
    void poll(const spectrum::AnalysisFrame &frame);
    void recordTo(const QString &directory);
    QJsonObject snapshot() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
