#include "QueuedUpdate.h"
#include <QCoreApplication>
#include <atomic>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <vector>

namespace {
void require(bool value, const char *message)
{
    if (!value)
        throw std::runtime_error(message);
}
} // namespace
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    try {
        QObject context;
        std::vector<std::uint64_t> received;
        spectrum::demo::QueuedUpdate update(&context,
                                            [&](auto sequence) { received.push_back(sequence); });
        std::thread producer([&] {
            for (std::uint64_t sequence = 1; sequence <= 1000; ++sequence)
                update.post(sequence);
        });
        producer.join();
        require(received.empty() && update.posted() == 1 && update.maximumPending() == 1 &&
                    update.coalesced() == 999,
                "Blocked GUI accumulated stale notifications");
        app.processEvents();
        require(received.size() == 1 && received[0] == 1000,
                "GUI did not receive the latest sequence");
        update.post(1001);
        update.close();
        app.processEvents();
        require(received.size() == 1, "Closed notification invoked a stale consumer");
        auto target = std::make_unique<QObject>();
        spectrum::demo::QueuedUpdate destroyed(target.get(), [&](auto) {
            throw std::runtime_error("Destroyed context received a callback");
        });
        destroyed.post(1);
        destroyed.close();
        target.reset();
        app.processEvents();
        int calls = 0;
        spectrum::demo::QueuedUpdate *recursive = nullptr;
        spectrum::demo::QueuedUpdate followup(&context, [&](auto sequence) {
            ++calls;
            if (sequence == 1)
                recursive->post(2);
        });
        recursive = &followup;
        followup.post(1);
        app.processEvents();
        app.processEvents();
        require(calls == 2 && followup.sequence() == 2 && followup.maximumPending() == 1,
                "Notification arriving during consumption was lost");
        std::cout << "Queued updates: bounded backlog, latest sequence, close, destruction and "
                     "followup passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
