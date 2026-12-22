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
    std::optional<bool> elevated;
    std::vector<Process> processes;
    std::vector<Service> services;
    std::vector<std::string> drivers;
    bool processes_complete{true}, services_complete{true}, drivers_complete{true};
    std::vector<std::string> warnings;
};
struct Changes {
    std::vector<std::string> added, removed, changed;
    bool comparable{true};
    std::string reason;
};
struct ServiceChange { Service before, after; };
struct Diff {
    Changes processes, services, drivers;
    unsigned uncertain_processes{};
    std::string before_at, after_at;
    std::vector<std::string> warnings;
    std::vector<Process> added_processes, removed_processes;
    std::vector<Service> added_services, removed_services;
    std::vector<ServiceChange> changed_services;
};
Snapshot read_snapshot(const std::filesystem::path&);
void write_snapshot(const std::filesystem::path&, const Snapshot&);
Diff compare(const Snapshot&, const Snapshot&);
std::string report(const Diff&, bool json);
std::string display_text(const std::string&);
}
