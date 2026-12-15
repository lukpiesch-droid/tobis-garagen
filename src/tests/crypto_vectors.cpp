#include "../firmware/TobiGarage/tg_crypto.h"
#include <stdio.h>
#include <string.h>
#include <sys/random.h>
namespace tgc { void random(uint8_t* o, size_t n){ getrandom(o,n,0);} }
static int fails=0;
static void chk(const char* name, const uint8_t* got, const char* hexexp, size_t n){
  char h[200]; tgc::toHex(got,n,h); bool ok=strcmp(h,hexexp)==0; if(!ok) fails++;
  printf("%-28s %s %s\n", name, ok?"OK ":"FAIL", ok?"":h);
}
int main(int argc,char**argv){
  uint8_t o[64];
  tgc::sha256("abc",3,o); chk("sha256(abc)",o,"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",32);
  tgc::hmac((const uint8_t*)"Jefe",4,"what do ya want for nothing?",28,o); chk("hmac rfc4231 #2",o,"5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843",32);
  uint8_t k[32],u[32];
  tgc::fromHex("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4",k,32);
  tgc::fromHex("e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c",u,32);
  tgc::x25519(k,u,o); chk("x25519 rfc7748 5.2a",o,"c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552",32);
  tgc::fromHex("4b66e9d4d1b4673c5ad22691957d6af5c11b6421e0ea01d42ca4169e7918ba0d",k,32);
  tgc::fromHex("e5210f12786811d3f4b7959d0538ae2c31dbe7106fc03c3efc4cd549c715a493",u,32);
  tgc::x25519(k,u,o); chk("x25519 rfc7748 5.2b",o,"95cbde9476e8907d7ade45cb4b873f88b595a68799fa152f6f8f7647aac7957",32);
  uint8_t a[32],b[32],ap[32],bp[32],base[32]={9};
  tgc::fromHex("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a",a,32);
  tgc::fromHex("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb",b,32);
  tgc::x25519(a,base,ap); chk("alice pub",ap,"8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a",32);
  tgc::x25519(b,base,bp); chk("bob pub",bp,"de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f",32);
  tgc::x25519(a,bp,o); chk("shared a",o,"4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742",32);
  tgc::x25519(b,ap,o); chk("shared b",o,"4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742",32);
  // seal fixed vector for JS cross-check
  uint8_t key[32]; for(int i=0;i<32;i++) key[i]=i; uint8_t nonce[12]; for(int i=0;i<12;i++) nonce[i]=0xA0+i;
  const char* pt="Garage Tobi: Haupttor oeffnen, bitte! 0123456789 abcdefghijklmnop";
  uint8_t box[200]; size_t bl=tgc::seal(key,(const uint8_t*)"aad",3,(const uint8_t*)pt,strlen(pt),box,nonce);
  char hx[500]; tgc::toHex(box,bl,hx); printf("SEALVEC %s\n",hx);
  uint8_t back[200]; bool ok=tgc::open(key,(const uint8_t*)"aad",3,box,bl,back); back[bl-28]=0;
  printf("%-28s %s\n","open roundtrip", ok&&strcmp((char*)back,pt)==0?"OK":"FAIL");
  box[20]^=1; printf("%-28s %s\n","open tamper", !tgc::open(key,(const uint8_t*)"aad",3,box,bl,back)?"OK":"FAIL");
  // random keypair agreement
  uint8_t p1[32],q1[32],p2[32],q2[32],s1[32],s2[32];
  tgc::x25519Keypair(p1,q1); tgc::x25519Keypair(p2,q2); tgc::x25519(p1,q2,s1); tgc::x25519(p2,q1,s2);
  printf("%-28s %s\n","random agreement", memcmp(s1,s2,32)==0?"OK":"FAIL");
  return fails;
}
