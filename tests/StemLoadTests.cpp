#include "../examples/algorithmconsole/stems/StemLoadMonitor.h"
#include <iostream>
#include <stdexcept>

namespace {
void require(bool value, const char *message)
{
    if (!value)
        throw std::runtime_error(message);
}
using Monitor = spectrum::demo::StemLoadMonitor;
constexpr double Batch = 1024 * 1000. / 44100;
void boundaryJitter()
{
    Monitor monitor;
    int transitions = 0;
    bool previous = false;
    for (int i = 0; i < 200; ++i) {
        const bool warning = monitor.update(
            {i * 25., i % 2 ? 25.3 : 21., Batch, 20, 1, std::uint64_t(i + 1), 0, true});
        transitions += warning != previous;
        previous = warning;
    }
    std::cout << "Boundary trace: " << transitions << " warning transitions over 5 seconds\n";
    require(transitions <= 1 && !previous,
            "Processing status flickers with isolated deadline crossings");
}
void sustainedOverloadAndRecovery()
{
    Monitor monitor;
    for (int i = 0; i < 15; ++i)
        require(!monitor.update({i * 25., 35, Batch, 20, 1, std::uint64_t(i + 1), 0, true}),
                "Startup spike immediately triggered an overload warning");
    for (int i = 15; i < 100; ++i)
        monitor.update({i * 25., 35, Batch, 20, 1, std::uint64_t(i + 1), 0, true});
    require(monitor.overloaded(), "Sustained slow processing did not trigger a warning");
    for (int i = 100; i < 200; ++i)
        monitor.update({i * 25., i % 2 ? 25.3 : 23.3, Batch, 20, 1, std::uint64_t(i + 1), 0, true});
    require(monitor.overloaded(), "A borderline recovery repeatedly clears the warning");
    for (int i = 200; i < 400; ++i)
        monitor.update({i * 25., 12, Batch, 5, 1, std::uint64_t(i + 1), 0, true});
    require(!monitor.overloaded(), "Healthy processing did not clear the warning");
}
void freshSamplesAndReset()
{
    Monitor monitor;
    for (int i = 0; i < 500; ++i)
        monitor.update({i * 10., 40, Batch, 20, 1, 1, 0, true});
    require(!monitor.overloaded(),
            "Repeated UI polling treated one slow inference as sustained overload");
    for (int i = 500; i < 650; ++i)
        monitor.update({i * 25., 40, Batch, 20, 1, std::uint64_t(i), 0, true});
    require(monitor.overloaded(), "Fresh slow inferences were not observed");
    require(!monitor.update({17000, 40, 2 * Batch, 20, 1, 650, 0, true}),
            "Profile switch retained the old warning");
    require(!monitor.update({17025, 40, Batch, 20, 2, 651, 0, true}),
            "Generation switch retained the old warning");
    require(!monitor.update({17050, 40, Batch, 20, 2, 652, 0, false}),
            "Pause or silence retained the old warning");
}
void queuePressure()
{
    Monitor monitor;
    for (int i = 0; i < 80; ++i)
        monitor.update({i * 25., 12, Batch, 100, 1, std::uint64_t(i + 1), 0, true});
    require(monitor.overloaded(), "Sustained input backlog was hidden by fast inference timings");
    monitor.reset();
    for (int i = 0; i < 100; ++i)
        monitor.update(
            {i * 25., 12, Batch, 10, 1, std::uint64_t(i + 1), i < 10 ? 0u : 1024u, true});
    require(!monitor.overloaded(),
            "One isolated dropped block became a persistent overload warning");
    for (int i = 100; i < 200; ++i)
        monitor.update(
            {i * 25., 12, Batch, 10, 1, std::uint64_t(i + 1), std::uint64_t(i) * 1024, true});
    require(monitor.overloaded(), "Continuing audio drops did not trigger a warning");
}
} // namespace
int main()
{
    try {
        boundaryJitter();
        sustainedOverloadAndRecovery();
        freshSamplesAndReset();
        queuePressure();
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "Stem load warning stability, sustained overload, recovery and input queue: OK\n";
}
