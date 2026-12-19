#include "certificate.h"
using namespace offline;

struct Offer {int sh, dest, score;};
using Offers = array<vector<Offer>,99>;
using Objectives = array<int,8>;
using Tables = array<Offers,8>;
static constexpr array<Budget,3> limits{{{1,64},{4,256},{16,1024}}};
static const array<string,3> budgets{"low","mid","high"};

static std::ofstream output(const fs::path& path) {
    std::ofstream out;
    out.exceptions(std::ios::failbit|std::ios::badbit);
    out.open(path,std::ios::binary);
    out<<std::setprecision(17);
    return out;
}
// All future inputs used here are offline only. Compute the eight objective
// columns together while a single latency is in cache. No target tensor.
static Tables build_tables(const Input& w,const Outcome& baseline){
    Tables tables;
    array<double,4> cut{baseline.q99,.95*baseline.q99,18.,17.};
    double floor=*std::min_element(cut.begin(),cut.end());
    for(int t=0;t<w.stripes;t++)for(int j=0;j<K;j++){
        const auto &rows=w.visits[t];
        int sh=t*N+j;
        if(std::none_of(rows.begin(),rows.end(),[&](int i){
            return i>=w.width && w.requests[i].original[j]>floor;
        }))continue;
        array<Objectives,99> best{},target{};
        for(int d:w.disks){
            if(occupied(w.initial[t],d))continue;
            Objectives gain{};
            auto it=rows.rbegin();
            for(int b=98;b>=0;b--){
                while(it!=rows.rend() && *it>=(b+1)*w.width){
                    int i=*it++;
                    auto &r=w.requests[i];
                    double old=r.original[j],alt=w.world.latency(r.clock,sh,d);
                    for(int k=0;k<4;k++){
                        int delta=int(old>cut[k])-int(alt>cut[k]);
                        gain[2*k]+=delta;
                        gain[2*k+1]+=delta*(baseline.trace[i].ms>cut[k]?3:1);
                    }
                }
                for(int k=0;k<8;k++)if(gain[k]>best[b][k]){
                    best[b][k]=gain[k];target[b][k]=d;
                }
            }
        }
        for(int b=0;b<99;b++)for(int k=0;k<8;k++)
            if(best[b][k]>0)tables[k][b].push_back({sh,target[b][k],best[b][k]});
    }
    for(auto &table:tables)for(auto &row:table){
        std::sort(row.begin(),row.end(),[](auto a,auto b){
            return a.score!=b.score?a.score>b.score:a.sh<b.sh;
        });
    }
    return tables;
}
static Plan assemble(const Input& w,const Offers& table,Budget cap) {
    vector<Layout> layout=w.initial;
    vector<bool> used(w.stripes*N);
    Plan plan;
    for(int b=0;b<w.bins-1 && int(plan.size())<cap.total;b++){
        Plan batch;
        for(auto offer:table[b]){
            int t=offer.sh/N;
            if(used[offer.sh] || occupied(layout[t],offer.dest))continue;
            int same=0;bool conflict=false;
            for(auto a:batch)if(a.sh/N==t){same++;conflict|=a.dest==offer.dest;}
            if(same>=2 || conflict)continue;
            batch.push_back({b,offer.sh,offer.dest});used[offer.sh]=true;
            if(int(batch.size())==cap.window || int(plan.size()+batch.size())==cap.total)break;
        }
        std::sort(batch.begin(),batch.end());
        for(auto a:batch){layout[a.sh/N][a.sh%N]=a.dest;plan.push_back(a);}
    }
    return plan;
}
static void raw(const fs::path& dst,const Input& w,const Outcome& y) {
    // Same little-endian 14-byte record as migration_decision/kernel.cpp.
    auto out=output(dst);
    vector<unsigned char> block;
    block.reserve(14*10000);
    for(size_t i=0;i<y.trace.size();i++){
        auto r=y.trace[i];
        uint64_t bits;
        std::memcpy(&bits,&r.ms,8);
        uint32_t sh=w.requests[i].stripe;
        for(int j=0;j<4;j++)block.push_back((sh>>(8*j))&255);
        for(int j=0;j<8;j++)block.push_back((bits>>(8*j))&255);
        block.push_back(r.parity);block.push_back(r.decode);
        if(block.size()==140000 || i+1==y.trace.size()){
            out.write(reinterpret_cast<char*>(block.data()),block.size());
            block.clear();
        }
    }
    out.close();
}
static void metrics(std::ostream& out,string id,const Plan& plan,const Outcome& y){
    long long bytes=plan.size()*BYTES;
    out<<id<<','<<y.q95<<','<<y.q99<<','<<y.parity<<','<<y.decode<<','
       <<(4LL*y.trace.size()+y.parity)*BYTES<<','<<1LL*y.parity*BYTES<<','
       <<plan.size()<<','<<bytes<<','<<bytes<<','<<bytes<<','<<bytes*2<<','
       <<y.early<<','<<y.repeated<<'\n';
}
static void run(const Input& w,const fs::path& out){
    auto candidates=output(out/"candidates.csv"),plans=output(out/"plans.csv"),summary=output(out/"summary.csv");
    candidates<<"id,p95_ms,p99_ms,parity,decode,read_bytes,parity_bytes,moves,payload_bytes,source_read_bytes,target_write_bytes,migration_io_bytes,pre_onset_or_never,repeat\n";
    plans<<"id,bin,shard,source,generation,target\n";
    summary<<"budget,id,baseline_ms,feasible_ms,lower_ms,achieved,upper,gap,whole,part0,part1,part2,part3,part4,required\n";
    auto base=replay(w,{},Budget{0,0});
    require(base.q99>0,"zero comparison denominator");
    check_series(w,{},base);
    metrics(candidates,"none",{},base);
    raw(out/"none.bin",w,base);
    auto tables=build_tables(w,base);
    Bound bound(w);
    string id="none";
    Plan incumbent;
    double best=base.q99;
    for(int level=0;level<3;level++){
        auto cap=limits[level];
        for(int k=0;k<8;k++){
            string name=budgets[level]+"_"+std::to_string(k);
            auto plan=assemble(w,tables[k],cap);
            auto y=replay(w,plan,cap);
            metrics(candidates,name,plan,y);
            for(auto a:plan)plans<<name<<','<<a.bin<<','<<a.sh<<','<<w.initial[a.sh/N][a.sh%N]
                                 <<",0,"<<a.dest<<'\n';
            if(better(y.q99,plan,best,incumbent)){incumbent=plan;best=y.q99;id=name;}
        }
        auto y=replay(w,incumbent,cap);
        check_series(w,incumbent,y);
        require(y.q99==best,"unstable witness");
        raw(out/(budgets[level]+".bin"),w,y);
        Proof p=bound.certify(best,cap);
        double achieved=1-best/base.q99,upper=1-p.z/base.q99;
        summary<<budgets[level]<<','<<id<<','<<base.q99<<','<<best<<','<<p.z<<','
               <<achieved<<','<<upper<<','<<upper-achieved<<','<<p.whole;
        for(auto x:p.parts)summary<<','<<x;
        summary<<','<<bound.required()<<'\n';
    }
    candidates.close();plans.close();summary.close();
}
int main(int argc,char** argv)try{
    require(argc==5,"usage: oracle scene control seed new_output_directory");
    require(std::set<string>{"realistic_2pct","overlap_4pct","stress_20pct"}.count(argv[1]),"scene");
    require(std::set<string>{"native","healthy","mixed_adverse","hotspot_shift","target_degrades"}.count(argv[2]),"control");
    auto seed=std::stoull(argv[3]);
    require(std::to_string(seed)==argv[3],"noncanonical seed");
    require(fs::create_directory(argv[4]),"output exists");
    Input w(argv[1],argv[2],seed,false);
    run(w,argv[4]);
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
