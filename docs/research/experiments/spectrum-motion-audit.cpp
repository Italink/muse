#include "AudioSession.cpp"
#include <fstream>
#include <iomanip>
#include <iostream>

void capture(const AudioData& audio, const std::wstring& output)
{
    MotionControls controls;
    MotionAnalyser analyser(audio.rate, controls.fftSize);
    analyser.setControls(controls);
    std::ofstream csv(output);
    csv << std::setprecision(12) << "time,row,mean,maximum,clipped";
    for (int i = 0; i < controls.bandCount; ++i) csv << ",band" << i;
    csv << '\n';
    const auto limit = std::min(audio.frames(), std::size_t(audio.rate) * 6);
    for (std::size_t offset = 0; offset + MotionHop <= limit; offset += MotionHop) {
        analyser.push(audio.samples.data() + offset * audio.channels, MotionHop, audio.channels);
        const auto frame = analyser.frame();
        if (!frame.samples || (offset / MotionHop) % 3) continue;
        for (int row = 0; row < MotionVariantCount; ++row) {
            csv << frame.audioTime << ',' << row << ',' << frame.means[row]
                << ',' << frame.maxima[row] << ',' << frame.clipped[row];
            for (int i = 0; i < frame.bandCount; ++i) csv << ',' << frame.bars[row][i];
            csv << '\n';
        }
    }
    if (!csv) throw std::runtime_error("Cannot write audit CSV");
}

int wmain(int argc, wchar_t** argv)
{
    if (argc != 4) return 1;
    try {
        Apartment apartment;
        MotionPlayback request;
        request.source = MotionSource::Clusters;
        const auto diagnostic = loadAudio(request, [] { return false; });
        capture(*diagnostic, argv[2]);
        request.source = MotionSource::File;
        request.path = argv[1];
        const auto mixedAudio = loadAudio(request, [] { return false; });
        capture(*mixedAudio, argv[3]);
        std::cout << "Decoded published mix: " << mixedAudio->rate << " Hz, "
            << mixedAudio->channels << " channels, " << mixedAudio->frames() << " frames\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 2;
    }
}
