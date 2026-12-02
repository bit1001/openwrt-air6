/* Unified Full-Band + CA-232 + MML1 native unlock engine for MediaTek T830 (V109.P23 & V86.P56):
 *  - 5G NR (8 bands): n1, n3, n8, n28, n41 (2496-2690 MHz + PA100), n77, n78, n79
 *  - 4G LTE (6 bands): B1, B3, B8, B28, B41, B42
 *  - 5G SA CA (232 combinations across 14 groups + MML1 hardware routing, incl. bidirectional n1+n78, n8+n78, n8+n41, n1+n3)
 *  - Per-unit hardware-safe calibration inheritance from each device's own factory NVRAM */
#include "ca_mml1_tables.inc"
#include "tpc_policy_tables.inc"

#define N41_SHADOW_CAP     0x0dccU
#define CA_MML1_CAP        0x20000U
#define CA_UHEAD9_OFF      0x0d430U
#define CA_UHEAD8_OFF      0x22420U
#define N41_BASE           (g_md->n41_base)
#define N41_LIMIT          (g_md->n41_limit)
#define CA_MML1_BASE       (g_md->usage_hash - CA_MML1_CAP)
#define CA_MML1_LIMIT      (g_md->usage_hash)
#define ADDR_PART_BAND     (g_md->part_band)
#define ADDR_CDF_COMMON    (g_md->cdf_common)
#define ADDR_CDF_PA        (g_md->cdf_pa)
#define ADDR_FR1_PTR       (g_md->fr1_ptr)
#define ADDR_CAL_BASE      (g_md->cal_base)
#define ADDR_RX_MAP        (g_md->rx_map)
#define ADDR_TX_POOL       (g_md->tx_pool)
#define ADDR_TX_MAP_BASE   (g_md->tx_map_base)
#define ADDR_TX_MAP        (g_md->tx_map)
#define ADDR_META_POOL     (g_md->meta_pool)
#define ADDR_META_SET      (g_md->meta_set)
#define ADDR_BOOT_MODE     (g_md->boot_mode)

#define ADDR_CA_COUNT        (g_md->ca_count)
#define ADDR_CA_GRP_COUNT    (g_md->ca_count + 4U)
#define ADDR_CA_REMAP        (g_md->ca_remap)
#define ADDR_CA_GROUPS       (g_md->ca_groups)
#define ADDR_CA_PTRS         (g_md->ca_ptrs)
#define ADDR_CA_FORCE_RECALC (g_md->ca_force_recalc)
#define ADDR_CA_RECALC       (g_md->ca_recalc)
#define ADDR_CA_ABORTED      (g_md->ca_aborted)
#define ADDR_CA_HPUE         (g_md->ca_hpue)
#define ADDR_CA_SRS          (g_md->ca_srs)
#define ADDR_CA_FPOWER       (g_md->ca_fpower)
#define ADDR_NWOTA_ROWS      (g_md->nwota_rows)
#define ADDR_CA_PLMN_CACHE   (g_md->ca_plmn_cache)

#define MAX_TX      20U
#define ROOT_PAIRS  28U
#define TRY(x) do{int z=(x);if(z)return z;}while(0)

struct tx_source {U bw,rec,column;unsigned char data[452];};
struct profile {U magic,version,flags,minarfcn,maxarfcn,minkhz,maxkhz,ntx;struct tx_source tx[MAX_TX];};
struct accepted {
 U magic,version,oldcookie,ntx;
 U roots[ROOT_PAIRS*2];
 U txidx[MAX_TX],txidx_n1,txidx_n8;
 U rxidx[5]; /* n41[0..1], n1[0..1], n8[0] */
 unsigned char tx[MAX_TX][452],tx_n1[452],tx_n8[452];
 unsigned char csif[5][804];
};

static struct profile pr;
static struct accepted ac;
static unsigned char shadow[N41_SHADOW_CAP],ca_sh[CA_MML1_CAP];
static unsigned char src_rx[2][1364],factory_rx[2][1364],axis_rx[2][68];
static unsigned char src_tx_n1[452],src_tx_n8[452],src_rx_n18[3][1364];
static unsigned char poc_nv_56832[32744],poc_nv_56839[61004];
static U used,ca_used,oldpart,oldroute,oldpa,newpart,newroute,newpa;
static U ca_ro_off[1024],ca_ro_len[1024],ca_ro_cnt;
static U oldcacnt,oldcagrpcnt,oldcaremap,oldcagrp,oldcaptrs,oldcahpue,oldcasrs,oldcafpwr;
static U newcacnt,newcagrpcnt,newcaremap,newcagrp,newcaptrs,newcahpue,newcasrs,newcafpwr;
static U new_sku_ptr,new_rt20_ptr,new_rt24_ptr,new_ant_root_ptr,new_cal_root_ptr,new_lte_cap_ptr,new_nr_cap_ptr;
static U old_rt20_ptr,old_rt24_ptr,new_lte_uhead_ptr,new_nr_uhead_ptr;
static U olduh_ptr[3],olduh_cnt[3],newuh_ptr[3],newuh_cnt[3];
static unsigned char lte_uhash_patch[232],nr_uhash_patch[232],uhead_patch[24],uhash_patch[696];
static unsigned char req[2004],pdu[16000],scratch[8192],nvbuf[64000];

/* NR TPC N=10 -> N=12 rehome snapshot storage (82,520 bytes total) */
static const U nl1_tpc_strides[7] = { 0x5c8U, 0xe88U, 0x408U, 0x3e8U, 0x1b8U, 0x190U, 0xb4U };
static const U nl1_tpc_offs[7]    = { 0U, 14800U, 52000U, 62320U, 72320U, 76720U, 80720U };
static unsigned char nl1_tpc_old_snap[82520];
static U nl1_tpc_old_ptrs[7],nl1_tpc_new_ptrs[7];
static char fail_detail[320];
#define FAIL_DETAIL(...) snprintf(fail_detail,sizeof(fail_detail),__VA_ARGS__)

static int readmem(U addr,unsigned char *out,U n){
 U first=addr&~3U,last=(addr+n+3)&~3U;
 if(!n||last<first)return -200;
 for(U a=first;a<last;){U count=(last-a)/4;if(count>64)count=64;U as[64],vs[64];
  for(U i=0;i<count;i++)as[i]=a+4*i;TRY(gp(count,as,vs,0));
  for(U i=0;i<count*4;i++){U at=a+i;if(at>=addr&&at<addr+n)out[at-addr]=(unsigned char)(vs[i/4]>>(8*(i%4)));}a+=count*4;
 }return 0;
}

static int detect_modem_profile(void){
 g_md=0;
 for(U i=0;i<sizeof(md_profiles)/sizeof(md_profiles[0]);i++){
  const struct md_profile *m=&md_profiles[i];
  unsigned char vbuf[40]={0},dbuf[24]={0};
  if(N41_SHADOW_CAP!=(m->n41_limit - m->n41_base))return -298;
  TRY(readmem(m->verno_addr,vbuf,m->verno_len));
  TRY(readmem(m->verno_addr+0x94U,dbuf,m->bdate_len));
  if(!memcmp(vbuf,m->verno,m->verno_len)&&!memcmp(dbuf,m->bdate,m->bdate_len)){
   g_md=m;
   printf("MODEM DETECTED: %s (%s) -> profile %s\n",m->verno,m->bdate,m->name);
   return 0;
  }
 }
 printf("ERROR: unrecognized modem firmware (neither V109.P23 nor V86.P56 signature matched); zero RAM writes performed\n");
 return -299;
}

static int writebytes(U addr,const unsigned char *data,U n){
 if(!g_md)return -299;
 U lo=addr&~3U,len=(addr-lo+n+3)&~3U;unsigned char b[4096];
 if(!n||len>sizeof(b))return -201;TRY(readmem(lo,b,len));memcpy(b+addr-lo,data,n);
 for(U i=0;i<len;i+=256){U k=(len-i)/4;if(k>64)k=64;U a[64],v[64];for(U j=0;j<k;j++){a[j]=lo+i+4*j;v[j]=r32(b+i+4*j);}TRY(gp_write_verify(k,a,v));}return 0;
}
static int writemem_large(U addr,const unsigned char *data,U n){
 for(U off=0;off<n;off+=2048U){
  U chunk=(n-off>2048U)?2048U:(n-off);
  TRY(writebytes(addr+off,data+off,chunk));
 }
 return 0;
}
static int zero_large(U addr,U n){
 memset(scratch,0,2048U);
 for(U off=0;off<n;off+=2048U){
  U chunk=(n-off>2048U)?2048U:(n-off);
  TRY(writebytes(addr+off,scratch,chunk));
 }
 return 0;
}
static int readword(U a,U *v){unsigned char b[4];TRY(readmem(a,b,4));*v=r32(b);return 0;}
static int writeword(U a,U v){unsigned char b[4];w32(b,v);return writebytes(a,b,4);}
static int writehalf(U a,U v){unsigned char b[2];w16(b,v);return writebytes(a,b,2);}
static int writebyte(U a,unsigned char v){return writebytes(a,&v,1U);}
static int valid_ptr(U a){return ((a>=0x20000000U&&a<0x30000000U)||(a>=0x60000000U&&a<0x70000000U))&&!(a&3U);}
static int heap(U a){return a>=0x60000000U&&a<0x70000000U&&!(a&3U);}
static int heap_u16(U a){return a>=0x60000000U&&a<0x70000000U&&!(a&1U);}
static int zero(const unsigned char *p,U n){for(U i=0;i<n;i++)if(p[i])return 0;return 1;}
static int check_range_zero(U addr,U n){
 for(U off=0;off<n;off+=2048U){
  U chunk=(n-off>2048U)?2048U:(n-off);
  TRY(readmem(addr+off,scratch,chunk));
  if(!zero(scratch,chunk))return -218;
 }
 return 0;
}
static U add(const unsigned char *data,U n){
 used=(used+3U)&~3U;if(used+n>sizeof(shadow))return 0;U addr=N41_BASE+used;memcpy(shadow+used,data,n);used+=n;return addr;
}
static U ca_add(const void *data,U n){
 ca_used=(ca_used+3U)&~3U;if(ca_used+n>sizeof(ca_sh))return 0;
 U addr=CA_MML1_BASE+ca_used;memcpy(ca_sh+ca_used,data,n);ca_used+=n;return addr;
}
static U ca_add_ro(const void *data,U n){
 for(U i=0;i<ca_ro_cnt;i++){
  if(ca_ro_len[i]>=n&&!memcmp(ca_sh+ca_ro_off[i],data,n))return CA_MML1_BASE+ca_ro_off[i];
 }
 U addr=ca_add(data,n);
 if(addr&&ca_ro_cnt<1024U){ca_ro_off[ca_ro_cnt]=addr-CA_MML1_BASE;ca_ro_len[ca_ro_cnt]=n;ca_ro_cnt++;}
 return addr;
}
static int fix(U addr,U offset,U value){if(addr<N41_BASE||addr+offset+4U>N41_BASE+used)return -202;w32(shadow+addr-N41_BASE+offset,value);return 0;}
static int ca_fix(U addr,U offset,U value){
 if(addr<CA_MML1_BASE||addr+offset+4U>CA_MML1_BASE+ca_used)return -302;
 w32(ca_sh+addr-CA_MML1_BASE+offset,value);return 0;
}

static int read_profile(const char *path){
 unsigned char b[32+MAX_TX*12];U n;TRY(load(path,b,sizeof(b),&n));
 if(n<32||r32(b)!=0x3142344eU||r32(b+4)!=1||r32(b+8)>1)return -203;
 pr.magic=r32(b);pr.version=r32(b+4);pr.flags=r32(b+8);pr.minarfcn=r32(b+12);pr.maxarfcn=r32(b+16);pr.minkhz=r32(b+20);pr.maxkhz=r32(b+24);pr.ntx=r32(b+28);
 if(!pr.ntx||pr.ntx>MAX_TX||n!=32+12*pr.ntx||pr.minarfcn>=pr.maxarfcn||pr.minkhz>=pr.maxkhz)return -204;
 for(U i=0;i<pr.ntx;i++){pr.tx[i].bw=r32(b+32+i*12);pr.tx[i].rec=r32(b+36+i*12);pr.tx[i].column=r32(b+40+i*12);
  if(!pr.tx[i].bw||!pr.tx[i].rec||pr.tx[i].column>=20)return -205;
  for(U j=0;j<i;j++)if(pr.tx[i].column==pr.tx[j].column||pr.tx[i].bw==pr.tx[j].bw)return -206;
 }return 0;
}

static long long floor_div(long long a,long long b){long long q=a/b,r=a%b;return q-(r<0);}
static int derive_rx(const unsigned char source[1364],const unsigned char axis[68],unsigned char out[1364]){
 U sx[15],dx[15];if(memcmp(source,axis,4)||r32(source+64)||r32(axis+64))return -260;
 for(U i=0;i<15;i++){sx[i]=r32(source+4+4*i);dx[i]=r32(axis+4+4*i);if(!sx[i]||!dx[i]||(i&&(sx[i]<=sx[i-1]||dx[i]<=dx[i-1])))return -261;}
 memcpy(out,source,1364);memcpy(out+4,axis+4,64);memset(out+68,0,1280);
 for(U j=0;j<15;j++){
  U lo=0,hi=0,f=dx[j];
  if(f<sx[0])lo=hi=0;else if(f>sx[14])lo=hi=14;
  else {while(lo<14&&sx[lo+1]<=f)lo++;if(lo==14)lo=13;hi=lo+1;}
  for(U k=0;k<40;k++){
   long long v=(short)r16(source+68+lo*80+2*k),den=1,num=v;
   if(lo!=hi){den=(long long)sx[hi]-sx[lo];num=v*den+((long long)(short)r16(source+68+hi*80+2*k)-v)*((long long)f-sx[lo]);}
   long long q=2*floor_div(num+den,2*den);if(q < -32768 || q > 32767)return -262;w16(out+68+j*80+2*k,(U)q);
  }
 }
 for(U k=0;k<40;k++){int low=32767,high=-32768;for(U j=0;j<15;j++){int v=(short)r16(out+68+j*80+2*k);if(v<low)low=v;if(v>high)high=v;if(v%2)return -263;}if(high-low>510)return -263;}
 return 0;
}
static int derive_live_rx(void){
 U root,pool;TRY(readword(ADDR_FR1_PTR,&root));if(!heap(root))return -264;TRY(readword(root,&pool));if(!heap(pool))return -264;
 for(U i=0;i<2;i++){
  unsigned char map[10];TRY(readmem(ADDR_RX_MAP+(7+i)*10,map,10));U rec=r16(map+2);
  if(r16(map)!=41||!rec||rec>=228||!zero(map+4,6))return -265;
  TRY(readmem(pool+rec*832,axis_rx[i],68));TRY(derive_rx(factory_rx[i],axis_rx[i],src_rx[i]));
 }return 0;
}

static int nv_ensure_slot(U lid,U rec,const unsigned char *want,U sz){
 static unsigned char cur[1500];
 U n=0;
 if(sz>sizeof(cur))return -330;
 TRY(nv_read(lid,rec,cur,&n));
 if(n!=sz)return -331;
 if(!memcmp(cur,want,sz))return 0;
 if(!zero(cur,sz)&&r16(cur)!=r16(want))return -332; /* Never overwrite another band's record! */
 TRY(nv_write(lid,rec,want,sz));
 TRY(nv_read(lid,rec,cur,&n));
 return (n==sz&&!memcmp(cur,want,sz))?0:-333;
}

static int capture_sources_and_lte_nv(void){
 U n=0;
 /* 0. Backup POC OTA NV 56832/1 (32744B) & 56839/1 (61004B) before any POC run */
 TRY(nv_read(56832U,1U,poc_nv_56832,&n));if(n!=32744U)return -334;
 TRY(nv_read(56839U,1U,poc_nv_56839,&n));if(n!=61004U)return -335;

 /* 1. Same-unit n41 sources (from factory LTE B41 NV) */
 for(U i=0;i<pr.ntx;i++){TRY(nv_read(60548U,pr.tx[i].rec,nvbuf,&n));if(n!=452U||r16(nvbuf)!=41U)return -207;memcpy(pr.tx[i].data,nvbuf,452U);}
 for(U i=0;i<2U;i++){TRY(nv_read(60550U,5U+i,nvbuf,&n));if(n!=1364U||r16(nvbuf)!=41U)return -208;memcpy(src_rx[i],nvbuf,1364U);memcpy(factory_rx[i],nvbuf,1364U);}
 if(pr.flags&1U){TRY(derive_live_rx());}

 /* 2. Same-unit NR n1 & n8 sources (from factory LTE B1 & B8 NV; RAM-only for NR) */
 TRY(nv_read(60548U,2U,nvbuf,&n));if(n!=452U||r16(nvbuf)!=1U)return -336;memcpy(src_tx_n1,nvbuf,452U);
 TRY(nv_read(60548U,3U,nvbuf,&n));if(n!=452U||r16(nvbuf)!=8U)return -337;memcpy(src_tx_n8,nvbuf,452U);
 TRY(nv_read(60550U,2U,nvbuf,&n));if(n!=1364U||r16(nvbuf)!=1U)return -338;memcpy(src_rx_n18[0],nvbuf,1364U);
 TRY(nv_read(60550U,3U,nvbuf,&n));if(n!=1364U||r16(nvbuf)!=1U)return -338;memcpy(src_rx_n18[1],nvbuf,1364U);
 TRY(nv_read(60550U,4U,nvbuf,&n));if(n!=1364U||r16(nvbuf)!=8U)return -339;memcpy(src_rx_n18[2],nvbuf,1364U);

 /* 3. Same-unit LTE B3 & B28 calibration inheritance (from factory NR n3 & n28 NV -> unused LTE NV slots) */
 unsigned char b3_tx[2][452],b3_rx[2][1364],b28_tx[2][452],b28_rx[1364],txm[42],rxm[10];
 U b3_src_rec0=33U;
 TRY(nv_read(57346U,33U,b3_tx[0],&n));
 if(n!=452U||r16(b3_tx[0])!=3U){b3_src_rec0=2U;TRY(nv_read(57346U,2U,b3_tx[0],&n));}
 if(n!=452U||r16(b3_tx[0])!=3U)return -340;
 TRY(nv_read(57346U,b3_src_rec0+1U,b3_tx[1],&n));if(n!=452U||r16(b3_tx[1])!=3U)return -340;
 for(U i=0;i<2U;i++){TRY(nv_read(57348U,2U+i,b3_rx[i],&n));if(n!=1364U||r16(b3_rx[i])!=3U)return -341;}

 for(U i=0;i<2U;i++){TRY(nv_read(57346U,6U+i,b28_tx[i],&n));if(n!=452U||r16(b28_tx[i])!=28U)return -342;}
 TRY(nv_read(57348U,4U,b28_rx,&n));if(n!=1364U||r16(b28_rx)!=28U)return -343;

 /* Ensure B3 LTE NV (60548 recs 8,9; 60549 rec 5; 60550 recs 9,10; 60551 recs 8,9) */
 TRY(nv_ensure_slot(60548U,8U,b3_tx[0],452U));
 TRY(nv_ensure_slot(60548U,9U,b3_tx[1],452U));
 memset(txm,0,sizeof(txm));w16(txm+0U,3U);w16(txm+2U,7U);w16(txm+4U,8U);
 TRY(nv_ensure_slot(60549U,5U,txm,42U));
 TRY(nv_ensure_slot(60550U,9U,b3_rx[0],1364U));
 TRY(nv_ensure_slot(60550U,10U,b3_rx[1],1364U));
 memset(rxm,0,sizeof(rxm));w16(rxm+0U,3U);w16(rxm+2U,8U);TRY(nv_ensure_slot(60551U,8U,rxm,10U));
 w16(rxm+2U,9U);TRY(nv_ensure_slot(60551U,9U,rxm,10U));

 /* Ensure B28 LTE NV (60548 recs 10,11; 60549 rec 6; 60550 rec 11; 60551 rec 10) */
 TRY(nv_ensure_slot(60548U,10U,b28_tx[0],452U));
 TRY(nv_ensure_slot(60548U,11U,b28_tx[1],452U));
 memset(txm,0,sizeof(txm));w16(txm+0U,28U);w16(txm+2U,9U);w16(txm+4U,10U);
 TRY(nv_ensure_slot(60549U,6U,txm,42U));
 TRY(nv_ensure_slot(60550U,11U,b28_rx,1364U));
 memset(rxm,0,sizeof(rxm));w16(rxm+0U,28U);w16(rxm+2U,10U);TRY(nv_ensure_slot(60551U,10U,rxm,10U));
 return 0;
}

static int restore_poc_nv(void){
 U n=0;
 TRY(nv_read(56832U,1U,nvbuf,&n));if(n!=32744U)return -344;
 if(memcmp(nvbuf,poc_nv_56832,32744U)){
  TRY(nv_write(56832U,1U,poc_nv_56832,32744U));
  TRY(nv_read(56832U,1U,nvbuf,&n));if(n!=32744U||memcmp(nvbuf,poc_nv_56832,32744U))return -345;
 }
 TRY(nv_read(56839U,1U,nvbuf,&n));if(n!=61004U)return -344;
 if(memcmp(nvbuf,poc_nv_56839,61004U)){
  TRY(nv_write(56839U,1U,poc_nv_56839,61004U));
  TRY(nv_read(56839U,1U,nvbuf,&n));if(n!=61004U||memcmp(nvbuf,poc_nv_56839,61004U))return -345;
 }
 return 0;
}

static void build_fe_hash(const unsigned char rows[][12],U n,unsigned char out_hash[116]){
 for(U b=0;b<29U;b++){
  U idx=n-1U;
  for(U i=0;i<n;i++){if((r16(rows[i])%29U)>=b){idx=i;break;}}
  w32(out_hash+b*4U,idx);
 }
}
static void sort_fe_ant(unsigned char fe[][12],unsigned char ant[][2],unsigned char rt20[][4],unsigned char rt24[][4],U n){
 unsigned char sfe[24][12],sant[24][2],srt20[24][4],srt24[24][4];
 U oi=0;
 for(U b=0;b<29U;b++){
  for(U i=0;i<n;i++){
   if((r16(fe[i])%29U)==b){
    memcpy(sfe[oi],fe[i],12U);memcpy(sant[oi],ant[i],2U);
    memcpy(srt20[oi],rt20[i],4U);memcpy(srt24[oi],rt24[i],4U);
    oi++;
   }
  }
 }
 memcpy(fe,sfe,n*12U);memcpy(ant,sant,n*2U);
 memcpy(rt20,srt20,n*4U);memcpy(rt24,srt24,n*4U);
}

static int prepare_shadow(void){
 unsigned char desc[24],ptrs[12],row[20],root[16],db[32],counts_b[16],headers[512],units[256],txunits[256];U descptr,counts[8];
 used=0;memset(shadow,0,sizeof(shadow));TRY(readword(ADDR_PART_BAND,&oldpart));TRY(readword(ADDR_CDF_COMMON,&oldroute));TRY(readword(ADDR_CDF_PA,&oldpa));
 TRY(readword(oldpart,&descptr));TRY(readmem(descptr,desc,24));if(r32(desc)!=2){FAIL_DETAIL("rc=-209 oldpart=0x%08x desc=0x%08x w0=%u",oldpart,descptr,r32(desc));return -209;}
 TRY(readmem(r32(desc+12),ptrs,12));unsigned char nil[4]={0};newpart=add(nil,4);U nd=add(desc,24),np=add(ptrs,12);
 if(!newpart||!nd||!np)return -217;
 TRY(fix(newpart,0,nd));TRY(fix(nd,12,np));
 for(U i=0;i<2;i++){TRY(readmem(r32(ptrs+4*i),row,20));if(r16(row)!=41){FAIL_DETAIL("rc=-210 i=%u band=%u",i,r16(row));return -210;}
  w32(row+4,pr.minarfcn);w32(row+8,pr.maxarfcn);w32(row+12,pr.minkhz);w32(row+16,pr.maxkhz);U ra=add(row,20);if(!ra)return -217;TRY(fix(np,4*i,ra));}
 TRY(readmem(oldroute,root,16));TRY(readmem(r32(root+8),db,32));TRY(readmem(r32(root+12),counts_b,16));for(U i=0;i<8;i++)counts[i]=r16(counts_b+2*i);
 if(counts[3]<17||counts[3]>=64||counts[1]<16||counts[1]>=64||counts[4]<18||counts[4]>64||counts[0]<16||counts[0]>64){FAIL_DETAIL("rc=-211 c0=%u c1=%u c3=%u c4=%u",counts[0],counts[1],counts[3],counts[4]);return -211;}
 newroute=add(root,16);U ndb=add(db,32);if(!newroute||!ndb)return -217;TRY(fix(newroute,8,ndb));
 TRY(readmem(r32(db+12),headers,counts[3]*8));U nh=add(headers,counts[3]*8);if(!nh)return -217;TRY(fix(ndb,12,nh));
 TRY(readmem(r32(db+16),units,counts[4]*4));
 for(U i=0;i<2;i++){U idx=15+i;unsigned char u[2];TRY(readmem(r32(units+(16+i)*4),u,2));if(r16(u)!=idx||r32(headers+idx*8)!=1)return -212;
  TRY(readmem(r32(headers+idx*8+4),row,20));
  if(!((r32(row)==2535000U&&r32(row+4)==2655000U)||(r32(row)==pr.minkhz&&r32(row+4)==pr.maxkhz)||(r32(row)>=2490000U&&r32(row+4)<=2700000U&&r32(row)<r32(row+4)))){
   FAIL_DETAIL("rc=-213 i=%u r0=%u r1=%u",i,r32(row),r32(row+4));
   return -213;
  }
  w32(row,pr.minkhz);w32(row+4,pr.maxkhz);U ra=add(row,20);if(!ra)return -217;TRY(fix(nh,idx*8+4,ra));}
 TRY(readmem(r32(db+4),txunits,counts[1]*4));unsigned char target[8],donor[8],tb[20],donorbase[20];
 TRY(readmem(r32(txunits+60),target,8));TRY(readmem(r32(txunits+24),donor,8));
 if(r16(donor)!=6||r16(donor+2)!=6||r16(donor+4)!=3||r16(donor+6)||r16(target)!=15||r16(target+6))return -214;
 if(!((r16(target+2)==15&&r16(target+4)==9)||(r16(target+2)==6&&r16(target+4)==3)))return -214;
 TRY(readmem(r32(db),headers,counts[0]*8));if(r32(headers+120)!=1||r32(headers+48)!=1)return -215;
 TRY(readmem(r32(headers+124),tb,20));TRY(readmem(r32(headers+52),donorbase,20));
 if(memcmp(tb+8,donorbase+8,8)
    ||!(r32(tb)>=2490000U&&r32(tb+4)<=2700000U&&r32(tb)<r32(tb+4))
    ||!(r32(donorbase)>=2490000U&&r32(donorbase+4)<=2700000U&&r32(donorbase)<r32(donorbase+4))){
  FAIL_DETAIL("rc=-216 tb=%u..%u db6=%u..%u",r32(tb),r32(tb+4),r32(donorbase),r32(donorbase+4));
  return -216;
 }
 U nth=add(headers,counts[0]*8);if(!nth)return -217;TRY(fix(ndb,0,nth));
 w32(tb,pr.minkhz);w32(tb+4,pr.maxkhz);U ntb=add(tb,20);if(!ntb)return -217;TRY(fix(nth,124,ntb));
 w32(donorbase,pr.minkhz);w32(donorbase+4,pr.maxkhz);U ndb6=add(donorbase,20);if(!ndb6)return -217;TRY(fix(nth,52,ndb6));
 U nt=add(txunits,counts[1]*4);if(!nt)return -217;TRY(fix(ndb,4,nt));w16(target,15);w16(target+2,6);w16(target+4,3);w16(target+6,0);
 U ntgt=add(target,8);if(!ntgt)return -217;TRY(fix(nt,60,ntgt));
 unsigned char captrs[36],ca[12],bands[48],cc[4];
 if(r32(desc+4)!=8||r32(desc+8)!=0){FAIL_DETAIL("rc=-270 w1=%u w2=%u",r32(desc+4),r32(desc+8));return -270;}
 TRY(readmem(r32(desc+16),captrs,sizeof(captrs)));if(r32(captrs+32))return -271;
 U ncap=add(captrs,sizeof(captrs));if(!ncap)return -217;TRY(fix(nd,16,ncap));
 for(U i=0;i<8;i++){
  TRY(readmem(r32(captrs+4*i),ca,sizeof(ca)));if(r32(ca)!=2){FAIL_DETAIL("rc=-272 i=%u ca_n=%u",i,r32(ca));return -272;}
  TRY(readmem(r32(ca+4),bands,sizeof(bands)));TRY(readmem(r32(ca+8),cc,sizeof(cc)));
  for(U j=0;j<2;j++){
   unsigned char *b=bands+24*j;U band=r16(b+2);
   if(band==41){
    U h0=r16(b),a1=r32(b+4),a2=r32(b+8),k1=r32(b+12),k2=r32(b+16),tl=r32(b+20);
    int ok_range=((a1==507000U&&a2==531000U&&k1==2535000U&&k2==2655000U)||
                  (a1==pr.minarfcn&&a2==pr.maxarfcn&&k1==pr.minkhz&&k2==pr.maxkhz)||
                  (h0==32U&&a1>=499000U&&a2<=540000U&&a1<a2&&k1>=2490000U&&k2<=2700000U&&k1<k2)||
                  (h0==32U&&a1==0U&&a2==0U&&k1==0U&&k2==0U&&tl<=1U));
    if(!ok_range){
     FAIL_DETAIL("rc=-273 i=%u j=%u oldpart=0x%08x desc=0x%08x ca=0x%08x bands=0x%08x h0=0x%x band=%u a1=%u a2=%u k1=%u k2=%u tl=0x%x",
                 i,j,oldpart,descptr,r32(captrs+4*i),r32(ca+4),h0,band,a1,a2,k1,k2,tl);
     return -273;
    }
    w32(b+4,pr.minarfcn);w32(b+8,pr.maxarfcn);w32(b+12,pr.minkhz);w32(b+16,pr.maxkhz);
   }else if(band!=79){
    FAIL_DETAIL("rc=-274 i=%u j=%u h0=0x%x band=%u",i,j,r16(b),band);
    return -274;
   }
  }
  U nb=add(bands,sizeof(bands)),nc=add(cc,sizeof(cc));if(!nb||!nc)return -217;
  w32(ca+4,nb);w32(ca+8,nc);
  U nca_i=add(ca,sizeof(ca));if(!nca_i)return -217;
  TRY(fix(ncap,4*i,nca_i));
 }
 unsigned char paroot[12],paptrs[72],pa6[48],padb[16];
 TRY(readmem(oldpa,paroot,12));if(r32(paroot+4)!=18){FAIL_DETAIL("rc=-275 cnt=%u",r32(paroot+4));return -275;}
 TRY(readmem(r32(paroot),paptrs,72));TRY(readmem(r32(paptrs+24),pa6,48));
 if(r32(pa6)!=0||(r32(pa6+4)!=0x202&&r32(pa6+4)!=0x203)||r32(pa6+8)!=20000||r32(pa6+16)!=60000||r32(pa6+12)!=r32(pa6+20)){
  FAIL_DETAIL("rc=-276 w0=%u w1=0x%x w2=%u w4=%u p12=0x%08x p20=0x%08x",r32(pa6),r32(pa6+4),r32(pa6+8),r32(pa6+16),r32(pa6+12),r32(pa6+20));
  return -276;
 }
 TRY(readmem(r32(pa6+12),padb,16));
 if(((r32(padb)==2535000U&&r32(padb+8)==2655000U)||(r32(padb)==pr.minkhz&&r32(padb+8)==pr.maxkhz))&&r32(padb+4)==5U&&r32(padb+12)==5U){
  w32(padb,pr.minkhz);w32(padb+8,pr.maxkhz);
  U npadb=add(padb,16);if(!npadb)return -217;
  w32(pa6+4,0x203);w32(pa6+12,npadb);w32(pa6+20,npadb);w32(pa6+24,100000);w32(pa6+28,npadb);
 }else{
  w32(pa6+4,0x203);w32(pa6+24,100000);w32(pa6+28,r32(pa6+12));
 }
 newpa=add(paroot,12);U npap=add(paptrs,72),npa6=add(pa6,48);
 if(!newpa||!npap||!npa6)return -217;
 TRY(fix(newpa,0,npap));TRY(fix(npap,24,npa6));
 return 0;
}

static int map_n77_rx_tag(U tag,U *out){
 if(tag==0x0012U){*out=0x001aU;return 0;}
 if(tag==0x3013U){*out=0x301bU;return 0;}
 if(tag==0x0032U){*out=0x004aU;return 0;}
 if(tag==0x302bU){*out=0x3043U;return 0;}
 if(tag==0x1002U){*out=0x102aU;return 0;}
 if(tag==0x101aU){*out=0x1032U;return 0;}
 if((tag>>12)==5U){
  U idx=(tag&0xfffU)>>3,low=tag&7U;
  if(idx<=4U&&(low==2U||low==3U)){*out=tag+(25U<<3);return 0;}
  if(idx>=15U&&idx<=19U&&(low==2U||low==3U)){*out=tag+(15U<<3);return 0;}
 }
 return -310;
}
static int map_n77_tx_tag(U tag,U *out){
 if(tag==0x0011U){*out=0x0019U;return 0;}
 if(tag==0x300aU){*out=0x3012U;return 0;}
 return -311;
}

struct sb_oa_info { U band,nrx,rx[2],ntx,tx[2],tx_2ul,comp,ant; };
static const struct sb_oa_info sb_oa_tbl[7] = {
 {  1U, 2U, {0x0052U,0x304bU}, 1U, {0x0051U,0x0000U}, 0x0051U, 20U, 0U },
 {  3U, 2U, {0x0002U,0x3003U}, 2U, {0x0001U,0x3002U}, 0x0049U,  6U, 1U },
 {  8U, 1U, {0x005aU,0x0000U}, 1U, {0x0059U,0x0000U}, 0x0059U, 21U, 2U },
 { 28U, 1U, {0x002aU,0x0000U}, 1U, {0x0029U,0x0000U}, 0x0029U, 11U, 3U },
 { 41U, 2U, {0x000aU,0x300bU}, 1U, {0x0009U,0x0000U}, 0x0009U,  7U, 4U },
 { 78U, 2U, {0x001aU,0x301bU}, 2U, {0x0019U,0x3012U}, 0x0019U,  9U, 8U },
 { 79U, 2U, {0x0022U,0x3023U}, 2U, {0x0021U,0x301aU}, 0x0021U, 10U, 7U }
};
static const struct sb_oa_info *find_sb_oa(U band){
 for(U i=0;i<7U;i++)if(sb_oa_tbl[i].band==band)return &sb_oa_tbl[i];
 return 0;
}

static int synth_non_ncca_group(U rgns,const U *dl_b,const U *ul_b,U ul_cnt,unsigned char out_ur[20]){
 U ul_slots=(rgns==2U)?2U:3U,psz=(rgns==2U)?22U:38U;
 const struct sb_oa_info *di[3]={0},*ui[2]={0};
 for(U k=0;k<rgns;k++){di[k]=find_sb_oa(dl_b[k]);if(!di[k])return -312;}
 for(U k=0;k<ul_cnt;k++){ui[k]=find_sb_oa(ul_b[k]);if(!ui[k])return -312;}
 unsigned char dlb_raw[12]={0},ulb_raw[12]={0};
 for(U k=0;k<rgns;k++){w16(dlb_raw+k*4U,0x0020U);w16(dlb_raw+k*4U+2U,dl_b[k]);}
 for(U k=0;k<ul_slots;k++){
  if(k<ul_cnt){w16(ulb_raw+k*4U,0x0020U);w16(ulb_raw+k*4U+2U,ul_b[k]);}
  else{w16(ulb_raw+k*4U,0x0000U);w16(ulb_raw+k*4U+2U,0xfffdU);}
 }
 U dlb_addr=ca_add_ro(dlb_raw,rgns*4U),ulb_addr=ca_add_ro(ulb_raw,ul_slots*4U);
 if(!dlb_addr||!ulb_addr)return -313;
 U n_r2=(rgns==3U)?di[2]->nrx:1U,n_t=(ul_cnt==1U)?ui[0]->ntx:1U;
 U first_sn=0,prev_sn=0;
 for(U r0=0;r0<di[0]->nrx;r0++){
  for(U r1=0;r1<di[1]->nrx;r1++){
   for(U r2=0;r2<n_r2;r2++){
    for(U tm=0;tm<n_t;tm++){
     unsigned char pl[40]={0},sn[12]={0};
     w16(pl+0U,di[0]->rx[r0]);w16(pl+2U,di[1]->rx[r1]);
     if(rgns==3U)w16(pl+4U,di[2]->rx[r2]);
     for(U u=0;u<ul_slots;u++){
      U tx_tag=0xffe8U;
      if(ul_cnt==1U&&u==0U)tx_tag=ui[0]->tx[tm];
      else if(ul_cnt==2U&&u<2U)tx_tag=ui[u]->tx_2ul;
      w16(pl+rgns*2U+u*2U,tx_tag);
     }
     U sc_off=(rgns+ul_slots)*2U;
     for(U k=0;k<rgns;k++)for(U u=0;u<ul_slots;u++)w16(pl+sc_off+(k*ul_slots+u)*2U,di[k]->comp);
     U fc_off=sc_off+rgns*ul_slots*2U;
     for(U k=0;k<rgns;k++)w16(pl+fc_off+k*2U,di[k]->comp);
     pl[psz-2U]=(unsigned char)ui[0]->ant;pl[psz-1U]=0U;
     U pl_addr=ca_add_ro(pl,psz);if(!pl_addr)return -313;
     w32(sn+0U,0U);w32(sn+4U,rgns<<16);w32(sn+8U,pl_addr);
     U sn_addr=ca_add(sn,12U);if(!sn_addr)return -313;
     if(!first_sn)first_sn=sn_addr;
     if(prev_sn)TRY(ca_fix(prev_sn,0U,sn_addr));
     prev_sn=sn_addr;
    }
   }
  }
 }
 memset(out_ur,0,20U);
 w32(out_ur+0U,first_sn);w32(out_ur+4U,dlb_addr);w32(out_ur+8U,ulb_addr);
 return 0;
}

/* remap_mode: 0 = n77->n78 only; 1 = n3->n41 + n77->n78; 2 = n3->n1 + n77->n78; 3 = n28->n8 + n77->n78 */
static int clone_live_usage_entry(U rgns,const unsigned char src_ur[20],int remap_mode,unsigned char out_ur[20],int *created){
 *created=0;
 U ul_slots=(rgns==2U)?2U:3U,psz=(rgns==2U)?22U:((rgns==3U)?38U:48U);
 U donor_b=(remap_mode==1||remap_mode==2)?3U:((remap_mode==3)?28U:0U);
 U dst_b=(remap_mode==1)?41U:((remap_mode==2)?1U:((remap_mode==3)?8U:0U));
 const struct sb_oa_info *dst_oa=dst_b?find_sb_oa(dst_b):0;
 unsigned char dlb[16]={0},ulb[12]={0},ndlb[16]={0},nulb[12]={0};
 TRY(readmem(r32(src_ur+4U),dlb,rgns*4U));
 TRY(readmem(r32(src_ur+8U),ulb,ul_slots*4U));
 int has77=0,has_donor=0;
 for(U k=0;k<rgns;k++){
  U rat=r16(dlb+k*4U),b=r16(dlb+k*4U+2U);
  if(rat==0x0020U&&b==77U)has77=1;
  if(donor_b&&rat==0x0020U&&b==donor_b)has_donor=1;
  if(donor_b&&rat==0x0020U&&b!=77U&&b!=donor_b)return 0; /* Only pure (donor, 77[, 77]) NCCA entries! */
 }
 if(!has77)return 0;
 if(donor_b&&!has_donor)return 0;
 int has_ul77=0,has_ul79=0;
 for(U u=0;u<ul_slots;u++){if(r16(ulb+u*4U+2U)==77U)has_ul77=1;if(r16(ulb+u*4U+2U)==79U)has_ul79=1;}
 if(has_ul77&&has_ul79)return 0;

 memcpy(ndlb,dlb,rgns*4U);memcpy(nulb,ulb,ul_slots*4U);
 for(U k=0;k<rgns;k++){
  U b=r16(ndlb+k*4U+2U);
  if(b==77U)w16(ndlb+k*4U+2U,78U);
  else if(donor_b&&b==donor_b)w16(ndlb+k*4U+2U,dst_b);
 }
 for(U u=0;u<ul_slots;u++){
  U b=r16(nulb+u*4U+2U);
  if(b==77U)w16(nulb+u*4U+2U,78U);
  else if(donor_b&&b==donor_b)w16(nulb+u*4U+2U,dst_b);
 }
 U dlb_addr=ca_add_ro(ndlb,rgns*4U),ulb_addr=ca_add_ro(nulb,ul_slots*4U);
 if(!dlb_addr||!ulb_addr)return -314;

 U snp=r32(src_ur),first_sn=0,prev_sn=0,guard=0;
 while(snp){
  if(!heap(snp)||++guard>64U)return -315;
  unsigned char sn[12],pl[48];
  TRY(readmem(snp,sn,12U));
  U plp=r32(sn+8U);if(!heap_u16(plp))return -315;
  TRY(readmem(plp,pl,psz));
  snp=r32(sn);

  if((remap_mode==1||remap_mode==2)&&r16(ulb+2U)==3U&&r16(pl+rgns*2U)==0x3002U)continue;

  for(U k=0;k<rgns;k++){
   U b=r16(dlb+k*4U+2U),tag=r16(pl+k*2U),ntag=tag;
   if(b==77U){TRY(map_n77_rx_tag(tag,&ntag));w16(pl+k*2U,ntag);}
   else if(donor_b&&b==donor_b){
    if(donor_b==3U&&tag==0x0002U)w16(pl+k*2U,dst_oa->rx[0]);
    else if(donor_b==3U&&tag==0x3003U)w16(pl+k*2U,dst_oa->rx[1]);
    else if(donor_b==28U&&tag==0x002aU)w16(pl+k*2U,dst_oa->rx[0]);
    else return -316;
   }
  }
  for(U u=0;u<ul_slots;u++){
   U b=r16(ulb+u*4U+2U),tag=r16(pl+rgns*2U+u*2U),ntag=tag;
   if(b==77U){TRY(map_n77_tx_tag(tag,&ntag));w16(pl+rgns*2U+u*2U,ntag);}
   else if(donor_b&&b==donor_b){
    if(donor_b==3U&&(tag==0x0001U||tag==0x0049U))w16(pl+rgns*2U+u*2U,dst_oa->tx[0]);
    else if(donor_b==28U&&tag==0x0029U)w16(pl+rgns*2U+u*2U,dst_oa->tx[0]);
    else return -317;
   }
  }
  U sc_off=(rgns+ul_slots)*2U,fc_off=sc_off+rgns*ul_slots*2U;
  for(U k=0;k<rgns;k++){
   U b=r16(dlb+k*4U+2U);
   if(b==77U){
    for(U u=0;u<ul_slots;u++)w16(pl+sc_off+(k*ul_slots+u)*2U,9U);
    w16(pl+fc_off+k*2U,9U);
   }else if(donor_b&&b==donor_b){
    for(U u=0;u<ul_slots;u++)w16(pl+sc_off+(k*ul_slots+u)*2U,dst_oa->comp);
    w16(pl+fc_off+k*2U,dst_oa->comp);
   }
  }
  if(r16(ulb+2U)==77U)pl[psz-2U]=8U;
  else if(donor_b&&r16(ulb+2U)==donor_b)pl[psz-2U]=(unsigned char)dst_oa->ant;

  U new_pl=ca_add_ro(pl,psz);if(!new_pl)return -314;
  unsigned char nsn[12]={0};
  w32(nsn+0U,0U);w32(nsn+4U,r32(sn+4U));w32(nsn+8U,new_pl);
  U new_sn=ca_add(nsn,12U);if(!new_sn)return -314;
  if(!first_sn)first_sn=new_sn;
  if(prev_sn)TRY(ca_fix(prev_sn,0U,new_sn));
  prev_sn=new_sn;
 }
 if(!first_sn)return -318;
 memset(out_ur,0,20U);
 w32(out_ur+0U,first_sn);w32(out_ur+4U,dlb_addr);w32(out_ur+8U,ulb_addr);
 *created=1;
 return 0;
}

static int calc_ur_bucket(U rgns,const unsigned char ur[20],U *bkt){
 unsigned char dlb[16];
 U dp=r32(ur+4U);
 if(dp>=CA_MML1_BASE&&dp+rgns*4U<=CA_MML1_BASE+ca_used)memcpy(dlb,ca_sh+(dp-CA_MML1_BASE),rgns*4U);
 else TRY(readmem(dp,dlb,rgns*4U));
 U sum=0;
 for(U k=0;k<rgns;k++)sum+=r16(dlb+k*4U+2U);
 *bkt=sum%29U;
 return 0;
}

static int build_sorted_usage_slice(U slice_idx,U rgns,unsigned char entries[][20],U total_n){
 unsigned char sorted[160][20];
 U bkts[160],first_idx[29],cnt_bkt[29];
 if(total_n>160U)return -319;
 for(U i=0;i<total_n;i++)TRY(calc_ur_bucket(rgns,entries[i],&bkts[i]));
 U out_i=0;
 for(U b=0;b<29U;b++){
  first_idx[b]=out_i;cnt_bkt[b]=0U;
  for(U i=0;i<total_n;i++){
   if(bkts[i]==b){memcpy(sorted[out_i++],entries[i],20U);cnt_bkt[b]++;}
  }
 }
 if(out_i!=total_n)return -319;
 U arr_addr=ca_add(sorted,total_n*20U);if(!arr_addr)return -320;
 newuh_ptr[slice_idx]=arr_addr;newuh_cnt[slice_idx]=total_n;
 w32(uhead_patch+slice_idx*8U,arr_addr);
 w16(uhead_patch+slice_idx*8U+4U,total_n);
 w16(uhead_patch+slice_idx*8U+6U,0U);
 for(U b=0;b<29U;b++){
  U off=(slice_idx*29U+b)*8U;
  if(cnt_bkt[b]){
   w32(uhash_patch+off,arr_addr+first_idx[b]*20U);
   w32(uhash_patch+off+4U,cnt_bkt[b]);
  }else{
   w32(uhash_patch+off,0U);
   w32(uhash_patch+off+4U,0U);
  }
 }
 return 0;
}

static int prepare_fullband_cdf_shadow(void){
 /* 1. Read live Set 8 SKU / FE / RT20 / RT24 / ANT / CAL roots and expand LTE (B3+B28) + NR (n1+n8) together! */
 U old_sku,old_fe_root,old_rt20_s,old_rt24_s,old_ant_root,old_cal_root;
 unsigned char sku[8],fe_root[208],rt20_s[52],rt24_s[52],ant_root[96],cal_root[40];
 TRY(readword(ADDR_CDF_COMMON+0x20U,&old_rt20_ptr));
 TRY(readword(ADDR_CDF_COMMON+0x24U,&old_rt24_ptr));
 TRY(readword(ADDR_CDF_COMMON+0x28U,&old_sku));
 TRY(readword(ADDR_CDF_COMMON+0x2cU,&old_cal_root));
 TRY(readword(g_md->ant_db_root_ptr,&old_ant_root));
 if(!valid_ptr(old_rt20_ptr)||!valid_ptr(old_rt24_ptr)||!valid_ptr(old_sku))return -350;
 TRY(readword(old_rt20_ptr,&old_rt20_s));
 TRY(readword(old_rt24_ptr,&old_rt24_s));
 if(!valid_ptr(old_rt20_s)||!valid_ptr(old_rt24_s))return -350;
 TRY(readmem(old_rt20_s,rt20_s,52U));
 TRY(readmem(old_rt24_s,rt24_s,52U));
 if(!valid_ptr(r32(rt20_s+0x14U))||!valid_ptr(r32(rt20_s+0x18U))||!valid_ptr(r32(rt24_s+0x14U))||!valid_ptr(r32(rt24_s+0x18U)))return -350;
 TRY(readmem(old_sku,sku,8U));old_fe_root=r32(sku);
 TRY(readmem(old_fe_root,fe_root,208U));
 TRY(readmem(old_ant_root,ant_root,96U));
 TRY(readmem(old_cal_root,cal_root,40U));
 if(r32(fe_root+40U)!=7U||r32(fe_root+48U)!=19U||r32(ant_root+32U)!=7U||r32(ant_root+40U)!=19U)return -350;
 if(r16(cal_root+0U)!=7U||r16(cal_root+4U)!=4U||r16(cal_root+20U)!=11U||r16(cal_root+24U)!=12U)return -351;

 unsigned char lte_fe[24][12],lte_ant[24][2],lte_rt20[24][4],lte_rt24[24][4];
 unsigned char nr_fe[24][12],nr_ant[24][2],nr_rt20[24][4],nr_rt24[24][4];
 unsigned char orig_lte_fe[7][12],orig_lte_ant[7][2],orig_lte_rt20[7][4],orig_lte_rt24[7][4];
 TRY(readmem(r32(fe_root+44U),lte_fe[0],7U*12U));
 TRY(readmem(r32(ant_root+36U),lte_ant[0],7U*2U));
 TRY(readmem(r32(rt20_s+0x14U),lte_rt20[0],7U*4U));
 TRY(readmem(r32(rt24_s+0x14U),lte_rt24[0],7U*4U));
 TRY(readmem(r32(fe_root+52U),nr_fe[0],19U*12U));
 TRY(readmem(r32(ant_root+44U),nr_ant[0],19U*2U));
 TRY(readmem(r32(rt20_s+0x18U),nr_rt20[0],19U*4U));
 TRY(readmem(r32(rt24_s+0x18U),nr_rt24[0],19U*4U));
 for(U i=0;i<7U;i++)if(!valid_ptr(r32(lte_rt20[i]))||!valid_ptr(r32(lte_rt24[i])))return -350;
 for(U i=0;i<19U;i++)if(!valid_ptr(r32(nr_rt20[i]))||!valid_ptr(r32(nr_rt24[i])))return -350;
 memcpy(orig_lte_fe,lte_fe,sizeof(orig_lte_fe));
 memcpy(orig_lte_ant,lte_ant,sizeof(orig_lte_ant));
 memcpy(orig_lte_rt20,lte_rt20,sizeof(orig_lte_rt20));
 memcpy(orig_lte_rt24,lte_rt24,sizeof(orig_lte_rt24));

 /* Expand LTE FE + ANT + RT20/24: 7 -> 10 (+2 B3 from NR n3 tx_fe==5 -> tx_fe=3, +1 B28 from NR n28) */
 U nlte=7U,b3_added=0U,b28_added=0U;
 for(U i=0;i<19U;i++){
  U b=r16(nr_fe[i]),tx_fe=r16(nr_fe[i]+4U);
  if(b==3U&&tx_fe==5U){
   memcpy(lte_fe[nlte],nr_fe[i],12U);w16(lte_fe[nlte]+4U,3U);
   memcpy(lte_ant[nlte],nr_ant[i],2U);
   memcpy(lte_rt20[nlte],nr_rt20[i],4U);memcpy(lte_rt24[nlte],nr_rt24[i],4U);
   nlte++;b3_added++;
  }else if(b==28U){
   memcpy(lte_fe[nlte],nr_fe[i],12U);
   memcpy(lte_ant[nlte],nr_ant[i],2U);
   memcpy(lte_rt20[nlte],nr_rt20[i],4U);memcpy(lte_rt24[nlte],nr_rt24[i],4U);
   nlte++;b28_added++;
  }
 }
 if(b3_added!=2U||b28_added!=1U||nlte!=10U)return -352;
 sort_fe_ant(lte_fe,lte_ant,lte_rt20,lte_rt24,10U);

 /* Expand NR FE + ANT + RT20/24: 19 -> 22 (+2 n1 from LTE B1, +1 n8 from LTE B8) */
 U nnr=19U,n1_added=0U,n8_added=0U;
 unsigned char n1_ant0[2]={0},n1_ant1[2]={0},n8_ant0[2]={0};
 for(U i=0;i<7U;i++){
  U b=r16(orig_lte_fe[i]);
  if(b==1U){
   memcpy(nr_fe[nnr],orig_lte_fe[i],12U);memcpy(nr_ant[nnr],orig_lte_ant[i],2U);
   memcpy(nr_rt20[nnr],orig_lte_rt20[i],4U);memcpy(nr_rt24[nnr],orig_lte_rt24[i],4U);
   if(!n1_added)memcpy(n1_ant0,orig_lte_ant[i],2U);else memcpy(n1_ant1,orig_lte_ant[i],2U);
   nnr++;n1_added++;
  }else if(b==8U){
   memcpy(nr_fe[nnr],orig_lte_fe[i],12U);memcpy(nr_ant[nnr],orig_lte_ant[i],2U);
   memcpy(nr_rt20[nnr],orig_lte_rt20[i],4U);memcpy(nr_rt24[nnr],orig_lte_rt24[i],4U);
   memcpy(n8_ant0,orig_lte_ant[i],2U);
   nnr++;n8_added++;
  }
 }
 if(n1_added!=2U||n8_added!=1U||nnr!=22U)return -353;
 sort_fe_ant(nr_fe,nr_ant,nr_rt20,nr_rt24,22U);

 unsigned char lte_fe_hash[116],nr_fe_hash[116],rt20_w[4],rt24_w[4];
 build_fe_hash(lte_fe,10U,lte_fe_hash);
 build_fe_hash(nr_fe,22U,nr_fe_hash);
 U lte_fe_a=ca_add(lte_fe,10U*12U),lte_ant_a=ca_add(lte_ant,10U*2U),lte_hash_a=ca_add(lte_fe_hash,116U);
 U nr_fe_a=ca_add(nr_fe,22U*12U),nr_ant_a=ca_add(nr_ant,22U*2U),nr_hash_a=ca_add(nr_fe_hash,116U);
 U lte_rt20_a=ca_add(lte_rt20,10U*4U),lte_rt24_a=ca_add(lte_rt24,10U*4U);
 U nr_rt20_a=ca_add(nr_rt20,22U*4U),nr_rt24_a=ca_add(nr_rt24,22U*4U);
 if(!lte_fe_a||!lte_ant_a||!lte_hash_a||!nr_fe_a||!nr_ant_a||!nr_hash_a||!lte_rt20_a||!lte_rt24_a||!nr_rt20_a||!nr_rt24_a)return -354;
 w32(fe_root+40U,10U);w32(fe_root+44U,lte_fe_a);w32(fe_root+148U,lte_hash_a);
 w32(fe_root+48U,22U);w32(fe_root+52U,nr_fe_a);w32(fe_root+156U,nr_hash_a);
 w32(ant_root+32U,10U);w32(ant_root+36U,lte_ant_a);
 w32(ant_root+40U,22U);w32(ant_root+44U,nr_ant_a);
 w32(rt20_s+0x14U,lte_rt20_a);w32(rt20_s+0x18U,nr_rt20_a);
 w32(rt24_s+0x14U,lte_rt24_a);w32(rt24_s+0x18U,nr_rt24_a);
 U fe_root_a=ca_add(fe_root,208U),rt20_s_a=ca_add(rt20_s,52U),rt24_s_a=ca_add(rt24_s,52U);
 if(!fe_root_a||!rt20_s_a||!rt24_s_a)return -354;
 w32(sku,fe_root_a);
 w32(rt20_w,rt20_s_a);
 w32(rt24_w,rt24_s_a);
 new_sku_ptr=ca_add(sku,8U);
 new_rt20_ptr=ca_add(rt20_w,4U);
 new_rt24_ptr=ca_add(rt24_w,4U);
 new_ant_root_ptr=ca_add(ant_root,96U);
 if(!new_sku_ptr||!new_rt20_ptr||!new_rt24_ptr||!new_ant_root_ptr)return -354;

 /* 2. Unified cal_root (LTE rx 7->10, tx 4->6; NR rx 11->14, tx 12->14) */
 unsigned char lte_rx_p[40]={0},lte_tx_p[24]={0},nr_rx_p[56]={0},nr_tx_p[56]={0},cd[8];
 TRY(readmem(r32(cal_root+8U),lte_rx_p,7U*4U));
 TRY(readmem(r32(cal_root+16U),lte_tx_p,4U*4U));
 TRY(readmem(r32(cal_root+28U),nr_rx_p,11U*4U));
 TRY(readmem(r32(cal_root+36U),nr_tx_p,12U*4U));

 /* Read B1 & B8 FE keys directly from live LTE cal descriptors */
 unsigned char d_b1_rx0[8],d_b1_rx1[8],d_b8_rx0[8],d_b1_tx[8],d_b8_tx[8];
 TRY(readmem(r32(lte_rx_p+0U),d_b1_rx0,8U));
 TRY(readmem(r32(lte_rx_p+4U),d_b1_rx1,8U));
 TRY(readmem(r32(lte_rx_p+8U),d_b8_rx0,8U));
 TRY(readmem(r32(lte_tx_p+0U),d_b1_tx,8U));
 TRY(readmem(r32(lte_tx_p+4U),d_b8_tx,8U));
 if(r16(d_b1_rx0)!=1U||r16(d_b1_rx1)!=1U||r16(d_b8_rx0)!=8U||r16(d_b1_tx)!=1U||r16(d_b8_tx)!=8U)return -355;

 /* Append LTE RX cals 7,8 (B3) and 9 (B28); LTE TX cals 4 (B3) and 5 (B28) */
 w16(cd+0U,3U);w16(cd+2U,0U);w16(cd+4U,7U);w16(cd+6U,8U);w32(lte_rx_p+7U*4U,ca_add(cd,8U));
 w16(cd+4U,8U);w16(cd+6U,11U);w32(lte_rx_p+8U*4U,ca_add(cd,8U));
 w16(cd+0U,28U);w16(cd+4U,9U);w16(cd+6U,2U);w32(lte_rx_p+9U*4U,ca_add(cd,8U));

 w16(cd+0U,3U);w16(cd+2U,0U);w16(cd+4U,4U);w16(cd+6U,10U);w32(lte_tx_p+4U*4U,ca_add(cd,8U));
 w16(cd+0U,28U);w16(cd+4U,5U);w16(cd+6U,2U);w32(lte_tx_p+5U*4U,ca_add(cd,8U));

 /* Append NR RX cals 11,12 (n1) and 13 (n8); NR TX cals 12 (n1) and 13 (n8) */
 w16(cd+0U,1U);w16(cd+2U,0U);w16(cd+4U,11U);w16(cd+6U,r16(d_b1_rx0+6U));w32(nr_rx_p+11U*4U,ca_add(cd,8U));
 w16(cd+4U,12U);w16(cd+6U,r16(d_b1_rx1+6U));w32(nr_rx_p+12U*4U,ca_add(cd,8U));
 w16(cd+0U,8U);w16(cd+4U,13U);w16(cd+6U,r16(d_b8_rx0+6U));w32(nr_rx_p+13U*4U,ca_add(cd,8U));

 w16(cd+0U,1U);w16(cd+2U,0U);w16(cd+4U,12U);w16(cd+6U,r16(d_b1_tx+6U));w32(nr_tx_p+12U*4U,ca_add(cd,8U));
 w16(cd+0U,8U);w16(cd+4U,13U);w16(cd+6U,r16(d_b8_tx+6U));w32(nr_tx_p+13U*4U,ca_add(cd,8U));

 w16(cal_root+0U,10U);w16(cal_root+4U,6U);
 w32(cal_root+8U,ca_add(lte_rx_p,40U));w32(cal_root+16U,ca_add(lte_tx_p,24U));
 w16(cal_root+20U,14U);w16(cal_root+24U,14U);
 w32(cal_root+28U,ca_add(nr_rx_p,56U));w32(cal_root+36U,ca_add(nr_tx_p,56U));
 new_cal_root_ptr=ca_add(cal_root,40U);
 if(!new_cal_root_ptr)return -356;

 /* 3. LTE Capability (4 -> 6: B1, B3, B8, B28, B41, B42) & NR Capability (6 -> 8: + n1, n8) */
 U old_lcap,old_ncap;
 unsigned char lcap_old[20],lcap_new[28],ncap_old[28],ncap_new[36];
 unsigned char b3_cap[12]={3,3,3,0,0,0,0,0,0,0,0,0},b28_cap[12]={28,3,3,0,0,0,0,0,0,0,0,0};
 unsigned char n1_cap[4]={1,0,0,1},n8_cap[4]={8,0,0,0};
 TRY(readword(g_md->lte_sb_band_addr,&old_lcap));TRY(readmem(old_lcap,lcap_old,20U));
 if(r32(lcap_old+16U)!=0U)return -357;
 w32(lcap_new+0U,r32(lcap_old+0U));
 w32(lcap_new+4U,ca_add(b3_cap,12U));
 w32(lcap_new+8U,r32(lcap_old+4U));
 w32(lcap_new+12U,ca_add(b28_cap,12U));
 w32(lcap_new+16U,r32(lcap_old+8U));
 w32(lcap_new+20U,r32(lcap_old+12U));
 w32(lcap_new+24U,0U);
 new_lte_cap_ptr=ca_add(lcap_new,28U);

 TRY(readword(g_md->nr_sb_band_addr,&old_ncap));TRY(readmem(old_ncap,ncap_old,28U));
 if(r32(ncap_old+24U)!=0U)return -358;
 memcpy(ncap_new,ncap_old,24U);
 w32(ncap_new+24U,ca_add(n1_cap,4U));
 w32(ncap_new+28U,ca_add(n8_cap,4U));
 w32(ncap_new+32U,0U);
 new_nr_cap_ptr=ca_add(ncap_new,36U);
 if(!new_lte_cap_ptr||!new_nr_cap_ptr)return -359;

 /* 4. LTE SB Usage (4 -> 6) & NR SB Usage (6 -> 8) + 29-bucket hashes */
 unsigned char uhead_0_5[48],lte_uh[6][12],nr_uh[8][12],sn[12],ub[10];
 TRY(readmem(g_md->usage_head,uhead_0_5,48U));
 U old_lte_up=r32(uhead_0_5+0x20U),old_lte_uc=r32(uhead_0_5+0x24U);
 U old_nr_up=r32(uhead_0_5+0x28U),old_nr_uc=r32(uhead_0_5+0x2cU);
 if(old_lte_uc!=4U||old_nr_uc!=6U)return -360;
 TRY(readmem(old_lte_up,lte_uh[0],4U*12U));
 TRY(readmem(old_nr_up,nr_uh[0],6U*12U));

 /* B3 LTE SB usage (head[4], 2 linked nodes: rx1 OA4 + pair OA 0x603) */
 w16(ub+0U,(4U<<3)|2U);w16(ub+2U,(4U<<3)|1U);w16(ub+4U,6U);w16(ub+6U,6U);w16(ub+8U,0x0106U);
 U b3_ub0=ca_add(ub,10U);
 w16(ub+0U,(0x603U<<3)|3U);w16(ub+8U,0x0105U);
 U b3_ub1=ca_add(ub,10U);
 w32(sn+0U,0U);w32(sn+4U,0x10000U);w32(sn+8U,b3_ub1);U b3_sn1=ca_add(sn,12U);
 w32(sn+0U,b3_sn1);w32(sn+4U,0x10000U);w32(sn+8U,b3_ub0);U b3_sn0=ca_add(sn,12U);
 w32(lte_uh[4]+0U,b3_sn0);lte_uh[4][4]=16U;lte_uh[4][5]=0U;w16(lte_uh[4]+6U,3U);w16(lte_uh[4]+8U,16U);w16(lte_uh[4]+10U,3U);

 /* B28 LTE SB usage (head[5], 1 node: rx1 OA5, tx OA5, overall 11, ant 0x0300) */
 w16(ub+0U,(5U<<3)|2U);w16(ub+2U,(5U<<3)|1U);w16(ub+4U,11U);w16(ub+6U,11U);w16(ub+8U,0x0300U);
 U b28_ub0=ca_add(ub,10U);
 w32(sn+0U,0U);w32(sn+4U,0x10000U);w32(sn+8U,b28_ub0);U b28_sn0=ca_add(sn,12U);
 w32(lte_uh[5]+0U,b28_sn0);lte_uh[5][4]=16U;lte_uh[5][5]=0U;w16(lte_uh[5]+6U,28U);w16(lte_uh[5]+8U,16U);w16(lte_uh[5]+10U,28U);
 new_lte_uhead_ptr=ca_add(lte_uh,6U*12U);

 /* n1 NR SB usage (head[6], 2 linked nodes: rx1 OA10 + pair OA 0x609, tx OA10, overall 20) */
 w16(ub+0U,(10U<<3)|2U);w16(ub+2U,(10U<<3)|1U);w16(ub+4U,20U);w16(ub+6U,20U);memcpy(ub+8U,n1_ant0,2U);
 U n1_ub0=ca_add(ub,10U);
 w16(ub+0U,(0x609U<<3)|3U);memcpy(ub+8U,n1_ant1,2U);
 U n1_ub1=ca_add(ub,10U);
 w32(sn+0U,0U);w32(sn+4U,0x10000U);w32(sn+8U,n1_ub1);U n1_sn1=ca_add(sn,12U);
 w32(sn+0U,n1_sn1);w32(sn+4U,0x10000U);w32(sn+8U,n1_ub0);U n1_sn0=ca_add(sn,12U);
 w32(nr_uh[6]+0U,n1_sn0);nr_uh[6][4]=32U;nr_uh[6][5]=0U;w16(nr_uh[6]+6U,1U);w16(nr_uh[6]+8U,32U);w16(nr_uh[6]+10U,1U);

 /* n8 NR SB usage (head[7], 1 node: rx1 OA11, tx OA11, overall 21) */
 w16(ub+0U,(11U<<3)|2U);w16(ub+2U,(11U<<3)|1U);w16(ub+4U,21U);w16(ub+6U,21U);memcpy(ub+8U,n8_ant0,2U);
 U n8_ub0=ca_add(ub,10U);
 w32(sn+0U,0U);w32(sn+4U,0x10000U);w32(sn+8U,n8_ub0);U n8_sn0=ca_add(sn,12U);
 w32(nr_uh[7]+0U,n8_sn0);nr_uh[7][4]=32U;nr_uh[7][5]=0U;w16(nr_uh[7]+6U,8U);w16(nr_uh[7]+8U,32U);w16(nr_uh[7]+10U,8U);
 new_nr_uhead_ptr=ca_add(nr_uh,8U*12U);
 if(!new_lte_uhead_ptr||!new_nr_uhead_ptr)return -361;

 memset(lte_uhash_patch,0,sizeof(lte_uhash_patch));
 for(U i=0;i<6U;i++){
  U bkt=r16(lte_uh[i]+6U)%29U;
  if(r32(lte_uhash_patch+bkt*8U+4U))return -362; /* All 6 LTE bands have distinct mod-29 buckets! */
  w32(lte_uhash_patch+bkt*8U,new_lte_uhead_ptr+i*12U);
  w32(lte_uhash_patch+bkt*8U+4U,1U);
 }
 memset(nr_uhash_patch,0,sizeof(nr_uhash_patch));
 for(U i=0;i<8U;i++){
  U bkt=r16(nr_uh[i]+6U)%29U;
  if(r32(nr_uhash_patch+bkt*8U+4U))return -363; /* All 8 NR bands (1,3,8,28,41,77,78,79) have distinct mod-29 buckets! */
  w32(nr_uhash_patch+bkt*8U,new_nr_uhead_ptr+i*12U);
  w32(nr_uhash_patch+bkt*8U+4U,1U);
 }
 return 0;
}

/* Synthesize hardware-safe 8-byte p_NR_RFD_CA_SRS_INFO struct for DRDI Set 8:
 *  - Only n77/n78/n79 have 4-antenna SRS TX switching hardware (tx2_u dual-TX + 4-way ANT switch).
 *  - n41 (single-TX woSRS PAMiD) and FDD bands (n1/n3/n8/n28) ALWAYS receive 0x07 (notSupported).
 *  - Mode is 0x01 (1T4R) when coexisting with n41 or >=2 UHB UL CCs, else 0x02 (2T4R). */
static int synth_ca_srs_entry(U srs_meta_ptr,const unsigned char *bps,U cnt,U *out_ptr){
 if(!cnt||cnt>4U)return -322;
 U ul_mask=0U,n_uhb_ul=0U,has_n41=0U;
 for(U k=0;k<cnt;k++){
  U b=r16(bps+k*4U),ul=bps[k*4U+2U];
  if(b==41U)has_n41=1U;
  if(ul!=0x11U){
   ul_mask|=(1U<<k);
   if(b==77U||b==78U||b==79U)n_uhb_ul++;
  }
 }
 if(!n_uhb_ul){*out_ptr=0U;return 0;}
 unsigned char uhb_mode=(has_n41||n_uhb_ul>=2U)?0x01U:0x02U;
 unsigned char ent[8];
 w32(ent+0U,srs_meta_ptr);
 ent[4]=(unsigned char)ul_mask;
 ent[5]=0x07U;ent[6]=0x07U;ent[7]=0x07U;
 U mpos=0U;
 for(U k=0;k<cnt;k++){
  if(ul_mask&(1U<<k)){
   U b=r16(bps+k*4U);
   if(mpos>=3U)return -323;
   ent[5U+mpos++]=(b==77U||b==78U||b==79U)?uhb_mode:0x07U;
  }
 }
 U addr=ca_add_ro(ent,8U);if(!addr)return -217;
 *out_ptr=addr;
 return 0;
}

static int prepare_ca_and_mml1_shadow(int include_fullband_cdf){
 ca_used=0;ca_ro_cnt=0;memset(ca_sh,0,sizeof(ca_sh));
 unsigned char uhead_all[96];
 TRY(readmem(g_md->usage_head,uhead_all,96U));
 if(r32(uhead_all+9*8U)!=(g_md->usage_hash-CA_UHEAD9_OFF)||r16(uhead_all+9*8U+4U)!=0U||r16(uhead_all+10*8U+4U)!=0U||r16(uhead_all+11*8U+4U)!=0U)return -300;
 for(U s=0;s<3U;s++){olduh_ptr[s]=r32(uhead_all+(6U+s)*8U);olduh_cnt[s]=r16(uhead_all+(6U+s)*8U+4U);}
 if(olduh_cnt[0]!=23U||olduh_cnt[1]!=21U||olduh_cnt[2]!=12U)return -301;
 if(olduh_ptr[2]!=(g_md->usage_hash-CA_UHEAD8_OFF)&&!heap(olduh_ptr[2]))return -300;

 if(include_fullband_cdf){TRY(prepare_fullband_cdf_shadow());}

 /* 1. Prepare NL1_CAP 232-combo / 14-group tables in CA_MML1_BASE */
 TRY(readword(ADDR_CA_COUNT,&oldcacnt));TRY(readword(ADDR_CA_GRP_COUNT,&oldcagrpcnt));
 TRY(readword(ADDR_CA_REMAP,&oldcaremap));TRY(readword(ADDR_CA_GROUPS,&oldcagrp));TRY(readword(ADDR_CA_PTRS,&oldcaptrs));
 TRY(readword(ADDR_CA_HPUE,&oldcahpue));TRY(readword(ADDR_CA_SRS,&oldcasrs));TRY(readword(ADDR_CA_FPOWER,&oldcafpwr));
 U cur_n=oldcacnt>>16,cur_g=oldcagrpcnt&0xffffU;
 if(!((cur_n==80U||cur_n==81U)&&cur_g==11U))return -277;

 unsigned char captrs_buf[FULL_CA_TOTAL_NUM*4U],hpue_buf[FULL_CA_TOTAL_NUM*4U],srs_buf[FULL_CA_TOTAL_NUM*4U],fpwr_buf[FULL_CA_TOTAL_NUM+4U];
 unsigned char remap_buf[FULL_CA_TOTAL_NUM*2U+2U],grp_buf[FULL_CA_GROUP_NUM*12U];
 memset(fpwr_buf,0,sizeof(fpwr_buf));memset(remap_buf,0,sizeof(remap_buf));
 TRY(readmem(oldcaptrs,captrs_buf,FULL_CA_ORIG_NUM*4U));
 TRY(readmem(oldcahpue,hpue_buf,FULL_CA_ORIG_NUM*4U));
 TRY(readmem(oldcasrs,srs_buf,FULL_CA_ORIG_NUM*4U));
 TRY(readmem(oldcafpwr,fpwr_buf,FULL_CA_ORIG_NUM));

 /* Validate live SRS_META pointer from factory ca[3] (n77 2T4R) before synthesizing n78/n79 SRS entries */
 static const unsigned char srs_meta_sig[6]={0x80,0x80,0x00,0x80,0x80,0x00};
 U srs3_ptr=r32(srs_buf+3U*4U);
 if(!valid_ptr(srs3_ptr))return -321;
 unsigned char srs3_ent[8],srs_sig[6];
 TRY(readmem(srs3_ptr,srs3_ent,8U));
 U srs_meta_ptr=r32(srs3_ent);
 if(!valid_ptr(srs_meta_ptr)||srs3_ent[4]!=0x01U||srs3_ent[5]!=0x02U)return -321;
 TRY(readmem(srs_meta_ptr,srs_sig,6U));
 if(memcmp(srs_sig,srs_meta_sig,6U))return -321;

 /* Enable 2T4R SRS TX switching on factory orig[0..79] n78 entries (ca[4,8..11]); preserve all other orig entries verbatim */
 U srs_orig_n78=0U,srs_new_cnt=0U,srs_total_cnt=0U;
 for(U i=0;i<FULL_CA_ORIG_NUM;i++){
  if(r32(srs_buf+i*4U))continue;
  U ndp=r32(captrs_buf+i*4U);if(!valid_ptr(ndp))continue;
  unsigned char ond[16],odt[16],obp[16];
  TRY(readmem(ndp,ond,16U));
  U dtp=r32(ond+12U);if(!valid_ptr(dtp))continue;
  TRY(readmem(dtp,odt,16U));
  U ocnt=r32(odt),obpp=r32(odt+4U);
  if(!ocnt||ocnt>4U||!valid_ptr(obpp))continue;
  TRY(readmem(obpp,obp,ocnt*4U));
  int has78=0;
  for(U k=0;k<ocnt;k++)if(r16(obp+k*4U)==78U)has78=1;
  if(!has78)continue;
  U srs_addr=0U;
  TRY(synth_ca_srs_entry(srs_meta_ptr,obp,ocnt,&srs_addr));
  if(srs_addr){w32(srs_buf+i*4U,srs_addr);srs_orig_n78++;}
 }

 U bp_base=ca_add(ca_bp_pool,sizeof(ca_bp_pool));
 U cc_base=ca_add(ca_cc_pool,sizeof(ca_cc_pool));
 if(!bp_base||!cc_base)return -217;

 for(U i=0;i<FULL_CA_NEW_NUM;i++){
  const struct ca_new_spec *sp=&ca_new_specs[i];
  unsigned char nd[16],dt[16],d_dt[16];
  TRY(readmem(r32(captrs_buf+sp->nd_donor*4U),nd,16U));
  w32(dt+0U,sp->cnt);
  w32(dt+4U,bp_base+sp->bp_off);
  if(sp->cc_off==0xffffU){
   TRY(readmem(r32(nd+12U),d_dt,16U));
   w32(dt+8U,r32(d_dt+8U));
   w32(dt+12U,r32(d_dt+12U));
  }else{
   w32(dt+8U,sp->w8);
   w32(dt+12U,cc_base+sp->cc_off);
  }
  U dt_addr=ca_add(dt,16U);if(!dt_addr)return -217;
  w16(nd+0U,0U);w16(nd+2U,sp->h2);w32(nd+12U,dt_addr);
  U nd_addr=ca_add(nd,16U);if(!nd_addr)return -217;
  U idx=FULL_CA_ORIG_NUM+i;
  w32(captrs_buf+idx*4U,nd_addr);
  memcpy(hpue_buf+idx*4U,hpue_buf+sp->hp_donor*4U,4U);
  U srs_addr=0U;
  TRY(synth_ca_srs_entry(srs_meta_ptr,ca_bp_pool+sp->bp_off,sp->cnt,&srs_addr));
  w32(srs_buf+idx*4U,srs_addr);
  if(srs_addr)srs_new_cnt++;
  fpwr_buf[idx]=fpwr_buf[sp->hp_donor];
 }
 for(U i=0;i<FULL_CA_TOTAL_NUM;i++)if(r32(srs_buf+i*4U))srs_total_cnt++;
 printf("CA_SRS_MAP: meta=0x%08x orig_n78=%u new_srs=%u total_srs=%u\n",srs_meta_ptr,srs_orig_n78,srs_new_cnt,srs_total_cnt);
 for(U i=0;i<FULL_CA_TOTAL_NUM;i++)w16(remap_buf+i*2U,ca_full_remap[i]);
 for(U i=0;i<FULL_CA_GROUP_NUM*3U;i++)w32(grp_buf+i*4U,ca_full_groups[i]);

 newcaptrs=ca_add(captrs_buf,FULL_CA_TOTAL_NUM*4U);
 newcaremap=ca_add(remap_buf,(FULL_CA_TOTAL_NUM*2U+3U)&~3U);
 newcagrp=ca_add(grp_buf,sizeof(grp_buf));
 newcahpue=ca_add(hpue_buf,FULL_CA_TOTAL_NUM*4U);
 newcasrs=ca_add(srs_buf,FULL_CA_TOTAL_NUM*4U);
 newcafpwr=ca_add(fpwr_buf,(FULL_CA_TOTAL_NUM+3U)&~3U);
 newcacnt=(FULL_CA_TOTAL_NUM<<16)|(oldcacnt&0xffffU);
 newcagrpcnt=(oldcagrpcnt&0xffff0000U)|FULL_CA_GROUP_NUM;
 if(!newcaptrs||!newcaremap||!newcagrp||!newcahpue||!newcasrs||!newcafpwr)return -217;

 /* 2. Prepare MML1 usage_head[6/7/8] & usage_hash[186..359] */
 unsigned char u6[160][20],u7[160][20],u8[64][20];
 U n6=23U,n7=21U,n8=12U;
 TRY(readmem(olduh_ptr[0],u6[0],23U*20U));
 TRY(readmem(olduh_ptr[1],u7[0],21U*20U));
 TRY(readmem(olduh_ptr[2],u8[0],12U*20U));

 /* 2a. Clone all live n77 -> n78 sibling groups + n1+n78C & n8+n78C NCCA groups! */
 for(U i=0;i<23U;i++){
  int cr=0;unsigned char ur[20];
  TRY(clone_live_usage_entry(2U,u6[i],0,ur,&cr));if(cr){if(n6>=160U)return -319;memcpy(u6[n6++],ur,20U);}
  if(include_fullband_cdf){
   TRY(clone_live_usage_entry(2U,u6[i],2,ur,&cr));if(cr){if(n6>=160U)return -319;memcpy(u6[n6++],ur,20U);} /* (3,77)->(1,78) */
   TRY(clone_live_usage_entry(2U,u6[i],3,ur,&cr));if(cr){if(n6>=160U)return -319;memcpy(u6[n6++],ur,20U);} /* (28,77)->(8,78) */
  }
 }
 for(U i=0;i<21U;i++){
  int cr=0;unsigned char ur[20];
  TRY(clone_live_usage_entry(3U,u7[i],0,ur,&cr));if(cr){if(n7>=160U)return -319;memcpy(u7[n7++],ur,20U);}
  TRY(clone_live_usage_entry(3U,u7[i],1,ur,&cr));if(cr){if(n7>=160U)return -319;memcpy(u7[n7++],ur,20U);} /* (3,77,77)->(41,78,78) */
  if(include_fullband_cdf){
   TRY(clone_live_usage_entry(3U,u7[i],2,ur,&cr));if(cr){if(n7>=160U)return -319;memcpy(u7[n7++],ur,20U);} /* (3,77,77)->(1,78,78) */
   TRY(clone_live_usage_entry(3U,u7[i],3,ur,&cr));if(cr){if(n7>=160U)return -319;memcpy(u7[n7++],ur,20U);} /* (28,77,77)->(8,78,78) */
  }
 }
 for(U i=0;i<12U;i++){int cr=0;unsigned char ur[20];TRY(clone_live_usage_entry(4U,u8[i],0,ur,&cr));if(cr){if(n8>=64U)return -319;memcpy(u8[n8++],ur,20U);}}

 /* 2b. Synthesize non-NCCA domestic 2rgn & 3rgn groups */
 static const struct { U dl[2],ul[2],ucnt; } syn2_base[7] = {
  {{28U,41U},{28U,0U},1U}, {{28U,41U},{41U,0U},1U},
  {{ 3U,28U},{ 3U,0U},1U}, {{ 3U,28U},{28U,0U},1U},
  {{41U,78U},{41U,0U},1U}, {{41U,78U},{78U,0U},1U}, {{41U,78U},{41U,78U},2U}
 };
 for(U i=0;i<7U;i++){if(n6>=160U)return -319;TRY(synth_non_ncca_group(2U,syn2_base[i].dl,syn2_base[i].ul,syn2_base[i].ucnt,u6[n6]));n6++;}

 if(include_fullband_cdf){
  static const struct { U dl[2],ul[2],ucnt; } syn2_ext[10] = {
   {{ 1U,78U},{ 1U, 0U},1U}, {{ 1U,78U},{78U, 0U},1U}, {{ 1U,78U},{ 1U,78U},2U},
   {{ 8U,78U},{ 8U, 0U},1U}, {{ 8U,78U},{78U, 0U},1U}, {{ 8U,78U},{ 8U,78U},2U},
   {{ 8U,41U},{ 8U, 0U},1U}, {{ 8U,41U},{41U, 0U},1U},
   {{ 1U, 3U},{ 1U, 0U},1U}, {{ 1U, 3U},{ 3U, 0U},1U}
  };
  for(U i=0;i<10U;i++){if(n6>=160U)return -319;TRY(synth_non_ncca_group(2U,syn2_ext[i].dl,syn2_ext[i].ul,syn2_ext[i].ucnt,u6[n6]));n6++;}
 }

 static const struct { U dl[3],ul[2],ucnt; } syn3[20] = {
  {{28U,41U,79U},{28U, 0U},1U}, {{28U,41U,79U},{41U, 0U},1U}, {{28U,41U,79U},{79U, 0U},1U},
  {{28U,41U,79U},{28U,79U},2U}, {{28U,41U,79U},{41U,79U},2U},
  {{28U,41U,78U},{28U, 0U},1U}, {{28U,41U,78U},{41U, 0U},1U}, {{28U,41U,78U},{78U, 0U},1U},
  {{28U,41U,78U},{28U,78U},2U}, {{28U,41U,78U},{41U,78U},2U},
  {{ 3U,28U,78U},{ 3U, 0U},1U}, {{ 3U,28U,78U},{28U, 0U},1U}, {{ 3U,28U,78U},{78U, 0U},1U},
  {{ 3U,28U,78U},{ 3U,78U},2U}, {{ 3U,28U,78U},{28U,78U},2U},
  {{ 3U,28U,79U},{ 3U, 0U},1U}, {{ 3U,28U,79U},{28U, 0U},1U}, {{ 3U,28U,79U},{79U, 0U},1U},
  {{ 3U,28U,79U},{ 3U,79U},2U}, {{ 3U,28U,79U},{28U,79U},2U}
 };
 for(U i=0;i<20U;i++){if(n7>=160U)return -319;TRY(synth_non_ncca_group(3U,syn3[i].dl,syn3[i].ul,syn3[i].ucnt,u7[n7]));n7++;}

 TRY(build_sorted_usage_slice(0U,2U,u6,n6));
 TRY(build_sorted_usage_slice(1U,3U,u7,n7));
 TRY(build_sorted_usage_slice(2U,4U,u8,n8));

 TRY(check_range_zero(CA_MML1_BASE,ca_used));
 return 0;
}

static int prepare_all_shadow(void){
 TRY(prepare_shadow());
 TRY(prepare_ca_and_mml1_shadow(1));
 if(!newpart||!newroute||!newpa||used>sizeof(shadow)||ca_used>sizeof(ca_sh))return -217;
 TRY(readmem(N41_BASE,scratch,used));if(!zero(scratch,used))return -218;
 return 0;
}

static void record_roots_in_ac(void){
 U idx=0;
 ac.roots[idx++]=ADDR_PART_BAND;          ac.roots[idx++]=newpart;
 ac.roots[idx++]=ADDR_CDF_COMMON;         ac.roots[idx++]=newroute;
 ac.roots[idx++]=ADDR_CDF_PA;             ac.roots[idx++]=newpa;
 ac.roots[idx++]=ADDR_CDF_COMMON+0x28U;   ac.roots[idx++]=new_sku_ptr;
 ac.roots[idx++]=ADDR_CDF_COMMON+0x2cU;   ac.roots[idx++]=new_cal_root_ptr;
 ac.roots[idx++]=g_md->ant_db_root_ptr;   ac.roots[idx++]=new_ant_root_ptr;
 ac.roots[idx++]=g_md->lte_sb_band_addr;  ac.roots[idx++]=new_lte_cap_ptr;
 ac.roots[idx++]=g_md->lte_mask_buffer;   ac.roots[idx++]=0x08000085U;
 ac.roots[idx++]=g_md->nr_sb_band_addr;   ac.roots[idx++]=new_nr_cap_ptr;
 ac.roots[idx++]=g_md->usage_head+0x20U;  ac.roots[idx++]=new_lte_uhead_ptr;
 ac.roots[idx++]=g_md->usage_head+0x24U;  ac.roots[idx++]=6U;
 ac.roots[idx++]=g_md->usage_head+0x28U;  ac.roots[idx++]=new_nr_uhead_ptr;
 ac.roots[idx++]=g_md->usage_head+0x2cU;  ac.roots[idx++]=8U;
 ac.roots[idx++]=ADDR_CA_HPUE;            ac.roots[idx++]=newcahpue;
 ac.roots[idx++]=ADDR_CA_SRS;             ac.roots[idx++]=newcasrs;
 ac.roots[idx++]=ADDR_CA_FPOWER;          ac.roots[idx++]=newcafpwr;
 ac.roots[idx++]=ADDR_CA_REMAP;           ac.roots[idx++]=newcaremap;
 ac.roots[idx++]=ADDR_CA_GROUPS;          ac.roots[idx++]=newcagrp;
 ac.roots[idx++]=ADDR_CA_PTRS;            ac.roots[idx++]=newcaptrs;
 ac.roots[idx++]=ADDR_CA_COUNT;           ac.roots[idx++]=newcacnt;
 ac.roots[idx++]=ADDR_CA_GRP_COUNT;       ac.roots[idx++]=newcagrpcnt;
 ac.roots[idx++]=g_md->usage_head+48U;    ac.roots[idx++]=newuh_ptr[0];
 ac.roots[idx++]=g_md->usage_head+52U;    ac.roots[idx++]=newuh_cnt[0];
 ac.roots[idx++]=g_md->usage_head+56U;    ac.roots[idx++]=newuh_ptr[1];
 ac.roots[idx++]=g_md->usage_head+60U;    ac.roots[idx++]=newuh_cnt[1];
 ac.roots[idx++]=g_md->oa_tbl+0x2a17cU;   ac.roots[idx++]=35U;
 ac.roots[idx++]=ADDR_CDF_COMMON+0x20U;   ac.roots[idx++]=new_rt20_ptr;
 ac.roots[idx++]=ADDR_CDF_COMMON+0x24U;   ac.roots[idx++]=new_rt24_ptr;
}

static int stage_oa_fcomp_tpc_rfic(void){
 unsigned char hb[4],tx[24],rx1[26],rxp[32],donor_cfg[204],comp_buf[6404];

 /* Verify clean pre-run counts */
 TRY(readmem(g_md->oa_tbl+0x020d0U,hb,2U));if(r16(hb)!=4U)return -364;  /* LTE TX OA == 4 */
 TRY(readmem(g_md->oa_tbl+0x05a86U,hb,2U));if(r16(hb)!=4U)return -364;  /* LTE RX1 OA == 4 */
 TRY(readmem(g_md->oa_tbl+0x09f8aU,hb,2U));if(r16(hb)!=3U)return -364;  /* LTE RX2 OA == 3 */
 TRY(readmem(g_md->oa_tbl+0x173f8U,hb,2U));if(r16(hb)!=10U)return -365; /* NR TX OA == 10 */
 TRY(readmem(g_md->oa_tbl+0x1afc0U,hb,2U));if(r16(hb)!=9U)return -365;  /* NR RX1 OA == 9 */
 TRY(readmem(g_md->oa_tbl+0x1f884U,hb,2U));if(r16(hb)!=8U)return -365;  /* NR RX3 OA == 8 */
 TRY(readmem(g_md->oa_tbl+0x1c662U,hb,2U));if(r16(hb)!=5U)return -365;
 TRY(readmem(g_md->oa_tbl+0x2a17cU,hb,2U));if(r16(hb)!=25U)return -365;
 TRY(readmem(g_md->rfic_overall_cnt,hb,4U));if(r16(hb)!=18U||r16(hb+2U)!=29U)return -366;

 /* 1. Stage LTE OA routes for B3 (OA4 + pair OA3) & B28 (OA5) from live NR n3 & n28 */
 /* B3 TX OA4 from NR TX OA9 (FE3 route), RX1 OA4 from NR RX1 OA0, RX2 OA3 from NR RX3 OA0 */
 TRY(readmem(g_md->oa_tbl+0x15310U+9U*24U,tx,24U));
 if(r16(tx)!=3U||r16(tx+22U)!=14U)return -367;
 w16(tx+8U,2U);w16(tx+10U,2U);w16(tx+18U,4U);w16(tx+22U,18U);
 TRY(writebytes(g_md->oa_tbl+0x00588U+4U*24U,tx,24U));

 TRY(readmem(g_md->oa_tbl+0x18c1aU+0U*26U,rx1,26U));
 if(r16(rx1)!=3U)return -367;
 w16(rx1+8U,2U);w16(rx1+10U,2U);w16(rx1+20U,7U);
 TRY(writebytes(g_md->oa_tbl+0x030c8U+4U*26U,rx1,26U));

 TRY(readmem(g_md->oa_tbl+0x1c664U+0U*32U,rxp,32U));
 if(r16(rxp)!=3U)return -367;
 w16(rxp+8U,2U);w16(rxp+10U,2U);w16(rxp+22U,7U);w16(rxp+26U,8U);
 TRY(writebytes(g_md->oa_tbl+0x0712aU+3U*32U,rxp,32U));

 /* B28 TX OA5 from NR TX OA5 (n28), RX1 OA5 from NR RX1 OA5 (n28) */
 TRY(readmem(g_md->oa_tbl+0x15310U+5U*24U,tx,24U));
 if(r16(tx)!=28U||r16(tx+22U)!=11U)return -368;
 w16(tx+8U,2U);w16(tx+10U,2U);w16(tx+18U,5U);w16(tx+22U,19U);
 TRY(writebytes(g_md->oa_tbl+0x00588U+5U*24U,tx,24U));

 TRY(readmem(g_md->oa_tbl+0x18c1aU+5U*26U,rx1,26U));
 if(r16(rx1)!=28U)return -368;
 w16(rx1+8U,2U);w16(rx1+10U,2U);w16(rx1+20U,9U);
 TRY(writebytes(g_md->oa_tbl+0x030c8U+5U*26U,rx1,26U));

 /* 2. Stage NR OA routes: CA-203 n78 alt/NCCA + n1 (TX OA10, RX1 OA10, RX3 OA9) + n8 (TX OA11, RX1 OA11) */
 TRY(writebytes(g_md->oa_tbl+0x18c1aU+9U*26U,oa_add_rx_2rx_9,sizeof(oa_add_rx_2rx_9)));
 TRY(writebytes(g_md->oa_tbl+0x1c664U+8U*32U,oa_add_rx_4rx_8,sizeof(oa_add_rx_4rx_8)));
 TRY(writebytes(g_md->oa_tbl+0x1afc2U+5U*32U,oa_add_rx_2rx_ncca_5_6,sizeof(oa_add_rx_2rx_ncca_5_6)));
 TRY(writebytes(g_md->oa_tbl+0x1f886U+25U*54U,oa_add_rx_4rx_ncca_25_34,sizeof(oa_add_rx_4rx_ncca_25_34)));

 /* n1 from live LTE B1 (tx[0], rx1[0], rx2[0]) */
 TRY(readmem(g_md->oa_tbl+0x00588U+0U*24U,tx,24U));if(r16(tx)!=1U)return -369;
 w16(tx+0U,1U);w16(tx+8U,3U);w16(tx+10U,3U);w16(tx+18U,12U);w16(tx+22U,20U);
 TRY(writebytes(g_md->oa_tbl+0x15310U+10U*24U,tx,24U));

 TRY(readmem(g_md->oa_tbl+0x030c8U+0U*26U,rx1,26U));if(r16(rx1)!=1U)return -369;
 w16(rx1+0U,1U);w16(rx1+8U,3U);w16(rx1+10U,3U);w16(rx1+20U,11U);w16(rx1+24U,20U);
 TRY(writebytes(g_md->oa_tbl+0x18c1aU+10U*26U,rx1,26U));

 TRY(readmem(g_md->oa_tbl+0x0712aU+0U*32U,rxp,32U));if(r16(rxp)!=1U)return -369;
 w16(rxp+0U,1U);w16(rxp+8U,3U);w16(rxp+10U,3U);w16(rxp+22U,11U);w16(rxp+26U,12U);w16(rxp+30U,20U);
 TRY(writebytes(g_md->oa_tbl+0x1c664U+9U*32U,rxp,32U));

 /* n8 from live LTE B8 (tx[1], rx1[1]) */
 TRY(readmem(g_md->oa_tbl+0x00588U+1U*24U,tx,24U));if(r16(tx)!=8U)return -370;
 w16(tx+0U,8U);w16(tx+8U,3U);w16(tx+10U,3U);w16(tx+18U,13U);w16(tx+22U,21U);
 TRY(writebytes(g_md->oa_tbl+0x15310U+11U*24U,tx,24U));

 TRY(readmem(g_md->oa_tbl+0x030c8U+1U*26U,rx1,26U));if(r16(rx1)!=8U)return -370;
 w16(rx1+0U,8U);w16(rx1+8U,3U);w16(rx1+10U,3U);w16(rx1+20U,13U);w16(rx1+24U,21U);
 TRY(writebytes(g_md->oa_tbl+0x18c1aU+11U*26U,rx1,26U));

 /* 3. fcomp_tbl reverse maps + cal_usage_tbl & counts */
 unsigned char hw6[6];
 w16(hw6+0U,4U);w16(hw6+2U,5U);TRY(writebytes(g_md->fcomp_tbl+0x0008U,hw6,4U));
 TRY(writehalf(g_md->fcomp_tbl+0x03feU,6U));
 w16(hw6+0U,4U);w16(hw6+2U,0x0603U);w16(hw6+4U,5U);TRY(writebytes(g_md->fcomp_tbl+0x040eU,hw6,6U));
 TRY(writehalf(g_md->fcomp_tbl+0x07feU,10U));

 w16(hw6+0U,10U);w16(hw6+2U,11U);TRY(writebytes(g_md->fcomp_tbl+0x0a18U,hw6,4U));
 TRY(writehalf(g_md->fcomp_tbl+0x0dfeU,14U));
 w16(hw6+0U,10U);w16(hw6+2U,0x0609U);w16(hw6+4U,11U);TRY(writebytes(g_md->fcomp_tbl+0x0e16U,hw6,6U));
 TRY(writehalf(g_md->fcomp_tbl+0x11feU,14U));

 w16(hw6+0U,11U);w16(hw6+2U,12U);w16(hw6+4U,13U);TRY(writebytes(g_md->cal_usage_tbl+0x0c0U+22U,hw6,6U));
 TRY(writehalf(g_md->cal_usage_cnt+2U,14U));
 w16(hw6+0U,12U);w16(hw6+2U,13U);TRY(writebytes(g_md->cal_usage_tbl+0x264U+24U,hw6,4U));
 TRY(writehalf(g_md->cal_usage_cnt+4U,14U));
 w16(hw6+0U,7U);w16(hw6+2U,8U);w16(hw6+4U,9U);TRY(writebytes(g_md->cal_usage_tbl+0x49eU,hw6,6U));
 w16(hw6+0U,4U);w16(hw6+2U,5U);TRY(writebytes(g_md->cal_usage_tbl+0x6b4U,hw6,4U));
 w16(hw6+0U,10U);w16(hw6+2U,6U);TRY(writebytes(g_md->cal_usage_cnt+8U,hw6,4U));

 /* 4. ROM Set 2 TPC per-band policy tables (15 LTE tables for B3/B28 + 10 NR tables for n1/n8) */
 for(U i=0;i<15U;i++){
  U st=lte_tpc_specs[i].stride;
  TRY(writebytes(g_md->lte_tpc_ram[i]+4U*st,lte_tpc_pool+lte_tpc_specs[i].pool_off,2U*st));
 }
 TRY(writebyte(g_md->lte_tpc_band_map+3U,4U));
 TRY(writebyte(g_md->lte_tpc_band_map+28U,5U));

 for(U i=0;i<10U;i++){
  U st=nr_tpc_specs[i].stride;
  TRY(writebytes(g_md->nr_tpc_ram[i]+6U*st,nr_tpc_pool+nr_tpc_specs[i].pool_off,2U*st));
 }
 TRY(writebyte(g_md->nr_tpc_band_map+1U,6U));
 TRY(writebyte(g_md->nr_tpc_band_map+8U,7U));

 /* 5. NR capability reverse append (indices 6,7) & <=20MHz reported BW restriction for n1 & n8 */
 unsigned char rev16[16]={ 6,0, 1,0,0,1, 2,0,  7,0, 8,0,0,0, 2,0 };
 TRY(writebytes(g_md->nr_cap_rev_info+6U*8U,rev16,16U));
 static const U bw_bands[2]={1U,8U};
 for(U i=0;i<2U;i++){
  unsigned char bw8[8],z8[8]={0};
  TRY(readmem(g_md->nl1_cap_bw_rep+bw_bands[i]*8U,bw8,8U));
  for(U k=0;k<4U;k++)w16(bw8+k*2U,r16(bw8+k*2U)&0xf000U);
  TRY(writebytes(g_md->nl1_cap_bw_rep+bw_bands[i]*8U,bw8,8U));
  TRY(writebytes(g_md->nl1_cap_bw_v1590_rep+bw_bands[i]*8U,z8,8U));
 }

 /* 6. RFIC overalls (18=B3, 19=B28, 20=n1, 21=n8) + isolated NR base_comp (29=n1, 30=n8) + POC prep */
 /* 6a. LTE B3 overall 18 from NR n3 overall 14 (comp 22), B28 overall 19 from NR n28 overall 11 (comp 16) */
 TRY(readmem(g_md->rfic_overall_cfg+14U*204U,donor_cfg,204U));
 if(donor_cfg[0]!=5U||r16(donor_cfg+4U)!=3U||r16(donor_cfg+40U)!=22U)return -371;
 donor_cfg[0]=4U;w16(donor_cfg+2U,4U);w16(donor_cfg+4U,3U);
 TRY(writebytes(g_md->rfic_overall_cfg+18U*204U,donor_cfg,204U));

 TRY(readmem(g_md->rfic_overall_cfg+11U*204U,donor_cfg,204U));
 if(donor_cfg[0]!=5U||r16(donor_cfg+4U)!=28U||r16(donor_cfg+40U)!=16U)return -372;
 donor_cfg[0]=4U;w16(donor_cfg+2U,5U);w16(donor_cfg+4U,28U);
 TRY(writebytes(g_md->rfic_overall_cfg+19U*204U,donor_cfg,204U));

 TRY(writehalf(g_md->rfic_nv2emi_tx+22U*2U,0xffffU));
 TRY(writehalf(g_md->rfic_nv2emi_tx+16U*2U,0xffffU));
 TRY(zero_large(g_md->tx_rcf_cal_clear,0x90U));

 /* 6b. Isolated NR base_comp[29] (from B1 comp[2]) & base_comp[30] (from B8 comp[3]) */
 TRY(check_range_zero(g_md->rfic_base_comp+29U*6404U,2U*6404U));
 TRY(readmem(g_md->rfic_base_comp+2U*6404U,comp_buf,6404U));
 if(comp_buf[4]!=4U||r32(comp_buf+0x1900U)!=65535U)return -373;
 comp_buf[4]=5U;w16(comp_buf+6U,1U);w16(comp_buf+8U,10U);
 TRY(writemem_large(g_md->rfic_base_comp+29U*6404U,comp_buf,6404U));

 TRY(readmem(g_md->rfic_base_comp+3U*6404U,comp_buf,6404U));
 if(comp_buf[4]!=4U||r32(comp_buf+0x1900U)!=65535U)return -374;
 comp_buf[4]=5U;w16(comp_buf+6U,8U);w16(comp_buf+8U,11U);
 TRY(writemem_large(g_md->rfic_base_comp+30U*6404U,comp_buf,6404U));

 /* 6c. NR n1 overall 20 (from B1 overall 2 -> comp 29) & NR n8 overall 21 (from B8 overall 3 -> comp 30) */
 TRY(readmem(g_md->rfic_overall_cfg+2U*204U,donor_cfg,204U));
 if(donor_cfg[0]!=4U||r16(donor_cfg+4U)!=1U||r16(donor_cfg+40U)!=2U)return -375;
 donor_cfg[0]=5U;w16(donor_cfg+2U,10U);w16(donor_cfg+4U,1U);w16(donor_cfg+40U,29U);
 TRY(writebytes(g_md->rfic_overall_cfg+20U*204U,donor_cfg,204U));

 TRY(readmem(g_md->rfic_overall_cfg+3U*204U,donor_cfg,204U));
 if(donor_cfg[0]!=4U||r16(donor_cfg+4U)!=8U||r16(donor_cfg+40U)!=3U)return -376;
 donor_cfg[0]=5U;w16(donor_cfg+2U,11U);w16(donor_cfg+4U,8U);w16(donor_cfg+40U,30U);
 TRY(writebytes(g_md->rfic_overall_cfg+21U*204U,donor_cfg,204U));

 w16(hb+0U,22U);w16(hb+2U,31U);
 TRY(writebytes(g_md->rfic_overall_cnt,hb,4U));
 return 0;
}

static int publish(void){
 U p,r,pa,r20,r24,cc,cg_cnt,cr,cg,cp,ch,cs,cf,recalc;
 TRY(readword(ADDR_PART_BAND,&p));TRY(readword(ADDR_CDF_COMMON,&r));TRY(readword(ADDR_CDF_PA,&pa));
 TRY(readword(ADDR_CDF_COMMON+0x20U,&r20));TRY(readword(ADDR_CDF_COMMON+0x24U,&r24));
 TRY(readword(ADDR_CA_COUNT,&cc));TRY(readword(ADDR_CA_GRP_COUNT,&cg_cnt));
 TRY(readword(ADDR_CA_REMAP,&cr));TRY(readword(ADDR_CA_GROUPS,&cg));TRY(readword(ADDR_CA_PTRS,&cp));
 TRY(readword(ADDR_CA_HPUE,&ch));TRY(readword(ADDR_CA_SRS,&cs));TRY(readword(ADDR_CA_FPOWER,&cf));
 if(p!=oldpart||r!=oldroute||pa!=oldpa||r20!=old_rt20_ptr||r24!=old_rt24_ptr||cc!=oldcacnt||cg_cnt!=oldcagrpcnt||cr!=oldcaremap||cg!=oldcagrp||cp!=oldcaptrs||ch!=oldcahpue||cs!=oldcasrs||cf!=oldcafpwr)return -219;
 TRY(readmem(N41_BASE,scratch,used));if(!zero(scratch,used))return -218;
 TRY(check_range_zero(CA_MML1_BASE,ca_used));

 /* 1. Write shadow arenas + staged OA/fcomp/TPC/RFIC objects */
 TRY(writebytes(N41_BASE,shadow,used));
 TRY(writemem_large(CA_MML1_BASE,ca_sh,ca_used));
 TRY(stage_oa_fcomp_tpc_rfic());

 /* 2. Publish OA counts & linkage counts */
 TRY(writehalf(g_md->oa_tbl+0x020d0U,6U));
 TRY(writehalf(g_md->oa_tbl+0x05a86U,6U));
 TRY(writehalf(g_md->oa_tbl+0x09f8aU,4U));
 TRY(writehalf(g_md->oa_tbl+0x173f8U,12U));
 TRY(writehalf(g_md->oa_tbl+0x1afc0U,12U));
 TRY(writehalf(g_md->oa_tbl+0x1f884U,10U));
 TRY(writehalf(g_md->oa_tbl+0x1c662U,7U));
 TRY(writehalf(g_md->oa_tbl+0x2a17cU,35U));
 unsigned char ln4[4];w16(ln4+0U,10U);w16(ln4+2U,22U);
 TRY(writebytes(g_md->linkage_num+8U,ln4,4U));

 /* 3. Publish usage hashes & usage heads (LTE SB, NR SB, NR CA 2/3/4rgn) */
 TRY(writebytes(g_md->usage_hash+0x118U,lte_uhash_patch,sizeof(lte_uhash_patch)));
 TRY(writebytes(g_md->usage_hash+0x200U,nr_uhash_patch,sizeof(nr_uhash_patch)));
 TRY(writebytes(g_md->usage_hash+0x2e8U,uhash_patch,sizeof(uhash_patch)));
 TRY(writeword(g_md->usage_head+0x20U,new_lte_uhead_ptr));
 TRY(writeword(g_md->usage_head+0x24U,6U));
 TRY(writeword(g_md->usage_head+0x28U,new_nr_uhead_ptr));
 TRY(writeword(g_md->usage_head+0x2cU,8U));
 TRY(writebytes(g_md->usage_head+48U,uhead_patch,sizeof(uhead_patch)));

 /* 4. Publish CDF / SKU / ANT / CAL / Capability / CA-232 roots */
 TRY(writeword(ADDR_PART_BAND,newpart));
 TRY(writeword(ADDR_CDF_COMMON,newroute));
 TRY(writeword(ADDR_CDF_PA,newpa));
 TRY(writeword(ADDR_CDF_COMMON+0x20U,new_rt20_ptr));
 TRY(writeword(ADDR_CDF_COMMON+0x24U,new_rt24_ptr));
 TRY(writeword(ADDR_CDF_COMMON+0x28U,new_sku_ptr));
 TRY(writeword(ADDR_CDF_COMMON+0x2cU,new_cal_root_ptr));
 TRY(writeword(g_md->ant_db_root_ptr,new_ant_root_ptr));
 TRY(writeword(g_md->lte_sb_band_addr,new_lte_cap_ptr));
 TRY(writebyte(g_md->lte_sb_cfg_num,6U));
 TRY(writeword(g_md->lte_mask_buffer,0x08000085U));
 TRY(writeword(g_md->nr_sb_band_addr,new_nr_cap_ptr));
 TRY(writehalf(g_md->nr_sb_cfg_num,8U));

 TRY(writeword(ADDR_CA_HPUE,newcahpue));TRY(writeword(ADDR_CA_SRS,newcasrs));TRY(writeword(ADDR_CA_FPOWER,newcafpwr));
 TRY(writeword(ADDR_CA_REMAP,newcaremap));TRY(writeword(ADDR_CA_GROUPS,newcagrp));TRY(writeword(ADDR_CA_PTRS,newcaptrs));
 TRY(writeword(ADDR_CA_GRP_COUNT,newcagrpcnt));TRY(writeword(ADDR_CA_COUNT,newcacnt));
 TRY(writeword(ADDR_CA_PLMN_CACHE,0U));
 TRY(writeword(ADDR_CA_FORCE_RECALC,1U));
 TRY(writeword(ADDR_CA_ABORTED,1U));
 TRY(readword(ADDR_CA_RECALC,&recalc));TRY(writeword(ADDR_CA_RECALC,recalc|1U));
 record_roots_in_ac();
 return 0;
}

static int call(U op,U pn,struct response *r,int detail){TRY(native_command(op,req,sizeof(req),pdu,pn,r));return native_confirm(r,op,detail);}
static void nr_request(void){memset(req,0,sizeof(req));memset(pdu,0,sizeof(pdu));w32(req,1);}

/* Unified SX 255 + MMTST 12-pointer detach for BOTH LTE (4->6) and NR (12->14) */
static int run_unified_sx255(void){
 unsigned char z24[24]={0},mm_after[0x88];
 U f1,f2,lte_sx,nr_sx;
 TRY(writebytes(g_md->mmtst_base+0x30U,z24,24U)); /* Detach NR 6 CAL/VERIFY ptrs */
 TRY(writebytes(g_md->mmtst_base+0x70U,z24,24U)); /* Detach LTE 6 CAL/VERIFY ptrs */
 TRY(readword(g_md->sx_init_flag1,&f1));TRY(writeword(g_md->sx_init_flag1,f1&0xffff0000U));
 TRY(readword(g_md->sx_init_flag2,&f2));TRY(writeword(g_md->sx_init_flag2,f2&0xffff0000U));
 struct response r;
 TRY(native_command(255U,0,0,0,0,&r));
 TRY(readword(g_md->lte_sx_tx_type1,&lte_sx));
 TRY(readword(g_md->nr_sx_tx_type1,&nr_sx));
 if(lte_sx!=6U||nr_sx!=14U)return -377;
 TRY(readmem(g_md->mmtst_base,mm_after,sizeof(mm_after)));
 if(r16(mm_after+0x1aU)<14U||r16(mm_after+0x18U)<14U||!valid_ptr(r32(mm_after+0x44U))||!valid_ptr(r32(mm_after+0x40U)))return -378;
 if(r16(mm_after+0x58U)<6U||r16(mm_after+0x56U)<10U||!valid_ptr(r32(mm_after+0x84U))||!valid_ptr(r32(mm_after+0x80U)))return -378;
 return 0;
}

/* Run LTE POC 54 (RAT=16) for B3 (OA4 -> overall 18) & B28 (OA5 -> overall 19), then rebuild LTE TPC N4->N6 */
static int run_lte_poc_and_tpc(void){
 unsigned char orig_oa0[24],tgt_oa[24],orig_cnt[2],orig_masks[24],done[172],pl54[12]={0},b1_tx[452],b1_chk[452];
 U orig_rat,orig_man;
 U oa0_a=g_md->oa_tbl+0x00588U,cnt_a=g_md->oa_tbl+0x020d0U;
 TRY(readmem(oa0_a,orig_oa0,24U));
 TRY(readmem(cnt_a,orig_cnt,2U));if(r16(orig_cnt)!=6U)return -379;
 TRY(readword(g_md->poc_rat_manual,&orig_rat));
 TRY(readword(g_md->mmrfc_mrx_iq_cal,&orig_man));
 TRY(readmem(g_md->mmrfc_cal_bitmap,orig_masks,24U));

 static const U lte_oa_idx[2]={4U,5U},lte_ov_idx[2]={18U,19U};
 int rc=0;
 for(U k=0;k<2U;k++){
  if((rc=readmem(oa0_a+lte_oa_idx[k]*24U,tgt_oa,24U)))break;
  if((rc=writebytes(oa0_a,tgt_oa,24U)))break;
  if((rc=writehalf(cnt_a,1U)))break;
  if((rc=writeword(g_md->poc_rat_manual,16U)))break;
  U mval=(orig_man&0xff0000ffU)|0x00010000U;
  if((rc=writeword(g_md->mmrfc_mrx_iq_cal,mval)))break;
  unsigned char m24[24]={0};w32(m24+16U,0x18d82U);
  if((rc=writebytes(g_md->mmrfc_cal_bitmap,m24,24U)))break;
  w32(pl54+8U,16U);
  struct response r;
  if((rc=native_command(54U,pl54,12U,0,0,&r)))break;
  if((rc=readmem(g_md->mmrfc_det_tx_done,done,170U)))break;
  if(!done[lte_ov_idx[k]]){rc=-380;break;}
 }
 int rr0=writebytes(oa0_a,orig_oa0,24U);
 int rr1=writebytes(cnt_a,orig_cnt,2U);
 int rr2=writeword(g_md->poc_rat_manual,orig_rat);
 int rr3=writeword(g_md->mmrfc_mrx_iq_cal,orig_man);
 int rr4=writebytes(g_md->mmrfc_cal_bitmap,orig_masks,24U);
 if(rc)return rc;
 if(rr0||rr1||rr2||rr3||rr4)return -381;

 /* Rebuild LTE dynamic TPC caches N=4 -> N=6 via fresh B1 FT107 GET -> FT106 SET */
 U el1_cnt=0;
 TRY(readword(g_md->tpc_cache_item_sz,&el1_cnt));
 if(el1_cnt!=4U)return -382;
 memset(req,0,sizeof(req));memset(pdu,0,sizeof(pdu));
 req[6]=1U; /* loc+0x12 == 1 -> LTE RAT (req starts at loc+12) */
 w16(pdu+0x100U,1U);w16(pdu+0x102U,0U);w32(pdu+0x104U,20000U);
 struct response r;
 TRY(call(107U,0x538U,&r,1));
 unsigned char *p;U plen=0;
 TRY(get_pdu(&r,&p,&plen));
 if(plen<0x538U+452U||r16(p+0x538U)!=1U)return -383;
 memcpy(b1_tx,p+0x538U,452U);

 TRY(writeword(g_md->el1_tpc_ptrs[0],0U)); /* Clear el1_tpc_a_path_gap allocation guard */
 memset(req,0,sizeof(req));memset(pdu,0,sizeof(pdu));
 w16(req+14U,1U);w16(req+16U,0x110U); /* loc+0x1a=1, loc+0x1c=0x110 */
 w32(pdu+0x108U,20000U);w16(pdu+0x10cU,1U);w16(pdu+0x10eU,0U);
 memcpy(pdu+0x110U,b1_tx,452U);
 TRY(call(106U,0x110U+452U,&r,1));

 TRY(readword(g_md->tpc_cache_item_sz,&el1_cnt));
 if(el1_cnt!=6U)return -384;
 for(U i=0;i<7U;i++){U ptr=0;TRY(readword(g_md->el1_tpc_ptrs[i],&ptr));if(!heap(ptr)||(ptr&15U))return -385;}
 unsigned char bpi6[6];TRY(readmem(g_md->el1d_tpc_bpi_flag,bpi6,6U));
 if(bpi6[4]!=1U||bpi6[5]!=1U)return -386;

 memset(req,0,sizeof(req));memset(pdu,0,sizeof(pdu));
 req[6]=1U;w16(pdu+0x100U,1U);w16(pdu+0x102U,0U);w32(pdu+0x104U,20000U);
 TRY(call(107U,0x538U,&r,1));TRY(get_pdu(&r,&p,&plen));
 if(plen<0x538U+452U||memcmp(p+0x538U,b1_tx,452U))return -387;
 (void)b1_chk;
 return 0;
}

static int send_nr_tx_ft106_all(void){
 U tot=pr.ntx+2U,offset=0x108U+8U*tot;
 nr_request();
 w16(req+14U,tot);w16(req+16U,offset);
 for(U i=0;i<pr.ntx;i++){
  w32(pdu+0x108U+8U*i,pr.tx[i].bw);w16(pdu+0x10cU+8U*i,1U);w16(pdu+0x10eU+8U*i,7U);
  memcpy(pdu+offset+452U*i,pr.tx[i].data,452U);
 }
 U i1=pr.ntx,i8=pr.ntx+1U;
 w32(pdu+0x108U+8U*i1,20000U);w16(pdu+0x10cU+8U*i1,1U);w16(pdu+0x10eU+8U*i1,12U);
 memcpy(pdu+offset+452U*i1,src_tx_n1,452U);
 w32(pdu+0x108U+8U*i8,20000U);w16(pdu+0x10cU+8U*i8,1U);w16(pdu+0x10eU+8U*i8,13U);
 memcpy(pdu+offset+452U*i8,src_tx_n8,452U);
 struct response r;
 return call(106U,offset+452U*tot,&r,1);
}

static int migrate_nr_tpc_old_rows(void){
 for(U i=0;i<7U;i++){
  U st=nl1_tpc_strides[i],np=nl1_tpc_new_ptrs[i];
  const unsigned char *src=nl1_tpc_old_snap+nl1_tpc_offs[i];
  if(i==2U){
   TRY(writemem_large(np,src,10U*1032U));
  }else{
   U unit=st/5U;
   for(U bw=0;bw<5U;bw++){
    TRY(writemem_large(np+bw*12U*unit,src+bw*10U*unit,10U*unit));
   }
  }
 }
 return 0;
}

static int run_nr_poc_n1_n8(void){
 unsigned char orig_oa0[24],tgt_oa[24],orig_cnts[3][2],orig_masks[24],done[172],pl54[12]={0};
 U orig_rat,orig_man;
 U oa0_a=g_md->oa_tbl+0x15310U;
 U cnt_as[3]={ g_md->oa_tbl+0x173f8U, g_md->oa_tbl+0x18000U, g_md->oa_tbl+0x18c18U };
 TRY(readmem(oa0_a,orig_oa0,24U));
 for(U i=0;i<3U;i++)TRY(readmem(cnt_as[i],orig_cnts[i],2U));
 if(r16(orig_cnts[0])!=12U)return -388;
 TRY(readword(g_md->poc_rat_manual,&orig_rat));
 TRY(readword(g_md->mmrfc_mrx_iq_cal,&orig_man));
 TRY(readmem(g_md->mmrfc_cal_bitmap,orig_masks,24U));

 static const U nr_oa_idx[2]={10U,11U},nr_ov_idx[2]={20U,21U};
 int rc=0;
 for(U k=0;k<2U;k++){
  if((rc=readmem(oa0_a+nr_oa_idx[k]*24U,tgt_oa,24U)))break;
  if((rc=writebytes(oa0_a,tgt_oa,24U)))break;
  if((rc=writehalf(cnt_as[0],1U)))break;
  if((rc=writehalf(cnt_as[1],0U)))break;
  if((rc=writehalf(cnt_as[2],0U)))break;
  if((rc=writeword(g_md->poc_rat_manual,32U)))break;
  U mval=(orig_man&0xff0000ffU)|0x00010000U;
  if((rc=writeword(g_md->mmrfc_mrx_iq_cal,mval)))break;
  unsigned char m24[24]={0};w32(m24+20U,0x18d82U);
  if((rc=writebytes(g_md->mmrfc_cal_bitmap,m24,24U)))break;
  w32(pl54+8U,32U);
  struct response r;
  if((rc=native_command(54U,pl54,12U,0,0,&r)))break;
  if((rc=readmem(g_md->mmrfc_det_tx_done,done,170U)))break;
  if(!done[nr_ov_idx[k]]){rc=-389;break;}
 }
 int rr=writebytes(oa0_a,orig_oa0,24U);
 for(U i=0;i<3U;i++)if(writebytes(cnt_as[i],orig_cnts[i],2U))rr=-1;
 if(writeword(g_md->poc_rat_manual,orig_rat))rr=-1;
 if(writeword(g_md->mmrfc_mrx_iq_cal,orig_man))rr=-1;
 if(writebytes(g_md->mmrfc_cal_bitmap,orig_masks,24U))rr=-1;
 if(rc)return rc;
 return rr?-390:0;
}

static int tx_apply_and_nr_poc(void){
 /* 1. Snapshot live N=10 NR TPC arrays */
 U nl1_cnt=0;
 TRY(readword(g_md->tpc_cache_item_sz+4U,&nl1_cnt));
 if(nl1_cnt!=10U)return -391;
 for(U i=0;i<7U;i++){
  TRY(readword(g_md->nl1_tpc_ptrs[i],&nl1_tpc_old_ptrs[i]));
  if(!heap(nl1_tpc_old_ptrs[i])||(nl1_tpc_old_ptrs[i]&15U))return -392;
  TRY(readmem(nl1_tpc_old_ptrs[i],nl1_tpc_old_snap+nl1_tpc_offs[i],10U*nl1_tpc_strides[i]));
 }

 /* 2. Detach TX maps for n41 (cal 7), n1 (cal 12), n8 (cal 13), clear nl1_tpc_a_gap guard, allocate N=12 */
 unsigned char map[42];
 memset(map,0,sizeof(map));w16(map,41U);TRY(writebytes(ADDR_TX_MAP,map,42U));
 w16(map,1U);TRY(writebytes(ADDR_TX_MAP_BASE+12U*42U,map,42U));
 w16(map,8U);TRY(writebytes(ADDR_TX_MAP_BASE+13U*42U,map,42U));

 TRY(writeword(g_md->nl1_tpc_ptrs[0],0U));
 TRY(send_nr_tx_ft106_all());

 TRY(readword(g_md->tpc_cache_item_sz+4U,&nl1_cnt));
 if(nl1_cnt!=12U)return -393;
 for(U i=0;i<7U;i++){
  TRY(readword(g_md->nl1_tpc_ptrs[i],&nl1_tpc_new_ptrs[i]));
  if(!heap(nl1_tpc_new_ptrs[i])||(nl1_tpc_new_ptrs[i]&15U)||nl1_tpc_new_ptrs[i]==nl1_tpc_old_ptrs[i])return -394;
  TRY(zero_large(nl1_tpc_new_ptrs[i],12U*nl1_tpc_strides[i]));
 }
 TRY(send_nr_tx_ft106_all());
 TRY(migrate_nr_tpc_old_rows());

 /* 3. Run NR POC 54 for n1 (overall 20) & n8 (overall 21), then final FT106 + migrate_old */
 TRY(run_nr_poc_n1_n8());
 TRY(send_nr_tx_ft106_all());
 TRY(migrate_nr_tpc_old_rows());

 /* 4. Verify n41, n1, and n8 TX maps & normal pool records via FT107 + RAM readback */
 struct response r;unsigned char *p;U n=0;
 TRY(readmem(ADDR_TX_MAP,map,42U));if(r16(map)!=41U)return -220;
 for(U i=0;i<pr.ntx;i++){
  U index=r16(map+2U+2U*pr.tx[i].column);if(!index||index>=276U)return -221;
  nr_request();req[6]=1U;w16(pdu+0x100U,4U);w16(pdu+0x102U,7U);w32(pdu+0x104U,pr.tx[i].bw);TRY(call(107U,0x538U,&r,1));
  TRY(get_pdu(&r,&p,&n));if(n<0x538U+452U||memcmp(p+0x538U,pr.tx[i].data,452U))return -222;
  TRY(readmem(ADDR_TX_POOL+452U*index,scratch,452U));if(memcmp(scratch,pr.tx[i].data,452U))return -223;
  ac.txidx[i]=index;memcpy(ac.tx[i],scratch,452U);
 }
 TRY(readmem(ADDR_TX_MAP_BASE+12U*42U,map,42U));if(r16(map)!=1U)return -395;
 ac.txidx_n1=r16(map+2U);if(!ac.txidx_n1||ac.txidx_n1>=276U)return -395;
 TRY(readmem(ADDR_TX_POOL+452U*ac.txidx_n1,scratch,452U));if(memcmp(scratch,src_tx_n1,452U))return -395;
 memcpy(ac.tx_n1,src_tx_n1,452U);

 TRY(readmem(ADDR_TX_MAP_BASE+13U*42U,map,42U));if(r16(map)!=8U)return -396;
 ac.txidx_n8=r16(map+2U);if(!ac.txidx_n8||ac.txidx_n8>=276U)return -396;
 TRY(readmem(ADDR_TX_POOL+452U*ac.txidx_n8,scratch,452U));if(memcmp(scratch,src_tx_n8,452U))return -396;
 memcpy(ac.tx_n8,src_tx_n8,452U);
 return 0;
}

static int meta_pool(U pages[6]){
 U root,flag;TRY(readword(ADDR_META_POOL,&root));TRY(readword(ADDR_META_SET,&flag));flag&=255;
 if(!root){if(flag)return -224;nr_request();struct response r;TRY(call(217,0x538,&r,0));TRY(readword(ADDR_META_POOL,&root));TRY(readword(ADDR_META_SET,&flag));flag&=255;}
 if(!heap(root)||flag!=1)return -225;unsigned char b[24];TRY(readmem(root,b,24));for(U i=0;i<6;i++){pages[i]=r32(b+4*i);if(!heap(pages[i]))return -226;}return 0;
}
static void meta_csif(const unsigned char m[804],unsigned char c[804]){
 memset(c,0,804);memcpy(c,m,68);memcpy(c+788,m+788,16);
 for(U row=0;row<20;row++){U d=68+row*36,b=708+row*4;memcpy(c+d,m+b+2,2);memcpy(c+d+18,m+b,2);
  for(U f=0;f<16;f++){U s=68+f*40+row*2;c[d+2+f]=m[s+1];c[d+20+f]=m[s];}}
}
static void meta_nv(const unsigned char m[804],unsigned char out[1364]){
 memset(out,0,1364);memcpy(out,m,68);memcpy(out+1348,m+788,16);
 for(U f=0;f<16;f++){if(!r32(m+4+4*f))break;for(U row=0;row<20;row++)for(U co=0;co<2;co++)w16(out+68+f*80+row*4+2*co,r16(m+708+row*4+2*co)+2*m[68+f*40+row*2+co]);}
}
static void nv_to_meta(const unsigned char src[1364],unsigned char m[804]){
 memset(m,0,804);memcpy(m,src,68);memcpy(m+788,src+1348,16);
 for(U k=0;k<40;k++){
  int low=32767;
  for(U f=0;f<16;f++){if(!r32(src+4+4*f))break;int v=(short)r16(src+68+f*80+2*k);if(v<low)low=v;}
  w16(m+708+2*k,(U)low);
  for(U f=0;f<16;f++){if(!r32(src+4+4*f))break;int v=(short)r16(src+68+f*80+2*k);m[68+f*40+k]=(unsigned char)((v-low)/2);}
 }
}
static int derive_tx(const unsigned char source[452],const unsigned char axis[152],unsigned char out[452]){
 U sx[15],dx[15];if(r16(source)!=77||r16(axis)!=78)return -280;
 for(U i=0;i<15;i++){sx[i]=r32(source+92+4*i);dx[i]=r32(axis+92+4*i);if(!sx[i]||!dx[i]||(i&&(sx[i]<=sx[i-1]||dx[i]<=dx[i-1])))return -281;}
 memcpy(out,axis,152);memset(out+152,0,300);
 for(U j=0;j<15;j++){
  U lo=0,hi=0,f=dx[j];
  if(f<=sx[0])lo=hi=0;else if(f>=sx[14])lo=hi=14;
  else {while(lo<14&&sx[lo+1]<=f)lo++;if(lo==14)lo=13;hi=lo+1;}
  for(U k=0;k<10;k++){
   long long v=(short)r16(source+152+lo*20+2*k),q=v;
   if(lo!=hi){long long den=(long long)sx[hi]-sx[lo],num=v*den+((long long)(short)r16(source+152+hi*20+2*k)-v)*((long long)f-sx[lo]);q=floor_div(2*num+den,2*den);}
   if(q < -32768 || q > 32767)return -282;w16(out+152+j*20+2*k,(U)q);
  }
 }
 return 0;
}
static int validate_rx(const unsigned char *source,const unsigned char *expanded,const unsigned char *meta,const unsigned char *csif){
 unsigned char expected[1364];if(memcmp(source,expanded,68)||memcmp(source,meta,68)||memcmp(source,csif,68)||memcmp(source+1348,expanded+1348,16)||memcmp(source+1348,meta+788,16))return -227;
 meta_nv(meta,expected);if(memcmp(expected,expanded,1364))return -228;
 for(U i=68;i<1348;i+=2){int a=(short)r16(source+i),b=(short)r16(expanded+i),delta=a-b;if(delta!=0&&delta!=1)return -229;}
 meta_csif(meta,expected);if(memcmp(expected,csif,804)||zero(meta+68,720)||zero(csif+68,720))return -230;return 0;
}

static int tx_slot_used_by_ac(U s){
 for(U i=0;i<ac.ntx;i++)if(ac.txidx[i]==s)return 1;
 if(ac.txidx_n1==s||ac.txidx_n8==s)return 1;
 return 0;
}

static int apply_n78_cal(int check_only){
 U root,pool,mpool=0,mflag=0,pages[6]={0};
 TRY(readword(ADDR_FR1_PTR,&root));if(!heap(root))return -283;TRY(readword(root,&pool));if(!heap(pool))return -283;
 TRY(readword(ADDR_META_POOL,&mpool));TRY(readword(ADDR_META_SET,&mflag));mflag&=255;
 if(heap(mpool)&&mflag==1){unsigned char b[24];TRY(readmem(mpool,b,24));for(U i=0;i<6;i++)pages[i]=r32(b+4*i);}
 for(U i=0;i<2;i++){
  unsigned char map[10],ax[68],out78[1364],exp78[1364],meta78[804],csif78[804];U n=0;
  TRY(readmem(ADDR_RX_MAP+(9+i)*10,map,10));U rec=r16(map+2);
  if(r16(map)!=78||!rec||rec>=228||!zero(map+4,6))return -284;
  TRY(nv_read(57348,5+i,nvbuf,&n));if(n!=1364||r16(nvbuf)!=77)return -285;
  TRY(readmem(pool+rec*832,ax,68));memcpy(nvbuf,ax,4);
  TRY(derive_rx(nvbuf,ax,out78));nv_to_meta(out78,meta78);meta_nv(meta78,exp78);meta_csif(meta78,csif78);
  TRY(validate_rx(out78,exp78,meta78,csif78));
  if(!check_only){
   TRY(writebytes(pool+rec*832,csif78,804));
   if(heap(pages[rec/45]))TRY(writebytes(pages[rec/45]+(rec%45)*804,meta78,804));
  }
  TRY(readmem(pool+rec*832,scratch,804));if(memcmp(scratch,csif78,804))return -286;
 }
 static const U d_r1[5]={27,28,29,30,31},t_r1_def[5]={34,35,36,37,38};
 static const U d_r2[5]={12,13,14,15,16},t_r2_def[5]={39,40,41,51,52};
 U t_r1[5],t_r2[5],spare=240U;
 for(U b=0;b<5U;b++){
  t_r1[b]=t_r1_def[b];
  if(tx_slot_used_by_ac(t_r1[b])){while(spare<275U&&tx_slot_used_by_ac(spare))spare++;t_r1[b]=spare++;}
 }
 for(U b=0;b<5U;b++){
  t_r2[b]=t_r2_def[b];
  if(tx_slot_used_by_ac(t_r2[b])){while(spare<275U&&tx_slot_used_by_ac(spare))spare++;t_r2[b]=spare++;}
 }
 if(!check_only){
  printf("TX_POOL_MAP: n41=[%u,%u] n1=%u n8=%u n78_r2=[%u,%u,%u,%u,%u]\n",
   ac.ntx>0?ac.txidx[0]:0U,ac.ntx>1?ac.txidx[1]:0U,ac.txidx_n1,ac.txidx_n8,
   t_r2[0],t_r2[1],t_r2[2],t_r2[3],t_r2[4]);
 }
 unsigned char ax_tx[152],donor[452],out_tx[452],m1[42],m2[42];
 TRY(readmem(ADDR_TX_POOL+452*34,ax_tx,152));
 memset(m1,0,42);memset(m2,0,42);w16(m1,78);w16(m2,78);
 for(U b=0;b<5;b++){
  w16(m1+2+2*b,t_r1[b]);w16(m2+2+2*b,t_r2[b]);
  TRY(readmem(ADDR_TX_POOL+452*d_r1[b],donor,452));TRY(derive_tx(donor,ax_tx,out_tx));
  if(!check_only)TRY(writebytes(ADDR_TX_POOL+452*t_r1[b],out_tx,452));
  TRY(readmem(ADDR_TX_POOL+452*t_r1[b],scratch,452));if(memcmp(scratch,out_tx,452))return -287;
  TRY(readmem(ADDR_TX_POOL+452*d_r2[b],donor,452));TRY(derive_tx(donor,ax_tx,out_tx));
  if(!check_only)TRY(writebytes(ADDR_TX_POOL+452*t_r2[b],out_tx,452));
  TRY(readmem(ADDR_TX_POOL+452*t_r2[b],scratch,452));if(memcmp(scratch,out_tx,452))return -288;
 }
 if(!check_only){TRY(writebytes(ADDR_TX_MAP+42*1,m1,42));TRY(writebytes(ADDR_TX_MAP+42*2,m2,42));}
 TRY(readmem(ADDR_TX_MAP+42*1,scratch,42));if(memcmp(scratch,m1,42))return -289;
 TRY(readmem(ADDR_TX_MAP+42*2,scratch,42));if(memcmp(scratch,m2,42))return -290;
 return 0;
}

static int rx_apply(void){
 U pages[6];TRY(meta_pool(pages));
 static const U rx_cals[5]  = { 7U, 8U, 11U, 12U, 13U };
 static const U rx_bands[5] = { 41U, 41U, 1U, 1U, 8U };
 const unsigned char *rx_srcs[5] = { src_rx[0], src_rx[1], src_rx_n18[0], src_rx_n18[1], src_rx_n18[2] };
 unsigned char map[10];
 for(U i=0;i<5U;i++){memset(map,0,10U);w16(map,rx_bands[i]);TRY(writebytes(ADDR_RX_MAP+rx_cals[i]*10U,map,10U));}

 nr_request();w16(req+6U,5U);w16(req+8U,20U);
 for(U i=0;i<5U;i++){
  w16(pdu+4U*i,1U);w16(pdu+4U*i+2U,rx_cals[i]);
  memcpy(pdu+20U+1364U*i,rx_srcs[i],1364U);
 }
 struct response r;TRY(call(106U,20U+5U*1364U,&r,1));
 U root,pool;TRY(readword(ADDR_FR1_PTR,&root));if(!heap(root))return -231;TRY(readword(root,&pool));if(!heap(pool))return -231;
 for(U i=0;i<5U;i++){
  unsigned char meta[804],csif[832];
  TRY(readmem(ADDR_RX_MAP+rx_cals[i]*10U,map,10U));U rec=r16(map+2U);
  if(r16(map)!=rx_bands[i]||!rec||rec>=228U||!zero(map+4U,6U))return -232;
  TRY(readmem(pages[rec/45U]+(rec%45U)*804U,meta,804U));TRY(readmem(pool+rec*832U,csif,832U));
  nr_request();req[4]=1U;w16(pdu,2U);w16(pdu+2U,rx_cals[i]);TRY(call(107U,0x538U,&r,1));
  unsigned char *expanded;U n;TRY(get_pdu(&r,&expanded,&n));if(n<0x538U+1364U)return -233;
  TRY(validate_rx(rx_srcs[i],expanded+0x538U,meta,csif));
  ac.rxidx[i]=rec;memcpy(ac.csif[i],csif,804U);
 }
 return apply_n78_cal(0);
}

static int verify_normal(void){
 TRY(lifetime_check());
 for(U i=0;i<ROOT_PAIRS*2U;i+=2U){
  U v=0;
  if(ac.roots[i]==g_md->oa_tbl+0x2a17cU||ac.roots[i]==g_md->usage_head+52U||ac.roots[i]==g_md->usage_head+60U){
   unsigned char hb[2];TRY(readmem(ac.roots[i],hb,2U));v=r16(hb);
  }else TRY(readword(ac.roots[i],&v));
  if(v!=ac.roots[i+1U])return -234;
 }
 unsigned char map[42];TRY(readmem(ADDR_TX_MAP,map,42U));if(r16(map)!=41U)return -235;
 for(U i=0;i<ac.ntx;i++){
  if(r16(map+2U+2U*pr.tx[i].column)!=ac.txidx[i])return -236;
  TRY(readmem(ADDR_TX_POOL+452U*ac.txidx[i],scratch,452U));
  if(memcmp(scratch,ac.tx[i],452U)){FAIL_DETAIL("rc=-237 kind=n41 i=%u idx=%u got0=0x%08x exp0=0x%08x",i,ac.txidx[i],r32(scratch),r32(ac.tx[i]));return -237;}
 }
 TRY(readmem(ADDR_TX_MAP_BASE+12U*42U,map,42U));if(r16(map)!=1U||r16(map+2U)!=ac.txidx_n1)return -236;
 TRY(readmem(ADDR_TX_POOL+452U*ac.txidx_n1,scratch,452U));
 if(memcmp(scratch,ac.tx_n1,452U)){FAIL_DETAIL("rc=-237 kind=n1 idx=%u got0=0x%08x exp0=0x%08x",ac.txidx_n1,r32(scratch),r32(ac.tx_n1));return -237;}
 TRY(readmem(ADDR_TX_MAP_BASE+13U*42U,map,42U));if(r16(map)!=8U||r16(map+2U)!=ac.txidx_n8)return -236;
 TRY(readmem(ADDR_TX_POOL+452U*ac.txidx_n8,scratch,452U));
 if(memcmp(scratch,ac.tx_n8,452U)){FAIL_DETAIL("rc=-237 kind=n8 idx=%u got0=0x%08x exp0=0x%08x",ac.txidx_n8,r32(scratch),r32(ac.tx_n8));return -237;}

 U root,pool;TRY(readword(ADDR_FR1_PTR,&root));if(!heap(root))return -238;TRY(readword(root,&pool));if(!heap(pool))return -238;
 static const U rx_cals[5]  = { 7U, 8U, 11U, 12U, 13U };
 static const U rx_bands[5] = { 41U, 41U, 1U, 1U, 8U };
 for(U i=0;i<5U;i++){
  TRY(readmem(ADDR_RX_MAP+rx_cals[i]*10U,map,10U));
  if(r16(map)!=rx_bands[i]||r16(map+2U)!=ac.rxidx[i]||!zero(map+4U,6U))return -239;
  TRY(readmem(pool+832U*ac.rxidx[i],scratch,804U));if(memcmp(scratch,ac.csif[i],804U))return -240;
 }
 return apply_n78_cal(1);
}

static int refresh_ca_runtime(void){
 TRY(apply_n78_cal(0));
 unsigned char sa_hdr[36];TRY(readmem(g_md->probe_nv0+0xf8d4U,sa_hdr,36U));
 if(!zero(sa_hdr,36U)){memset(sa_hdr,0,36U);TRY(writebytes(g_md->probe_nv0+0xf8d4U,sa_hdr,36U));}
 TRY(writeword(ADDR_CA_PLMN_CACHE,0U));
 TRY(writeword(ADDR_CA_FORCE_RECALC,1U));
 TRY(writeword(ADDR_CA_ABORTED,1U));
 U recalc;TRY(readword(ADDR_CA_RECALC,&recalc));TRY(writeword(ADDR_CA_RECALC,recalc|1U));
 return 0;
}
