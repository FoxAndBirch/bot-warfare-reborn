// botnav_body_glue.inl -- Split in place (Spec 2 Stage 1) into state + game HAL + step.
#include "botnav_body_state.inl"
#ifndef BOTNAV_GAME_T4
#include "games/iw5/iw5_body_hal.inl"
#endif
#include "botnav_body_step.inl"
