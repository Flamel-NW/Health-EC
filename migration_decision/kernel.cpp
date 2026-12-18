#include "mechanisms.h"
#include "ledger.h"
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
using namespace migration;
namespace fs=std::filesystem;
static std::string join(const std::vector<int>&v){std::string s;for(int x:v){if(!s.empty())s+=';';s+=std::to_string(x);}return s;}
static std::string join_double(const std::vector<double>&v){std::ostringstream s;s<<std::setprecision(17);for(size_t i=0;i<v.size();++i){if(i)s<<';';s<<v[i];}return s.str();}
static double percentile(std::vector<double> v,double q){if(v.empty())return -1;std::sort(v.begin(),v.end());double p=(v.size()-1)*q;size_t i=size_t(p);return v[i]+(p-i)*(v[std::min(i+1,v.size()-1)]-v[i]);}
struct Event {long reads=0;bool migrated=false;};
struct Evaluation {
    const World &w;std::vector<long> opportunity;std::vector<bool> qualified;
    std::map<int,std::map<int,Event>> events;
    long reference=0,residual=0,introduced=0,fp=0,pre=0,recovery_target=0,repeats=0,returns=0,future_target=0;
    long source_nonpositive=0;
    int first_onset=100,first_migration=-1;std::array<int,DISKS> first_f{};
    std::vector<double> latencies,post,severe;long parity=0,decode=0,tail15=0,tail30=0,bypass_eligible=0,bypass_triggered=0;
    explicit Evaluation(const World &world):w(world),opportunity(w.stripes*N,0),qualified(w.stripes*N,false) {first_f.fill(-1);for(int disk=0;disk<DISKS;++disk)first_onset=std::min(first_onset,w.onset(disk));}
    void exposure(int sh,int current,int bin) {
        bool a=positive(w.state(sh%DISKS,bin)),b=positive(w.state(current,bin));
        if(a){opportunity[sh]++;reference++;residual+=b;}else introduced+=b;
        if(b)events[w.event(current,bin)][sh].reads++;
    }
    void action(const Candidate &c,int bin) {
        if(first_migration<0)first_migration=(bin+1)*(w.reads/100);
        for(size_t j=0;j<c.members.size();++j){int sh=c.members[j],src=c.source[j],dst=c.target[j];
            bool a=positive(w.state(src,bin)),good=w.state(dst,bin)==0;
            fp+=!a||!good;source_nonpositive+=!a;pre+=bin<w.onset(src);recovery_target+=w.state(dst,bin)==3;
            if(a)events[w.event(src,bin)][sh].migrated=true;
            if(src==sh%DISKS&&a&&good)qualified[sh]=true;
            repeats+=c.generation[j]>0;returns+=dst==sh%DISKS;
            bool future=false;for(int t=bin+1;t<100;++t)future|=positive(w.state(dst,t));future_target+=future;
        }
    }
    void latency(double value,int bin,bool p,bool d) {latencies.push_back(value);if(bin>=first_onset)post.push_back(value);if(w.severe(bin))severe.push_back(value);parity+=p;decode+=d;tail15+=value>15;tail30+=value>30;}
};
static void raw_record(std::ofstream &out,int stripe,double value,bool parity,bool decode){uint64_t bits;std::memcpy(&bits,&value,8);unsigned char data[14];for(int i=0;i<4;++i)data[i]=(uint32_t(stripe)>>(8*i))&255;for(int i=0;i<8;++i)data[4+i]=(bits>>(8*i))&255;data[12]=parity;data[13]=decode;out.write(reinterpret_cast<char*>(data),14);}
int main(int argc,char**argv)try{
    std::cout<<std::setprecision(17);
    if(argc==2&&std::string(argv[1])=="--self-test"){mechanisms();return 0;}
    std::map<std::string,std::string>args;
    for(int i=1;i<argc;i+=2){if(i+1==argc)throw std::runtime_error("missing option value");if(!args.emplace(argv[i],argv[i+1]).second)throw std::runtime_error("duplicate option");}
    auto get=[&](const std::string&key){if(!args.count(key))throw std::runtime_error("missing "+key);return args.at(key);};
    const std::set<std::string> valid_args={"--scene","--control","--seed","--stripes","--reads","--strategy","--lookback","--tau","--budget","--out","--history-window","--source-ratio","--ablation","--component-trace"};for(const auto &a:args)if(!valid_args.count(a.first))throw std::runtime_error("unknown option");
    auto integer=[&](const std::string&key){const auto text=get(key);size_t used=0;int n=std::stoi(text,&used);if(used!=text.size())throw std::runtime_error("invalid integer");return n;};
    int stripes=integer("--stripes"),reads=integer("--reads");
    if(stripes<1||stripes>5000||reads<100||reads>1000000||reads%100)throw std::runtime_error("unsupported shape");
    Config cfg;cfg.strategy=get("--strategy");cfg.lookback=integer("--lookback");cfg.tau=integer("--tau");
    const std::set<std::string> strategies={"no_migration","d12_budgeted","d2_a005_budgeted","d2_a010_budgeted","f_utility","d_utility","ungated_utility","f_hotness","f_utility_single","f_decision"};
    if(!strategies.count(cfg.strategy)||(cfg.lookback!=1&&cfg.lookback!=3)||(cfg.tau!=15&&cfg.tau!=30))throw std::runtime_error("unregistered strategy/candidate");
    cfg.theta_d=cfg.strategy=="d12_budgeted"?12:2;cfg.alpha_d=cfg.strategy=="d2_a010_budgeted"?.10:.05;
    std::string budget=get("--budget");if(budget=="low"){cfg.per_bin=1;cfg.cap=64;}else if(budget=="high"){cfg.per_bin=16;cfg.cap=1024;}else if(budget!="mid")throw std::runtime_error("invalid budget");
    std::string scene=get("--scene"),control=get("--control");
    if(!std::set<std::string>{"realistic_2pct","overlap_4pct","stress_20pct"}.count(scene))throw std::runtime_error("invalid scene");
    if(!std::set<std::string>{"native","healthy","benign_drift","transient","history_drift","correlated","hotspot_shift","mixed_adverse","target_degrades"}.count(control))throw std::runtime_error("invalid control");
    size_t seed_used=0;std::string seed_text=get("--seed");uint64_t seed=std::stoull(seed_text,&seed_used);if(seed_used!=seed_text.size()||seed_text[0]=='-')throw std::runtime_error("invalid seed");
    fs::path out=get("--out");if(fs::exists(out))throw std::runtime_error("output directory already exists");fs::create_directories(out);
    World world(scene,control,seed,stripes,reads);DecisionPolicy policy(stripes,cfg,integer("--history-window"),std::stod(get("--source-ratio")),get("--ablation"));Evaluation eval(world);
    std::ofstream raw(out/"requests.bin",std::ios::binary),actions(out/"actions.csv"),decisions(out/"decisions.csv"),metrics(out/"metrics.json"),observations(out/"observations.csv");
    for(auto *stream:{&raw,&actions,&decisions,&metrics,&observations}){stream->exceptions(std::ios::failbit|std::ios::badbit);*stream<<std::setprecision(17);}
    actions<<"bin,evidence_first_bin,evidence_last_bin,stripe,members,source,target,generation,target_mean,source_health,target_health,support,tail_gain,latency_gain_ms,rank_primary,rank_secondary,f_signal,bin_before,bin_after,round_before_bytes,round_after_bytes,source_state,target_state\n";
    decisions<<"bin,kind,count\n";observations<<"bin,disk,count,latency_mean_ms,health\n";
    std::ofstream ledger(out/"ledger.bin",std::ios::binary), hashes(out/"candidate_hashes.csv"), utility(out/"utility.csv");
    ledger.exceptions(std::ios::failbit|std::ios::badbit);hashes.exceptions(std::ios::failbit|std::ios::badbit);utility.exceptions(std::ios::failbit|std::ios::badbit);
    header_out(ledger,policy);hashes<<"bin,sha256\n";utility<<std::setprecision(17)<<"bin,stripe,members,threshold_ms,forecast_visits,mean_gain_mode0,mean_gain_mode1,excess_gain_mode0,excess_gain_mode1,support\n";
    bool trace=integer("--component-trace")==1;std::ofstream components;if(trace){components.open(out/"components.bin",std::ios::binary);components.exceptions(std::ios::failbit|std::ios::badbit);}
    uint64_t request_hash=1469598103934665603ULL;
    for(int bin=0;bin<100;++bin){policy.begin_bin(bin);policy.prune(bin);
        for(int ri=0;ri<reads/100;++ri){int read=bin*(reads/100)+ri,rank=world.rank(),stripe=world.stripe(rank,bin);
            request_hash^=uint64_t(stripe);request_hash*=1099511628211ULL;
            Record r;r.bin=bin;r.stripe=stripe;
            bool proactive=false;for(int i=0;i<K;++i)proactive|=policy.s[stripe*N+i]>.03;
            for(int i=0;i<K;++i){int sh=stripe*N+i,disk=policy.source[sh];r.source[i]=disk;r.generation[i]=policy.generation[sh];r.latency[i]=world.latency(read,sh,disk);policy.observe(disk,r.latency[i]);eval.exposure(sh,disk,bin);}
            // Data and parity occupy distinct disks, so these data H updates
            // cannot change the parity choice based on pre-request parity H.
            int parity_sh=stripe*N+4;if(policy.obs[policy.source[stripe*N+5]].health>policy.obs[policy.source[parity_sh]].health)parity_sh=stripe*N+5;
            bool decoded=false;std::array<std::pair<double,int>,5> ordered{};
            if(proactive){r.n=5;r.latency[4]=world.latency(read,parity_sh,policy.source[parity_sh]);policy.observe(policy.source[parity_sh],r.latency[4]);for(int i=0;i<5;++i)ordered[i]={r.latency[i],i};std::stable_sort(ordered.begin(),ordered.end());for(int i=0;i<K;++i)decoded|=ordered[i].second==4;}
            r.completion=first_k(r.latency,r.n);eval.latency(r.completion,bin,proactive,decoded);raw_record(raw,stripe,r.completion,proactive,decoded);
            // Privileged counterfactual belongs exclusively to post-read evaluation.
            auto audit_order=ordered;if(!proactive){for(int i=0;i<4;++i)audit_order[i]={r.latency[i],i};audit_order[4]={world.latency(read,parity_sh,policy.source[parity_sh]),4};std::stable_sort(audit_order.begin(),audit_order.end());}
            bool audit_parity=false;int excluded=audit_order[4].second;for(int i=0;i<4;++i)audit_parity|=audit_order[i].second==4;
            bool eligible=audit_parity&&excluded<4&&positive(world.state(r.source[excluded],bin));eval.bypass_eligible+=eligible;eval.bypass_triggered+=eligible&&proactive;
            int loser=0;for(int i=1;i<K;++i)if(r.latency[i]>r.latency[loser])loser=i;
            auto sorted=r.latency;std::sort(sorted.begin(),sorted.begin()+4);bool significant=r.latency[loser]>=(sorted[1]+sorted[2])*.5+25;
            for(int i=0;i<K;++i){int sh=stripe*N+i;double win=proactive?double(decoded&&r.latency[i]-r.latency[4]>15):double(significant&&i==loser);policy.s[sh]=.8*policy.s[sh]+.2*world.weight[rank]*win;if(proactive)policy.d[sh]=(1-cfg.alpha_d)*policy.d[sh]+cfg.alpha_d*world.weight[rank]*win;policy.dmax[sh]=std::max(policy.dmax[sh],policy.d[sh]);}
            if(trace){for(int j=0;j<4;++j)put(components,r.latency[j]);if(proactive){put<uint8_t>(components,parity_sh%N);put(components,r.latency[4]);}}
            policy.retain(r);
        }
        std::cout<<"BIN "<<bin<<'\n';for(int disk=0;disk<DISKS;++disk){const auto &o=policy.obs[disk];std::cout<<disk<<' '<<o.count<<' '<<(o.count?o.sum/o.count:0)<<'\n';observations<<bin<<','<<disk<<','<<o.count<<','<<(o.count?o.sum/o.count:0)<<','<<o.health<<'\n';}std::cout<<std::flush;
        std::string marker;int response_bin=-1;if(!(std::cin>>marker>>response_bin)||marker!="FLAGS"||response_bin!=bin)throw std::runtime_error("detector response mismatch");
        for(int disk=0;disk<DISKS;++disk){int id,ready,confirmed,ood;double signal;if(!(std::cin>>id>>ready>>confirmed>>ood>>signal)||id!=disk||(ready!=0&&ready!=1)||(confirmed!=0&&confirmed!=1)||(ood!=0&&ood!=1)||!std::isfinite(signal)||signal<0||confirmed>ready)throw std::runtime_error("invalid detector response");policy.flags[disk]={bool(confirmed),bool(ood),bool(ready),signal};if(confirmed&&eval.first_f[disk]<0)eval.first_f[disk]=bin;}
        policy.prepare(bin);auto candidates=policy.propose(bin);inputs_out(ledger,policy,bin);std::set<int> selected_stripes;int batch=0;decisions<<bin<<",eligible_candidates,"<<candidates.size()<<'\n';
        for(const auto &c:candidates){if(selected_stripes.count(c.stripe)){policy.rejected["stripe_already_selected"]++;policy.selection(c,"stripe_already_selected",bin,batch);continue;}
            if(batch+int(c.members.size())>cfg.per_bin||policy.moved+int(c.members.size())>cfg.cap){policy.rejected["budget"]++;policy.selection(c,"budget",bin,batch);continue;}
            if(!policy.validate(c,bin,batch)){policy.rejected["stale_or_conflict"]++;policy.selection(c,"stale_or_conflict",bin,batch);continue;}
            int before=policy.moved;
            policy.selection(c,"selected",bin,batch);
            if(policy.modern()){const auto&e=policy.selected_extra.at(c.members);utility<<bin<<','<<c.stripe<<','<<join(c.members)<<','<<e.q<<','<<e.forecast<<','<<e.gain[0]<<','<<e.gain[1]<<','<<e.tail[0]<<','<<e.tail[1]<<','<<c.support<<'\n';}
            eval.action(c,bin);policy.apply(c,bin);selected_stripes.insert(c.stripe);
            actions<<bin<<','<<std::max(0,bin-(policy.modern()?(policy.ablation=="window3"?3:policy.window):cfg.lookback)+1)<<','<<bin<<','<<c.stripe<<','<<join(c.members)<<','<<join(c.source)<<','<<join(c.target)<<','<<join(c.generation)<<','<<join_double(c.target_mean)<<','<<join_double(c.source_health)<<','<<join_double(c.target_health)<<','<<c.support<<','<<c.tail<<','<<c.gain<<','<<c.primary<<','<<c.secondary<<','<<c.signal<<','<<batch<<','<<batch+c.members.size()<<','<<before*BYTES<<','<<policy.moved*BYTES;std::vector<int> source_state,target_state;for(size_t j=0;j<c.members.size();++j){source_state.push_back(world.state(c.source[j],bin));target_state.push_back(world.state(c.target[j],bin));}actions<<','<<join(source_state)<<','<<join(target_state)<<'\n';batch+=int(c.members.size());
        }
        for(const auto &item:policy.rejected)decisions<<bin<<','<<item.first<<','<<item.second<<'\n';
        hashes<<bin<<','<<policy.canonical.sha.hex()<<'\n';policy.finish_bin();
    }
    long cohort=0,tp=0,oldtp=0,oldfn=0;
    std::ofstream opportunities(out/"opportunities.csv");opportunities.exceptions(std::ios::failbit|std::ios::badbit);opportunities<<"shard,initial_source,positive_accesses,qualified\n";
    for(int sh=0;sh<stripes*N;++sh)if(sh%N<K){opportunities<<sh<<','<<sh%DISKS<<','<<eval.opportunity[sh]<<','<<eval.qualified[sh]<<'\n';if(eval.opportunity[sh]>=5){cohort++;tp+=eval.qualified[sh];}}
    std::ofstream events(out/"policy_events.csv");events.exceptions(std::ios::failbit|std::ios::badbit);events<<"event,shard,reads,migrated\n";
    for(const auto &event:eval.events)for(const auto &item:event.second){events<<event.first<<','<<item.first<<','<<item.second.reads<<','<<item.second.migrated<<'\n';if(item.second.reads>=5){oldtp+=item.second.migrated;oldfn+=!item.second.migrated;}}
    auto nullable=[&](double value){if(value<0)metrics<<"null";else metrics<<value;};
    metrics<<"{\"schema\":\"t4.2.migration.v1\",\"scene\":\""<<scene<<"\",\"control\":\""<<control<<"\",\"seed\":"<<seed<<",\"stripes\":"<<stripes<<",\"reads\":"<<reads<<",\"strategy\":\""<<cfg.strategy<<"\",\"lookback\":"<<cfg.lookback<<",\"tau\":"<<cfg.tau<<",\"budget\":\""<<budget<<"\",\"request_hash_fnv64\":\""<<request_hash<<"\",\"fixed_cohort\":"<<cohort<<",\"fixed_tp\":"<<tp<<",\"fixed_opportunity_recall\":";nullable(cohort?double(tp)/cohort:-1);
    metrics<<",\"reference_positive_exposures\":"<<eval.reference<<",\"residual_positive_exposures\":"<<eval.residual<<",\"new_positive_exposures\":"<<eval.introduced<<",\"weighted_exposure_reduction\":";if(eval.reference)metrics<<1.-double(eval.residual+eval.introduced)/eval.reference;else metrics<<"null";
    metrics<<",\"successful_shards\":"<<policy.moved<<",\"payload_bytes\":"<<policy.moved*BYTES<<",\"source_read_bytes\":"<<policy.moved*BYTES<<",\"target_write_bytes\":"<<policy.moved*BYTES<<",\"migration_io_bytes\":"<<2L*policy.moved*BYTES<<",\"migration_fp_actions\":"<<eval.fp<<",\"migration_fp_share\":";nullable(policy.moved?double(eval.fp)/policy.moved:-1);
    metrics<<",\"pre_onset_actions\":"<<eval.pre<<",\"recovery_target_actions\":"<<eval.recovery_target<<",\"repeat_actions\":"<<eval.repeats<<",\"returned_to_initial_source\":"<<eval.returns<<",\"targets_with_future_degradation\":"<<eval.future_target<<",\"policy_local_event_tp\":"<<oldtp<<",\"policy_local_event_fn\":"<<oldfn<<",\"policy_local_source_nonpositive_actions\":"<<eval.source_nonpositive<<",\"first_onset_bin\":";nullable(eval.first_onset<100?eval.first_onset:-1);metrics<<",\"first_migration_request\":";nullable(eval.first_migration);
    metrics<<",\"parity_reads\":"<<eval.parity<<",\"read_bytes\":"<<(4L*reads+eval.parity)*BYTES<<",\"parity_bytes\":"<<eval.parity*BYTES<<",\"decode_count\":"<<eval.decode<<",\"tail15_count\":"<<eval.tail15<<",\"tail30_count\":"<<eval.tail30;
    for(const auto &phase:std::vector<std::pair<std::string,const std::vector<double>*>>{{"all",&eval.latencies},{"post",&eval.post},{"severe",&eval.severe}}){metrics<<",\""<<phase.first<<"_n\":"<<phase.second->size();for(double q:{.95,.99}){metrics<<",\""<<phase.first<<"_p"<<int(q*100)<<"_ms\":";nullable(percentile(*phase.second,q));}}
    metrics<<",\"read_bypass_eligible\":"<<eval.bypass_eligible<<",\"read_bypass_triggered\":"<<eval.bypass_triggered<<",\"read_bypass_coverage\":";nullable(eval.bypass_eligible?double(eval.bypass_triggered)/eval.bypass_eligible:-1);
    int slow_disks=0,affected_shards=0,affected_stripes=0;for(int disk=0;disk<DISKS;++disk)slow_disks+=world.onset(disk)<100;for(int stripe=0;stripe<stripes;++stripe){bool affected=false;for(int i=0;i<N;++i)if(world.onset((stripe*N+i)%DISKS)<100){affected=true;affected_shards++;}affected_stripes+=affected;}
    metrics<<",\"positive_disks\":"<<slow_disks<<",\"initial_shards_on_positive_disks\":"<<affected_shards<<",\"full_disk_accounting_bytes\":"<<affected_shards*BYTES<<",\"full_stripe_accounting_bytes\":"<<affected_stripes*N*BYTES;
    metrics<<",\"first_f_confirmed_bin\":[";for(int disk=0;disk<DISKS;++disk){if(disk)metrics<<',';nullable(eval.first_f[disk]);}metrics<<"]}\n";
    std::cout<<"DONE\n";return 0;
}catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}
