#include "certificate.h"
#include <functional>
using namespace offline;

struct Optimum {
    Plan plan;
    double q=std::numeric_limits<double>::infinity();
    long leaves=0,pruned=0;
    array<int,3> misses{201,201,201};
    void consider(const Plan& path,double v){
        leaves++;
        if(better(v,path,q,plan)){q=v;plan=path;}
    }
};

// Search batches at successive boundaries. Partial reads survive layout changes.
static void branch(const Input& w,Budget cap,int b,State state,vector<double> x,
                   Plan& path,Optimum& opt){
    for(int i=b*w.width;i<(b+1)*w.width;i++)x[i]=state.read(w,i).ms;
    double floor=percentile(x);
    if(floor>opt.q){opt.pruned++;return;}
    if(b==w.bins-1){opt.consider(path,floor);return;}
    const size_t start=path.size();
    auto extend=[&](int first,auto &self)->void{
        State child=state;
        for(size_t j=start;j<path.size();j++)child.apply(path[j]);
        branch(w,cap,b+1,std::move(child),x,path,opt);
        if(int(path.size())==cap.total || int(path.size()-start)==cap.window)return;
        for(int sh=first;sh<w.stripes*N;sh++){
            if(sh%N>=K)continue;
            const auto &stripe=state.stripes[sh/N];
            if(b<=stripe.last[sh%N]+1)continue;
            for(int d:w.disks){
                if(occupied(stripe.disk,d))continue;
                if(path.size()>start && path.back().sh/N==sh/N && path.back().dest==d)continue;
                path.push_back({b,sh,d});
                self(sh+1,self);
                path.pop_back();
            }
        }
    };
    extend(0,extend);
}
constexpr array<int,3> probes{15,20,30};
// Enumerate sorted subsets of the universe (time,member,disk). No latency
// bound, prefix cache or batch generation from the optimizer is used here.
static void enumerate(const Input& w,Budget cap,const Plan& universe,size_t from,
                      Plan& path,Optimum& opt){
    const auto ref=reference(w,path);
    vector<double> x;
    x.reserve(ref.size());
    for(const auto& r:ref)x.push_back(r.ms);
    std::sort(x.begin(),x.end());
    opt.consider(path,quantile(x,.99));
    for(int j=0;j<3;j++){
        int count=int(x.end()-std::upper_bound(x.begin(),x.end(),probes[j]));
        opt.misses[j]=std::min(opt.misses[j],count);
    }
    if(int(path.size())==cap.total)return;
    for(size_t k=from;k<universe.size();k++){
        auto a=universe[k];
        auto current=w.initial[a.sh/N];
        int used=0;
        bool ok=true;
        for(auto prev:path){
            if(prev.bin==a.bin){
                used++;
                if(prev.sh/N==a.sh/N && prev.dest==a.dest)ok=false;
            }else if(prev.sh/N==a.sh/N)current[prev.sh%N]=prev.dest;
            if(prev.sh==a.sh && a.bin-prev.bin<2)ok=false;
        }
        if(!ok || used>=cap.window || std::count(current.begin(),current.end(),a.dest))continue;
        path.push_back(a);
        enumerate(w,cap,universe,k+1,path,opt);
        path.pop_back();
    }
}

static void tests(){
    Input w("stress_20pct","native",761217001,true);
    const Budget cap{2,3};
    auto reject=[&](const Plan& plan){
        try{replay(w,plan,cap);}catch(const std::runtime_error&){return;}
        throw std::runtime_error("invalid action accepted");
    };
    reject({{4,0,98}});reject({{0,0,96}});reject({{0,4,98}});
    reject({{0,0,98},{0,1,98}});reject({{0,0,98},{0,1,0}});
    reject({{0,0,98},{1,0,0}});reject({{0,0,98},{0,1,99},{0,6,2}});
    reject({{0,0,98},{0,1,99},{2,0,0},{2,1,1}});
    Plan plan{{0,0,98},{0,1,99},{2,0,0}};
    auto y=replay(w,plan,cap);
    require(y.repeated==1,"return not counted");
    check_series(w,plan,y);
    State state(w);
    state.stripes[0].s={1,1,1,1};state.stripes[0].d={1,1,1,1};
    state.apply({0,1,98});
    require(state.stripes[0].s==Data{1,0,1,1} && state.stripes[0].d==Data{1,0,1,1},"reset scope");
    auto a=replay(w,{},Budget{0,0});
    for(int i=0;i<w.width;i++)require(y.trace[i]==a.trace[i],"changed action prefix");
    require(percentile({0,10,20,30})==quantile({0,10,20,30},.99),"interpolation mismatch");
    vector<Counts> table(2);
    for(auto& c:table){c.fill(0);c[0]=10;for(int j:{1,2,4,8})c[j]=9;}
    require(relaxed_cost(table,1)==19 && relaxed_cost(table,2)==10 &&
            relaxed_cost(table,3)==9 && relaxed_cost(table,4)==0,"nonadditive optimization");
    std::cout<<"structural checks passed\n";
}
int main(int argc,char**argv)try{
    if(argc==2 && string(argv[1])=="--check"){tests();return 0;}
    require(argc==3,"usage: micro scene seed");
    Input w(argv[1],"native",std::stoull(argv[2]),true);
    Bound bound(w);
    Plan universe,path;
    for(int b=0;b<w.bins-1;b++)for(int sh=0;sh<w.stripes*N;sh++)if(sh%N<K)
        for(int disk:w.disks)universe.push_back({b,sh,disk});
    std::cout<<std::setprecision(17);
    auto base=replay(w,{},Budget{0,0});
    for(auto cap:{Budget{1,1},Budget{1,2},Budget{2,2},Budget{2,3}}){
        Optimum opt,brute;
        branch(w,cap,0,State(w),vector<double>(w.requests.size(),0),path,opt);
        enumerate(w,cap,universe,0,path,brute);
        require(opt.q==brute.q && opt.plan==brute.plan,"exhaustive optimum mismatch");
        auto y=replay(w,opt.plan,cap);
        check_series(w,opt.plan,y);
        auto proof=bound.certify(base.q99,cap);
        require(y.q99==opt.q && proof.z<=opt.q && opt.q<=base.q99,"optimum outside interval");
        std::cout<<argv[1]<<','<<argv[2]<<','<<cap.window<<','<<cap.total<<','<<base.q99<<','
                 <<opt.q<<','<<brute.q<<','<<proof.z<<','<<brute.leaves<<','<<opt.leaves<<','
                 <<opt.pruned<<','<<opt.plan.size();
        for(int j=0;j<3;j++){
            int floor=bound.count(probes[j],cap).forced();
            require(floor<=brute.misses[j],"miss count overestimate");
            std::cout<<','<<floor<<','<<brute.misses[j];
        }
        std::cout<<',';
        for(auto a:opt.plan)std::cout<<a.bin<<'/'<<a.sh<<'/'<<a.dest<<';';
        std::cout<<'\n';
    }
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
