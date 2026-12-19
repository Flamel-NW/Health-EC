#pragma once
#include "simulation.h"

namespace offline {
struct Proof {
    double z=0;
    int whole=0;
    array<int,5> parts{};
    int forced()const{
        return std::max(whole,std::accumulate(parts.begin(),parts.end(),0));
    }
};
using Counts=array<int,16>;
constexpr int bits(int mask){
    return (mask&1)+((mask>>1)&1)+((mask>>2)&1)+((mask>>3)&1);
}
// Each stripe contributes exactly one choice. dp[b] is the minimum number
// of unavoidable misses for at most b distinct data members ever moved.
inline int relaxed_cost(const vector<Counts>& table,int budget){
    vector<int> dp(budget+1);
    int fixed=0;
    for(const auto &counts:table){
        if(!counts[0])continue;
        array<int,5> save{};
        for(int m=1;m<16;m++)
            save[bits(m)]=std::max(save[bits(m)],counts[0]-counts[m]);
        fixed+=counts[0];
        // Descending budgets prevent spending twice on the same stripe.
        for(int b=budget;b>=1;b--){
            int best=std::max(dp[b],dp[b-1]+save[1]);
            for(int j=2;j<=std::min(4,b);j++)best=std::max(best,dp[b-j]+save[j]);
            dp[b]=best;
        }
    }
    return fixed-dp.back();
}
class Bound {
    const Input& w;
    vector<double> untouched;
public:
    explicit Bound(const Input& in):w(in){
        vector<Data> envelope(w.stripes);
        untouched.reserve(w.requests.size());
        for(const auto &r:w.requests){
            auto &u=envelope[r.stripe];
            bool possible=*std::max_element(u.begin(),u.end())>.03;
            Data v;std::copy_n(r.original.begin(),K,v.begin());
            int worst=int(std::max_element(v.begin(),v.end())-v.begin());
            std::sort(v.begin(),v.end());
            double extra=std::min(r.original[4],r.original[5]);
            untouched.push_back(possible?std::min(v[3],std::max(extra,v[2])):v[3]);
            for(int j=0;j<K;j++){
                // A proactive win at either parity is possible only if
                // the faster one can win. Allow the ordinary mode as well.
                bool can=(j==worst && v[3]>=(v[1]+v[2])*.5+25) ||
                         (possible && r.original[j]-extra>15);
                u[j]=.8*u[j]+.2*r.weight*can;
            }
        }
    }
    Proof count(double z,Budget cap)const{
        Proof proof;proof.z=z;
        vector<Counts> all(w.stripes);
        int length=w.bins/5;
        for(int part=0;part<5;part++){
            int end=(part+1)*length;
            vector<Counts> segment(w.stripes);
            for(int i=part*length*w.width;i<end*w.width;i++){
                if(untouched[i]<=z)continue; // moved masks are at least as optimistic
                const auto &r=w.requests[i];
                auto &c=segment[r.stripe];
                ++c[0];
                if(i<w.width){
                    for(int m=1;m<16;m++)++c[m];
                    continue;
                }
                int mask=0;
                for(int j=0;j<K;j++)mask|=int(r.original[j]>z)<<j;
                int extra=(r.original[4]>z && r.original[5]>z);
                if(bits(mask)+extra<2)continue;
                for(int m=1;m<16;m++)c[m]+=bits(mask & ~m)+extra>=2;
            }
            for(int t=0;t<w.stripes;t++)for(int m=0;m<16;m++)all[t][m]+=segment[t][m];
            proof.parts[part]=relaxed_cost(segment,std::min(cap.total,cap.window*(end-1)));
        }
        proof.whole=relaxed_cost(all,std::min(cap.total,(w.bins-1)*cap.window));
        return proof;
    }
    int required()const{
        return int(w.requests.size())-int(std::floor(.99*(w.requests.size()-1)));
    }
    Proof certify(double feasible,Budget cap)const{
        int lo=0,hi=int(std::ceil(feasible*100))+1;
        Proof best=count(0,cap);
        while(lo+1<hi){
            int mid=(lo+hi)/2;
            auto p=count(mid/100.,cap);
            if(p.forced()>=required()){lo=mid;best=p;}
            else hi=mid;
        }
        require(best.z<=feasible && (best.z==0 || best.forced()>=required()),"invalid latency certificate");
        return best;
    }
};
} // namespace offline
