#pragma once
#include "read.h"

namespace alternatives {
using Cost=array<int,3>;  // disk blocks, requests requiring decode, cache fills
struct Relaxation {
    const Input &w;
    const Tags &tags;
    Rule rule;
    vector<double> minimum;
    vector<Cost> untouched, touched;
    Relaxation(const Input &world,const Tags &order,const Rule &policy,int credits,const Run &base):
        w(world),tags(order),rule(policy),minimum(w.requests.size()),untouched(w.stripes),touched(w.stripes){
        vector<unsigned> states(w.stripes,1);
        for(int i=0;i<int(w.requests.size());i++){
            const auto &r=w.requests[i];
            int t=r.stripe;
            auto &observed=base.events[i];
            minimum[i]=observed.ms;
            Cost lower{observed.reads(),int(observed.rebuilt!=0),rule.cache?bits(observed.rebuilt):0};
            bool certain=(i%w.width+1)*rule.width<=credits;
            if(tags.cold[i])states[t]=1;
            if(i<w.width || certain || rule.bypass){
                // No previous throttling possible in this bin, or no extra reads.
                states[t]=1u<<(rule.cache?(observed.hits|observed.rebuilt):0);
            }else{
                unsigned next=0;
                minimum[i]=std::numeric_limits<double>::infinity();
                lower={6,1,2};
                require(states[t]&(1u<<observed.hits),"unreachable observed mask");
                for(unsigned s=states[t];s;s&=s-1){
                    int hits=__builtin_ctz(s);
                    for(int available=0;available<=rule.width;available++){
                        Event e=serve(rule,r.original,hits,-1,available);
                        next|=1u<<(rule.cache?(hits|e.rebuilt):0);
                        minimum[i]=std::min(minimum[i],e.ms);
                        lower[0]=std::min(lower[0],e.reads());
                        lower[1]=std::min(lower[1],int(e.rebuilt!=0));
                        lower[2]=std::min(lower[2],rule.cache?bits(e.rebuilt):0);
                    }
                }
                states[t]=next;
            }
            require(minimum[i]<=observed.ms,"untouched delay bound");
            int mandatory=(!rule.cache || tags.cold[i])?4+((!rule.timer && certain)?rule.width:0):0;
            Cost relaxed=i<w.width?lower:Cost{mandatory,0,0};
            for(int j=0;j<3;j++){
                require(relaxed[j]<=lower[j],"invalid resource relaxation");
                untouched[t][j]+=lower[j];
                touched[t][j]+=relaxed[j];
            }
        }
    }
    Cost floor(int budget)const{
        Cost result{};
        for(int j=0;j<3;j++){
            vector<int> gains;
            for(int t=0;t<w.stripes;t++){
                result[j]+=untouched[t][j];
                gains.push_back(untouched[t][j]-touched[t][j]);
            }
            std::sort(gains.rbegin(),gains.rend());
            result[j]-=std::accumulate(gains.begin(),gains.begin()+std::min(w.stripes,budget),0);
        }
        return result;
    }
    Proof count(double z,Budget cap)const{
        Proof p;
        p.z=z;
        vector<Counts> all(w.stripes);
        for(int part=0;part<5;part++){
            vector<Counts> segment(w.stripes);
            int end=(part+1)*w.bins/5;
            for(int i=part*w.bins/5*w.width;i<end*w.width;i++){
                if(minimum[i]<=z)continue;
                auto &r=w.requests[i];
                auto &c=segment[r.stripe];
                ++c[0];
                if(i<w.width){
                    for(int m=1;m<16;m++)++c[m];
                }else if(!rule.cache || tags.cold[i]){
                    int late=0,parity=rule.bypass?1:rule.width;
                    for(int j=0;j<K;j++)late|=int(r.original[j]>z)<<j;
                    int timely=0;
                    for(int j=4;j<4+parity;j++)timely+=rule.timer+r.original[j]<=z;
                    for(int m=1;m<16;m++)c[m]+=bits(late&~m)>timely;
                }
            }
            for(int t=0;t<w.stripes;t++)for(int m=0;m<16;m++)all[t][m]+=segment[t][m];
            p.parts[part]=relaxed_cost(segment,std::min(cap.total,(end-1)*cap.window));
        }
        p.whole=relaxed_cost(all,std::min(cap.total,(w.bins-1)*cap.window));
        return p;
    }
    Proof certify(double base,Budget cap)const{
        int required=w.requests.size()-int(std::floor(.99*(w.requests.size()-1)));
        int lo=0,hi=std::ceil(base*100)+1;
        auto proof=count(0,cap);
        while(lo+1<hi){
            int mid=(lo+hi)/2;
            auto trial=count(mid/100.,cap);
            if(trial.forced()>=required){lo=mid;proof=trial;}
            else hi=mid;
        }
        require(proof.z<=base && (proof.z==0 || proof.forced()>=required),"certificate");
        return proof;
    }
};
} // namespace alternatives
