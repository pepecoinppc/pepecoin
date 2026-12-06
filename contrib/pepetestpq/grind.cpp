// Scrypt parent-header grinder for contrib/pepetestpq/proof.py: grind prefix76hex targetLEhex threads
#include <crypto/scrypt.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
static int hexv(char c){return c<='9'?c-'0':(c|32)-'a'+10;}
static void unhex(const char*s,unsigned char*o,size_t n){for(size_t i=0;i<n;i++)o[i]=hexv(s[2*i])*16+hexv(s[2*i+1]);}
int main(int argc,char**argv){
  unsigned char pre[76],tgt[32];unhex(argv[1],pre,76);unhex(argv[2],tgt,32);int T=atoi(argv[3]);
  std::atomic<bool> done{false};std::atomic<uint32_t> win{0};
  std::vector<std::thread> th;
  for(int t=0;t<T;t++)th.emplace_back([&,t]{
    char hdr[80],out[32];char*pad=(char*)malloc(SCRYPT_SCRATCHPAD_SIZE);memcpy(hdr,pre,76);
    for(uint32_t n=t;!done;n+=T){memcpy(hdr+76,&n,4);scrypt_1024_1_1_256_sp_generic(hdr,out,pad);
      bool ok=true;for(int i=31;i>=0;i--){unsigned char a=out[i],b=tgt[i];if(a<b)break;if(a>b){ok=false;break;}}
      if(ok&&!done.exchange(true)){win=n;}}
    free(pad);});
  for(auto&x:th)x.join();uint32_t n=win;
  for(int i=0;i<76;i++)printf("%02x",pre[i]);unsigned char*p=(unsigned char*)&n;for(int i=0;i<4;i++)printf("%02x",p[i]);printf("\n");
}
