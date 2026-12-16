// iw5_aux_glue.inl -- IW5-only VM surgery & OS glue isolated out of shared botnav_aux_glue.cpp.
// Contains: botchat chatwire, rng_glue, s5b VM reaper, and peekstub (PeekMessageA IAT hook).
// NEVER compiled into T4 builds (where peekstub would freeze a -lan listen-server window
// and IW5 VM struct offsets would corrupt T4 VM-0!).

#include "../../botnav_botchat_glue.inl"
#include "../../botnav_rng_glue.inl"
#include "../../botnav_s5b_glue.inl"
#include "../../botnav_peekstub_glue.inl"
