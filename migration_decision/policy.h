#pragma once
// Independent policy: observes issued reads only; no World or GT interface.
#include "legacy_policy.h"
#include "audit.h"
#include <limits>
#include <numeric>
namespace migration {
using decision_audit::require;
constexpr std::array<int,16> CUTS{0,100,200,300,400,500,600,700,800,900,950,975,990,995,999,1000};
inline double quantile(const std::vector<double>& sorted,double p){require(!sorted.empty(),"empty quantile");double at=p*(sorted.size()-1);auto i=size_t(at);return sorted[i]+(at-i)*(sorted[std::min(i+1,sorted.size()-1)]-sorted[i]);}
struct DiskDistribution {double median=0,p90=0;std::array<double,15> atoms{};};
struct Extra {double excess=0,forecast=0,q=0;std::array<double,2> gain{},tail{};};
class DecisionPolicy:public Policy {
public:
    int window;double rho;std::string ablation;bool replaying=false;
    std::array<std::vector<int>,16> visits;
    std::vector<int> stripe_reset;
    std::array<std::vector<double>,100> samples;
    std::array<DiskDistribution,100> distributions{};
    std::array<std::vector<double>,3> completions;
    std::array<std::deque<std::pair<int,double>>,100> ratios;
    std::array<double,100> current_ratio{};
    std::vector<long> replay_support;
    mutable std::map<std::vector<int>,Candidate> legacy_estimates;
    std::map<std::vector<int>,Extra> selected_extra;
    decision_audit::Canonical canonical;
    double threshold=0,reference=0;int current_bin=-1;
    DecisionPolicy(int stripes,Config config,int w=8,double r=2,std::string a="none"):
        Policy(stripes,std::move(config)),window(w),rho(r),ablation(std::move(a)),stripe_reset(stripes,-100),replay_support(stripes,0){
        require(w==8||w==16,"invalid history window");require(r==1.5||r==2,"invalid source ratio");
        static const std::set<std::string> allowed{"none","window3","stripe_clear","no_recent_guard","target_mean","highest_H_target","history_volume_rank","single_only","old_D_gate","ungated_source","fixed_tail30"};require(allowed.count(ablation),"invalid ablation");
        for(auto &v:visits)v.assign(stripes,0);
    }
    bool modern()const{return cfg.strategy=="f_decision";}
    void begin_bin(int bin){current_bin=bin;std::fill(visits[bin%16].begin(),visits[bin%16].end(),0);for(auto &x:samples)x.clear();completions[bin%3].clear();legacy_estimates.clear();selected_extra.clear();canonical=decision_audit::Canonical{};}
    void observe(int disk,double value){Policy::observe(disk,value);samples[disk].push_back(value);}
    void retain(const Record&r){visits[r.bin%16][r.stripe]++;completions[r.bin%3].push_back(r.completion);if(!modern())Policy::retain(r);}
    void prune(int bin){if(!modern())Policy::prune(bin);}
    long support_for(int stripe)const override{return replaying?replay_support[stripe]:Policy::support_for(stripe);}
    Candidate estimate(Candidate c)const override{
        if(!replaying){auto result=Policy::estimate(std::move(c));legacy_estimates[result.members]=result;return result;}
        auto it=legacy_estimates.find(c.members);require(it!=legacy_estimates.end(),"missing legacy estimate");const auto &saved=it->second;
        require(c.source==saved.source&&c.target==saved.target&&c.generation==saved.generation,"legacy assignment differs");
        c.support=saved.support;c.tail=saved.tail;c.gain=saved.gain;c.primary=double(c.tail)/(c.members.size()*BYTES);c.secondary=c.gain/(c.members.size()*BYTES);
        for(int sh:c.members){c.signal+=std::min(flags[source[sh]].signal,1.);}
        c.signal/=c.members.size();it->second=c;return c;
    }
    long support(int sh,int bin)const{int age=ablation=="window3"?3:window;int lo=std::max({0,bin-age+1,last_move[sh]+1});if(ablation=="stripe_clear")lo=std::max(lo,stripe_reset[sh/N]+1);long n=0;for(int b=lo;b<=bin;++b)n+=visits[b%16][sh/N];return n;}
    double forecast(int stripe,int bin)const{double short_mean=0,long_mean=0,weight=0;for(int age=0;age<std::min(window,bin+1);++age){double w=std::exp2(-age/3.);long_mean+=w*visits[(bin-age)%16][stripe];weight+=w;if(age<3)short_mean+=visits[(bin-age)%16][stripe];}short_mean/=std::min(3,bin+1);return std::min(short_mean,long_mean/weight)*std::min(3,99-bin);}
    void prepare(int bin){
        if(!replaying){
            for(int d=0;d<DISKS;++d){auto &x=samples[d];std::sort(x.begin(),x.end());auto &m=distributions[d];m={};if(x.empty())continue;m.median=quantile(x,.5);m.p90=quantile(x,.9);for(int j=0;j<15;++j)m.atoms[j]=quantile(x,(CUTS[j]+CUTS[j+1])/2000.);}
            std::vector<double> all;for(const auto &v:completions)all.insert(all.end(),v.begin(),v.end());std::sort(all.begin(),all.end());threshold=ablation=="fixed_tail30"?30:quantile(all,.99);
        }
        std::vector<double> peers;for(int d=0;d<DISKS;++d)if(obs[d].count>=20&&flags[d].ready&&!flags[d].ood&&!flags[d].confirmed)peers.push_back(distributions[d].median);
        std::sort(peers.begin(),peers.end());reference=peers.size()>=40?quantile(peers,.5):0;
        for(int d=0;d<DISKS;++d){auto &v=ratios[d];if(!v.empty()&&bin-v.back().first>2)v.clear();current_ratio[d]=0;
            if(reference>0&&std::isfinite(reference)&&obs[d].count>=20){current_ratio[d]=distributions[d].median/reference;v.push_back({bin,current_ratio[d]});while(v.size()>3)v.pop_front();}}
    }
    bool admitted(int sh,int bin){
        std::string reason="pass";int dsk=source[sh];const auto &f=flags[dsk];
        if(support(sh,bin)<5)reason="generation_support";
        else if(bin<=last_move[sh]+1)reason="cooldown";
        else if(ablation=="old_D_gate"&&dmax[sh]<=2)reason="old_D_gate";
        else if(ablation!="old_D_gate"&&ablation!="ungated_source"&&(!f.ready||f.ood||!f.confirmed))reason="source_F";
        else if(obs[dsk].count<20)reason="source_observation";
        else if(ablation!="no_recent_guard"){
            std::vector<double> past;for(auto pair:ratios[dsk])past.push_back(pair.second);std::sort(past.begin(),past.end());
            if(reference<=0)reason="reference_support";
            else if(current_ratio[dsk]<rho)reason="source_ratio";
            else if(current_ratio[dsk]<.8*quantile(past,.5))reason="source_trend";
        }
        canonical.text("member");canonical.value(sh);canonical.value<int64_t>(support(sh,bin));canonical.text(reason);if(reason!="pass"){rejected[reason]++;return false;}return true;
    }
    std::vector<int> targets(int sh) {
        std::vector<int> result;std::set<int> used;for(int i=0;i<N;++i)used.insert(source[(sh/N)*N+i]);
        for(int disk=0;disk<DISKS;++disk){bool yes=!used.count(disk)&&obs[disk].count>=20&&obs[disk].health>obs[source[sh]].health&&flags[disk].ready&&!flags[disk].ood&&!flags[disk].confirmed;
            canonical.text("target");canonical.value(sh);canonical.value(disk);canonical.value<uint8_t>(yes);if(yes)result.push_back(disk);}
        std::sort(result.begin(),result.end(),[&](int a,int b){if(ablation!="highest_H_target"&&distributions[a].p90!=distributions[b].p90)return distributions[a].p90<distributions[b].p90;if(obs[a].health!=obs[b].health)return obs[a].health>obs[b].health;return a<b;});
        canonical.text("legal_order");canonical.value<uint32_t>(result.size());for(int d:result)canonical.value(d);
        if(ablation!="highest_H_target"&&result.size()>4){result.resize(4);}
        return result;
    }
    static std::vector<int> edges(int n,int mode){std::set<int> values{0,1000};for(int j=0;j<n;++j)for(int c:CUTS)values.insert((c-(mode?j*200:0)+1000)%1000);return {values.begin(),values.end()};}
    static int atom(double u){auto it=std::upper_bound(CUTS.begin(),CUTS.end(),u);return std::max(0,int(it-CUTS.begin())-1);}
    std::array<double,2> expected(int stripe,const Candidate* candidate,int mode,bool proactive,int parity,double q)const{
        auto limits=edges(proactive?5:4,mode);double mean=0,tail=0;
        for(size_t i=0;i+1<limits.size();++i){double u=(limits[i]+limits[i+1])*.5,w=(limits[i+1]-limits[i])/1000.;std::array<double,5> x{};
            for(int j=0;j<(proactive?5:4);++j){int disk=j<4?source[stripe*N+j]:parity;bool target=false;
                if(candidate)for(size_t k=0;k<candidate->members.size();++k)if(candidate->members[k]%N==j){disk=candidate->target[k];target=true;}
                double rank=std::fmod(u+(mode?j*200:0),1000.);x[j]=(target&&ablation=="target_mean")?obs[disk].sum/obs[disk].count:distributions[disk].atoms[atom(rank)];}
            double completion=first_k(x,proactive?5:4);mean+=w*completion;tail+=w*std::max(0.,completion-q);
        }return {mean,tail};
    }
    std::vector<Candidate> propose(int bin){
        if(!modern()){auto result=Policy::propose(bin);for(const auto &p:legacy_estimates){canonical.text("legacy_estimate");emit(p.second);}for(const auto &p:rejected){canonical.text(p.first);canonical.value<int64_t>(p.second);}for(const auto &c:result){canonical.text("ranked");emit(c);}return result;}
        rejected.clear();if(bin==99)return {};std::vector<Candidate> result;
        for(int stripe=0;stripe<int(history.size());++stripe){
            std::vector<int> eligible;for(int j=0;j<K;++j)if(admitted(stripe*N+j,bin))eligible.push_back(stripe*N+j);if(eligible.empty())continue;
            bool before=false;for(int j=0;j<K;++j)before|=s[stripe*N+j]>.03;
            int parity=source[stripe*N+4];if(obs[source[stripe*N+5]].health>obs[parity].health)parity=source[stripe*N+5];
            bool observed=true;for(int j=0;j<K;++j)observed&=obs[source[stripe*N+j]].count>=20;if(before)observed&=obs[parity].count>=20;
            canonical.text("component_support");canonical.value(stripe);canonical.value<uint8_t>(observed);if(!observed){rejected["component_support"]++;continue;}
            std::array<std::array<double,2>,2> baseline;for(int mode=0;mode<2;++mode)baseline[mode]=expected(stripe,nullptr,mode,before,parity,threshold);
            std::map<int,std::vector<int>> choices;for(int sh:eligible)choices[sh]=targets(sh);
            std::vector<std::vector<int>> groups;for(int sh:eligible)groups.push_back({sh});if(ablation!="single_only")for(size_t j=0;j<eligible.size();++j)for(size_t k=j+1;k<eligible.size();++k)groups.push_back({eligible[j],eligible[k]});
            for(const auto &members:groups){Candidate best;Extra best_extra;bool have=false;std::vector<std::vector<int>> assignments;
                if(ablation=="highest_H_target") {std::vector<int> dst;for(int sh:members){auto found=std::find_if(choices[sh].begin(),choices[sh].end(),[&](int d){return std::find(dst.begin(),dst.end(),d)==dst.end();});if(found!=choices[sh].end())dst.push_back(*found);}if(dst.size()==members.size())assignments.push_back(dst);}
                else if(members.size()==1){for(int d:choices[members[0]])assignments.push_back({d});}
                else for(int a:choices[members[0]])for(int b:choices[members[1]])if(a!=b)assignments.push_back({a,b});
                canonical.text("assignment_count");for(int sh:members)canonical.value(sh);canonical.value<uint32_t>(assignments.size());if(assignments.empty())rejected["no_joint_target"]++;
                for(const auto &dst:assignments){Candidate c;c.stripe=stripe;c.members=members;c.target=dst;c.support=std::numeric_limits<long>::max();bool after=false;for(int j=0;j<K;++j)if(std::find(members.begin(),members.end(),stripe*N+j)==members.end())after|=s[stripe*N+j]>.03;
                    for(size_t j=0;j<members.size();++j){int sh=members[j];c.source.push_back(source[sh]);c.generation.push_back(generation[sh]);c.target_mean.push_back(obs[dst[j]].sum/obs[dst[j]].count);c.source_health.push_back(obs[source[sh]].health);c.target_health.push_back(obs[dst[j]].health);c.support=std::min(c.support,support(sh,bin));c.signal+=std::min(flags[source[sh]].signal,1.);}c.signal/=members.size();
                    Extra e;e.q=threshold;e.forecast=ablation=="history_volume_rank"?double(c.support):forecast(stripe,bin);bool positive=e.forecast>0;
                    for(int mode=0;mode<2;++mode){auto value=expected(stripe,&c,mode,after,parity,threshold);e.gain[mode]=baseline[mode][0]-value[0];e.tail[mode]=baseline[mode][1]-value[1];positive&=e.gain[mode]>0&&e.tail[mode]>0;}
                    c.gain=std::min(e.gain[0],e.gain[1]);e.excess=std::min(e.tail[0],e.tail[1]);c.primary=e.forecast*e.excess/(members.size()*BYTES);c.secondary=e.forecast*c.gain/(members.size()*BYTES);
                    canonical.text("assignment");emit(c);canonical.value(e.q);canonical.value(e.forecast);for(auto x:e.gain)canonical.value(x);for(auto x:e.tail)canonical.value(x);canonical.value<uint8_t>(positive);
                    if(!positive){rejected[e.forecast>0?"nonpositive_distribution_gain":"forecast_zero"]++;continue;}
                    if(!have||better(c,best)){best=c;best_extra=e;have=true;}
                }if(have){result.push_back(best);selected_extra[members]=best_extra;}
            }
        }
        std::sort(result.begin(),result.end(),better);for(const auto &c:result){canonical.text("ranked");emit(c);}return result;
    }
    void emit(const Candidate& c){canonical.value(c.stripe);canonical.value<uint32_t>(c.members.size());for(auto *v:{&c.members,&c.source,&c.generation,&c.target})for(int x:*v)canonical.value(x);canonical.value<int64_t>(c.support);canonical.value<int64_t>(c.tail);canonical.value(c.gain);canonical.value(c.primary);canonical.value(c.secondary);canonical.value(c.signal);}
    void selection(const Candidate& c,const std::string& reason,int bin,int batch){canonical.text(reason);canonical.value(bin);canonical.value(batch);canonical.value(moved);emit(c);}
    void apply(const Candidate& c,int bin){Policy::apply(c,bin);stripe_reset[c.stripe]=bin;}
};
} // namespace migration
