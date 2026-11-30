/* Native CCCI/GP transport with dual-modem profile support (V109.P23 & V86.P56).
 * Supports both hardware AArch64 libccci.so and SIM_HOST_TEST offline verification. */
typedef unsigned int U;
typedef unsigned long Z;
extern int printf(const char *, ...), snprintf(char *, Z, const char *, ...);
extern int strcmp(const char *, const char *), memcmp(const void *, const void *, Z);
extern void *memcpy(void *, const void *, Z), *memset(void *, int, Z);
extern Z strtoul(const char *, char **, int);
extern void *fopen(const char *, const char *);
extern Z fread(void *, Z, Z, void *), fwrite(const void *, Z, Z, void *);
extern int fclose(void *), usleep(U);
extern U alarm(U);
extern int ccci_ccb_register(int,int), ccci_ccb_unregister(void);
struct config { U header, dl_page, ul_page, dl_buffer, ul_buffer; };
extern int ccci_ccb_get_config(int,int,U,struct config *);
extern unsigned char *ccci_ccb_write_alloc(U);
extern int ccci_ccb_write_done(U,unsigned char *,U);
extern int ccci_ccb_read_get(U,unsigned char **,U *),ccci_ccb_read_done(U);

#include "md_profiles.inc"

#define CAP 69632U
static unsigned char tx[CAP] __attribute__((aligned(8)));
static unsigned char rx[CAP] __attribute__((aligned(8)));
static unsigned char loc[2016], peer[64000];
static U serial=0xd100,ul_page;
struct response { unsigned char *local,*peer; U ll,pl; };
static U r16(const unsigned char *p){return p[0]|((U)p[1]<<8);}
static U r32(const unsigned char *p){return r16(p)|(r16(p+2)<<16);}
static void w16(unsigned char *p,U v){p[0]=(unsigned char)v;p[1]=(unsigned char)(v>>8);}
static void w32(unsigned char *p,U v){w16(p,v);w16(p+2,v>>16);}
static int load(const char *path,unsigned char *p,U cap,U *n){
 void *f=fopen(path,"rb");if(!f)return -1;
 *n=(U)fread(p,1,cap,f);unsigned char x;int extra=fread(&x,1,1,f)!=0;fclose(f);
 return extra?-2:0;
}
static int save(const char *path,const void *p,U n){
 void *f=fopen(path,"wb");if(!f)return -1;U k=(U)fwrite(p,1,n,f);int rc=fclose(f);return k==n&&!rc?0:-2;
}
static U make_frame(const unsigned char *l,U ll,const unsigned char *p,U pl){
 U body=20+ll+pl,total=body+16;if(body>65535||total+8>CAP)return 0;
 memset(tx,0,(total+7)&~7U);w32(tx,0xe5cfdbac);tx[4]=0x40;tx[5]=1;w16(tx+6,body);
 w32(tx+8,15);w32(tx+12,989);w32(tx+16,8);w32(tx+20,0x2044);
 w16(tx+24,ll);w16(tx+26,pl);memcpy(tx+28,l,ll);if(pl)memcpy(tx+28+ll,p,pl);
 U tail=body+8,sum=0;w16(tx+tail,0xff00);w16(tx+tail+2,4);
 for(U i=8;i<tail;i++)sum+=tx[i];tx[tail+6]=(unsigned char)sum;sum=0;
 for(U i=4;i<8;i++)sum+=tx[i];tx[tail+7]=(unsigned char)sum;return total;
}
static int exchange(U ll,U pl,struct response *res){
 U token=r16(loc+4),id=r16(loc+6),total=make_frame(loc,ll,peer,pl);
 if(!total||total>ul_page)return -10;
 unsigned char *p=ccci_ccb_write_alloc(0);if(!p)return -11;
 /* CCB requires naturally aligned 64-bit accesses; never memcpy this mapping. */
 for(U i=0;i<(total+7)/8;i++)((volatile Z *)p)[i]=((Z *)tx)[i];
 if(ccci_ccb_write_done(0,p,total)<0)return -12;
 for(U tick=0;tick<40000;tick++){
  unsigned char *q=0;U n=0;int rc=ccci_ccb_read_get(0,&q,&n);
  if(rc>=0&&q&&n){
   if(n+8>CAP){ccci_ccb_read_done(0);return -13;}
   for(U i=0;i<(n+7)/8;i++)((Z *)rx)[i]=((volatile Z *)q)[i];
   ccci_ccb_read_done(0);
   if(n<40||r32(rx)!=0xe5cfdbac||rx[4]!=0x20||rx[5]!=9||r16(rx+36)!=token||r16(rx+38)!=id+1)continue;
   U a=r16(rx+28),b=r16(rx+30);
   if(n!=12+r16(rx+6)||32+a+b>n||a<8)return -14;
   res->local=rx+32;res->ll=a;res->peer=rx+32+a;res->pl=b;return 0;
  }
  usleep(1000);
 }
 return -15;
}
static void init(U id,U len){memset(loc,0,sizeof(loc));loc[0]=1;w16(loc+2,len);w16(loc+4,serial++);w16(loc+6,id);}
static U peer_pdu(const unsigned char *p,U n){w16(peer,n);peer[2]=1;peer[3]=0;w16(peer+4,0);w16(peer+6,0);if(n)memcpy(peer+8,p,n);return n+8;}
static int get_pdu(struct response *r,unsigned char **p,U *n){
 if(r->pl<8)return -16;*n=r16(r->peer);U start=8+r16(r->peer+4);
 if(start+*n+r16(r->peer+6)>r->pl)return -17;*p=r->peer+start;return 0;
}
static int native_confirm(struct response *r,U op,int detail){
 if(r->ll<16||r32(r->local+8)!=op||r32(r->local+12)!=1)return -18;
 if(detail&&(r->ll<17||r->local[16]!=1))return -19;return 0;
}
static U lifetime_armed,lifetime_lost,lifetime_old;
#define LIFETIME_ADDR   (g_md->lifetime_addr)
#define LIFETIME_COOKIE 0x46423233U /* "FB23" Full-Band + CA-232 */
static int gp(U n,const U *addresses,U *values,int write){
 if(write&&!g_md)return -299;
 if(write&&lifetime_armed){U a=LIFETIME_ADDR,v;int z=gp(1,&a,&v,0);if(z||v!=LIFETIME_COOKIE){lifetime_lost=1;return -151;}}
 if(!n||n>64)return -20;init(95,2016);w32(loc+8,0x7ffff004);
 memset(peer,0,776);w16(peer,768);peer[2]=1;
 for(U i=0;i<n;i++){
  if(addresses[i]&3)return -21;U o=8+i*12;peer[o]=1;peer[o+1]=write?0:1;
  w32(peer+o+4,addresses[i]);w32(peer+o+8,write?values[i]:0);
 }
 struct response r;int rc=exchange(2016,776,&r);if(rc)return rc;
 if((rc=native_confirm(&r,0x7ffff004,0)))return rc;
 unsigned char *p;U len;if((rc=get_pdu(&r,&p,&len)))return rc;if(len!=768)return -22;
 for(U i=0;i<n;i++){U o=i*12;if(p[o]!=1||p[o+1]!=(write?0:1)||r32(p+o+4)!=addresses[i])return -23;if(!write)values[i]=r32(p+o+8);}
 return 0;
}
static int gp_write_verify(U n,U *a,U *v){U actual[64];int rc=gp(n,a,v,1);if(!rc)rc=gp(n,a,actual,0);if(!rc&&memcmp(v,actual,n*4))rc=-24;return rc;}
static int lifetime_check(void){if(lifetime_lost)return -151;if(!lifetime_armed)return 0;U a=LIFETIME_ADDR,v;int rc=gp(1,&a,&v,0);if(rc||v!=LIFETIME_COOKIE){lifetime_lost=1;return -151;}return 0;}
static int lifetime_arm(void){U a=LIFETIME_ADDR,v=LIFETIME_COOKIE;int rc=gp(1,&a,&lifetime_old,0);if(!rc)rc=gp_write_verify(1,&a,&v);if(rc){lifetime_lost=1;return rc;}lifetime_armed=1;return 0;}
static int lifetime_release(void){int rc=lifetime_check();if(rc)return rc;U a=LIFETIME_ADDR;lifetime_armed=0;rc=gp_write_verify(1,&a,&lifetime_old);if(rc)lifetime_lost=1;return rc;}
static int native_command(U opcode,const unsigned char *payload,U payload_n,const unsigned char *pdu,U pdu_n,struct response *r){
 if(payload_n>2004||pdu_n>sizeof(peer)-8)return -25;
 if(opcode!=99&&opcode!=96&&lifetime_check())return -151;
 init(95,2016);w32(loc+8,opcode);if(payload_n)memcpy(loc+12,payload,payload_n);
 U pl=pdu_n?peer_pdu(pdu,pdu_n):0;int rc=exchange(2016,pl,r);if(rc)return rc;
 if(opcode==54){
  unsigned char *result;U n;
  if(r->ll<16||r32(r->local+8)!=54||r32(r->local+12)!=0||r->pl!=60076)return -18;
  if((rc=get_pdu(r,&result,&n)))return rc;
  return n==60068?0:-18;
 }
 return native_confirm(r,opcode,0);
}
static int nv_read(U lid,U rec,unsigned char *data,U *size){
 init(22,18);w16(loc+8,lid);w16(loc+10,rec);struct response r;int rc=exchange(18,0,&r);
 if(rc)return rc;if(r.ll<13||r16(r.local+8)!=lid||r16(r.local+10)!=rec||r.local[12])return -30;
 unsigned char *p;if((rc=get_pdu(&r,&p,size)))return rc;if(*size>64000)return -31;memcpy(data,p,*size);return 0;
}
static int nv_write(U lid,U rec,const unsigned char *data,U size){
 if(lifetime_check())return -151;
 init(24,14);w16(loc+8,lid);w16(loc+10,rec);loc[12]=1;
 U pl=peer_pdu(data,size);struct response r;int rc=exchange(14,pl,&r);
 if(rc)return rc;return r.ll>=13&&r16(r.local+8)==lid&&r16(r.local+10)==rec&&!r.local[12]?0:-32;
}
