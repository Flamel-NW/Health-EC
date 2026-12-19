#include "bounds.h"

using namespace alternatives;

int main()try{
    require(grid().size()==23,"configuration grid");
    array<double,N> x{3,4,8,17,1,2};
    Rule delay{"","",2,8,0,true},eager{"","",2,0,0,true},cache{"","",0,0,15,true};
    auto late=serve(delay,x,0,-1,2);
    require(late.ms==9 && late.parity==2 && late.rebuilt==8,"hedge clock");
    x[3]=8;
    require(serve(delay,x,0,-1,2).parity==0,"timer tie");
    require(serve(eager,x,0,-1,2).rebuilt==12,"two-member recovery");
    require(serve(eager,x,15,-1,0).reads()==0 && serve(eager,x,15,-1,0).ms==0,"full cache");
    require(serve(eager,x,1,-1,0).extra==1 && serve(eager,x,0,-1,0).clipped==2,"budget");
    x[3]=25;
    require(serve(cache,x,0,-1,0).next==3 && serve(cache,x,0,3,0).rebuilt==8 &&
            serve(cache,x,0,3,0).reads()==4,"replacement");
    for(auto r:grid())for(int mask=0;mask<16;mask++)for(int p=-1;p<4;p++)for(int c=0;c<3;c++)
        for(auto test:{x,array<double,N>{0,0,0,0,0,0},array<double,N>{25,6,25,25,6,0}})
            require(serve(r,test,mask,p,c)==reference_read(r,test,mask,p,c),"event reference");
    Input w("stress_20pct","native",762217003,true);
    Tags tags(w);
    int trials=0;
    for(auto rule:grid())for(int credit:{3,80}){
        auto base=simulate(w,tags,rule,credit,{});
        Relaxation relaxed(w,tags,rule,credit,base);
        auto proof=relaxed.certify(base.q99,{1,1});
        auto cost=relaxed.floor(1);
        for(int b=0;b<4;b++)for(int t=0;t<3;t++)for(int j=0;j<4;j++)for(auto d:w.disks){
            if(occupied(w.initial[t],d))continue;
            auto test=simulate(w,tags,rule,credit,{{b,t*N+j,d}});
            for(int i=0;i<(b+1)*w.width;i++)require(test.events[i]==base.events[i],"future leak");
            auto &v=test.total;
            require(test.q99>=proof.z && v.data+v.parity>=cost[0] && v.decode>=cost[1] &&
                    v.fills>=cost[2],"micro bound");
            for(double z:{10.,15.,25.}){
                int misses=0;
                for(auto &e:test.events)misses+=e.ms>z;
                require(relaxed.count(z,{1,1}).forced()<=misses,"exceedance bound");
            }
            trials++;
        }
    }
    require(trials==4416,"micro coverage");
    std::cout<<trials<<" one-move paths checked\n";
    return 0;
}catch(const std::exception &e){std::cerr<<e.what()<<'\n';return 1;}
