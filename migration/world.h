#pragma once
// Simulator-only exogenous world. Policy in policy.h never receives this object.
#include "policy.h"
#include <cstdint>
#include <limits>
#include <random>
namespace migration {
inline uint64_t splitmix(uint64_t &x){uint64_t z=(x+=0x9E3779B97F4A7C15ULL);z=(z^(z>>30))*0xBF58476D1CE4E5B9ULL;z=(z^(z>>27))*0x94D049BB133111EBULL;return z^(z>>31);}
inline double uniform(uint64_t &x){return double(splitmix(x)>>11)/9007199254740992.;}
inline uint64_t latency_key(uint64_t seed,int read,int shard,int disk,bool parity){uint64_t x=seed^0xD1B54A32D192ED03ULL;x^=uint64_t(read)*0x9E3779B97F4A7C15ULL;x^=uint64_t(shard)*0xBF58476D1CE4E5B9ULL;x^=uint64_t(disk)*0x94D049BB133111EBULL;if(parity)x^=0xA24BAED4963EE407ULL;return splitmix(x);}
inline double normal(uint64_t &x){double u=std::max(uniform(x),std::numeric_limits<double>::min());double v=uniform(x);return std::sqrt(-2*std::log(u))*std::cos(6.28318530717958647692*v);}
// State: healthy=0,mild=1,severe=2,recovery=3.
inline bool positive(int state){return state==1||state==2;}
struct World {
    std::string scene,control;uint64_t seed;int stripes,reads;
    std::vector<double> cdf,weight;
    std::array<std::array<double,DISKS>,100> ar{};
    std::mt19937_64 rng;std::uniform_real_distribution<double> uni{0.,1.};
    World(std::string scene_,std::string control_,uint64_t seed_,int stripes_,int reads_):scene(std::move(scene_)),control(std::move(control_)),seed(seed_),stripes(stripes_),reads(reads_),rng(seed_) {
        double z=0,acc=0;for(int i=0;i<stripes;++i)z+=1./(i+1);
        for(int i=0;i<stripes;++i){double v=1./(i+1)/z;acc+=v;cdf.push_back(acc);weight.push_back(v*stripes);}cdf.back()=1.;
        for(int b=0;b<100;++b)for(int disk=0;disk<DISKS;++disk){uint64_t key=seed^0x7151DAE8D75B499FULL^uint64_t(disk)*0x9E3779B97F4A7C15ULL^uint64_t(b)*0xBF58476D1CE4E5B9ULL;ar[b][disk]=(b?.8*ar[b-1][disk]:0)+2*normal(key);}
    }
    int rank(){auto it=std::upper_bound(cdf.begin(),cdf.end(),uni(rng));return int(it-cdf.begin());}
    int stripe(int rank,int bin)const{return control=="hotspot_shift"&&bin>=50?(rank+stripes/2)%stripes:rank;}
    int state(int disk,int bin)const {
        if(control=="healthy"||control=="benign_drift"||control=="transient")return 0;
        if(control=="target_degrades"&&disk<4&&bin>=60&&bin<90)return bin<70?1:bin<80?2:3;
        int w=bin/5;
        if(scene=="overlap_4pct") {
            if(disk<96)return 0;
            const int start[4]={3,5,8,11},severe[4]={6,8,11,14},recovery[4]={10,12,15,17},end[4]={12,14,17,18};int i=disk-96;
            return w<start[i]?0:w<severe[i]?1:w<recovery[i]?2:w<end[i]?3:0;
        }
        bool a=scene=="realistic_2pct"?disk==98:disk>=80&&disk<90;
        bool b=scene=="realistic_2pct"?disk==99:disk>=90;
        if(a)return w<3?0:w<6?1:w<9?2:w<11?3:w<14?0:w<15?1:w<16?3:0;
        if(b)return w<9?0:w<11?1:w<14?2:w<16?3:0;
        return 0;
    }
    double latency(int read,int shard,int disk)const {
        int bin=read/(reads/100),st=state(disk,bin);
        double mean=st==0?9:st==1?24:st==2?55:13.5,jitter=st==0?3.5:st==1?8:st==2?18:5;
        uint64_t key=latency_key(seed,read,shard,disk,shard%N>=K);
        double value=std::max(0.,mean+jitter*normal(key));
        if(st&&uniform(key)<(st==1?.01:st==2?.03:.005))value+=st==1?150:st==2?500:80;
        double bias=1.5*(disk%4-1.5);
        if(control=="benign_drift")value=value*(bin>=50?1.5:1)+(bin>=50?2:1)*bias;
        if(control=="history_drift"||control=="mixed_adverse")value+=(bin>=50?2:1)*bias;
        if(control=="correlated"||control=="mixed_adverse")value+=ar[bin][disk];
        if((control=="transient"||control=="mixed_adverse")&&(uint64_t(disk)+seed)%20==0&&(bin==25||bin==26))value+=60;
        if(!std::isfinite(value))throw std::runtime_error("invalid latency");
        return std::max(0.,value);
    }
    int onset(int disk)const {for(int b=0;b<100;++b)if(positive(state(disk,b)))return b;return 100;}
    bool severe(int bin)const{for(int disk=0;disk<DISKS;++disk)if(state(disk,bin)==2)return true;return false;}
    int event(int disk,int bin)const {int begin=bin;while(begin>0&&state(disk,begin-1)==state(disk,bin))--begin;return disk*100+begin;}
};
} // namespace migration
