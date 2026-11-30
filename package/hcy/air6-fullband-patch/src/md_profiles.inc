/* Auto-detected dual-modem RAM symbol profiles for MediaTek T830 (RG620T / Air6).
 * Cross-validated 3-way: eu-modem.elf (V25.2.P40) -> V109.P23 -> V86.P56.
 * Zero RAM writes occur unless BOTH verno_str AND build_date_time_str match. */
struct md_profile {
 const char *name, *verno; U verno_len; const char *bdate; U bdate_len;
 U verno_addr, boot_mode;
 U lifetime_addr, n41_base, n41_limit;
 U fcomp_tbl, oa_tbl, usage_head, usage_hash;
 U cdf_common, cdf_pa, linkage_num, ant_db_root_ptr;
 U cal_usage_tbl, cal_usage_cnt;
 U sx_init_flag1, sx_init_flag2, nr_sx_tx_type1, lte_sx_tx_type1;
 U lte_sb_cfg_num, lte_sb_band_addr, lte_mask_buffer, lte_tpc_band_map;
 U lte_tpc_ram[15];
 U el1_tpc_ptrs[7];
 U nl1_tpc_ptrs[7];
 U tpc_cache_item_sz, el1d_tpc_bpi_flag;
 U rfic_overall_cfg, rfic_overall_cnt, rfic_base_comp, rfic_nv2emi_tx;
 U poc_rat_manual, tx_rcf_cal_clear, mmrfc_mrx_iq_cal, mmrfc_det_tx_done, mmrfc_cal_bitmap, mmtst_base;
 U fr1_ptr, cal_base, rx_map, tx_pool, tx_map_base, tx_map;
 U meta_pool, meta_set, part_band;
 U nr_band_mask_flag, nr_band_mask_buf, mrs_context;
 U nr_tpc_band_map;
 U nr_tpc_ram[10];
 U nr_cap_rev_info, nl1_cap_bw_v1590_rep, nl1_cap_bw_rep;
 U nr_sb_cfg_num, nr_sb_band_addr;
 U ca_count, ca_remap, ca_groups, ca_ptrs;
 U ca_force_recalc, ca_aborted, ca_recalc, ca_hpue, ca_srs, ca_fpower;
 U nwota_rows, ca_plmn_cache, probe_cap_source, probe_nv0, probe_band_list, probe_cap_state;
};

static const struct md_profile md_profiles[2] = {
 {
  "V109.P23",
  "MOLY.NR16.R2.MD800.MP.V109.P23", 31U,
  "2025/11/25 16:38", 17U,
  0x242beec8U, 0x2420bfd4U,
  0x25edc110U, 0x25edcda0U, 0x25eddb6cU,
  0x25eda69cU, 0x25edba9cU, 0x25f05c30U, 0x25f41c84U,
  0x25f424dcU, 0x25f424e8U, 0x25e97bb4U, 0x2617bdd8U,
  0x25f671b0U, 0x25f6795cU,
  0x25f67974U, 0x265486f8U, 0x25f96ab0U, 0x25f9c888U,
  0x24d66e28U, 0x24d66e2cU, 0x24d67470U, 0x24dc27f4U,
  { 0x24dc2524U, 0x24dc1854U, 0x24dc0ae4U, 0x24dc04f4U, 0x24dbd6b4U, 0x24dbc3f4U, 0x24dbaaf4U, 0x24dbaa54U, 0x24db8de4U, 0x24db88e4U, 0x24db8524U, 0x24db60dcU, 0x24db5d1cU, 0x24db56dcU, 0x24db509cU },
  { 0x25b52e6cU, 0x25b52e60U, 0x25b52e4cU, 0x25b52e48U, 0x25b52e3cU, 0x25b52e30U, 0x25b52e1cU },
  { 0x25b52e68U, 0x25b52e5cU, 0x25b52e50U, 0x25b52e44U, 0x25b52e38U, 0x25b52e2cU, 0x25b51798U },
  0x25b52e70U, 0x25b5def8U,
  0x26220210U, 0x26228988U, 0x26392410U, 0x262b7750U,
  0x2428a62cU, 0x2428af54U, 0x26529a18U, 0x26529d48U, 0x26529fa0U, 0x265486f0U,
  0x2429acf4U, 0x26ddb090U, 0x26ddb428U, 0x26ddc1a0U, 0x26dfa8f2U, 0x26dfaa18U,
  0x26ddb08cU, 0x26ddb07cU, 0x26dfc494U,
  0x26e08b58U, 0x26e08c5cU, 0x2655e3e8U,
  0x26e39d28U,
  { 0x26e398c4U, 0x26e38e68U, 0x26e37150U, 0x26e33c50U, 0x26e33128U, 0x26e2b340U, 0x26e28d00U, 0x26e27518U, 0x26e2744cU, 0x26e128c4U },
  0x265b45dcU, 0x265b48d4U, 0x265b4bf4U,
  0x265b4f28U, 0x265b4f48U,
  0x265b4f1cU, 0x265b4f2cU, 0x265b4f30U, 0x265b4f54U,
  0x265dbe28U, 0x265dbe2cU, 0x265dbe40U, 0x26e3a2fcU, 0x26e06b10U, 0x26e3a2f0U,
  0x265c471cU, 0x265dc498U, 0x265d9520U, 0x265b9e00U, 0x265dc5acU, 0x265b9c70U
 },
 {
  "V86.P56",
  "MOLY.NR16.R2.MD800.MP.V86.P56", 30U,
  "2026/07/07 19:29", 17U,
  0x242c0088U, 0x2420cfa4U,
  0x25ed8c18U, 0x25ed98a8U, 0x25eda674U,
  0x25ed71a4U, 0x25ed85a4U, 0x25f02738U, 0x25f3e78cU,
  0x25f3efe4U, 0x25f3eff0U, 0x25e946bcU, 0x261788e0U,
  0x25f63cb8U, 0x25f64464U,
  0x25f6447cU, 0x26545200U, 0x25f935b8U, 0x25f99390U,
  0x24d63148U, 0x24d6314cU, 0x24d63790U, 0x24dbeb14U,
  { 0x24dbe844U, 0x24dbdb74U, 0x24dbce04U, 0x24dbc814U, 0x24db99d4U, 0x24db8714U, 0x24db6e14U, 0x24db6d74U, 0x24db5104U, 0x24db4c04U, 0x24db4844U, 0x24db23fcU, 0x24db203cU, 0x24db19fcU, 0x24db13bcU },
  { 0x25b4f974U, 0x25b4f968U, 0x25b4f954U, 0x25b4f950U, 0x25b4f944U, 0x25b4f938U, 0x25b4f924U },
  { 0x25b4f970U, 0x25b4f964U, 0x25b4f958U, 0x25b4f94cU, 0x25b4f940U, 0x25b4f934U, 0x25b4e2a0U },
  0x25b4f978U, 0x25b5aa00U,
  0x2621cd18U, 0x26225490U, 0x2638ef18U, 0x262b4258U,
  0x2428b834U, 0x2428c15cU, 0x26526520U, 0x26526850U, 0x26526aa8U, 0x265451f8U,
  0x2429befcU, 0x26dd88d8U, 0x26dd8c70U, 0x26dd99e8U, 0x26df813aU, 0x26df8260U,
  0x26dd88d4U, 0x26dd88c4U, 0x26df9cdcU,
  0x26e063a0U, 0x26e064a4U, 0x2655aef0U,
  0x26e37570U,
  { 0x26e3710cU, 0x26e366b0U, 0x26e34998U, 0x26e31498U, 0x26e30970U, 0x26e28b88U, 0x26e26548U, 0x26e24d60U, 0x26e24c94U, 0x26e1010cU },
  0x265b10e4U, 0x265b13dcU, 0x265b16fcU,
  0x265b1a30U, 0x265b1a50U,
  0x265b1a24U, 0x265b1a34U, 0x265b1a38U, 0x265b1a5cU,
  0x265d8940U, 0x265d8944U, 0x265d8958U, 0x26e37b44U, 0x26e04358U, 0x26e37b38U,
  0x265c1234U, 0x265d8fb0U, 0x265d6038U, 0x265b6918U, 0x265d90c4U, 0x265b6778U
 }
};
static const struct md_profile *g_md;
