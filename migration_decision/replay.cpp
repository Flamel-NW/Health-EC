// Pure decision replay. Does not include world.h or evaluate latent latency.
#include "ledger.h"
#include <filesystem>
#include <iostream>
int main(int argc,char**argv)try{
    using namespace migration;require(argc==3,"usage: replay_decisions INPUT_LEDGER OUTPUT_JSON");require(!std::filesystem::exists(argv[2]),"output exists");std::ifstream in(argv[1],std::ios::binary);in.exceptions(std::ios::badbit);auto p=header_in(in);
    decision_audit::Sha256 actions_hash;
    std::ofstream out(argv[2]);out.exceptions(std::ios::failbit|std::ios::badbit);out<<"{\"schema\":\"t4.3.replay.v1\",\"bin_hashes\":[";
    for(int bin=0;bin<100;++bin){p.begin_bin(bin);inputs_in(in,p,bin);p.prepare(bin);auto candidates=p.propose(bin);std::set<int> selected;int batch=0;
        for(const auto&c:candidates){std::string reason=selected.count(c.stripe)?"stripe_already_selected":batch+int(c.members.size())>p.cfg.per_bin||p.moved+int(c.members.size())>p.cfg.cap?"budget":!p.validate(c,bin,batch)?"stale_or_conflict":"selected";p.selection(c,reason,bin,batch);if(reason=="selected"){int32_t b=bin,s=c.stripe;uint32_t n=c.members.size();actions_hash.update(&b,4);actions_hash.update(&s,4);actions_hash.update(&n,4);for(auto*v:{&c.members,&c.source,&c.generation,&c.target})for(int32_t x:*v)actions_hash.update(&x,4);p.apply(c,bin);selected.insert(c.stripe);batch+=c.members.size();}}
        if(bin){out<<',';}out<<'"'<<p.canonical.sha.hex()<<'"';p.finish_bin();
    }require(in.peek()==std::char_traits<char>::eof(),"trailing ledger data");out<<"],\"moved\":"<<p.moved<<",\"selected_actions_sha256\":\""<<actions_hash.hex()<<"\",\"pass\":true}\n";return 0;
}catch(const std::exception&e){std::cerr<<e.what()<<'\n';return 1;}
