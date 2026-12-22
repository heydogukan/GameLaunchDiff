#pragma once
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace gld {
struct Process {
    std::uint32_t pid{}, parent{};
    std::string name;
    std::optional<std::uint64_t> created;
};
struct Service { std::string name; std::uint32_t state{}, type{}; };
struct Snapshot {
    std::string captured_at;
    std::vector<Process> processes;
    std::vector<Service> services;
    std::vector<std::string> drivers;
    bool processes_complete{true}, services_complete{true}, drivers_complete{true};
    std::vector<std::string> warnings;
};
struct Changes {
    std::vector<std::string> added, removed, changed;
    bool comparable{true};
};
struct Diff {
    Changes processes, services, drivers;
    unsigned uncertain_processes{};
};
Snapshot read_snapshot(const std::filesystem::path&);
void write_snapshot(const std::filesystem::path&, const Snapshot&);
Diff compare(const Snapshot&, const Snapshot&);
std::string report(const Diff&, bool json);
}
