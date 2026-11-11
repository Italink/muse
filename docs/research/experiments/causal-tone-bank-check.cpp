#include "CausalToneBank.h"
#include <iomanip>
#include <iostream>
#include <stdexcept>

void require(bool condition, const char* message)
{ if (!condition) throw std::runtime_error(message); }

int main()
{
    using Bank = CausalToneBank<64>;
    constexpr int rate = 44100, count = 64, hop = 256;
    constexpr double pi = 3.14159265358979323846;
    double calibrationError = 0, stereoError = 0, scalingError = 0;
    for (int selected : {0, 15, 31, 47, 63}) {
        Bank mono(rate, 2048, hop, count, 40, 12000, true);
        Bank stereo(rate, 2048, hop, count, 40, 12000, true);
        Bank quieter(rate, 2048, hop, count, 40, 12000, true);
        const double frequency = 40 * std::pow(12000.0 / 40, (selected + .5) / count);
        for (int sample = 0; sample < Bank::HistorySize * 2; ++sample) {
            const float value = float(.12 * std::sin(2 * pi * frequency * sample / rate));
            const std::array<float, 2> opposite{value, -value};
            const float small = value * .125f;
            mono.pushFrame(&value, 1); stereo.pushFrame(opposite.data(), 2); quieter.pushFrame(&small, 1);
        }
        const auto a = mono.analyse(1), b = stereo.analyse(2), c = quieter.analyse(1);
        const double expected = .12 / std::sqrt(2.0);
        const std::array<Bank::Bands, 4> originals{a.fixed, a.variable, a.covered, a.continuous};
        const std::array<Bank::Bands, 4> opposites{b.fixed, b.variable, b.covered, b.continuous};
        const std::array<Bank::Bands, 4> reduced{c.fixed, c.variable, c.covered, c.continuous};
        for (int variant = 0; variant < 4; ++variant) {
            const auto& x = originals[variant];
            const auto& y = opposites[variant];
            const auto& z = reduced[variant];
            calibrationError = std::max(calibrationError, std::abs(x[selected] / expected - 1));
            for (int band = 0; band < count; ++band) {
                require(std::isfinite(x[band]), "Non-finite tone amplitude");
                stereoError = std::max(stereoError, std::abs(x[band] - y[band]));
                scalingError = std::max(scalingError, std::abs(x[band] - z[band] * 8));
            }
        }
    }
    require(calibrationError < .01, "Tone RMS calibration failed");
    require(stereoError < 1e-13, "Antiphase stereo lost power");
    require(scalingError < 1e-12, "Tone gain scaling failed");
    Bank silence(rate, 2048, hop, count, 40, 12000, true);
    const auto zero = silence.analyse(2);
    double delayError = 0;
    for (int band = 0; band < count; ++band) {
        require(zero.fixed[band] == 0 && zero.variable[band] == 0 && zero.covered[band] == 0 && zero.continuous[band] == 0, "Silence was not zero");
        const double center = (silence.coveredWindowSamples(band) - 1) * .5;
        delayError = std::max(delayError, std::abs(silence.resonatorDelaySamples(band) - center));
    }
    require(delayError < 1e-8, "Resonator center-frequency delay did not match window center");
    double weakestPulse = 1, weakestContinuousPulse = 1;
    for (int offset : {0, 1, 63, 127, 128, 191, 254, 255}) {
        Bank pulse(rate, 2048, hop, count, 40, 12000, true);
        double maximum = 0, maximumContinuous = 0;
        for (int sample = 0; sample < 3 * hop; ++sample) {
            const float value = sample == offset ? .1f : 0;
            pulse.pushFrame(&value, 1);
            if ((sample + 1) % hop == 0) {
                const auto frame = pulse.analyse(1);
                maximum = std::max(maximum, frame.covered[count - 1]);
                maximumContinuous = std::max(maximumContinuous, frame.continuous[count - 1]);
            }
        }
        weakestPulse = std::min(weakestPulse, maximum);
        weakestContinuousPulse = std::min(weakestContinuousPulse, maximumContinuous);
    }
    require(weakestPulse > .0002, "A pulse fell between observation windows");
    require(weakestContinuousPulse > .0001, "A pulse disappeared from continuous state");
    std::cout << std::setprecision(12) << "{\"max_relative_tone_calibration_error\":" << calibrationError
        << ",\"antiphase_power_error\":" << stereoError << ",\"gain_scaling_error\":" << scalingError
        << ",\"shortest_window_samples\":" << silence.windowSamples(count - 1, true)
        << ",\"longest_window_samples\":" << silence.windowSamples(0, true)
        << ",\"shortest_covered_window_samples\":" << silence.coveredWindowSamples(count - 1)
        << ",\"resonator_delay_match_error_samples\":" << delayError
        << ",\"weakest_pulse_response\":" << weakestPulse
        << ",\"weakest_continuous_pulse_response\":" << weakestContinuousPulse << "}\n";
}
