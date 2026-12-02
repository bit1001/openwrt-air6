/* Multi-version (V109.P23 & V86.P56) Full-Band (LTE B3+B28 + NR n1+n8+n41 + CA-232 + MML1) native runner. */
#include "transport.inc"
#include "n41_core.inc"
extern void *popen(const char *,const char *);
extern int pclose(void *),mkdir(const char *,U);
extern char *strstr(const char *,const char *);
static char state[384];
static int record(const char *name,const void *p,U n){char path[512];snprintf(path,sizeof(path),"%s/%s",state,name);return save(path,p,n);}
static int read_record(const char *name,void *p,U cap,U *n){char path[512];snprintf(path,sizeof(path),"%s/%s",state,name);return load(path,p,cap,n);}

#ifdef SIM_HOST_TEST
extern int sim_at_dispatch(const char *command,char *reply,U cap);
static int at(const char *command,char *reply,U cap){return sim_at_dispatch(command,reply,cap);}
#else
static int at(const char *command,char *reply,U cap){
 char shell[384];
 snprintf(shell,sizeof(shell),
  "mipc_wan_cli --at_cmd '%s' & p=$!; (sleep 12; kill -9 $p 2>/dev/null) </dev/null >/dev/null 2>&1 & w=$!; wait $p; r=$?; kill $w 2>/dev/null; exit $r",
  command);
 void *f=popen(shell,"r");if(!f)return -250;
 U n=(U)fread(reply,1,cap-1,f);reply[n]=0;int status=pclose(f);printf("AT %s %s",command,reply);
 return !status&&strstr(reply,"OK")?0:-251;
}
#endif

static int require_rf_off(void){char b[1024];TRY(at("AT+CFUN?",b,sizeof(b)));return strstr(b,"+CFUN: 0")?0:-252;}
static int meta_mode(int enable){char b[1024];TRY(at(enable?"AT+EMETACFG=1":"AT+EMETACFG=0",b,sizeof(b)));U stateword;TRY(readword(ADDR_BOOT_MODE,&stateword));return (stateword&255)==(enable?0U:1U)?0:-253;}
static int boot_save(void){
#ifdef SIM_HOST_TEST
 const char bid[]="sim-boot-0000-1111\n";return record("ap_boot_id",bid,sizeof(bid)-1);
#else
 unsigned char b[64];U n;TRY(load("/proc/sys/kernel/random/boot_id",b,64,&n));return record("ap_boot_id",b,n);
#endif
}
static int boot_check(void){
#ifdef SIM_HOST_TEST
 unsigned char b[64];U bn;TRY(read_record("ap_boot_id",b,64,&bn));return bn>0?0:-254;
#else
 unsigned char a[64],b[64];U an,bn;TRY(load("/proc/sys/kernel/random/boot_id",a,64,&an));TRY(read_record("ap_boot_id",b,64,&bn));return an==bn&&!memcmp(a,b,an)?0:-254;
#endif
}
static char cls_ch(U c){return c==0U?'A':(c==1U?'B':(c==2U?'C':(c==3U?'D':(c==17U?'-':'?'))));}
static const char *srs_str(U m){return m==2U?"2T4R":(m==1U?"1T4R":"-");}

/* Refresh NL1_RFD_Get_Band_Support_Mask cache & sync NR hardware mask to MRS
 * (supports both V109.P23 +0x2c00 and V86.P56 +0x2e80 with signature check so unrelated RAM is never touched) */
static int refresh_nr_supported_mask_and_mrs(void){
 unsigned char z128[128]={0},m128[128]={0},cur[16]={0},flg=0;
 char reply[1024];
 U sb_cnt=0;{unsigned char hb[2];TRY(readmem(g_md->nr_sb_cfg_num,hb,2U));sb_cnt=r16(hb);}
 if(sb_cnt!=8U)return -397;
 TRY(writebytes(g_md->nr_band_mask_buf,z128,128U));
 TRY(writebyte(g_md->nr_band_mask_flag,0U));
 TRY(at("AT+EPBSEH=?",reply,sizeof(reply)));
 TRY(readmem(g_md->nr_band_mask_buf,m128,128U));
 TRY(readmem(g_md->nr_band_mask_flag,&flg,1U));
 /* Expected word0=0x08000085 (n1,n3,n8,n28), word1=0x00000100 (n41), word2=0x00007000 (n77,n78,n79) */
 if(flg!=1U||r32(m128+0U)!=0x08000085U||r32(m128+4U)!=0x00000100U||r32(m128+8U)!=0x00007000U)return -398;
 static const U cand_offs[2] = { 0x2c00U, 0x2e80U };
 U found_off=0U;
 for(U ci=0;ci<2U;ci++){
  U a=g_md->mrs_context+cand_offs[ci];
  if(!readmem(a,cur,16U)){
   U w0=r32(cur),w1=r32(cur+4U),w2=r32(cur+8U);
   if((w0==0x08000004U||w0==0x08000085U)&&w1==0x00000100U&&w2==0x00007000U){
    found_off=cand_offs[ci];
    break;
   }
  }
 }
 if(!found_off){
  unsigned char sb[2048];
  for(U off=0x2a00U;off<0x3400U&&!found_off;off+=2048U){
   if(!readmem(g_md->mrs_context+off,sb,2048U)){
    for(U k=0;k+12U<=2048U;k+=4U){
     U w0=r32(sb+k),w1=r32(sb+k+4U),w2=r32(sb+k+8U);
     if(w0==0x08000004U&&w1==0x00000100U&&w2==0x00007000U){
      found_off=off+k;
      break;
     }
    }
   }
  }
 }
 if(!found_off)return -399;
 printf("MRS_NR_MASK_SYNC: off=0x%04x addr=0x%08x\n",found_off,g_md->mrs_context+found_off);
 for(U sim=0;sim<2U;sim++){
  U a=g_md->mrs_context+sim*0xa13cU+found_off;
  if(!readmem(a,cur,16U)){
   U w0=r32(cur),w1=r32(cur+4U),w2=r32(cur+8U);
   if((w0==0x08000004U||w0==0x08000085U)&&w1==0x00000100U&&w2==0x00007000U){
    TRY(writebytes(a,m128,16U));
   }
  }
 }
 return 0;
}

static int check_native_rom(void){
 TRY(detect_modem_profile());
 U sku=0,fe_root=0;unsigned char fb[56],lcnt=0,ncnt_b[2]={0};
 TRY(readword(ADDR_CDF_COMMON+0x28U,&sku));if(!valid_ptr(sku))return -350;
 TRY(readword(sku,&fe_root));if(!valid_ptr(fe_root))return -350;
 TRY(readmem(fe_root,fb,56U));
 TRY(readmem(g_md->lte_sb_cfg_num,&lcnt,1U));
 TRY(readmem(g_md->nr_sb_cfg_num,ncnt_b,2U));
 U lfe=r32(fb+40U),nfe=r32(fb+48U),nsb=r16(ncnt_b);
 if(lfe==10U&&nfe==22U&&(U)lcnt==6U&&nsb==8U&&fe_root>=0x60000000U&&fe_root<0x70000000U){
  printf("NATIVE_FULLBAND_ROM profile=%s fe_root=0x%08x lte_fe=%u nr_fe=%u lte_sb=%u nr_sb=%u\n",
   g_md->name,fe_root,lfe,nfe,(U)lcnt,nsb);
  return 0;
 }
 return -1;
}

static int probe_readonly(const char *profile_path){
 TRY(detect_modem_profile());
 TRY(read_profile(profile_path));
 U mode,cookie,lmask;unsigned char lcnt=0,ncnt_b[2]={0},rfic_b[4]={0};
 TRY(readword(ADDR_BOOT_MODE,&mode));TRY(readword(LIFETIME_ADDR,&cookie));
 TRY(readmem(g_md->lte_sb_cfg_num,&lcnt,1U));TRY(readword(g_md->lte_mask_buffer,&lmask));
 TRY(readmem(g_md->nr_sb_cfg_num,ncnt_b,2U));TRY(readmem(g_md->rfic_overall_cnt,rfic_b,4U));
 printf("PROBE profile=%s boot_mode=0x%02x lifetime=0x%08x lte_sb=%u(mask=0x%08x) nr_sb=%u rfic=(ov=%u,comp=%u)\n",
  g_md->name,mode&255U,cookie,(U)lcnt,lmask,r16(ncnt_b),r16(rfic_b),r16(rfic_b+2U));

 U ca_cnt,ca_grpcnt,ca_remap,ca_grp,ca_ptrs,ca_force,ca_recalc,ca_hpue,ca_srs,ca_fpwr;
 TRY(readword(ADDR_CA_COUNT,&ca_cnt));TRY(readword(ADDR_CA_GRP_COUNT,&ca_grpcnt));
 TRY(readword(ADDR_CA_REMAP,&ca_remap));TRY(readword(ADDR_CA_GROUPS,&ca_grp));
 TRY(readword(ADDR_CA_PTRS,&ca_ptrs));TRY(readword(ADDR_CA_FORCE_RECALC,&ca_force));
 TRY(readword(ADDR_CA_RECALC,&ca_recalc));TRY(readword(ADDR_CA_HPUE,&ca_hpue));
 TRY(readword(ADDR_CA_SRS,&ca_srs));TRY(readword(ADDR_CA_FPOWER,&ca_fpwr));
 printf("PROBE CA roots: cnt=0x%08x (n=%u) grpcnt=%u remap=0x%08x grp=0x%08x ptrs=0x%08x force=0x%08x recalc=0x%08x hpue=0x%08x srs=0x%08x fpwr=0x%08x\n",
  ca_cnt,ca_cnt>>16,ca_grpcnt&0xffffU,ca_remap,ca_grp,ca_ptrs,ca_force,ca_recalc,ca_hpue,ca_srs,ca_fpwr);

 unsigned char uhead[96],oa_cnts[12];
 TRY(readmem(g_md->usage_head,uhead,96U));
 TRY(readmem(g_md->oa_tbl+0x020d0U,oa_cnts+0U,2U));
 TRY(readmem(g_md->oa_tbl+0x173f8U,oa_cnts+2U,2U));
 TRY(readmem(g_md->oa_tbl+0x1afc0U,oa_cnts+4U,2U));
 TRY(readmem(g_md->oa_tbl+0x1c662U,oa_cnts+6U,2U));
 TRY(readmem(g_md->oa_tbl+0x1f884U,oa_cnts+8U,2U));
 TRY(readmem(g_md->oa_tbl+0x2a17cU,oa_cnts+10U,2U));
 printf("PROBE MML1: u4=(0x%08x,n=%u) u5=(0x%08x,n=%u) u6=(0x%08x,n=%u) u7=(0x%08x,n=%u) u8=(0x%08x,n=%u) oa=(ltx=%u,ntx=%u,rx2=%u,ncca2=%u,rx4=%u,ncca4=%u)\n",
  r32(uhead+32U),r32(uhead+36U),r32(uhead+40U),r32(uhead+44U),
  r32(uhead+48U),r16(uhead+52U),r32(uhead+56U),r16(uhead+60U),r32(uhead+64U),r16(uhead+68U),
  r16(oa_cnts+0U),r16(oa_cnts+2U),r16(oa_cnts+4U),r16(oa_cnts+6U),r16(oa_cnts+8U),r16(oa_cnts+10U));

 U p_oldpart=0,p_descptr=0,p_oldroute=0,p_oldpa=0,p_rt20=0,p_rt24=0,p_sku=0;
 if(!readword(ADDR_PART_BAND,&p_oldpart)&&!readword(ADDR_CDF_COMMON,&p_oldroute)&&!readword(ADDR_CDF_PA,&p_oldpa)){
  (void)readword(ADDR_CDF_COMMON+0x20U,&p_rt20);(void)readword(ADDR_CDF_COMMON+0x24U,&p_rt24);(void)readword(ADDR_CDF_COMMON+0x28U,&p_sku);
  printf("PROBE PART_ROOTS: part=0x%08x cdf_common=0x%08x cdf_pa=0x%08x rt20=0x%08x rt24=0x%08x sku=0x%08x\n",p_oldpart,p_oldroute,p_oldpa,p_rt20,p_rt24,p_sku);
  if(valid_ptr(p_oldpart)&&!readword(p_oldpart,&p_descptr)&&valid_ptr(p_descptr)){
   unsigned char pdesc[24],pcap[36],pca[12],pb[48];
   if(!readmem(p_descptr,pdesc,24U)){
    printf("PROBE PART_DESC: ptr=0x%08x w0=%u w1=%u w2=%u ptrs=0x%08x captrs=0x%08x\n",
     p_descptr,r32(pdesc),r32(pdesc+4),r32(pdesc+8),r32(pdesc+12),r32(pdesc+16));
    if(r32(pdesc+4)==8U&&valid_ptr(r32(pdesc+16))&&!readmem(r32(pdesc+16),pcap,36U)){
     for(U ci=0;ci<8U;ci++){
      U cap_a=r32(pcap+4U*ci);
      if(valid_ptr(cap_a)&&!readmem(cap_a,pca,12U)&&valid_ptr(r32(pca+4))&&!readmem(r32(pca+4),pb,48U)){
       printf("PROBE PART_CA[%u]: n=%u b0=(h=0x%x,b=%u,%u..%u,%u..%u,t=%u) b1=(h=0x%x,b=%u,%u..%u,%u..%u,t=%u)\n",
        ci,r32(pca),r16(pb),r16(pb+2),r32(pb+4),r32(pb+8),r32(pb+12),r32(pb+16),r32(pb+20),
        r16(pb+24),r16(pb+26),r32(pb+28),r32(pb+32),r32(pb+36),r32(pb+40),r32(pb+44));
      }
     }
    }
   }
  }
 }

 unsigned char cs[24],bl[12],cstate[320];
 TRY(readmem(g_md->probe_cap_source,cs,24U));
 TRY(readmem(g_md->probe_band_list,bl,12U));
 TRY(readmem(g_md->probe_cap_state,cstate,320U));
 U page0=r32(cstate+0x2cU),cur_pg=r32(cstate+0x30U),end_pg=r32(cstate+0x38U);
 printf("PROBE cap_state: page0=0x%08x cur_pg=0x%08x end_pg=0x%08x | src=0x%08x band_list=0x%08x_0x%08x ul_cca=0x%08x\n",
  page0,cur_pg,end_pg,r32(cs+4U),r32(bl),r32(bl+4U),r32(bl+8U));
 U pg=page0,total_r=0U,pg_guard=0U,srs_combos=0U,srs_n77=0U,srs_n78=0U,srs_n79=0U,srs_bad=0U;
 while(heap(pg)&&++pg_guard<=6U){
  U cnt=(pg==cur_pg&&end_pg>=pg&&end_pg<=pg+8800U)?(end_pg-pg)/88U:100U;
  for(U r=0;r<cnt;r++){
   unsigned char rec[88],b[4][20]={{0}};TRY(readmem(pg+r*88U,rec,88U));
   U bp=r32(rec+0x18U),tcc=rec[0x30U];if(tcc>4U)tcc=4U;
   for(U k=0;k<tcc;k++)if(heap(bp))TRY(readmem(bp+k*20U,b[k],20U));
   int has_srs=0;
   printf("PROBE comb[%3u]: type=%2u fsc=%3u tcc=%u ",total_r++,r32(rec+0x1cU),r16(rec+0x28U),tcc);
   for(U k=0;k<tcc;k++){
    U bd=r16(b[k]+0x0cU),sm=b[k][4];
    printf("%sn%u(%c/%c",k?"+":"",bd,cls_ch(b[k][0x0eU]),cls_ch(b[k][0x0fU]));
    if(sm==1U||sm==2U){
     printf(",%s",srs_str(sm));has_srs=1;
     if(bd==77U)srs_n77++;else if(bd==78U)srs_n78++;else if(bd==79U)srs_n79++;else srs_bad++;
    }
    printf(")");
   }
   if(has_srs)srs_combos++;
   printf(" flg=0x%08x\n",r32(rec+0x2cU));
  }
  if(pg==cur_pg)break;
  TRY(readword(pg+8800U,&pg));
 }
 printf("PROBE srs_summary: combos=%u n77=%u n78=%u n79=%u non_uhb_err=%u\n",srs_combos,srs_n77,srs_n78,srs_n79,srs_bad);
 printf("PROBE total_compiled_combos=%u\n",total_r);
 return 0;
}

static int apply(const char *profile_path,const char *dir){
 int rc,meta=0,dirty=0,poc_saved=0;
 TRY(detect_modem_profile());TRY(read_profile(profile_path));TRY(require_rf_off());
 U before;TRY(readword(ADDR_BOOT_MODE,&before));if((before&255U)!=1U)return -255;
 (void)mkdir(dir,0700);snprintf(state,sizeof(state),"%s",dir);
 {unsigned char mr[128];U mrn=0;if(!read_record("modem_restart_required",mr,sizeof(mr),&mrn)&&mrn>0)return -256;}
 TRY(boot_save());TRY(record("md_profile",g_md->name,8U));TRY(lifetime_arm());
 memset(&ac,0,sizeof(ac));ac.magic=0x3141344eU;ac.version=4U;ac.oldcookie=lifetime_old;ac.ntx=pr.ntx;

 memset(fail_detail,0,sizeof(fail_detail));
 if((rc=capture_sources_and_lte_nv()))goto fail;
 poc_saved=1;
 if((rc=record("poc_56832_1.bin",poc_nv_56832,sizeof(poc_nv_56832))))goto fail;
 if((rc=record("poc_56839_1.bin",poc_nv_56839,sizeof(poc_nv_56839))))goto fail;
 if((rc=prepare_all_shadow()))goto fail;
 if((rc=record("profile.bin",&pr,sizeof(pr))))goto fail;
 if((rc=record("rx_factory_sources.bin",factory_rx,sizeof(factory_rx))))goto fail;
 if((rc=record("rx_effective_sources.bin",src_rx,sizeof(src_rx))))goto fail;
 if(pr.flags&1U){
  const char derived[]="derived_non_factory: same-unit LTE/NR factory calibration sources; live normal NR axis.\n";
  if((rc=record("derived_non_factory",derived,sizeof(derived)-1U)))goto fail;
  if((rc=record("rx_live_axis.bin",axis_rx,sizeof(axis_rx))))goto fail;
 }
 if((rc=record("shadow.bin",shadow,used)))goto fail;
 if((rc=record("ca_mml1_shadow.bin",ca_sh,ca_used)))goto fail;

 dirty=1;
 if((rc=publish()))goto fail;
 meta=1;if((rc=meta_mode(1)))goto fail;
 if((rc=run_unified_sx255()))goto fail;
 if((rc=run_lte_poc_and_tpc()))goto fail;
 if((rc=tx_apply_and_nr_poc()))goto fail;
 if((rc=rx_apply()))goto fail;
 if((rc=meta_mode(0)))goto fail;meta=0;

 if((rc=restore_poc_nv()))goto fail;
 if((rc=refresh_nr_supported_mask_and_mrs()))goto fail;
 if((rc=verify_normal()))goto fail;
 if((rc=record("accepted.bin",&ac,sizeof(ac))))goto fail;
 const char note[]="Full-Band (LTE B1/B3/B8/B28/B41/B42 + NR n1/n3/n8/n28/n41/n77/n78/n79 + CA-232 + MML1) accepted after META exit; POC NV restored; RF remains off.\n";
 if((rc=record("native_consumers_rf_off",note,sizeof(note)-1U)))goto fail;
 printf("FULLBAND+CA232 RF-OFF CONSUMER ACCEPTANCE (%s + B3/B28 + n1/n8/n41 + PA100A + CA-%u + MML1); shadow=%u ca_mml1=%u TX=%u\n",
  g_md->name,FULL_CA_TOTAL_NUM,used,ca_used,pr.ntx);
 return 0;
fail:
 printf("FullBand failure (%s) rc=%d dirty=%d MDlost=%u detail=[%s]; restoring POC NV if needed\n",g_md?g_md->name:"unknown",rc,dirty,lifetime_lost,fail_detail);
 if(meta&&!lifetime_lost)meta_mode(0);
 if(poc_saved&&!lifetime_lost)restore_poc_nv();
 record("failure_code.bin",&rc,sizeof(rc));
 if(fail_detail[0]){U flen=0;while(flen<sizeof(fail_detail)-1U&&fail_detail[flen])flen++;record("fail_detail.txt",fail_detail,flen);}
 if(dirty||lifetime_lost){const char msg[]="ordinary reboot required; inhibit automatic replay\n";record("modem_restart_required",msg,sizeof(msg)-1U);}
 else lifetime_release();
 return rc;
}

static int upgrade_ca(const char *dir){
 unsigned char raw_ac[sizeof(struct accepted)];
 U n;TRY(detect_modem_profile());snprintf(state,sizeof(state),"%s",dir);TRY(boot_check());
 TRY(read_record("profile.bin",&pr,sizeof(pr),&n));if(n!=sizeof(pr)||pr.magic!=0x3142344eU)return -257;
 TRY(read_record("accepted.bin",raw_ac,sizeof(raw_ac),&n));
 if(n==sizeof(ac)){
  memcpy(&ac,raw_ac,sizeof(ac));
  if(ac.version==4U&&(ac.roots[39]>>16)==FULL_CA_TOTAL_NUM){
   TRY(refresh_ca_runtime());
   printf("FullBand + CA-%u + MML1 already active in state_dir (%s); runtime recalc refreshed\n",FULL_CA_TOTAL_NUM,g_md->name);
   return 0;
  }
 }
 return -258; /* Clean boot apply-rf-off required to expand LTE B3/B28 & NR n1/n8 from older v1/v2 state */
}

static int verify(const char *dir,int mode_op){
 if(mode_op==3)return upgrade_ca(dir);
 TRY(detect_modem_profile());
 U n;snprintf(state,sizeof(state),"%s",dir);TRY(boot_check());
 TRY(read_record("profile.bin",&pr,sizeof(pr),&n));if(n!=sizeof(pr)||pr.magic!=0x3142344eU||pr.version!=1U||pr.flags>1U||pr.ntx>MAX_TX||!pr.ntx)return -257;
 TRY(read_record("accepted.bin",&ac,sizeof(ac),&n));if(n!=sizeof(ac)||ac.magic!=0x3141344eU||ac.version!=4U||ac.ntx!=pr.ntx)return -258;
 for(U i=0;i<pr.ntx;i++)if(pr.tx[i].column>=20U||!ac.txidx[i]||ac.txidx[i]>=276U)return -259;
 if(!ac.txidx_n1||ac.txidx_n1>=276U||!ac.txidx_n8||ac.txidx_n8>=276U)return -259;
 for(U i=0;i<5U;i++)if(!ac.rxidx[i]||ac.rxidx[i]>=228U)return -259;
 if(mode_op==2){U mode;TRY(readword(ADDR_BOOT_MODE,&mode));if((mode&255U)!=1U)return -255;TRY(refresh_ca_runtime());printf("CA-%u runtime whitelist/recalc refreshed (%s)\n",FULL_CA_TOTAL_NUM,g_md->name);return 0;}
 U cur_cookie;TRY(readword(LIFETIME_ADDR,&cur_cookie));
 if(cur_cookie==LIFETIME_COOKIE){lifetime_armed=1;lifetime_old=ac.oldcookie;TRY(lifetime_check());}
 else if(cur_cookie!=ac.oldcookie)return -151;
 U mode;TRY(readword(ADDR_BOOT_MODE,&mode));if((mode&255U)!=1U)return -255;
 TRY(verify_normal());if(mode_op==1&&lifetime_armed)TRY(lifetime_release());
 printf("NORMAL consumer byte mapping preserved (%s, FullBand + CA-%u + MML1)\n",g_md->name,FULL_CA_TOTAL_NUM);
 return 0;
}

#ifdef SIM_HOST_TEST
int runner_main(int argc,char **argv){
#else
int main(int argc,char **argv){
#endif
 int is_detect=(argc==2&&!strcmp(argv[1],"detect"));
 int is_check_native=(argc==2&&!strcmp(argv[1],"check-native"));
 if(argc<2||(!(is_detect||is_check_native)&&argc<3)){printf("detect | check-native | probe-readonly PROFILE | apply-rf-off PROFILE STATE_DIR | upgrade-ca STATE_DIR | refresh-ca STATE_DIR | verify-normal STATE_DIR | release-lifetime STATE_DIR\n");return 2;}
 int is_probe=(argc==3&&!strcmp(argv[1],"probe-readonly"));
 int is_refresh=(argc==3&&!strcmp(argv[1],"refresh-ca"));
 int is_upgrade=(argc==3&&!strcmp(argv[1],"upgrade-ca"));
 if(!(is_detect||is_check_native||is_probe||is_refresh||is_upgrade||(argc==4&&!strcmp(argv[1],"apply-rf-off"))||(argc==3&&(!strcmp(argv[1],"verify-normal")||!strcmp(argv[1],"release-lifetime")))))return 2;
 alarm(600);if(ccci_ccb_register(0,2)<=0)return 60;struct config c={0};int rc=ccci_ccb_get_config(0,2,0,&c);
 if(!rc){ul_page=c.ul_page;rc=is_detect?detect_modem_profile():(is_check_native?check_native_rom():(is_probe?probe_readonly(argv[2]):(argc==4?apply(argv[2],argv[3]):verify(argv[2],is_upgrade?3:(is_refresh?2:!strcmp(argv[1],"release-lifetime"))))));}
 ccci_ccb_unregister();alarm(0);if(rc)printf("n41 native failed %d\n",rc);return rc?1:0;
}
#ifndef SIM_HOST_TEST
extern int __libc_start_main(int (*)(int,char **),int,char **,void *,void *,void *);
void start_c(long *stack){__libc_start_main(main,(int)stack[0],(char **)(stack+1),0,0,0);}
__asm__(".globl _start\n_start:\nmov x0, sp\nb start_c\n");
#endif
