// ArchDroid diagnostic: finds writes to freed memory (LD_PRELOAD after steam-shim.so; report in /tmp/quar.log
// with who allocated and freed the block). Found the Steam client bug fixed in steam-shim.c item 5.
// Build: gcc -g -O1 -shared -fPIC -fno-builtin -fno-omit-frame-pointer -o quar.so heap-quarantine.c -ldl
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
extern void *__libc_malloc(size_t); extern void __libc_free(void *); extern void *__libc_calloc(size_t,size_t); extern void *__libc_memalign(size_t,size_t);
#define MAGIC 0xA11C0DE5A11C0DE5ull
#define CAN 0xC3C3C3C3C3C3C3C3ull
#define NF 10
struct hdr { uint64_t size; uint32_t rec, pad; uint64_t zero; uint64_t magic; };          // 32 bytes before the block
struct rec { void *a[NF], *f[NF]; struct hdr *h; uint32_t size; _Atomic uint32_t state; }; // state 2 = in quarantine
#define N (6u<<20)
static struct rec *R; static _Atomic uint32_t nrec=1; static int fd=2; static _Atomic size_t bytes;
static void bt(void **o){ uint64_t *fp=__builtin_frame_address(0); char *lo=(char*)fp; for(int i=0;i<NF;i++) o[i]=0;
  for(int i=0;i<NF+2;i++){ uint64_t n=fp[0],lr=fp[1]; if(i>=1&&i-1<NF) o[i-1]=(void*)lr; if(n<=(uint64_t)fp||n>(uint64_t)lo+(1<<20)||(n&15)) break; fp=(uint64_t*)n; } }
static void report(const char *what, struct rec *r, size_t off){ char b[4096]; int n; Dl_info d;
  n=snprintf(b,sizeof b,"QUAR %s size %u offset %zu block %p\n bytes:",what,r->size,off,(void*)(r->h+1)); uint8_t*p=(uint8_t*)(r->h+1); size_t s=off&~15ul; for(size_t i=s;i<s+64&&i<r->size+16u;i++) n+=snprintf(b+n,sizeof b-n,"%s%02x",i%8?"":" ",p[i]);
  for(int k=0;k<2;k++){ n+=snprintf(b+n,sizeof b-n,"\n %s:",k?"freed":"allocated"); for(int i=0;i<NF;i++){ void*x=(k?r->f:r->a)[i]; if(!x) break; if(dladdr(x,&d)&&d.dli_fname){ const char*c=strrchr(d.dli_fname,'/'); n+=snprintf(b+n,sizeof b-n," %s+0x%lx",c?c+1:d.dli_fname,(long)((char*)x-(char*)d.dli_fbase)); } } }
  n+=snprintf(b+n,sizeof b-n,"\n"); write(fd,b,n); }
static void *check(void *z){ (void)z; int found=0; for(;;){ usleep(30000); uint32_t m=atomic_load(&nrec); if(m>N) m=N;
  for(uint32_t i=1;i<m;i++){ struct rec*r=&R[i]; if(atomic_load(&r->state)!=2) continue; uint8_t*p=(uint8_t*)(r->h+1); size_t s=r->size; size_t k=0; for(;k+8<=s;k+=8) if(*(uint64_t*)(p+k)!=0xDDDDDDDDDDDDDDDDull) break; for(;k<s&&k+8>s;k++) if(p[k]!=0xDD) break; if(k<s){ report("WRITE AFTER FREE",r,k); atomic_store(&r->state,3); if(++found>30) return 0; } } } }
__attribute__((constructor)) static void init(void){ setenv("LD_PRELOAD","/usr/local/lib/archdroid/steam-shim.so",1);
  struct rec*r=mmap(0,(size_t)N*sizeof(struct rec),PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_NORESERVE,-1,0); if(r==MAP_FAILED) return; fd=open("/tmp/quar.log",O_WRONLY|O_CREAT|O_APPEND|O_CLOEXEC,0644); R=r; pthread_t t; pthread_create(&t,0,check,0); }
static void *mk(size_t n){ uint32_t i; if(!R||n>16384||(i=atomic_fetch_add(&nrec,1))>=N) return 0; size_t rn=(n+7)&~7ul; struct hdr*h=__libc_malloc(sizeof*h+rn+16); if(!h) return 0;
  h->size=n; h->rec=i; h->zero=0; h->magic=MAGIC; uint8_t*p=(uint8_t*)(h+1); for(size_t k=n;k<rn;k++) p[k]=0xC3; *(uint64_t*)(p+rn)=CAN; *(uint64_t*)(p+rn+8)=CAN; R[i].h=h; R[i].size=n; bt(R[i].a); atomic_store(&R[i].state,1); return p; }
static struct hdr *hd(void *p){ struct hdr*h=(struct hdr*)p-1; return !((uintptr_t)p&15)&&h->magic==MAGIC&&h->rec&&h->rec<N&&R&&R[h->rec].h==h?h:0; }
void *malloc(size_t n){ void*p=mk(n); return p?p:__libc_malloc(n); }
void *calloc(size_t a,size_t b){ size_t n; if(!__builtin_mul_overflow(a,b,&n)){ void*p=mk(n); if(p) return memset(p,0,n);} return __libc_calloc(a,b); }
void free(void *p){ if(!p) return; struct hdr*h=hd(p); if(!h){ __libc_free(p); return; } int e=errno; struct rec*r=&R[h->rec]; uint32_t one=1; size_t n=r->size;
  if(!atomic_compare_exchange_strong(&r->state,&one,4)){ report("DOUBLE FREE",r,0); return; }
  uint8_t*b=p; size_t rn=(n+7)&~7ul; for(size_t k=n;k<rn+16;k++) if(b[k]!=0xC3){ report("OVERFLOW",r,k); break; }
  bt(r->f); if(atomic_fetch_add(&bytes,n)>900ul<<20){ atomic_store(&r->state,5); h->magic=0; r->h=0; __libc_free(h); atomic_fetch_sub(&bytes,n); } else { memset(p,0xDD,n); atomic_store(&r->state,2); } errno=e; }
size_t malloc_usable_size(void *p){ static size_t(*q)(void*); if(!p) return 0; struct hdr*h=hd(p); if(h) return h->size; if(!q) q=dlsym(RTLD_NEXT,"malloc_usable_size"); return q(p); }
extern void *__libc_realloc(void*,size_t);
void *realloc(void *p,size_t n){ if(!p) return malloc(n); struct hdr*h=hd(p); if(!h) return __libc_realloc(p,n); if(!n){ free(p); return 0; } void*q=malloc(n); if(!q) return 0; memcpy(q,p,h->size<n?h->size:n); free(p); return q; }
