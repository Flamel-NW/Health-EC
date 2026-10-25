#pragma once
#include "world.h"
#include <iostream>
namespace migration {
inline void check(bool ok,const std::string &name){if(!ok)throw std::runtime_error("mechanism failed: "+name);}
inline Policy fixture(std::string strategy="f_utility") {
    Config cfg;cfg.strategy=strategy;Policy p(1,cfg);
    for(int d=0;d<DISKS;++d){p.obs[d]={30,300.,.95};p.flags[d]={false,false,true,0};}
    for(int d=0;d<4;++d){p.obs[d].health=.5;p.flags[d]={true,false,true,.7};}
    for(int i=0;i<5;++i){Record r;r.bin=20;r.stripe=0;r.latency={9,10,55,55,0};r.completion=55;for(int j=0;j<4;++j)r.source[j]=j;p.retain(r);}return p;
}
inline void mechanisms() {
    auto emit=[](int seed,const char*name,const std::string &facts){std::cout<<"{\"seed\":"<<seed<<",\"mechanism\":\""<<name<<"\",\"pass\":true,"<<facts<<"}\n";};
    {auto p=fixture();for(auto &f:p.flags)f.confirmed=false;for(auto &v:p.dmax)v=99;check(p.propose(20).empty(),"normal/no-old-D-fallback");emit(404001,"normal","\"confirmed\":0,\"actions\":0");}
    {auto p=fixture();for(auto&r:p.history[0]){r.latency[2]=11;}auto c=p.propose(20);check(!c.empty()&&c[0].gain==220,"single");emit(404002,"single_slow","\"actual_ms\":55,\"estimated_ms\":11,\"gain_sum_ms\":220");}
    {auto p=fixture();auto c=p.propose(20);check(!c.empty()&&c[0].members==std::vector<int>({2,3})&&c[0].gain==225,"joint");emit(404003,"joint_complementarity","\"single_gain_ms\":0,\"joint_gain_ms\":225");}
    {auto p=fixture();for(auto&r:p.history[0]){r.n=5;r.latency[2]=11;r.latency[4]=12;r.completion=12;}auto c=p.propose(20);auto it=std::find_if(c.begin(),c.end(),[](const Candidate &x){return x.members==std::vector<int>({3});});check(it!=c.end()&&it->tail==0&&it->gain==5,"parity");emit(404004,"parity_bypass","\"tail_gain\":0,\"latency_gain_ms\":5");}
    {World w("realistic_2pct","transient",404005,500,100000);check(w.state(15,25)==0&&w.state(15,26)==0,"transient gt");emit(404005,"healthy_short_pulse","\"positive_gt\":false,\"duration_bins\":2");}
    {World a("overlap_4pct","native",404006,500,100000),b("overlap_4pct","history_drift",404006,500,100000);check(std::abs((b.latency(49000,3,3)-a.latency(49000,3,3))-2.25)<1e-10,"drift before");check(std::abs((b.latency(50000,3,3)-a.latency(50000,3,3))-4.5)<1e-10,"drift after");emit(404006,"history_drift","\"bias_before_ms\":2.25,\"bias_after_ms\":4.5");}
    {World a("stress_20pct","native",404007,500,100000),b("stress_20pct","hotspot_shift",404007,500,100000);for(int i=0;i<100;++i)check(a.rank()==b.rank(),"world stream");check(b.stripe(0,49)==0&&b.stripe(0,50)==250,"shift");emit(404007,"access_reversal","\"same_rank_stream\":true,\"new_stripe\":250");}
    {auto p=fixture(),q=p;auto a=p.propose(20),b=q.propose(20);check(a[0].target==b[0].target&&a[0].members==b[0].members,"future invariant");World w("realistic_2pct","target_degrades",404008,500,100000);check(w.state(0,59)==0&&w.state(0,60)==1&&w.state(0,70)==2&&w.state(0,80)==3,"target future");emit(404008,"same_past_different_future","\"actions_identical\":true,\"future_gt_changed\":true");}
    {auto p=fixture();auto c=p.propose(20).front();p.generation[c.members[0]]++;check(!p.validate(c,20,0)&&p.propose(20).empty(),"generation");emit(404009,"source_generation","\"stale_rejected\":true,\"old_history_ignored\":true");}
    {auto p=fixture();for(auto&f:p.flags){f.ready=false;f.confirmed=true;}check(p.propose(20).empty(),"missing");for(auto&f:p.flags){f.ready=true;f.ood=true;}check(p.propose(20).empty(),"ood");emit(404010,"f_missing_gap_ood","\"unready_rejected\":true,\"ood_rejected\":true");}
    {auto p=fixture();auto c=p.propose(20).front();check(c.target[0]!=c.target[1]&&c.target[0]>=6,"distinct");check(p.validate(c,20,0),"legal");p.apply(c,20);for(int sh:c.members){p.flags[p.source[sh]]={true,false,true,.7};check(!p.gated(sh,21)&&p.gated(sh,22),"cooldown");}auto collision=c;collision.target[0]=c.source[0];check(!p.validate(collision,22,0),"collision");emit(404011,"conflict_cooldown","\"distinct_targets\":true,\"next_boundary_actions\":0");}
    {auto p=fixture();auto c=p.propose(20).front();p.cfg.per_bin=1;check(!p.validate(c,20,0)&&p.moved==0,"atomic");p.cfg.per_bin=4;p.cfg.cap=1;check(!p.validate(c,20,0)&&p.moved==0,"round budget");check(!p.validate(c,99,0),"last bin");auto negative=fixture();for(auto &r:negative.history[0]){r.latency={9,10,11,12,0};r.completion=12;}Candidate n;n.stripe=0;n.members={3};n.target_mean={25};negative.cfg.tau=15;n=negative.estimate(n);check(n.tail==-5&&n.gain==-65,"signed loss");emit(404012,"budget_atomicity","\"joint_size\":2,\"remaining_shards\":1,\"actions\":0");}
}
}
