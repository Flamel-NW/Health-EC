#pragma once
#include "../migration_decision/world.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <limits>
#include <numeric>

namespace offline {
using namespace migration;
using decision_audit::require;
using std::vector;
using std::array;
using std::string;
namespace fs = std::filesystem;
using Layout = array<int,N>;
using Data = array<double,K>;
struct Budget { int window, total; };
struct Move {
    int bin, sh, dest;
    auto key() const { return std::tie(bin,sh,dest); }
    bool operator<(const Move& b) const {return key()<b.key();}
    bool operator==(const Move& b) const {return key()==b.key();}
};
using Plan = vector<Move>;
struct Request {
    int stripe, clock, epoch;
    double weight;
    array<double,N> original;
};
struct Input {
    World world;
    int bins, stripes, width;
    vector<int> disks;
    vector<Layout> initial;
    vector<Request> requests;
    vector<vector<int>> visits;
    // Small exhaustive tests repeatedly query the same finite latency table.
    vector<array<array<double,8>,K>> tiny;
    Input(string scene,string control,uint64_t seed,bool small):
        world(scene,control,seed,small?3:5000,1000000),
        bins(small?5:100),stripes(world.stripes),width(small?40:10000),
        initial(stripes),visits(stripes) {
        if(small) disks={0,1,2,3,96,97,98,99};
        else {disks.resize(DISKS);std::iota(disks.begin(),disks.end(),0);}
        for(int t=0;t<stripes;t++)for(int j=0;j<N;j++)
            initial[t][j]=disks[(t*N+j)%disks.size()];
        requests.reserve(bins*width);
        if(small) tiny.resize(bins*width);
        for(int i=0;i<bins*width;i++){
            int b=i/width;
            int epoch=small?array<int,5>{0,30,45,60,75}[b]:b;
            int rank=world.rank(), t=world.stripe(rank,epoch);
            Request r{t,epoch*10000+i%width,epoch,world.weight[rank],{}};
            for(int j=0;j<N;j++) r.original[j]=world.latency(r.clock,t*N+j,initial[t][j]);
            if(small) for(int j=0;j<K;j++)for(int d=0;d<8;d++)
                tiny[i][j][d]=world.latency(r.clock,t*N+j,disks[d]);
            requests.push_back(r);
            visits[t].push_back(i);
        }
    }
    double data(int i,int j,int disk) const {
        auto &r=requests[i];
        if(disk==initial[r.stripe][j]) return r.original[j];
        if(!tiny.empty())return tiny[i][j][disk>=96?disk-92:disk];
        return world.latency(r.clock,r.stripe*N+j,disk);
    }
};
struct Result {
    double ms;
    bool parity,decode;
    bool operator==(const Result& o)const{return ms==o.ms && parity==o.parity && decode==o.decode;}
};
struct Stripe {
    Layout disk;
    Data s{}, d{};
    array<int,K> last{-100,-100,-100,-100}, generation{};
};
struct State {
    array<double,DISKS> h;
    vector<Stripe> stripes;
    explicit State(const Input& w):stripes(w.stripes){
        h.fill(1);
        for(int t=0;t<w.stripes;t++)stripes[t].disk=w.initial[t];
    }
    void observe(int disk,double x) {
        h[disk]=.9*h[disk]+.1*(1-std::clamp(x/100.,0.,1.));
    }
    Result read(const Input& w,int i) {
        auto &r=w.requests[i];
        Stripe &v=stripes[r.stripe];
        bool parity=*std::max_element(v.s.begin(),v.s.end())>.03;
        Data x;
        for(int j=0;j<K;j++){
            x[j]=w.data(i,j,v.disk[j]);
            observe(v.disk[j],x[j]);
        }
        int loser=int(std::max_element(x.begin(),x.end())-x.begin());
        Data ordered=x;
        std::sort(ordered.begin(),ordered.end());
        int p=h[v.disk[5]]>h[v.disk[4]]?5:4;
        double extra=parity?r.original[p]:0.;
        if(parity)observe(v.disk[p],extra);
        bool decode=parity && extra<ordered[3];
        bool slow=x[loser]>=(ordered[1]+ordered[2])*.5+25;
        for(int j=0;j<K;j++){
            bool win=parity?(decode && x[j]-extra>15):(slow && loser==j);
            v.s[j]=.8*v.s[j]+.2*r.weight*win;
            if(parity)v.d[j]=.95*v.d[j]+.05*r.weight*win;
        }
        return {decode?std::max(extra,ordered[2]):ordered[3],parity,decode};
    }
    void apply(Move a){
        auto &v=stripes[a.sh/N];int j=a.sh%N;
        v.disk[j]=a.dest;v.last[j]=a.bin;v.generation[j]++;v.s[j]=v.d[j]=0;
    }
};

inline bool occupied(const Layout &layout,int disk) {
    return std::find(layout.begin(),layout.end(),disk)!=layout.end();
}
inline double percentile(vector<double> x,double q=.99) {
    require(!x.empty(),"empty sample");
    const double at=(x.size()-1)*q;
    const auto k=size_t(at);
    std::nth_element(x.begin(),x.begin()+k,x.end());
    double hi=k+1<x.size()?*std::min_element(x.begin()+k+1,x.end()):x[k];
    return x[k]+(at-k)*(hi-x[k]);
}
struct Outcome {
    double q95=0,q99=0;
    int parity=0,decode=0,early=0,repeated=0;
    vector<Result> trace;
};
inline Outcome replay(const Input& w,const Plan& plan,Budget cap) {
    require(std::is_sorted(plan.begin(),plan.end()) && int(plan.size())<=cap.total,"round budget or ordering");
    State state(w);
    size_t cursor=0;
    Outcome y;
    y.trace.reserve(w.requests.size());
    vector<double> x;
    x.reserve(w.requests.size());
    for(int b=0;b<w.bins;b++){
        for(int i=b*w.width;i<(b+1)*w.width;i++){
            Result r=state.read(w,i);
            y.parity+=r.parity;y.decode+=r.decode;
            y.trace.push_back(r);x.push_back(r.ms);
        }
        size_t start=cursor;
        while(cursor<plan.size() && plan[cursor].bin==b){
            auto a=plan[cursor++];
            require(b<w.bins-1 && int(cursor-start)<=cap.window,"late action or window budget");
            require(a.sh>=0 && a.sh<w.stripes*N && a.sh%N<K,"invalid member");
            auto &s=state.stripes[a.sh/N];
            require(std::find(w.disks.begin(),w.disks.end(),a.dest)!=w.disks.end(),"invalid disk");
            require(!occupied(s.disk,a.dest) && s.last[a.sh%N]+1<b,"placement or cooldown");
            if(cursor>=start+2){
                const auto &prev=plan[cursor-2];
                require(prev.sh!=a.sh,"member twice");
                if(prev.sh/N==a.sh/N)require(prev.dest!=a.dest,"target twice");
            }
            if(cursor>=start+3)require(plan[cursor-3].sh/N!=a.sh/N,"stripe cap");
            y.early+=w.requests[b*w.width].epoch<w.world.onset(s.disk[a.sh%N]);
            y.repeated+=s.generation[a.sh%N]>0;
        }
        for(size_t k=start;k<cursor;k++)state.apply(plan[k]);
    }
    require(cursor==plan.size(),"unreachable action");
    y.q95=percentile(x,.95);y.q99=percentile(std::move(x));
    return y;
}
// Independent read loop using the frozen Policy observation/apply operations.
// The exact enumerator also calls this with a prevalidated action list.
inline vector<Result> reference(const Input& w,const Plan& plan) {
    Config cfg;cfg.strategy="no_migration";
    Policy p(w.stripes,cfg);
    for(int t=0;t<w.stripes;t++)for(int j=0;j<N;j++)p.source[t*N+j]=w.initial[t][j];
    vector<Result> results;results.reserve(w.requests.size());
    size_t next=0;
    for(int i=0;i<int(w.requests.size());i++){
        const auto &r=w.requests[i];
        int base=r.stripe*N;
        bool proactive=false;
        array<double,5> x{};
        for(int j=0;j<K;j++){
            proactive|=p.s[base+j]>.03;
            int disk=p.source[base+j];
            x[j]=w.tiny.empty()?w.world.latency(i,base+j,disk):w.data(i,j,disk);
            p.observe(disk,x[j]);
        }
        bool decode=false;
        if(proactive){
            int j=p.obs[p.source[base+5]].health>p.obs[p.source[base+4]].health?5:4;
            x[4]=w.world.latency(r.clock,base+j,p.source[base+j]);
            p.observe(p.source[base+j],x[4]);
            array<std::pair<double,int>,5> order;
            for(int a=0;a<5;a++)order[a]={x[a],a};
            std::sort(order.begin(),order.end());
            decode=order[4].second!=4;
        }
        results.push_back({first_k(x,proactive?5:4),proactive,decode});
        int loser=0;
        for(int j=1;j<4;j++)if(x[j]>x[loser])loser=j;
        auto z=x;std::sort(z.begin(),z.begin()+4);
        for(int j=0;j<K;j++){
            int sh=base+j;
            bool win=proactive?(decode && x[j]-x[4]>15):
                (loser==j && x[j]>=(z[1]+z[2])*.5+25);
            p.s[sh]=.8*p.s[sh]+.2*r.weight*win;
            if(proactive)p.d[sh]=(1-cfg.alpha_d)*p.d[sh]+cfg.alpha_d*r.weight*win;
        }
        if((i+1)%w.width==0){
            const int b=i/w.width;
            while(next<plan.size() && plan[next].bin==b){
                Move a=plan[next++];
                Candidate c;c.stripe=a.sh/N;c.members={a.sh};c.target={a.dest};
                p.apply(c,b);
            }
            p.finish_bin();
        }
    }
    require(next==plan.size(),"reference action not applied");
    return results;
}
inline bool better(double value,const Plan& a,double best,const Plan& b) {
    if(value!=best)return value<best;
    return a.size()!=b.size()?a.size()<b.size():a<b;
}
inline void check_series(const Input& w,const Plan& plan,const Outcome& y) {
    auto ref=reference(w,plan);
    require(y.trace==ref,"read trajectory mismatch");
    vector<double> z;z.reserve(ref.size());
    for(const auto &r:ref)z.push_back(r.ms);
    std::sort(z.begin(),z.end());
    require(quantile(z,.99)==y.q99 && quantile(z,.95)==y.q95,"quantile mismatch");
}
} // namespace offline
