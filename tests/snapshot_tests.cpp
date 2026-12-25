#include "snapshot.hpp"
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>

namespace {
int assertions=0;
void check(bool condition,const char* msg) {
    ++assertions;
    if(!condition) throw std::runtime_error(msg);
}
template<class F> void rejects(F fn,const char* msg) {
    bool caught=false;
    try { fn(); } catch(const std::exception&) { caught=true; }
    check(caught,msg);
}
struct TempDir {
    std::filesystem::path path;
    TempDir() {
        std::random_device r;
        for(int attempt=0;attempt<16;++attempt) {
            auto candidate=std::filesystem::temp_directory_path()/("gld-tests-"+std::to_string(r())+"-"+std::to_string(r()));
            if(std::filesystem::create_directory(candidate)) { path=candidate; return; }
        }
        throw std::runtime_error("Cannot reserve test directory");
    }
    ~TempDir() { std::error_code ec; std::filesystem::remove_all(path,ec); }
};
void write_raw(const std::filesystem::path& p,const std::string& data) {
    std::ofstream f(p,std::ios::binary|std::ios::trunc);
    f<<data; f.close();
    if(!f) throw std::runtime_error("Failed to write fixture");
}
}

int main() {
    using namespace gld;
    try {
        TempDir temp;
        const auto path=temp.path/std::filesystem::path(u8"test-\u0131\u015f\u00e7.json");
        Snapshot a,b;
        a.captured_at="2026-12-23T00:00:00Z";
        b.captured_at="2026-12-23T00:01:00Z";
        a.elevated=b.elevated=false;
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
        check(r.elevated.has_value() && !*r.elevated,"false elevation round-trip");
        check(r.captured_at==a.captured_at,"timestamp round-trip");
        auto d=compare(r,b);
        check(d.processes.added.size()==3 && d.processes.removed.size()==2,"process add, remove and PID reuse");
        check(d.added_processes.size()==3 && d.removed_processes.size()==2,"typed process records");
        check(d.uncertain_processes==1,"uncertain identity");
        check(d.services.added.size()==1 && d.services.removed.size()==1 && d.services.changed.size()==1,"service changes");
        check(d.changed_services[0].before.state==1 && d.changed_services[0].after.state==4,"typed service records");
        check(d.drivers.added.size()==1 && d.drivers.removed.size()==1,"driver changes");
        check(report(d,true).find("\"uncertain_processes\":1")!=std::string::npos,"JSON report");
        check(report(d,true).find("\"added_records\":")!=std::string::npos,"typed JSON report");
        check(report(d,false).find("ServiceA: stopped -> running")!=std::string::npos,"text report");
        check(d.before_at==a.captured_at && d.after_at==b.captured_at,"report timestamps");
        b.drivers_complete=false;
        d=compare(a,b);
        check(!d.drivers.comparable && d.drivers.added.empty() && d.drivers.removed.empty(),"incomplete capture must not produce changes");
        b.drivers_complete=true;
        b.elevated=true;
        d=compare(a,b);
        check(!d.services.comparable && !d.drivers.comparable && d.processes.comparable,"elevation mismatch");
        check(d.services.reason=="capture elevation differs","elevation reason");
        b.elevated=false;
        auto incomplete=a; incomplete.processes_complete=false; incomplete.services_complete=false; incomplete.drivers_complete=false;
        d=compare(incomplete,b);
        check(!d.processes.comparable && !d.services.comparable && !d.drivers.comparable,"all incomplete");
        check(d.added_processes.empty() && d.changed_services.empty(),"no records for incomplete comparisons");
        auto same=compare(a,a);
        check(same.processes.added.empty() && same.services.changed.empty() && same.drivers.removed.empty(),"identical snapshots");
        check(display_text("bad\x1b[31m\n")=="bad\\x1b[31m\\x0a","escape terminal control characters");
        const std::string bidi="game.exe \xd8\x9c \xe2\x80\x8e \xe2\x80\x8f \xe2\x80\xaa \xe2\x80\xae \xe2\x81\xa6 \xe2\x81\xa9";
        check(display_text(bidi)=="game.exe \\u061c \\u200e \\u200f \\u202a \\u202e \\u2066 \\u2069",
              "escape Unicode bidi formatting characters");
        check(display_text("Turkish: \xc4\xb1")=="Turkish: \xc4\xb1","preserve ordinary Unicode text");
        Diff unsafe;
        unsafe.processes.added={bidi};
        check(report(unsafe,false).find("\\u202e")!=std::string::npos,"escape bidi characters in text reports");
        check(report(unsafe,true).find(bidi)!=std::string::npos,"preserve original names in JSON reports");
        // Atomic replacement, including an unsuccessful replacement of a valid snapshot.
        write_snapshot(path,b);
        check(read_snapshot(path).captured_at==b.captured_at,"existing file replacement");
        auto invalid=b;
        invalid.processes.push_back(invalid.processes.front());
        rejects([&]{write_snapshot(path,invalid);},"reject duplicate identity on write");
        check(read_snapshot(path).captured_at==b.captured_at,"preserve old file on validation failure");
        invalid=b;
        invalid.processes[0].name=std::string("\xc0\xaf",2);
        rejects([&]{write_snapshot(path,invalid);},"reject invalid UTF-8 on write");
        check(read_snapshot(path).captured_at==b.captured_at,"preserve old file after staged read failure");
        check(std::distance(std::filesystem::directory_iterator(temp.path),std::filesystem::directory_iterator{})==1,"staging cleanup");
        rejects([&]{write_snapshot(temp.path/"missing"/"snapshot.json",a);},"missing destination directory");
        const std::string base=R"({"schema_version":2,"tool":"GameLaunchDiff","captured_at":"x","processes_complete":true,"services_complete":true,"drivers_complete":true,"warnings":["\u00e9","\ud83d\ude00"],"processes":[],"services":[],"drivers":[]})";
        write_raw(path,base);
        r=read_snapshot(path);
        check(r.warnings[0]=="\xc3\xa9" && r.warnings[1]=="\xf0\x9f\x98\x80","Unicode escape decoding");
        check(!r.elevated,"legacy schema v2 support");
        write_raw(path,"\xef\xbb\xbf"+base);
        check(read_snapshot(path).captured_at=="x","UTF-8 BOM");
        auto bad=[&](const std::string& text,const char* reason) {
            write_raw(path,text); rejects([&]{(void)read_snapshot(path);},reason);
        };
        bad("{\"schema_version\":2,","truncated snapshot");
        bad(base+"junk","trailing bytes");
        bad("{\"schema_version\":2,"+base.substr(1),"duplicate JSON key");
        bad("{\"schema_version\":99,"+base.substr(base.find(",")+1),"unsupported schema");
        auto corrupted=base;
        corrupted.replace(corrupted.find("\\u00e9"),6,"\\ud800");
        bad(corrupted,"unpaired surrogate");
        corrupted=base; corrupted.replace(corrupted.find("\\u00e9"),6,std::string("\xed\xa0\x80",3));
        bad(corrupted,"raw surrogate UTF-8");
        corrupted=base; corrupted.replace(corrupted.find("\\u00e9"),6,std::string("\xf4\x90\x80\x80",4));
        bad(corrupted,"out-of-range UTF-8");
        corrupted=base; corrupted.replace(corrupted.find("[]"),2,R"([{"pid":4294967296,"parent_pid":0,"name":"bad","created":null}])");
        bad(corrupted,"PID overflow");
        corrupted=base; corrupted.replace(corrupted.find("[]"),2,R"([{"pid":1,"parent_pid":0,"name":"a","created":null},{"pid":1,"parent_pid":0,"name":"b","created":null}])");
        bad(corrupted,"duplicate PID on read");
        bad(std::string(64,'[')+std::string(64,']'),"depth limit");
        // Exercise the file size limit without allocating a giant fixture in memory.
        { std::ofstream f(path,std::ios::binary|std::ios::trunc); f.seekp(32*1024*1024); f.put('x'); }
        rejects([&]{(void)read_snapshot(path);},"file size limit");
        // Large inventory round-trip and deterministic comparison.
        Snapshot large; large.elevated=true; large.captured_at="test";
        for(std::uint32_t pid=1;pid<=10000;++pid) large.processes.push_back({pid,0,"fixture.exe",pid});
        write_snapshot(path,large);
        auto many=read_snapshot(path);
        check(many.processes.size()==10000 && compare(large,many).processes.added.empty(),"10,000 process inventory");
        std::cout<<assertions<<" assertions passed\n";
        return 0;
    } catch(const std::exception& e) {
        std::cerr<<e.what()<<"\n"; return 1;
    }
}
