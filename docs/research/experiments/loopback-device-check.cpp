#include "AudioSession.cpp"
#include <iomanip>
#include <iostream>

std::string jsonString(const std::string& value)
{
    std::string result = "\"";
    for (unsigned char c : value) {
        if (c == '"' || c == '\\') { result += '\\'; result += char(c); }
        else if (c < 32) result += " ";
        else result += char(c);
    }
    return result + '"';
}

int wmain(int argc, wchar_t** argv)
{
    try {
        Apartment apartment;
        const auto devices = audioOutputDevices();
        if (argc > 1 && std::wstring(argv[1]) == L"--list") {
            std::cout << '[';
            for (std::size_t i = 0; i < devices.size(); ++i) {
                const auto& device = devices[i];
                if (i) std::cout << ',';
                std::cout << "{\"id\":" << jsonString(utf8(device.id.c_str())) << ",\"name\":" << jsonString(device.name)
                    << ",\"isDefault\":" << (device.isDefault ? "true" : "false") << '}';
            }
            std::cout << "]\n";
            return 0;
        }
        const auto defaultDevice = std::find_if(devices.begin(), devices.end(), [](const auto& device) { return device.isDefault; });
        if (defaultDevice == devices.end()) throw std::runtime_error("A default audio output is required for this hardware check");

        AudioSession session;
        MotionControls settings;
        settings.rhythmStudy = true; settings.fftSize = 2048; settings.bandCount = 64;
        settings.lowFrequency = 40; settings.highFrequency = 12000; settings.logFrequency = true;
        settings.peakWidth = 1.5; settings.contrast = 1.2; settings.coupling = .85; settings.releaseMs = 180;
        session.setControls(settings);
        const auto waitFor = [&](const auto& accept, const char* operation) {
            const auto deadline = Clock::now() + std::chrono::seconds(8);
            MotionStatus status;
            while (Clock::now() < deadline) {
                status = session.snapshot();
                if (accept(status)) return status;
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            throw std::runtime_error(std::string(operation) + ": " + status.error);
        };

        MotionPlayback request;
        request.outputDeviceId = L"{SpectrumEngine-invalid-render-endpoint}";
        unsigned previous = session.snapshot().generation;
        session.setPlayback(request);
        auto status = waitFor([&](const auto& value) {
            return value.generation > previous && !value.ready && !value.error.empty();
        }, "Invalid endpoint was not rejected");
        std::cout << "{\"invalidEndpointRejected\":true}\n";

        previous = status.generation;
        request.outputDeviceId.clear();
        session.setPlayback(request);
        status = waitFor([&](const auto& value) {
            return value.generation > previous && value.ready && value.error.empty() && value.outputDeviceId == defaultDevice->id;
        }, "Default capture failed to recover");

        std::shared_ptr<AudioData> audio;
        std::unique_ptr<Player> player;
        if (argc > 1) {
            MotionPlayback file; file.source = MotionSource::File; file.path = argv[1];
            audio = loadAudio(file, [] { return false; });
            player = std::make_unique<Player>(*audio, 0, std::min(audio->frames(), std::size_t(audio->rate) * 4));
        }
        double maximum = 0, maximumRms = -120;
        const auto end = Clock::now() + std::chrono::seconds(3);
        while (Clock::now() < end) {
            status = session.snapshot();
            if (!status.error.empty()) throw std::runtime_error(status.error);
            maximum = std::max(maximum, status.frame.maxima[20]);
            maximumRms = std::max(maximumRms, status.frame.rmsDb);
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        if (!status.ready || !status.frame.samples || (player && (maximum <= 0 || maximumRms <= -75)))
            throw std::runtime_error("Loopback did not produce the expected live spectrum");
        std::cout << std::setprecision(12) << "{\"followDefault\":true,\"id\":" << jsonString(utf8(status.outputDeviceId.c_str()))
            << ",\"channels\":" << status.channels << ",\"sampleRate\":" << status.frame.sampleRate
            << ",\"samples\":" << status.frame.samples << ",\"row20Maximum\":" << maximum << ",\"maximumRmsDb\":" << maximumRms << "}\n";
        player.reset();

        for (const auto& device : devices) {
            previous = status.generation;
            request.outputDeviceId = device.id;
            session.setPlayback(request);
            status = waitFor([&](const auto& value) {
                return value.generation > previous && value.ready && value.error.empty() && value.outputDeviceId == device.id &&
                    value.frame.samples >= MotionHop * 4;
            }, "Explicit endpoint capture failed");
            std::cout << "{\"explicitEndpoint\":" << jsonString(device.name) << ",\"id\":" << jsonString(utf8(status.outputDeviceId.c_str()))
                << ",\"sampleRate\":" << status.frame.sampleRate << ",\"samples\":" << status.frame.samples << "}\n";
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n'; return 2;
    }
}
