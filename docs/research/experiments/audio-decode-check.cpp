#include "AudioSession.cpp"
#include <fstream>
#include <iomanip>
#include <iostream>

int wmain(int argc, wchar_t** argv)
{
    if (argc < 2) return 1;
    try {
        Apartment apartment;
        MotionPlayback request; request.source = MotionSource::File; request.path = argv[1];
        const bool cancel = argc > 2 && std::wstring(argv[2]) == L"--cancel";
        int checks = 0;
        const auto audio = loadAudio(request, [&] { return cancel && ++checks > 5; });
        double energy = 0, peak = 0;
        for (float sample : audio->samples) {
            if (!std::isfinite(sample)) throw std::runtime_error("Non-finite decoded sample");
            energy += double(sample) * sample;
            peak = std::max(peak, double(std::abs(sample)));
        }
        if (argc > 2 && !cancel) {
            std::ofstream output(argv[2], std::ios::binary);
            output.write(reinterpret_cast<const char*>(audio->samples.data()), std::streamsize(audio->samples.size() * sizeof(float)));
            if (!output) throw std::runtime_error("Cannot write decoded samples");
        }
        std::cout << std::setprecision(12) << "{\"sampleRate\":" << audio->rate << ",\"channels\":" << audio->channels
            << ",\"frames\":" << audio->frames() << ",\"duration\":" << double(audio->frames()) / audio->rate
            << ",\"rms\":" << (audio->samples.empty() ? 0 : std::sqrt(energy / audio->samples.size()))
            << ",\"peak\":" << peak << ",\"cancelled\":" << (cancel ? "true" : "false") << "}\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n'; return 2;
    }
}
