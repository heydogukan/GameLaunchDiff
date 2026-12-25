#include "snapshot.hpp"
#include <algorithm>
#include <charconv>
#include <chrono>
#include <random>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <variant>

namespace gld {
namespace {
struct Json {
    using Array = std::vector<Json>;
    using Object = std::map<std::string, Json>;
    std::variant<std::nullptr_t, bool, std::uint64_t, std::string, Array, Object> value;
    template<class T> const T& get() const {
        auto* p = std::get_if<T>(&value);
        if (!p) throw std::runtime_error("Unexpected JSON value type");
        return *p;
    }
    const Json* find(const std::string& key) const {
        const auto& o = get<Object>();
        const auto it = o.find(key);
        return it == o.end() ? nullptr : &it->second;
    }
    const Json& at(const std::string& key) const {
        const auto& o = get<Object>();
        auto it = o.find(key);
        if (it == o.end()) throw std::runtime_error("Missing JSON field: " + key);
        return it->second;
    }
};
class Parser {
    const std::string& s;
    std::size_t pos = 0, nodes = 0;
    [[noreturn]] void fail() const {
        throw std::runtime_error("Invalid snapshot JSON at byte " + std::to_string(pos));
    }
    void ws() {
        while (pos < s.size() && (s[pos]==' ' || s[pos]=='\n' || s[pos]=='\r' || s[pos]=='\t')) ++pos;
    }
    bool take(char c) { ws(); if (pos < s.size() && s[pos]==c) { ++pos; return true; } return false; }
    void expect(char c) { if (!take(c)) fail(); }
    unsigned hex4() {
        unsigned v=0;
        for(int i=0;i<4;++i) {
            if(pos==s.size()) fail();
            char c=s[pos++];
            if(c>='0' && c<='9') v=v*16+unsigned(c-'0');
            else if(c>='a' && c<='f') v=v*16+unsigned(c-'a'+10);
            else if(c>='A' && c<='F') v=v*16+unsigned(c-'A'+10);
            else fail();
        }
        return v;
    }
    static void append_utf8(std::string& out, unsigned c) {
        if(c<=0x7f) out+=char(c);
        else if(c<=0x7ff) { out+=char(0xc0|(c>>6)); out+=char(0x80|(c&63)); }
        else if(c<=0xffff) { out+=char(0xe0|(c>>12)); out+=char(0x80|((c>>6)&63)); out+=char(0x80|(c&63)); }
        else { out+=char(0xf0|(c>>18)); out+=char(0x80|((c>>12)&63)); out+=char(0x80|((c>>6)&63)); out+=char(0x80|(c&63)); }
    }
    std::string string() {
        expect('"');
        std::string out;
        while(pos<s.size()) {
            unsigned char c=static_cast<unsigned char>(s[pos++]);
            if(c=='"') return out;
            if(c<32) fail();
            if(c>=0x80) {
                // Reject overlong encodings, unpaired surrogates and out-of-range code points.
                unsigned continuation=0, cp=0, minimum=0;
                if(c>=0xc2 && c<=0xdf) { continuation=1; cp=c&31; minimum=0x80; }
                else if(c>=0xe0 && c<=0xef) { continuation=2; cp=c&15; minimum=0x800; }
                else if(c>=0xf0 && c<=0xf4) { continuation=3; cp=c&7; minimum=0x10000; }
                else fail();
                for(unsigned i=0;i<continuation;++i) {
                    if(pos==s.size()) fail();
                    const auto next=static_cast<unsigned char>(s[pos++]);
                    if((next&0xc0)!=0x80) fail();
                    cp=(cp<<6)|(next&63);
                }
                if(cp<minimum || cp>0x10ffff || (cp>=0xd800 && cp<=0xdfff)) fail();
                append_utf8(out,cp); continue;
            }
            if(c!='\\') { out+=char(c); continue; }
            if(pos==s.size()) fail();
            switch(s[pos++]) {
                case '"': out+='"'; break;
                case '\\': out+='\\'; break;
                case '/': out+='/'; break;
                case 'b': out+='\b'; break;
                case 'f': out+='\f'; break;
                case 'n': out+='\n'; break;
                case 'r': out+='\r'; break;
                case 't': out+='\t'; break;
                case 'u': {
                    unsigned cp=hex4();
                    if(cp>=0xd800 && cp<=0xdbff) {
                        if(s.compare(pos,2,"\\u")!=0) fail();
                        pos+=2; unsigned low=hex4();
                        if(low<0xdc00 || low>0xdfff) fail();
                        cp=0x10000+((cp-0xd800)<<10)+(low-0xdc00);
                    } else if(cp>=0xdc00 && cp<=0xdfff) fail();
                    append_utf8(out,cp); break;
                }
                default: fail();
            }
        }
        fail();
    }
    Json value(unsigned depth) {
        if(depth>32 || ++nodes>500000) fail();
        ws(); if(pos==s.size()) fail();
        if(s[pos]=='"') return Json{string()};
        if(take('{')) {
            Json::Object o;
            if(!take('}')) {
                do { auto k=string(); expect(':'); if(!o.emplace(k,value(depth+1)).second) fail(); } while(take(','));
                expect('}');
            }
            return Json{std::move(o)};
        }
        if(take('[')) {
            Json::Array a;
            if(!take(']')) {
                do { a.push_back(value(depth+1)); } while(take(','));
                expect(']');
            }
            return Json{std::move(a)};
        }
        if(s.compare(pos,4,"true")==0) { pos+=4; return Json{true}; }
        if(s.compare(pos,5,"false")==0) { pos+=5; return Json{false}; }
        if(s.compare(pos,4,"null")==0) { pos+=4; return Json{nullptr}; }
        const auto start=pos;
        while(pos<s.size() && s[pos]>='0' && s[pos]<='9') ++pos;
        if(start==pos || (pos-start>1 && s[start]=='0')) fail();
        std::uint64_t n{};
        auto result=std::from_chars(s.data()+start,s.data()+pos,n);
        if(result.ec!=std::errc{}) fail();
        return Json{n};
    }
public:
    explicit Parser(const std::string& data):s(data) {}
    Json parse() { if(s.compare(0,3,"\xef\xbb\xbf")==0) pos=3; auto j=value(0); ws(); if(pos!=s.size()) fail(); return j; }
};
std::string quote(const std::string& s) {
    std::string out="\"";
    constexpr char hex[]="0123456789abcdef";
    for(unsigned char c:s) {
        if(c=='"' || c=='\\') { out+='\\'; out+=char(c); }
        else if(c<32) { out+="\\u00"; out+=hex[c>>4]; out+=hex[c&15]; }
        else out+=char(c);
    }
    return out+'"';
}
template<class T, class F>
std::string array(const std::vector<T>& items, F render) {
    std::string out="[";
    for (const auto& item:items) { if(out.size()>1) out+=","; out+=render(item); }
    return out+"]";
}
std::string strings(const std::vector<std::string>& a) { return array(a,quote); }
const char* boolean(bool b) { return b?"true":"false"; }
std::string process_json(const Process& p) {
    return "{\"pid\":"+std::to_string(p.pid)+",\"parent_pid\":"+std::to_string(p.parent)+",\"name\":"+quote(p.name)+
           ",\"created\":"+(p.created?quote(std::to_string(*p.created)):"null")+"}";
}
std::string service_json(const Service& v) {
    return "{\"name\":"+quote(v.name)+",\"state\":"+std::to_string(v.state)+",\"type\":"+std::to_string(v.type)+"}";
}
constexpr std::size_t max_snapshot_bytes=32*1024*1024;
std::uint32_t u32(const Json& j) {
    auto n=j.get<std::uint64_t>();
    if(n>std::numeric_limits<std::uint32_t>::max()) throw std::runtime_error("Integer out of range");
    return static_cast<std::uint32_t>(n);
}
std::string lower_ascii(std::string s) {
    for(char& c:s) if(c>='A' && c<='Z') c=char(c-'A'+'a');
    return s;
}
std::string process_label(const Process& p) { return p.name+" (PID "+std::to_string(p.pid)+")"; }
std::string state(std::uint32_t s) {
    switch(s) {
        case 1: return "stopped"; case 2: return "start pending"; case 3: return "stop pending";
        case 4: return "running"; case 5: return "continue pending"; case 6: return "pause pending";
        case 7: return "paused"; default: return "unknown ("+std::to_string(s)+")";
    }
}
template<class T, class K>
auto index(const std::vector<T>& v,K key) {
    std::map<decltype(key(v.front())), const T*> m;
    for(const auto& x:v) if(!m.emplace(key(x),&x).second) throw std::runtime_error("Duplicate snapshot identity");
    return m;
}
}

void write_snapshot(const std::filesystem::path& path,const Snapshot& s) {
    // Validate identities before replacing an existing file.
    index(s.processes,[](const Process& p){return p.pid;});
    index(s.services,[](const Service& v){return lower_ascii(v.name);});
    index(s.drivers,lower_ascii);
    const auto target=std::filesystem::absolute(path);
    if(target.filename().empty()) throw std::runtime_error("Snapshot must be a file");
    // Stage in a uniquely reserved directory on the same volume. Rename only after
    // a complete write and successful readback; a failed capture preserves the old file.
    std::filesystem::path temp;
    std::random_device random;
    for(int attempt=0;attempt<16;++attempt) {
        auto candidate=target.parent_path()/(".gld-"+std::to_string(random())+"-"+std::to_string(random()));
        if(std::filesystem::create_directory(candidate)) { temp=std::move(candidate); break; }
    }
    if(temp.empty()) throw std::runtime_error("Cannot reserve temporary snapshot directory");
    struct Cleanup {
        std::filesystem::path directory;
        ~Cleanup() { std::error_code ec; std::filesystem::remove_all(directory,ec); }
    } cleanup{temp};
    const auto staged=temp/"snapshot.json";
    std::ofstream f(staged,std::ios::binary|std::ios::trunc);
    if(!f) throw std::runtime_error("Cannot open snapshot for writing");
    f<<"{\n\"schema_version\":2,\n\"tool\":\"GameLaunchDiff\",\n\"captured_at\":"<<quote(s.captured_at)
     <<",\n\"elevated\":"<<(s.elevated?boolean(*s.elevated):"null")
     <<",\n\"processes_complete\":"<<boolean(s.processes_complete)
     <<",\n\"services_complete\":"<<boolean(s.services_complete)
     <<",\n\"drivers_complete\":"<<boolean(s.drivers_complete)
     <<",\n\"warnings\":"<<strings(s.warnings)
     <<",\n\"processes\":"<<array(s.processes,process_json)
     <<",\n\"services\":"<<array(s.services,service_json)
     <<",\n\"drivers\":"<<strings(s.drivers)<<"\n}\n";
    f.close(); if(!f) throw std::runtime_error("Failed to write snapshot");
    (void)read_snapshot(staged);
    std::filesystem::rename(staged,target);
}

Snapshot read_snapshot(const std::filesystem::path& path) {
    std::ifstream f(path,std::ios::binary);
    if(!f) throw std::runtime_error("Cannot open snapshot");
    f.seekg(0,std::ios::end);
    const auto n=f.tellg();
    if(n<0 || n>static_cast<std::streamoff>(max_snapshot_bytes)) throw std::runtime_error("Invalid snapshot size (limit 32 MiB)");
    f.seekg(0);
    std::string input(static_cast<std::size_t>(n),'\0');
    if(!f.read(input.data(),static_cast<std::streamsize>(input.size()))) throw std::runtime_error("Cannot read snapshot");
    auto root=Parser(input).parse();
    if(root.at("schema_version").get<std::uint64_t>()!=2 || root.at("tool").get<std::string>()!="GameLaunchDiff")
        throw std::runtime_error("Unsupported snapshot schema; expected GameLaunchDiff v2");
    Snapshot s;
    s.captured_at=root.at("captured_at").get<std::string>();
    if(const auto* e=root.find("elevated"); e && !std::holds_alternative<std::nullptr_t>(e->value)) s.elevated=e->get<bool>();
    s.processes_complete=root.at("processes_complete").get<bool>();
    s.services_complete=root.at("services_complete").get<bool>();
    s.drivers_complete=root.at("drivers_complete").get<bool>();
    for(const auto& x:root.at("warnings").get<Json::Array>()) s.warnings.push_back(x.get<std::string>());
    for(const auto& x:root.at("processes").get<Json::Array>()) {
        Process p{u32(x.at("pid")),u32(x.at("parent_pid")),x.at("name").get<std::string>(),std::nullopt};
        const auto& created=x.at("created");
        if(!std::holds_alternative<std::nullptr_t>(created.value)) {
            const auto& str=created.get<std::string>(); std::uint64_t value{};
            auto r=std::from_chars(str.data(),str.data()+str.size(),value);
            if(r.ec!=std::errc{} || r.ptr!=str.data()+str.size()) throw std::runtime_error("Invalid creation time");
            p.created=value;
        }
        s.processes.push_back(std::move(p));
    }
    for(const auto& x:root.at("services").get<Json::Array>()) s.services.push_back({x.at("name").get<std::string>(),u32(x.at("state")),u32(x.at("type"))});
    for(const auto& x:root.at("drivers").get<Json::Array>()) s.drivers.push_back(x.get<std::string>());
    index(s.processes,[](const Process& p){return p.pid;});
    index(s.services,[](const Service& v){return lower_ascii(v.name);});
    index(s.drivers,lower_ascii);
    return s;
}

Diff compare(const Snapshot& a,const Snapshot& b) {
    Diff d;
    d.before_at=a.captured_at; d.after_at=b.captured_at;
    for(const auto& w:a.warnings) d.warnings.push_back("Before: "+w);
    for(const auto& w:b.warnings) d.warnings.push_back("After: "+w);
    d.processes.comparable=a.processes_complete&&b.processes_complete;
    d.services.comparable=a.services_complete&&b.services_complete;
    d.drivers.comparable=a.drivers_complete&&b.drivers_complete;
    for(auto* category:{&d.processes,&d.services,&d.drivers})
        if(!category->comparable) category->reason="incomplete capture";
    if(a.elevated && b.elevated && a.elevated!=b.elevated) {
        d.services.comparable=false; d.drivers.comparable=false;
        d.services.reason=d.drivers.reason="capture elevation differs";
        d.warnings.push_back("Service and driver comparisons suppressed because elevation differs.");
    } else if(!a.elevated || !b.elevated) {
        d.warnings.push_back("Capture elevation is unknown; compare using the same account and permissions.");
    }
    if(d.processes.comparable) {
        const auto am=index(a.processes,[](const Process& p){return p.pid;});
        const auto bm=index(b.processes,[](const Process& p){return p.pid;});
        for(const auto& [pid,p]:am) {
            auto it=bm.find(pid);
            if(it==bm.end()) { d.processes.removed.push_back(process_label(*p)); d.removed_processes.push_back(*p); continue; }
            const auto& q=*it->second;
            bool reuse=lower_ascii(p->name)!=lower_ascii(q.name) || p->parent!=q.parent ||
                (p->created && q.created && p->created!=q.created);
            if(reuse) {
                d.processes.removed.push_back(process_label(*p)); d.removed_processes.push_back(*p);
                d.processes.added.push_back(process_label(q)); d.added_processes.push_back(q);
            } else if(!p->created || !q.created) ++d.uncertain_processes;
        }
        for(const auto& [pid,p]:bm) if(!am.contains(pid)) { d.processes.added.push_back(process_label(*p)); d.added_processes.push_back(*p); }
    }
    if(d.services.comparable) {
        const auto am=index(a.services,[](const Service& v){return lower_ascii(v.name);});
        const auto bm=index(b.services,[](const Service& v){return lower_ascii(v.name);});
        for(const auto& [k,v]:am) {
            auto it=bm.find(k);
            if(it==bm.end()) { d.services.removed.push_back(v->name); d.removed_services.push_back(*v); }
            else if(v->state!=it->second->state || v->type!=it->second->type) {
                d.changed_services.push_back({*v,*it->second});
                d.services.changed.push_back(v->name+": "+state(v->state)+" -> "+state(it->second->state)+
                    " (type "+std::to_string(v->type)+" -> "+std::to_string(it->second->type)+")");
            }
        }
        for(const auto& [k,v]:bm) if(!am.contains(k)) { d.services.added.push_back(v->name); d.added_services.push_back(*v); }
    }
    if(d.drivers.comparable) {
        const auto am=index(a.drivers,lower_ascii), bm=index(b.drivers,lower_ascii);
        for(const auto& [k,v]:am) if(!bm.contains(k)) d.drivers.removed.push_back(*v);
        for(const auto& [k,v]:bm) if(!am.contains(k)) d.drivers.added.push_back(*v);
    }
    return d;
}
std::string display_text(const std::string& s) {
    // External snapshots are untrusted; don't let control or bidi formatting characters alter the terminal.
    constexpr char hex[]="0123456789abcdef";
    std::string out;
    for(std::size_t i=0;i<s.size();++i) {
        const auto c=static_cast<unsigned char>(s[i]);
        if(c<32 || c==127) { out+="\\x"; out+=hex[c>>4]; out+=hex[c&15]; }
        else if(c==0xc2 && i+1<s.size() && static_cast<unsigned char>(s[i+1])>=0x80 &&
                static_cast<unsigned char>(s[i+1])<=0x9f) {
            const auto next=static_cast<unsigned char>(s[++i]);
            out+="\\u00"; out+=hex[next>>4]; out+=hex[next&15];
        } else {
            unsigned codepoint=0;
            std::size_t bytes=0;
            if(c==0xd8 && i+1<s.size() && static_cast<unsigned char>(s[i+1])==0x9c) {
                codepoint=0x061c; bytes=2; // Arabic letter mark
            } else if(c==0xe2 && i+2<s.size()) {
                const auto second=static_cast<unsigned char>(s[i+1]);
                const auto third=static_cast<unsigned char>(s[i+2]);
                if(second==0x80 && (third==0x8e || third==0x8f || (third>=0xaa && third<=0xae))) {
                    codepoint=0x2000+(third&0x3f); bytes=3;
                } else if(second==0x81 && third>=0xa6 && third<=0xa9) {
                    codepoint=0x2040+(third&0x3f); bytes=3;
                }
            }
            if(bytes) {
                out+="\\u";
                for(int shift=12;shift>=0;shift-=4) out+=hex[(codepoint>>shift)&15];
                i+=bytes-1;
            } else out+=char(c);
        }
    }
    return out;
}
std::string report(const Diff& d,bool json) {
    auto obj=[](const Changes& c,const std::string& extra="") {
        return std::string("{\"comparable\":")+boolean(c.comparable)+",\"reason\":"+quote(c.reason)+
               ",\"added\":"+strings(c.added)+",\"removed\":"+strings(c.removed)+
               ",\"changed\":"+strings(c.changed)+extra+"}";
    };
    if(json) {
        const auto processes=",\"added_records\":"+array(d.added_processes,process_json)+
            ",\"removed_records\":"+array(d.removed_processes,process_json);
        const auto services=",\"added_records\":"+array(d.added_services,service_json)+
            ",\"removed_records\":"+array(d.removed_services,service_json)+
            ",\"changed_records\":"+array(d.changed_services,[](const ServiceChange& c){
                return "{\"before\":"+service_json(c.before)+",\"after\":"+service_json(c.after)+"}";
            });
        return "{\"report_schema_version\":1,\"before_at\":"+quote(d.before_at)+",\"after_at\":"+quote(d.after_at)+
            ",\"processes\":"+obj(d.processes,processes)+",\"services\":"+obj(d.services,services)+
            ",\"drivers\":"+obj(d.drivers)+",\"warnings\":"+strings(d.warnings)+
            ",\"uncertain_processes\":"+std::to_string(d.uncertain_processes)+"}\n";
    }
    std::ostringstream o;
    o<<"GameLaunchDiff - snapshot comparison\n";
    auto section=[&](const char* name,const Changes& c) {
        o<<"\n"<<name<<": ";
        if(!c.comparable) { o<<"unavailable ("<<display_text(c.reason)<<")\n"; return; }
        o<<c.added.size()<<" added, "<<c.removed.size()<<" removed, "<<c.changed.size()<<" changed\n";
        for(const auto& s:c.added) o<<"  + "<<display_text(s)<<"\n";
        for(const auto& s:c.removed) o<<"  - "<<display_text(s)<<"\n";
        for(const auto& s:c.changed) o<<"  ~ "<<display_text(s)<<"\n";
    };
    section("Processes",d.processes); section("Services",d.services); section("Loaded drivers",d.drivers);
    if(d.uncertain_processes) o<<"\n"<<d.uncertain_processes<<" matched process(es) have an unverified creation time.\n";
    for(const auto& warning:d.warnings) o<<"Warning: "<<display_text(warning)<<"\n";
    o<<"\nChanges alone are not evidence of cheating.\n";
    return o.str();
}
}
