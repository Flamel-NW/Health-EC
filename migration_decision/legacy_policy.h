#pragma once
// Observation-only scheduler. No World, latency generator or truth interface.
#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>
namespace migration {
constexpr int DISKS=100, K=4, N=6, BYTES=4096;
struct Observation {long count=0; double sum=0,health=1;};
struct Flag {bool confirmed=false,ood=false,ready=false; double signal=0;};
struct Record {
    int bin=0,stripe=0,n=4;
    std::array<double,5> latency{};
    std::array<int,4> source{},generation{};
    double completion=0;
};
inline double first_k(std::array<double,5> x,int n) {
    if(n!=4&&n!=5)throw std::invalid_argument("first-k requires four or five issued reads");
    for(int i=1;i<n;++i)for(int j=i;j>0&&x[j]<x[j-1];--j)std::swap(x[j],x[j-1]);
    return x[3];
}
struct Candidate {
    int stripe=0;std::vector<int> members,source,generation,target;
    std::vector<double> target_mean,source_health,target_health;
    long support=0,tail=0;double gain=0,primary=0,secondary=0,signal=0;
};
struct Config {std::string strategy="f_utility";int lookback=3;double tau=30;int per_bin=4,cap=256;double alpha_d=.05,theta_d=2;};
class Policy {
public:
    Config cfg;
    std::vector<int> source,generation,last_move;
    std::vector<double> s,d,dmax;
    std::vector<std::deque<Record>> history;
    std::array<Observation,DISKS> obs{};
    std::array<Flag,DISKS> flags{};
    std::map<std::string,long> rejected;
    int moved=0;
    explicit Policy(int stripes,Config config):cfg(std::move(config)),source(stripes*N),generation(stripes*N,0),last_move(stripes*N,-100),s(stripes*N,0),d(stripes*N,0),dmax(stripes*N,0),history(stripes) {
        for(int sh=0;sh<stripes*N;++sh)source[sh]=sh%DISKS;
        for(auto &o:obs)o.health=1;
    }
    void observe(int disk,double latency) {
        auto &o=obs[disk];o.count++;o.sum+=latency;
        o.health=.9*o.health+.1*(1-std::clamp(latency/100.,0.,1.));
    }
    void retain(const Record &r) {history[r.stripe].push_back(r);}
    bool matches(const Record &r) const {
        for(int i=0;i<K;++i) {int sh=r.stripe*N+i;if(r.source[i]!=source[sh]||r.generation[i]!=generation[sh])return false;}
        return true;
    }
    void prune(int bin) {
        for(auto &h:history)while(!h.empty() && h.front().bin<bin-cfg.lookback+1)h.pop_front();
    }
    bool gated(int sh,int bin) {
        if(bin<=last_move[sh]+1){rejected["cooldown"]++;return false;}
        if(cfg.strategy=="ungated_utility")return true;
        if(cfg.strategy=="d_utility" || cfg.strategy.rfind("d",0)==0) {
            if(dmax[sh]>cfg.theta_d)return true;
            rejected["old_d_below"]++;return false;
        }
        const auto &f=flags[source[sh]];
        if(f.ood){rejected["f_ood"]++;return false;}
        if(!f.ready||!f.confirmed){rejected["f_unconfirmed"]++;return false;}
        return true;
    }
    bool assign(Candidate &c) const {
        std::set<int> used;
        for(int i=0;i<N;++i)used.insert(source[c.stripe*N+i]);
        for(int sh:c.members) {
            int src=source[sh],best=-1;
            for(int target=0;target<DISKS;++target)
                if(!used.count(target)&&obs[target].count>=20&&obs[target].health>obs[src].health &&
                   (best<0||obs[target].health>obs[best].health))best=target;
            if(best<0)return false;
            c.source.push_back(src);c.generation.push_back(generation[sh]);c.target.push_back(best);
            c.target_mean.push_back(obs[best].sum/obs[best].count);
            c.source_health.push_back(obs[src].health);c.target_health.push_back(obs[best].health);
            used.insert(best);
        }
        return true;
    }
    virtual Candidate estimate(Candidate c) const {
        for(const auto &r:history[c.stripe])if(matches(r)) {
            auto estimated=r.latency;
            for(size_t j=0;j<c.members.size();++j)estimated[c.members[j]%N]=c.target_mean[j];
            double value=first_k(estimated,r.n);
            c.tail+=int(r.completion>cfg.tau)-int(value>cfg.tau);
            c.gain+=r.completion-value;c.support++;
        }
        double bytes=c.members.size()*BYTES;
        c.primary=c.tail/bytes;c.secondary=c.gain/bytes;
        for(int sh:c.members)c.signal+=std::min(flags[source[sh]].signal,1.);
        c.signal/=c.members.size();return c;
    }
    static bool better(const Candidate &a,const Candidate &b) {
        if(a.primary!=b.primary)return a.primary>b.primary;
        if(a.secondary!=b.secondary)return a.secondary>b.secondary;
        if(a.signal!=b.signal)return a.signal>b.signal;
        return std::tie(a.members,a.target)<std::tie(b.members,b.target);
    }
    virtual long support_for(int stripe) const { long n=0; for(const auto &r:history[stripe]) n+=matches(r); return n; }
    std::vector<Candidate> propose(int bin) {
        rejected.clear();prune(bin);
        if(bin==99||cfg.strategy=="no_migration")return {};
        bool old=cfg.strategy=="d12_budgeted"||cfg.strategy=="d2_a005_budgeted"||cfg.strategy=="d2_a010_budgeted";
        std::vector<Candidate> result;
        for(int stripe=0;stripe<int(history.size());++stripe) {
            long support=support_for(stripe);
            if(support<5) {rejected["cold_source_generation"]+=K;continue;}
            std::vector<int> eligible;
            for(int i=0;i<K;++i)if(gated(stripe*N+i,bin))eligible.push_back(stripe*N+i);
            std::vector<std::vector<int>> groups;for(int sh:eligible)groups.push_back({sh});
            if(!old&&cfg.strategy!="f_hotness"&&cfg.strategy!="f_utility_single")
                for(size_t i=0;i<eligible.size();++i)for(size_t j=i+1;j<eligible.size();++j)groups.push_back({eligible[i],eligible[j]});
            for(auto &members:groups) {
                Candidate c;c.stripe=stripe;c.members=members;
                if(!assign(c)){rejected["no_observed_healthy_target"]++;continue;}
                c=estimate(std::move(c));
                if(old) {c.primary=dmax[c.members[0]];c.secondary=0;c.signal=0;}
                else if(cfg.strategy=="f_hotness") {c.primary=double(support)/BYTES;c.secondary=0;}
                else if(c.tail<0||c.gain<=0){rejected[c.tail<0?"negative_tail":"nonpositive_gain"]++;continue;}
                result.push_back(std::move(c));
            }
        }
        std::sort(result.begin(),result.end(),better);return result;
    }
    bool validate(const Candidate &c,int bin,int batch) const {
        if(bin==99||batch+int(c.members.size())>cfg.per_bin||moved+int(c.members.size())>cfg.cap)return false;
        std::set<int> used;for(int i=0;i<N;++i)used.insert(source[c.stripe*N+i]);
        for(size_t j=0;j<c.members.size();++j) {
            int sh=c.members[j],target=c.target[j];
            if(source[sh]!=c.source[j]||generation[sh]!=c.generation[j]||bin<=last_move[sh]+1||used.count(target)||
                obs[target].count<20||obs[target].health<=obs[source[sh]].health)return false;
            used.insert(target);
        }
        return true;
    }
    void apply(const Candidate &c,int bin) {
        for(size_t j=0;j<c.members.size();++j) {
            int sh=c.members[j];source[sh]=c.target[j];generation[sh]++;s[sh]=d[sh]=dmax[sh]=0;last_move[sh]=bin;moved++;
        }
        // All records of this stripe contain the old generation of a moved member.
        history[c.stripe].clear();
    }
    void finish_bin(){for(auto &o:obs){o.count=0;o.sum=0;}dmax=d;}
};
} // namespace migration
