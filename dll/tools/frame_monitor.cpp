// External console front end for the same GameReader + GameLog as the overlay.
#include "stdafx.h"
#include "TekkenBot/GameLog.h"

namespace console {
    std::shared_ptr<PlayerSnapshot> p1, p2;
    void AddLog(const std::string& text) { std::cout << text << std::endl; }
    void AddLogError(const std::string& text) { std::cerr << text << std::endl; }
}
namespace overlay {
    void UpdateThrowTimeline(int, const ThrowTimeline&) {}
    void ClearThrowTimelines() {}
    uint64_t AddFlyingText(const std::string&, const std::optional<ScreenAnchor>&,
        const std::string&, const std::optional<WorldPoint>&) {
        static uint64_t id = 0;
        return ++id;
    }
    uint64_t UpdateFlyingText(uint64_t id, const std::string&, const std::optional<ScreenAnchor>&,
        const std::optional<WorldPoint>&) { return id; }
    uint64_t AddPublishedFlyingText(const std::string& text, const std::optional<ScreenAnchor>&,
        const std::optional<WorldPoint>&) { return AddFlyingText(text); }
}

int main(int argc, char** argv) {
    if (argc > 2) {
        std::cerr << "Usage: frame_monitor.exe [path/to/memory_address.ini]\n";
        return 2;
    }
    const char* game = "Polaris-Win64-Shipping.exe";
    auto pid = GameReader::get_pid(game);
    if (!pid) return 1;
    auto base = GameReader::get_module_address(pid, game);
    if (!base) return 1;
    HANDLE process = OpenProcess(PROCESS_VM_READ | SYNCHRONIZE, FALSE, pid);
    if (!process) {
        std::cerr << "Cannot open game for reading (Win32 " << GetLastError() << ").\n";
        return 1;
    }
    int result = 0;
    try {
        auto reader = std::make_shared<GameReader>(argc == 2 ? argv[1] : "config/memory_address.ini", process, base);
        GameLog log;
        std::cout << "Attached to PID " << pid << ". Waiting for match frames. Ctrl+C to exit.\n";
        bool announced = false;
        do {
            log.update(reader);
            if (reader->failed()) { result = 1; break; }
            if (!announced && log.get(true)) {
                announced = true;
                std::cout << "Receiving frames. Strike or block to see frame advantage.\n" << std::flush;
            }
        } while (WaitForSingleObject(process, reader->get_update_wait_ms(0)) == WAIT_TIMEOUT);
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        result = 1;
    }
    CloseHandle(process);
    return result;
}
