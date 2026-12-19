#include "bounds.h"

using namespace alternatives;
namespace {
const array<string,3> levels{"low","mid","high"};
constexpr array<Budget,3> limits{{{1,64},{4,256},{16,1024}}};

auto create(const fs::path &path){
    std::ofstream f;
    f.exceptions(std::ios::failbit|std::ios::badbit);
    f.open(path,std::ios::binary);
    f<<std::setprecision(17);
    return f;
}
vector<string> fields(string line){
    if(!line.empty() && line.back()=='\r')line.pop_back();
    std::istringstream input(line);
    vector<string> v;
    while(std::getline(input,line,','))v.push_back(line);
    return v;
}
std::map<string,Plan> plans(const fs::path &file,const Input &w){
    std::map<string,Plan> result;
    for(auto &level:levels)for(int k=0;k<8;k++)result[level+"_"+std::to_string(k)]={};
    std::ifstream input(file);
    string line;
    require(bool(std::getline(input,line)) && line=="id,bin,shard,source,generation,target","plan header");
    while(std::getline(input,line)){
        auto v=fields(line);
        require(v.size()==6 && result.count(v[0]),"unknown plan");
        Move a{std::stoi(v[1]),std::stoi(v[2]),std::stoi(v[5])};
        require(a.sh>=0 && a.sh<w.stripes*N && a.sh%N<K && a.bin>=0 && a.bin<99 &&
                a.dest>=0 && a.dest<100 && std::stoi(v[3])==a.sh%100 && v[4]=="0","move");
        result.at(v[0]).push_back(a);
    }
    require(input.eof(),"plan read error");
    for(int l=0;l<3;l++)for(int k=0;k<8;k++){
        auto &p=result.at(levels[l]+"_"+std::to_string(k));
        require(std::is_sorted(p.begin(),p.end()) && int(p.size())<=limits[l].total,"plan size");
        auto layout=w.initial;
        std::set<int> used;
        std::map<std::pair<int,int>,int> batch;
        array<int,99> actions{};
        for(auto a:p){
            int t=a.sh/N;
            require(++actions[a.bin]<=limits[l].window && ++batch[{a.bin,t}]<=2 &&
                    used.insert(a.sh).second && !occupied(w.initial[t],a.dest) &&
                    !occupied(layout[t],a.dest),"placement or budget");
            layout[t][a.sh%N]=a.dest;
        }
    }
    return result;
}

struct Choice {vector<Rule> rules;string winner;};
Choice read_lock(const fs::path &file,const string &profile){
    std::ifstream input(file);
    string line;
    require(bool(std::getline(input,line)) && fields(line)==vector<string>{"profile","family","rule","winner"},"lock header");
    Choice c;
    std::set<string> families;
    while(std::getline(input,line)){
        auto v=fields(line);
        require(v.size()==4,"lock row");
        if(v[0]!=profile)continue;
        for(auto r:grid())if(r.name==v[2] && r.family==v[1]){
            require(families.insert(r.family).second,"duplicate family");
            c.rules.push_back(r);
            if(v[3]=="1"){require(c.winner.empty(),"duplicate winner");c.winner=r.name;}
        }
    }
    require(input.eof() && families.size()==8 && !c.winner.empty(),"missing lock");
    return c;
}

void totals(std::ostream &out,const Totals &r){
    out<<','<<r.data<<','<<r.parity<<','<<r.extra<<','<<r.clipped<<','<<r.decode<<','
       <<r.reconstructed<<','<<r.hits<<','<<r.fills<<','<<r.peak<<','<<r.occupancy;
}
struct CandidateRun {
    string id;
    int moves;
    double p99;
    Totals t;
    vector<uint16_t> raw;
    int blocks()const{return t.data+t.parity+2*moves;}
    auto speed()const{return std::make_tuple(p99,blocks(),moves,id);}
    auto cost()const{return std::make_tuple(blocks(),t.decode,t.fills,p99,id);}
};
void execute(const Input &w,const fs::path &dest,const fs::path &planfile,const fs::path &lock){
    bool test=!lock.empty();
    auto library=test?plans(planfile,w):std::map<string,Plan>{};
    auto metrics=create(dest/"metrics.csv"),windows=create(dest/"windows.csv");
    string columns=",data,parity,extra,clipped,decode,reconstructed,hits,fills,peak,occupancy";
    metrics<<"profile,family,rule,id,moves,p95_ms,p99_ms,sha256,packed"<<columns<<"\n";
    windows<<"profile,rule,id,bin"<<columns<<"\n";
    auto proof=create(dest/"proof.csv");
    proof<<"profile,budget,rule,speed,cost,lower_ms,whole,part0,part1,part2,part3,part4,blocks_floor,decode_floor,fills_floor\n";
    Tags tags(w);
    decision_audit::Sha256 requests;
    for(auto &r:w.requests)requests.update(&r.stripe,4);
    auto identity=create(dest/"input.txt");
    identity<<w.world.scene<<','<<w.world.control<<','<<w.world.seed<<','<<requests.hex()<<'\n';
    identity.close();
    for(string profile:{"tight","wide"}){
        int credits=profile=="tight"?2500:20000;
        int ceiling=(4*w.width+credits)*w.bins;
        auto selected=test?read_lock(lock,profile):Choice{grid(),""};
        for(const auto &r:selected.rules){
            auto measure=[&](const string &id,const Plan &p){
                Run y=simulate(w,tags,r,credits,p);
                metrics<<profile<<','<<r.family<<','<<r.name<<','<<id<<','<<p.size()<<','<<y.q95<<','<<y.q99<<','<<y.digest;
                decision_audit::Sha256 packed;
                packed.update(y.codes.data(),y.codes.size()*sizeof(uint16_t));
                metrics<<','<<packed.hex();
                totals(metrics,y.total);metrics<<'\n';
                for(int b=0;b<w.bins;b++){
                    windows<<profile<<','<<r.name<<','<<id<<','<<b;
                    totals(windows,y.bins[b]);windows<<'\n';
                }
                return y;
            };
            auto base=measure("none",{});
            if(r.name!=selected.winner)continue;
            Relaxation relaxed(w,tags,r,credits,base);
            auto save=[&](const CandidateRun &a){
                auto raw=create(dest/(profile+"_"+a.id+".bin"));
                raw.write(reinterpret_cast<const char*>(a.raw.data()),a.raw.size()*sizeof(uint16_t));
                raw.close();
            };
            CandidateRun speed{"none",0,base.q99,base.total,std::move(base.codes)},cost=speed;
            save(speed);
            std::set<string> retained{"none"};
            for(int l=0;l<3;l++){
                auto cap=limits[l];
                auto cert=relaxed.certify(base.q99,cap);
                auto floor=relaxed.floor(cap.total);
                for(int k=0;k<8;k++){
                    auto id=levels[l]+"_"+std::to_string(k);
                    const auto &p=library.at(id);
                    auto y=measure(id,p);
                    CandidateRun trial{id,int(p.size()),y.q99,y.total,std::move(y.codes)};
                    require(trial.p99>=cert.z && trial.blocks()>=floor[0] &&
                            trial.t.decode>=floor[1] && trial.t.fills>=floor[2],"witness below certificate");
                    if(trial.blocks()>ceiling)continue;
                    if(trial.speed()<speed.speed())speed=trial;
                    if(trial.p99<=1.01*base.q99 && trial.cost()<cost.cost())cost=trial;
                }
                for(auto a:{&speed,&cost})if(retained.insert(a->id).second)save(*a);
                proof<<profile<<','<<levels[l]<<','<<r.name<<','<<speed.id<<','<<cost.id<<','<<cert.z<<','<<cert.whole;
                for(auto part:cert.parts)proof<<','<<part;
                for(auto value:floor)proof<<','<<value;
                proof<<'\n';
            }
        }
    }
    metrics.close();windows.close();proof.close();
}
}
int main(int argc,char**argv)try{
    require(argc==5 || argc==7,"alternatives scene control seed new_dir [plans.csv lock.csv]");
    require(std::set<string>{"realistic_2pct","overlap_4pct","stress_20pct"}.count(argv[1]),"scene");
    require(std::set<string>{"native","healthy","mixed_adverse","hotspot_shift","target_degrades"}.count(argv[2]),"control");
    auto seed=std::stoull(argv[3]);
    require(std::to_string(seed)==argv[3] && fs::create_directory(argv[4]),"seed or output exists");
    Input w(argv[1],argv[2],seed,false);
    execute(w,argv[4],argc==7?argv[5]:"",argc==7?argv[6]:"");
    return 0;
}catch(const std::exception &e){std::cerr<<e.what()<<'\n';return 1;}
