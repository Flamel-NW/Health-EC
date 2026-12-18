// Independent issued-component read replay, with no World/GT/latent generator.
#include "ledger.h"
#include <filesystem>
#include <iostream>
using namespace migration;
int main(int argc,char**argv)try{
    require(argc==6,"usage: verify_components LEDGER REQUESTS COMPONENTS CONTROL OUT_JSON");require(!std::filesystem::exists(argv[5]),"output exists");
    std::ifstream inputs(argv[1],std::ios::binary),raw(argv[2],std::ios::binary),components(argv[3],std::ios::binary);auto saved=header_in(inputs);DecisionPolicy actual(saved.history.size(),saved.cfg,saved.window,saved.rho,saved.ablation);
    auto size=std::filesystem::file_size(argv[2]);require(size%14==0&&size/14%100==0,"raw shape invalid");int reads=size/14,per_bin=reads/100,stripes=actual.history.size();std::string control=argv[4];
    double normalizer=0;for(int i=0;i<stripes;++i)normalizer+=1./(i+1);std::vector<double> weight;for(int i=0;i<stripes;++i)weight.push_back((1./(i+1)/normalizer)*stripes);
    long visits=0;
    for(int bin=0;bin<100;++bin){actual.begin_bin(bin);actual.prune(bin);saved.begin_bin(bin);
        for(int request=0;request<per_bin;++request){int stripe=get<uint32_t>(raw);double value=get<double>(raw);bool issued=get<uint8_t>(raw),decoded=get<uint8_t>(raw);require(stripe>=0&&stripe<stripes,"stripe range");Record r;r.stripe=stripe;r.bin=bin;bool proactive=false;
            for(int j=0;j<K;++j){proactive|=actual.s[stripe*N+j]>.03;}require(proactive==issued,"read mode changed");
            for(int j=0;j<K;++j){int sh=stripe*N+j;r.source[j]=actual.source[sh];r.generation[j]=actual.generation[sh];r.latency[j]=get<double>(components);actual.observe(r.source[j],r.latency[j]);}
            int parity=stripe*N+4;if(actual.obs[actual.source[stripe*N+5]].health>actual.obs[actual.source[parity]].health)parity=stripe*N+5;
            bool reconstructed=false;
            if(proactive){require(get<uint8_t>(components)==parity%N,"parity choice changed");r.n=5;r.latency[4]=get<double>(components);actual.observe(actual.source[parity],r.latency[4]);std::array<std::pair<double,int>,5> ordered;for(int j=0;j<5;++j)ordered[j]={r.latency[j],j};std::stable_sort(ordered.begin(),ordered.end());for(int j=0;j<4;++j)reconstructed|=ordered[j].second==4;}
            require(reconstructed==decoded,"decode changed");r.completion=first_k(r.latency,r.n);require(r.completion==value,"component completion differs");
            int loser=0;for(int j=1;j<K;++j)if(r.latency[j]>r.latency[loser])loser=j;auto sorted=r.latency;std::sort(sorted.begin(),sorted.begin()+4);bool significant=r.latency[loser]>=(sorted[1]+sorted[2])*.5+25;
            int rank=control=="hotspot_shift"&&bin>=50?(stripe-stripes/2+stripes)%stripes:stripe;
            for(int j=0;j<K;++j){int sh=stripe*N+j;double win=proactive?double(decoded&&r.latency[j]-r.latency[4]>15):double(significant&&j==loser);actual.s[sh]=.8*actual.s[sh]+.2*weight[rank]*win;if(proactive)actual.d[sh]=(1-actual.cfg.alpha_d)*actual.d[sh]+actual.cfg.alpha_d*weight[rank]*win;actual.dmax[sh]=std::max(actual.dmax[sh],actual.d[sh]);}
            actual.retain(r);visits++;
        }
        inputs_in(inputs,saved,bin);
        for(int d=0;d<DISKS;++d){require(actual.obs[d].count==saved.obs[d].count&&actual.obs[d].sum==saved.obs[d].sum&&actual.obs[d].health==saved.obs[d].health,"component observations differ");actual.flags[d]=saved.flags[d];}
        actual.prepare(bin);saved.prepare(bin);require(actual.threshold==saved.threshold,"q99 differs");
        for(int d=0;d<DISKS;++d)require(actual.distributions[d].median==saved.distributions[d].median&&actual.distributions[d].p90==saved.distributions[d].p90&&actual.distributions[d].atoms==saved.distributions[d].atoms,"quantile extraction differs");
        for(int stripe=0;stripe<stripes;++stripe)for(int j=0;j<K;++j){int sh=stripe*N+j;require((actual.s[sh]>.03)==(saved.s[sh]>.03),"S mask differs");require((actual.dmax[sh]>2)==(saved.dmax[sh]>2),"D gate differs");if(actual.dmax[sh]>2)require(actual.dmax[sh]==saved.dmax[sh],"D rank value differs");}
        auto a=actual.propose(bin),b=saved.propose(bin);require(a.size()==b.size()&&actual.canonical.sha.hex()==saved.canonical.sha.hex(),"component policy estimates differ");std::set<int> selected;int batch=0;
        for(const auto&c:a){std::string reason=selected.count(c.stripe)?"stripe_already_selected":batch+int(c.members.size())>actual.cfg.per_bin||actual.moved+int(c.members.size())>actual.cfg.cap?"budget":!actual.validate(c,bin,batch)?"stale_or_conflict":"selected";actual.selection(c,reason,bin,batch);saved.selection(c,reason,bin,batch);if(reason=="selected"){actual.apply(c,bin);saved.apply(c,bin);selected.insert(c.stripe);batch+=c.members.size();}}
        require(actual.canonical.sha.hex()==saved.canonical.sha.hex(),"component selection differs");actual.finish_bin();saved.finish_bin();
    }
    require(raw.peek()==std::char_traits<char>::eof()&&components.peek()==std::char_traits<char>::eof()&&inputs.peek()==std::char_traits<char>::eof(),"trailing component/input data");std::ofstream out(argv[5]);out.exceptions(std::ios::failbit|std::ios::badbit);out<<"{\"pass\":true,\"requests\":"<<visits<<",\"issued_components_read_path_and_quantiles\":true,\"historical_legacy_estimates_recomputed\":true}\n";return 0;
}catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}
