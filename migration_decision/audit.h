#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>
namespace decision_audit {
inline void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
class Sha256 {
    std::array<uint32_t,8> h{0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    std::array<unsigned char,64> block{};size_t used=0;uint64_t bytes=0;
    static uint32_t rotate(uint32_t v,int n){return (v>>n)|(v<<(32-n));}
    void compress(){
        static constexpr uint32_t k[64]={0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
        0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,
        0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,
        0xd192e819,0xd6990624,0xf40e3585,0x106aa070,0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
        0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
        uint32_t w[64];for(int i=0;i<16;++i)w[i]=(uint32_t(block[4*i])<<24)|(uint32_t(block[4*i+1])<<16)|(uint32_t(block[4*i+2])<<8)|block[4*i+3];
        for(int i=16;i<64;++i){auto a=w[i-15],b=w[i-2];w[i]=w[i-16]+(rotate(a,7)^rotate(a,18)^(a>>3))+w[i-7]+(rotate(b,17)^rotate(b,19)^(b>>10));}
        auto a=h[0],b=h[1],c=h[2],d=h[3],e=h[4],f=h[5],g=h[6],v=h[7];
        for(int i=0;i<64;++i){auto t=v+(rotate(e,6)^rotate(e,11)^rotate(e,25))+((e&f)^(~e&g))+k[i]+w[i];auto u=(rotate(a,2)^rotate(a,13)^rotate(a,22))+((a&b)^(a&c)^(b&c));v=g;g=f;f=e;e=d+t;d=c;c=b;b=a;a=t+u;}
        h[0]+=a;h[1]+=b;h[2]+=c;h[3]+=d;h[4]+=e;h[5]+=f;h[6]+=g;h[7]+=v;
    }
public:
    void update(const void* p,size_t n){auto x=static_cast<const unsigned char*>(p);bytes+=n;while(n--){block[used++]=*x++;if(used==64){compress();used=0;}}}
    std::string hex()const{auto copy=*this;auto bits=bytes*8;unsigned char v=0x80;copy.update(&v,1);v=0;while(copy.used!=56)copy.update(&v,1);unsigned char end[8];for(int i=0;i<8;++i)end[7-i]=(bits>>(8*i))&255;copy.update(end,8);std::ostringstream out;out<<std::hex<<std::setfill('0');for(auto x:copy.h)out<<std::setw(8)<<x;return out.str();}
};
template<class T> inline void put(std::ostream& out,const T &v){static_assert(std::is_trivially_copyable<T>::value);out.write(reinterpret_cast<const char*>(&v),sizeof(v));}
template<class T> inline T get(std::istream& in){T v{};in.read(reinterpret_cast<char*>(&v),sizeof(v));require(bool(in),"truncated ledger");return v;}
inline void string_out(std::ostream& out,const std::string &s){put<uint32_t>(out,uint32_t(s.size()));out.write(s.data(),s.size());}
inline std::string string_in(std::istream& in){auto n=get<uint32_t>(in);require(n<=256,"oversized ledger string");std::string s(n,'\0');in.read(s.data(),n);require(bool(in),"truncated ledger string");return s;}
struct Canonical {
    Sha256 sha;std::ostream* emitted=nullptr;
    template<class T> void value(const T& x){sha.update(&x,sizeof(x));if(emitted)put(*emitted,x);}
    void text(const std::string& s){value<uint32_t>(uint32_t(s.size()));sha.update(s.data(),s.size());if(emitted)emitted->write(s.data(),s.size());}
};
} // namespace decision_audit
