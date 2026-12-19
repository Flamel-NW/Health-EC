#pragma once
#include "../migration_oracle/certificate.h"
#include <list>

namespace alternatives {
using namespace offline;
constexpr int slots=64;
struct Rule {
    string family, name;
    int width, timer, bypass;
    bool cache;
};

inline vector<Rule> grid(){
    vector<Rule> out{{"direct","direct",0,0,0,false}};
    for(bool cache:{false,true}){
        string suffix=cache?"_cache":"";
        for(int n:{1,2}){
            string name="eager"+std::to_string(n)+suffix;
            out.push_back({name,name,n,0,0,cache});
            for(int timer:{8,12,15,20}){
                string fam="delay"+suffix;
                out.push_back({fam,fam+"_"+std::to_string(n)+"_"+std::to_string(timer),n,timer,0,cache});
            }
        }
    }
    for(int delay:{15,25})out.push_back({"cache","cache_"+std::to_string(delay),0,0,delay,true});
    return out;
}

struct Event {
    double ms=0;
    int hits=0, rebuilt=0, parity=0, extra=0, clipped=0, winner=0, next=-1;
    int reads() const {return 4-bits(hits)+extra;}
    uint16_t code()const{
        return hits|(rebuilt<<4)|(parity<<8)|(extra<<10)|(winner<<12);
    }
    bool operator==(const Event &r)const{
        return ms==r.ms && code()==r.code() && clipped==r.clipped && next==r.next;
    }
};

// The timer sees only whether all data have arrived. Parity latencies enter
// the response order only after the issue count is fixed.
inline Event serve(const Rule& rule, const array<double,N>& x, int hits, int previous, int credit){
    Event e;
    e.hits=hits;
    int skip=(rule.bypass && previous>=0 && !(hits>>previous&1))?previous:-1;
    double slow=rule.bypass;
    bool pending=false;
    array<std::pair<double,int>,N> order;
    int count=0;
    for(int j=0;j<K;j++){
        if(j==skip)continue;
        bool hit=hits>>j&1;
        double value=hit?0.:x[j];
        order[count++]={value,j};
        if(!hit){
            pending|=value>rule.timer;
            if(rule.bypass && value>slow){slow=value;e.next=j;}
        }
    }
    int wanted=(hits!=15 && (!rule.timer || pending))?rule.width:0;
    e.extra=std::min(wanted,credit+bits(hits));
    e.clipped=wanted-e.extra;
    e.parity=e.extra+(skip>=0);
    for(int j=4;j<4+e.parity;j++)order[count++]={rule.timer+x[j],j};
    for(int j=1;j<count;j++)
        for(int k=j;k>0 && order[k]<order[k-1];k--)std::swap(order[k],order[k-1]);
    e.rebuilt=15;
    for(int j=0;j<K;j++)e.rebuilt&=~(1<<order[j].second);
    e.ms=order[3].first;
    e.winner=order[3].second;
    return e;
}

// Independent reference: count outstanding requests at the timeout, then
// repeatedly scan for the earliest available response.
inline Event reference_read(const Rule &rule,array<double,N> x,int hits,int prev,int credit){
    Event r;
    r.hits=hits;
    const double inf=std::numeric_limits<double>::infinity();
    int unresolved=4;
    for(int j=3;j>=0;j--){
        if(hits&(1<<j)){x[j]=0;unresolved--;continue;}
        if(rule.bypass && prev==j){x[j]=inf;r.parity++;continue;}
        if(rule.bypass && x[j]>rule.bypass && (r.next==-1 || x[j]>=x[r.next]))r.next=j;
        if(rule.timer && x[j]<=rule.timer)unresolved--;
    }
    if(unresolved){
        for(int p=0;p<rule.width;p++){
            if(credit+__builtin_popcount(unsigned(hits))>p){r.parity++;r.extra++;}
            else r.clipped++;
        }
    }
    for(int p=0;p<2;p++)x[p+4]=p<r.parity?x[p+4]+rule.timer:inf;
    for(int k=0;k<4;k++){
        int j=std::min_element(x.begin(),x.end())-x.begin();
        r.winner=j;r.ms=x[j];x[j]=inf;
    }
    for(int j=0;j<4;j++)if(std::isfinite(x[j]) || (rule.bypass && prev==j && !(hits&(1<<j))))r.rebuilt|=1<<j;
    return r;
}

// Tags allocate on every access, including an empty fill. The order depends
// on the workload alone. Check the list against an independent timestamp set.
struct Tags {
    vector<int> evict;
    vector<bool> cold;
    explicit Tags(const Input& w):evict(w.requests.size(),-1),cold(w.requests.size()){
        for(int b=0;b<w.bins;b++){
            std::list<int> lru;
            vector<std::list<int>::iterator> pos(w.stripes,lru.end());
            std::set<std::pair<int,int>> recent;
            vector<int> last(w.stripes,-1);
            for(int i=b*w.width;i<(b+1)*w.width;i++){
                int t=w.requests[i].stripe;
                cold[i]=pos[t]==lru.end();
                if(!cold[i])lru.erase(pos[t]);
                else if(lru.size()==slots){
                    evict[i]=lru.back();
                    pos[lru.back()]=lru.end();
                    lru.pop_back();
                }
                lru.push_front(t);pos[t]=lru.begin();
                require((last[t]<0)==cold[i],"LRU tag mismatch");
                if(last[t]>=0)recent.erase({last[t],t});
                recent.insert({i,t});last[t]=i;
                int victim=-1;
                if(recent.size()>slots){
                    victim=recent.begin()->second;
                    last[victim]=-1;recent.erase(recent.begin());
                }
                require(victim==evict[i],"LRU victim mismatch");
            }
        }
    }
};

struct Totals {
    int data=0, parity=0, extra=0, clipped=0, decode=0, reconstructed=0;
    int hits=0, fills=0, peak=0;
    long long occupancy=0;
    void add(const Event& e,int residents,bool cache){
        data+=e.reads()-e.parity;
        parity+=e.parity;extra+=e.extra;clipped+=e.clipped;
        decode+=e.rebuilt!=0;reconstructed+=bits(e.rebuilt);
        hits+=bits(e.hits);fills+=cache?bits(e.rebuilt):0;
        peak=std::max(peak,residents);occupancy+=residents;
    }
};
struct Run {
    Totals total;
    vector<Totals> bins;
    vector<Event> events;
    vector<uint16_t> codes;
    double q95=0,q99=0;
    string digest;
};

// No policy receives a World or a schedule. Each plan starts with empty state.
inline Run simulate(const Input &w,const Tags &tags,const Rule &rule,int credits,const Plan &plan){
    Run run;
    auto layout=w.initial;
    auto ref_layout=w.initial;
    size_t cursor=0;
    decision_audit::Sha256 trace;
    vector<double> times;
    times.reserve(w.requests.size());
    run.events.reserve(w.requests.size());
    run.codes.reserve(w.requests.size());
    for(int b=0;b<w.bins;b++){
        vector<int> mask(w.stripes),previous(w.stripes,-1);
        vector<array<bool,K>> saved(w.stripes);
        vector<int> marked(w.stripes,-1);
        int resident=0,credit=credits,reads=0;
        Totals bin;
        for(int i=b*w.width;i<(b+1)*w.width;i++){
            auto &req=w.requests[i];
            int t=req.stripe, victim=tags.evict[i];
            if(rule.cache && victim>=0){
                resident-=bits(mask[victim]);mask[victim]=0;
                saved[victim].fill(false);
            }
            int hits=0;
            array<double,N> x=req.original, ref=req.original;
            for(int j=0;j<K;j++){
                hits+=int(saved[t][j])<<j;
                x[j]=w.data(i,j,layout[t][j]);
                ref[j]=w.data(i,j,ref_layout[t][j]);
            }
            auto e=serve(rule,x,mask[t],previous[t],credit);
            auto check=reference_read(rule,ref,hits,marked[t],credits+4*(i-b*w.width)-reads);
            require(e==check && !(e.rebuilt&e.hits) && bits(e.rebuilt)<=e.parity,"read or cache mismatch");
            if(rule.cache){
                mask[t]|=e.rebuilt;
                resident+=bits(e.rebuilt);
                for(int j=0;j<K;j++)if(check.rebuilt>>j&1)saved[t][j]=true;
            }
            previous[t]=e.next;marked[t]=check.next;
            credit+=bits(e.hits)-e.extra;
            reads+=check.reads();
            require(credit>=0 && resident>=0 && resident<=4*slots,"cache or read limit");
            bin.add(e,resident,rule.cache);run.total.add(e,resident,rule.cache);
            auto code=e.code();
            trace.update(&code,sizeof(code));trace.update(&e.ms,sizeof(double));
            run.codes.push_back(code);run.events.push_back(e);times.push_back(e.ms);
        }
        require(reads==bin.data+bin.parity && reads<=4*w.width+credits,"bin accounting");
        run.bins.push_back(bin);
        while(cursor<plan.size() && plan[cursor].bin==b){
            auto a=plan[cursor++];
            layout[a.sh/N][a.sh%N]=a.dest;
        }
        for(const auto &a:plan)if(a.bin==b)ref_layout.at(a.sh/N).at(a.sh%N)=a.dest;
    }
    require(cursor==plan.size(),"unused move");
    run.digest=trace.hex();
    run.q95=percentile(times,.95);run.q99=percentile(times);
    std::sort(times.begin(),times.end());
    require(run.q95==quantile(times,.95) && run.q99==quantile(times,.99),"quantile");
    return run;
}
} // namespace alternatives
