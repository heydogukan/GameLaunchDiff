#include "snapshot.hpp"
#include <windows.h>
#include <tlhelp32.h>
#include <winsvc.h>
#include <psapi.h>
#include <algorithm>
#include <cstdio>
#include <iostream>
#include <map>
#include <string_view>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
std::string utf8(const std::wstring& s) {
    if(s.empty()) return {};
    const int n=WideCharToMultiByte(CP_UTF8,0,s.data(),static_cast<int>(s.size()),nullptr,0,nullptr,nullptr);
    if(n<=0) throw std::runtime_error("UTF-8 conversion failed");
    std::string out(static_cast<std::size_t>(n),'\0');
    if(!WideCharToMultiByte(CP_UTF8,0,s.data(),static_cast<int>(s.size()),out.data(),n,nullptr,nullptr))
        throw std::runtime_error("UTF-8 conversion failed");
    return out;
}
struct Handle {
    HANDLE value;
    ~Handle() { if(value && value!=INVALID_HANDLE_VALUE) CloseHandle(value); }
    Handle(const Handle&)=delete;
    Handle& operator=(const Handle&)=delete;
    explicit Handle(HANDLE h):value(h){}
};
struct ScHandle {
    SC_HANDLE value;
    ~ScHandle() { if(value) CloseServiceHandle(value); }
    ScHandle(const ScHandle&)=delete;
    ScHandle& operator=(const ScHandle&)=delete;
    explicit ScHandle(SC_HANDLE h):value(h){}
};
std::string error_message(const char* operation,DWORD code=GetLastError()) {
    return std::string(operation)+" (Win32 error "+std::to_string(code)+")";
}
void incomplete(gld::Snapshot& s,bool& flag,const std::string& msg) {
    flag=false; s.warnings.push_back(msg);
}
std::string utc_now() {
    SYSTEMTIME t{}; GetSystemTime(&t);
    char b[32]{};
    std::snprintf(b,sizeof(b),"%04u-%02u-%02uT%02u:%02u:%02uZ",
        unsigned(t.wYear),unsigned(t.wMonth),unsigned(t.wDay),unsigned(t.wHour),unsigned(t.wMinute),unsigned(t.wSecond));
    return b;
}
std::optional<bool> token_elevated() {
    HANDLE raw=nullptr;
    if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&raw)) return std::nullopt;
    Handle token(raw);
    TOKEN_ELEVATION e{};
    DWORD returned=0;
    if(!GetTokenInformation(token.value,TokenElevation,&e,sizeof(e),&returned)) return std::nullopt;
    return e.TokenIsElevated!=0;
}
std::uint64_t filetime(const FILETIME& t) {
    return (std::uint64_t(t.dwHighDateTime)<<32)|t.dwLowDateTime;
}
std::string lower_ascii(std::string s) {
    for(char& c:s) if(c>='A' && c<='Z') c=char(c-'A'+'a');
    return s;
}
std::optional<std::uint64_t> creation_time(DWORD pid,std::uint64_t latest) {
    Handle h(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid));
    if(!h.value) return std::nullopt;
    FILETIME created{}, exit{}, kernel{}, user{};
    if(!GetProcessTimes(h.value,&created,&exit,&kernel,&user)) return std::nullopt;
    const auto t=filetime(created);
    // A process created after the snapshot was taken cannot identify its entry.
    if(t>latest) return std::nullopt;
    return t;
}
void collect_processes(gld::Snapshot& s) {
    Handle h(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0));
    if(h.value==INVALID_HANDLE_VALUE) {
        incomplete(s,s.processes_complete,error_message("CreateToolhelp32Snapshot failed")); return;
    }
    FILETIME now{}; GetSystemTimeAsFileTime(&now);
    const auto latest=filetime(now);
    PROCESSENTRY32W p{}; p.dwSize=sizeof(p);
    if(!Process32FirstW(h.value,&p)) {
        incomplete(s,s.processes_complete,error_message("Process32First failed")); return;
    }
    do {
        s.processes.push_back({p.th32ProcessID,p.th32ParentProcessID,utf8(p.szExeFile),creation_time(p.th32ProcessID,latest)});
    } while(Process32NextW(h.value,&p));
    const DWORD err=GetLastError();
    if(err!=ERROR_NO_MORE_FILES) incomplete(s,s.processes_complete,error_message("Process32Next failed",err));
}
void collect_services(gld::Snapshot& s) {
    ScHandle scm(OpenSCManagerW(nullptr,nullptr,SC_MANAGER_ENUMERATE_SERVICE));
    if(!scm.value) { incomplete(s,s.services_complete,error_message("OpenSCManager failed")); return; }
    std::vector<BYTE> buffer(256*1024);
    DWORD resume=0;
    std::set<std::string> seen;
    do {
        DWORD needed=0,count=0,previous=resume;
        BOOL ok=EnumServicesStatusExW(scm.value,SC_ENUM_PROCESS_INFO,SERVICE_WIN32|SERVICE_DRIVER,SERVICE_STATE_ALL,
            buffer.data(),static_cast<DWORD>(buffer.size()),&needed,&count,&resume,nullptr);
        DWORD err=ok?ERROR_SUCCESS:GetLastError();
        if(!ok && err!=ERROR_MORE_DATA) {
            incomplete(s,s.services_complete,error_message("EnumServicesStatusEx failed",err)); return;
        }
        auto* entries=reinterpret_cast<const ENUM_SERVICE_STATUS_PROCESSW*>(buffer.data());
        for(DWORD i=0;i<count;++i) {
            const auto& e=entries[i];
            const auto name=utf8(e.lpServiceName);
            if(!seen.insert(lower_ascii(name)).second) {
                if(s.services_complete) incomplete(s,s.services_complete,"Service inventory changed during enumeration");
                continue;
            }
            s.services.push_back({name,e.ServiceStatusProcess.dwCurrentState,e.ServiceStatusProcess.dwServiceType});
        }
        if(ok) break;
        if(!count || !resume || resume==previous) {
            incomplete(s,s.services_complete,"Service enumeration did not finish"); return;
        }
    } while(resume);
    if(s.services.empty() && s.services_complete) incomplete(s,s.services_complete,"No visible services");
}
void collect_drivers(gld::Snapshot& s) {
    std::vector<LPVOID> addresses(256);
    DWORD needed=0;
    bool done=false;
    for(int tries=0;tries<5;++tries) {
        const auto bytes=static_cast<DWORD>(addresses.size()*sizeof(LPVOID));
        if(!EnumDeviceDrivers(addresses.data(),bytes,&needed)) {
            incomplete(s,s.drivers_complete,error_message("EnumDeviceDrivers failed")); return;
        }
        if(needed<=bytes) {
            if(needed%sizeof(LPVOID)!=0) { incomplete(s,s.drivers_complete,"Invalid driver inventory size"); return; }
            addresses.resize(needed/sizeof(LPVOID)); done=true; break;
        }
        if(needed>16*1024*1024) { incomplete(s,s.drivers_complete,"Driver inventory exceeds safe size limit"); return; }
        addresses.resize((needed+sizeof(LPVOID)-1)/sizeof(LPVOID));
    }
    if(!done) { incomplete(s,s.drivers_complete,"Driver inventory changed too quickly"); return; }
    if(addresses.empty() || std::any_of(addresses.begin(),addresses.end(),[](LPVOID p){return p==nullptr;})) {
        incomplete(s,s.drivers_complete,"Driver addresses unavailable; Windows may require an elevated token with SeDebugPrivilege enabled"); return;
    }
    std::map<std::string,std::string> paths;
    std::vector<wchar_t> buffer(32768);
    for(const auto address:addresses) {
        const DWORD n=GetDeviceDriverFileNameW(address,buffer.data(),static_cast<DWORD>(buffer.size()));
        if(!n || n>=buffer.size()) {
            if(s.drivers_complete) incomplete(s,s.drivers_complete,"Some loaded driver paths were unavailable");
            continue;
        }
        auto path=utf8(std::wstring(buffer.data(),static_cast<std::size_t>(n)));
        paths.emplace(lower_ascii(path),path);
    }
    for(const auto& entry:paths) s.drivers.push_back(entry.second);
}
void usage() {
    std::cout<<"GameLaunchDiff v" GLD_VERSION "\n"
        <<"Usage:\n"
        <<"  GameLaunchDiff capture <snapshot.json> [--strict]\n"
        <<"  GameLaunchDiff diff <before.json> <after.json> [--json] [--strict]\n"
        <<"  GameLaunchDiff --help | --version\n"
        <<"--strict: exit 3 when a capture or comparison is incomplete.\n";
}
}

int wmain(int argc,wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    try {
        if(argc==1 || (argc==2 && (std::wstring(argv[1])==L"--help" || std::wstring(argv[1])==L"-h"))) { usage(); return 0; }
        const std::wstring cmd=argv[1];
        if(cmd==L"--version" && argc==2) { std::cout<<GLD_VERSION "\n"; return 0; }
        if(cmd==L"capture" && (argc==3 || (argc==4 && std::wstring_view(argv[3])==L"--strict"))) {
            const bool strict=argc==4;
            gld::Snapshot s; s.captured_at=utc_now(); s.elevated=token_elevated();
            if(!s.elevated) s.warnings.push_back("Capture elevation could not be determined");
            collect_processes(s); collect_services(s); collect_drivers(s);
            gld::write_snapshot(argv[2],s);
            std::cout<<"Processes: "<<s.processes.size()<<"\nServices: "<<s.services.size()<<"\nLoaded drivers: "<<s.drivers.size()<<"\n";
            for(const auto& w:s.warnings) std::cerr<<"Warning: "<<gld::display_text(w)<<"\n";
            std::cout<<"Snapshot saved: "<<gld::display_text(utf8(argv[2]))<<"\n";
            return strict && (!s.processes_complete || !s.services_complete || !s.drivers_complete) ? 3 : 0;
        }
        if(cmd==L"diff" && argc>=4 && argc<=6) {
            bool json=false,strict=false;
            for(int i=4;i<argc;++i) {
                const std::wstring_view arg=argv[i];
                if(arg==L"--json" && !json) json=true;
                else if(arg==L"--strict" && !strict) strict=true;
                else { usage(); return 1; }
            }
            auto a=gld::read_snapshot(argv[2]), b=gld::read_snapshot(argv[3]);
            auto d=gld::compare(a,b);
            if(json) for(const auto& w:d.warnings) std::cerr<<"Warning: "<<gld::display_text(w)<<"\n";
            std::cout<<gld::report(d,json);
            if(!std::cout) throw std::runtime_error("Cannot write comparison report");
            return strict && (!d.processes.comparable || !d.services.comparable || !d.drivers.comparable) ? 3 : 0;
        }
        usage(); return 1;
    } catch(const std::exception& e) {
        std::cerr<<"Error: "<<gld::display_text(e.what())<<"\n"; return 2;
    }
}
