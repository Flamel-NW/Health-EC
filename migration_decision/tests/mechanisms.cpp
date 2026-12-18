#include "../ledger.h"
#include <iostream>
#include <sstream>
using namespace migration;
static DecisionPolicy fixture(std::string a="none",int w=8,double rho=2){Config cfg;cfg.strategy="f_decision";DecisionPolicy p(1,cfg,w,rho,a);p.begin_bin(20);p.visits[20%16][0]=5;p.threshold=20;
    for(int d=0;d<100;++d){p.obs[d]={100,1000.,.9};p.flags[d]={false,false,true,0};auto&m=p.distributions[d];m.median=10;m.p90=10;m.atoms.fill(10);}
    for(int d=0;d<2;++d){p.flags[d]={true,false,true,.8};p.obs[d]={100,5500.,.4};p.distributions[d].median=55;p.distributions[d].p90=55;p.distributions[d].atoms.fill(55);}
    p.replaying=true;p.prepare(20);return p;
}
int main()try{
    auto done=[](int index,const char*name){std::cout<<"{\"seed\":"<<504000+index<<",\"name\":\""<<name<<"\",\"pass\":true}\n";};
    {decision_audit::Sha256 h;require(h.hex()=="e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855","SHA empty");h.update("abc",3);require(h.hex()=="ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad","SHA abc");done(1,"canonical_SHA256");}
    {auto p=fixture();p.visits[20%16][0]=0;p.visits[16%16][0]=5;require(p.support(0,20)==5,"long support");p.ablation="window3";require(p.support(0,20)==0,"short support");done(2,"support_window");}
    {auto p=fixture();Candidate c;c.stripe=0;c.members={0};c.target={10};p.apply(c,20);require(p.support(1,20)==5&&p.support(0,20)==0,"generation retention");done(3,"unmoved_support");}
    {auto p=fixture("stripe_clear");Candidate c;c.stripe=0;c.members={0};c.target={10};p.apply(c,20);require(p.support(1,20)==0,"stripe clear");done(4,"stripe_clear_ablation");}
    {auto p=fixture();p.last_move[0]=19;require(!p.admitted(0,20),"cooldown");done(5,"cooldown");}
    {auto p=fixture();p.flags[0].confirmed=false;require(!p.admitted(0,20),"F unconfirmed");p.flags[0].confirmed=true;p.flags[0].ready=false;require(!p.admitted(0,20),"F not ready");done(6,"F_unconfirmed_or_unready");}
    {auto p=fixture();p.flags[0].ood=true;require(!p.admitted(0,20),"F OOD");done(7,"F_OOD");}
    {auto p=fixture();p.reference=0;require(!p.admitted(0,20),"reference missing");p=fixture();for(int d=0;d<62;++d)p.flags[d].ready=false;p.prepare(21);require(p.reference==0,"fewer than 40 peers");p=fixture();p.ratios[0]={{16,8}};p.prepare(20);require(p.ratios[0].size()==1,"ratio validity gap");done(8,"reference_missing_and_validity_gap");}
    {auto p=fixture();p.current_ratio[0]=1.2;require(!p.admitted(0,20),"recovery ratio");done(9,"current_source_ratio");}
    {auto p=fixture();p.current_ratio[0]=2.1;p.ratios[0]={{18,6},{19,6},{20,2.1}};require(!p.admitted(0,20),"recovering trend");done(10,"recovery_trend");}
    {auto p=fixture("no_recent_guard");p.current_ratio[0]=1.2;p.reference=0;require(p.admitted(0,20),"guard ablation");done(11,"no_recent_guard");}
    {auto p=fixture();auto c=p.propose(20);require(!c.empty()&&c.front().members.size()==2,"joint positive");done(12,"joint_positive");}
    {auto p=fixture("single_only");require(p.propose(20).empty(),"two slow components cannot be improved singly");done(13,"joint_nonadditivity");}
    {auto p=fixture();for(auto&f:p.flags)f.confirmed=true;require(p.targets(0).empty(),"target F gate");done(14,"target_F_admission");}
    {auto p=fixture();p.obs[10].count=0;auto a=p.targets(0);require(std::find(a.begin(),a.end(),10)==a.end(),"unissued target");done(15,"observed_targets_only");}
    {auto p=fixture();auto a=p.targets(0);require(a.size()==4&&a[0]==6,"target ordering");done(16,"target_ties_and_occupation");}
    {auto p=fixture();auto c=p.propose(20).front();p.cfg.per_bin=1;require(!p.validate(c,20,0),"joint budget atomicity");done(17,"joint_atomic_budget");}
    {auto p=fixture();auto c=p.propose(20).front();p.moved=p.cfg.cap;require(!p.validate(c,20,0),"round budget");done(18,"round_budget");}
    {auto p=fixture();require(p.propose(99).empty(),"terminal no action");done(19,"terminal_boundary");}
    {auto p=fixture();for(auto &v:p.visits)std::fill(v.begin(),v.end(),0);require(p.forecast(0,20)==0,"cold forecast");done(20,"forecast_zero");}
    {for(int n:{4,5})for(int mode=0;mode<2;++mode){auto e=DecisionPolicy::edges(n,mode);require(e.front()==0&&e.back()==1000,"coupling limits");int mass=0;for(size_t i=1;i<e.size();++i)mass+=e[i]-e[i-1];require(mass==1000,"coupling mass");}
     require(quantile({0,10},.5)==5&&quantile({0,10},.9)==9,"linear empirical quantile");
     auto p=fixture();for(int d:{0,1})for(int j=0;j<15;++j)p.distributions[d].atoms[j]=j<5?10:50;
     auto aligned=p.expected(0,nullptr,0,false,4,20),shifted=p.expected(0,nullptr,1,false,4,20);require(std::abs(aligned[0]-30)<1e-9&&std::abs(shifted[0]-38)<1e-9,"same marginals different synthetic correlation");
     p=fixture();p.distributions[1].atoms.fill(10);p.distributions[6].atoms.fill(9);p.distributions[6].atoms.back()=1009;Candidate c;c.members={0};c.target={6};auto tail=p.expected(0,&c,0,false,4,20);p.ablation="target_mean";auto mean=p.expected(0,&c,0,false,4,20);require(std::abs(tail[0]-10.999)<1e-9&&mean[0]==10&&tail[1]>mean[1],"same target mean different tail");done(21,"coupling_mass_quantiles_correlation_and_target_tail");}
    {auto p=fixture();p.flags[0].confirmed=false;p.ablation="old_D_gate";p.dmax[0]=3;require(p.admitted(0,20),"D gate replacement");p.dmax[0]=0;require(!p.admitted(0,20),"D gate threshold");done(22,"matched_D_gate");}
    {auto a=fixture(),b=fixture();auto x=a.propose(20),y=b.propose(20);require(x.size()==y.size()&&a.canonical.sha.hex()==b.canonical.sha.hex(),"same past prefix");done(23,"same_past_prefix");}
    {auto a=fixture();a.replaying=false;auto candidates=a.propose(20);std::stringstream stream;header_out(stream,a);inputs_out(stream,a,20);auto b=header_in(stream);b.begin_bin(20);inputs_in(stream,b,20);b.prepare(20);auto other=b.propose(20);require(candidates.size()==other.size()&&a.canonical.sha.hex()==b.canonical.sha.hex(),"input roundtrip");bool failed=false;try{std::stringstream bad("x");header_in(bad);}catch(const std::exception&){failed=true;}require(failed,"truncated input accepted");done(24,"ledger_roundtrip_and_corruption");}
    // Regression for complete legacy canonical fields: exercise rejected
    // single estimates and an accepted joint estimate, then old-D ranking.
    for(const std::string strategy:{"f_utility","d2_a005_budgeted"}){
        auto a=fixture();a.cfg.strategy=strategy;a.replaying=false;a.dmax[0]=a.dmax[1]=3;
        for(int i=0;i<5;++i){Record r;r.bin=20;r.stripe=0;r.source={0,1,2,3};r.latency={55,55,10,10,0};r.completion=55;a.history[0].push_back(r);}
        auto expected=a.propose(20);std::stringstream stream;header_out(stream,a);inputs_out(stream,a,20);
        auto b=header_in(stream);b.begin_bin(20);inputs_in(stream,b,20);b.prepare(20);auto actual=b.propose(20);
        require(!expected.empty()&&expected.size()==actual.size()&&a.canonical.sha.hex()==b.canonical.sha.hex(),"legacy complete estimate canonical replay");
    }
    return 0;
}catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}
