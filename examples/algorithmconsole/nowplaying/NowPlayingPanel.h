#pragma once

#include <QWidget>
#include <QJsonObject>
#include <memory>

namespace nowplaying {

class NowPlayingPanel : public QWidget {
public:
    explicit NowPlayingPanel(QWidget *parent = nullptr);
    ~NowPlayingPanel() override;
    void setCaptureActive(bool active);
    QJsonObject snapshot() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace nowplaying
