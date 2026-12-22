#include "snapshot.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

void check(bool condition, const char* msg) {
    if(!condition) throw std::runtime_error(msg);
}
int main() {
    using namespace gld;
    auto path=std::filesystem::temp_directory_path()/"gld-snapshot-test.json";
    try {
        Snapshot a,b;
        a.captured_at="2026-12-23T00:00:00Z";
        a.processes={{1,0,"game.exe",123},{2,0,"old.exe",456},{3,0,"same.exe",987},{4,0,"unknown.exe",std::nullopt}};
        b.processes={{1,0,"game.exe",123},{2,0,"new.exe",777},{3,0,"same.exe",988},{4,0,"unknown.exe",std::nullopt},{5,0,"newer.exe",999}};
        a.services={{"ServiceA",1,16},{"Gone",4,1}};
        b.services={{"servicea",4,16},{"New",4,1}};
        a.drivers={"C:\\Windows\\A.sys","C:\\old.sys"};
        b.drivers={"c:\\windows\\a.sys","C:\\new.sys"};
        a.warnings={"escape \" \\ \n", "Turkish: \xC4\xB1"};
        write_snapshot(path,a);
        auto r=read_snapshot(path);
        check(r.warnings==a.warnings,"JSON string round-trip");
        check(r.processes[0].created==123,"process identity round-trip");
        check(r.drivers==a.drivers,"driver path round-trip");
        auto d=compare(r,b);
        check(d.processes.added.size()==3 && d.processes.removed.size()==2,"process add, remove and PID reuse");
        check(d.uncertain_processes==1,"uncertain identity");
        check(d.services.added.size()==1 && d.services.removed.size()==1 && d.services.changed.size()==1,"service changes");
        check(d.drivers.added.size()==1 && d.drivers.removed.size()==1,"driver changes");
        check(report(d,true).find("\"uncertain_processes\":1")!=std::string::npos,"JSON report");
        check(report(d,false).find("ServiceA: stopped -> running")!=std::string::npos,"text report");
        b.drivers_complete=false;
        d=compare(a,b);
        check(!d.drivers.comparable && d.drivers.added.empty() && d.drivers.removed.empty(),"incomplete capture must not produce changes");
        auto same=compare(a,a);
        check(same.processes.added.empty() && same.services.changed.empty() && same.drivers.removed.empty(),"identical snapshots");
        { std::ofstream f(path); f<<"{\"schema_version\":2,"; }
        bool rejected=false;
        try { (void)read_snapshot(path); } catch(const std::exception&) { rejected=true; }
        check(rejected,"reject truncated snapshot");
        { std::ofstream f(path); f<<R"({"schema_version":2,"tool":"GameLaunchDiff","captured_at":"x","processes_complete":true,"services_complete":true,"drivers_complete":true,"warnings":["\u00e9","\ud83d\ude00"],"processes":[],"services":[],"drivers":[]})"; }
        r=read_snapshot(path);
        check(r.warnings[0]=="\xc3\xa9" && r.warnings[1]=="\xf0\x9f\x98\x80","Unicode escape decoding");
        std::filesystem::remove(path);
        std::cout<<"All snapshot tests passed\n";
        return 0;
    } catch(const std::exception& e) {
        std::filesystem::remove(path);
        std::cerr<<e.what()<<"\n"; return 1;
    }
}
