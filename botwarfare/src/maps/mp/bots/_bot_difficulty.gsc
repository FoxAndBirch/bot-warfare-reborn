/*
	THE DIFFICULTY TABLE -- the one place a level's numbers live.

	Bot Warfare shipped seven difficulty bands as seven copies of the same
	thirty assignments inside a switch, plus six more per-band ladders
	scattered across four other files, plus about eighteen bare literals
	of the form "base <= 3".  Adding a level meant copying a thirty-line
	block; removing one meant finding every place that assumed 1..7.

	This file replaces all of that with one table.  THE LEVEL COUNT IS
	DERIVED FROM THE TABLE and is written as a literal nowhere: add a
	diff_add() block below and there are N + 1 levels, remove one and
	there are N - 1.  Nothing else needs touching.

	FOUR KINDS OF CELL, and which kind a value belongs in is the design:

	  row.skill      stamped onto every bot by _bot_script::bot_skill_stamps()
	                 every five seconds.  The archetype multipliers in
	                 _bot_personality::bot_apply_personality() then scale
	                 these, so an archetype expresses itself HERE and
	                 never by moving the bot to a different level.
	  row.behavior   stamped the same way; named 0-100 tunes. Strafe is
	                 local step size, crouch readiness, follow company worth;
	                 none of those is a Bernoulli action trigger.
	  row.tune       read from the level table at the point of use, by
	                 the code that used to carry its own band ladder.
	                 Not stamped, so no archetype scales them.
	  row.caps       0/1.  Each one replaces a bare threshold literal and
	                 says in its name what the level can do.

	WHERE THESE NUMBERS CAME FROM.  Every cell below is a byte-for-byte
	copy of a band that shipped, chosen so that nobody's game changes on
	the day this lands:

	  1  easy   <- old band 2
	  2  medium <- old band 4
	  3  hard   <- old band 6
	  4  unfair <- old band 7

	Medium maps to legacy band 4 (baseline calibration band), Unfair maps to
	legacy band 7 (the only band with zero aim error), and Easy/Hard fill the
	two remaining even steps.
	tools/difficulty.py prints the table as it actually is.

	TUNING BY HAND, two ways:

	  Permanent -- edit a number below, python botwarfare/build.py
	  --install, restart.  This file is the source of truth.

	  Live -- every cell is also a dvar, registered at map load and
	  re-read one level a second in turn.  Set one in the console mid-match
	  and every bot on that level has it within about nine seconds:

	      /set bots_diff_hard_aim_time 0.17
	      /set bots_diff_easy_nade 5

	  bots_diff_reset 1 throws every live value away and reloads this
	  file's numbers.  A value already set in server.cfg when the map
	  loads WINS over this file, which is what makes server.cfg useful.
*/

#include common_scripts\utility;
#include maps\mp\_utility;
#include maps\mp\bots\_bot_utility;

/*
	Builds the table.  Safe to call again at any time: it is pure
	construction and diff_reset() does exactly that.
*/
diff_init()
{
	level.bot_diff = [];

	diff_add( "easy", "Easy" );
	diff_add( "medium", "Medium" );
	diff_add( "hard", "Hard" );
	diff_add( "unfair", "Unfair" );

	level.bot_diff_count = level.bot_diff.size;
}

/*
	One level.  Everything a level can carry is set here, so nothing
	downstream ever has to test whether a cell exists -- the same rule
	_bot_personality::add_personality() follows, for the same reason.

	EVERY CELL IS WRITTEN EXPLICITLY FOR EVERY LEVEL, even where two
	levels agree.  A table you tune by hand is one you can read down a
	column; inheriting a default would save lines and cost that.
*/
diff_add( id, title )
{
	row = spawnstruct();

	row.id = id;
	row.title = title;
	row.skill = [];
	row.behavior = [];
	row.tune = [];
	row.caps = [];

	switch ( id )
	{
		case "easy":
			// ---- derived from legacy band 2: scales reaction, accuracy, recoil,
			// keeps medium's human fairness caps active, and scales footstep range
			// rather than disabling hearing completely.

			row.skill[ "aim_time" ] = 0.55;
			row.skill[ "init_react_time" ] = 1000;
			row.skill[ "reaction_time" ] = 800;
			row.skill[ "no_trace_ads_time" ] = 1000;
			row.skill[ "no_trace_look_time" ] = 1250;
			row.skill[ "remember_time" ] = 1500;
			row.skill[ "fov" ] = 0.65;
			row.skill[ "dist_max" ] = 3000;
			row.skill[ "dist_start" ] = 1500;
			row.skill[ "spawn_time" ] = 0.65;
			row.skill[ "help_dist" ] = 500;
			row.skill[ "semi_time" ] = 0.75;
			row.skill[ "shoot_after_time" ] = 0.75;
			row.skill[ "aim_offset_time" ] = 1;
			row.skill[ "aim_offset_amount" ] = 3;
			row.skill[ "recoil_comp" ] = 0.05;
			row.skill[ "fluster" ] = 1.25;
			row.skill[ "bone_update_interval" ] = 1.5;
			row.skill[ "bones" ] = "j_head,j_neck,j_spineupper,j_spineupper,j_spinelower,j_spinelower,j_spinelower,j_shoulder_le,j_shoulder_ri,j_hip_le,j_hip_ri,j_knee_le,j_knee_ri,j_ankle_le,j_ankle_ri";
			row.skill[ "ads_fov_multi" ] = 0.5;
			row.skill[ "ads_aimspeed_multi" ] = 0.5;

			row.behavior[ "strafe" ] = 10;
			row.behavior[ "nade" ] = 15;
			row.behavior[ "sprint" ] = 45;
			row.behavior[ "camp" ] = 5;
			row.behavior[ "follow" ] = 5;
			row.behavior[ "crouch" ] = 15;
			row.behavior[ "jump" ] = 10;

			row.tune[ "ks_harm_line" ] = 3;
			row.tune[ "ks_theta" ] = 160;
			row.tune[ "ks_tick" ] = 3000;
			row.tune[ "remote_boost" ] = 15000;
			row.tune[ "foot_step_error_pct" ] = 35; // once after a footwork choice; no knowledge or utility change
			row.tune[ "remote_furthest" ] = 6.0;
			row.tune[ "remote_speed" ] = 35;
			row.tune[ "semi_floor" ] = 0.4;
			row.tune[ "ks_target_spread" ] = 450;
			row.tune[ "intent_claim_sep" ] = 100;
			row.tune[ "intent_lead_use" ] = 100;
			row.tune[ "auto_torso_chance" ] = 0; // long-range automatic non-torso picks redirected to torso
			row.tune[ "recoil_feedback_delay" ] = 250;
			row.tune[ "recoil_feedback_rate" ] = 3;
			row.tune[ "harm_floor" ] = 150; // ms: harm from outside the view (a hit; a shot cracking past) is never reacted to sooner (_bot_reflex::bot_hit_react)
			row.tune[ "aim_error" ] = 100; // % of bots_aim_error_deg, the angular miss on a visible player
			row.tune[ "near_react" ] = 100; // % of the close-range speed-up of the reaction (bots_notice_react_pct)
			row.tune[ "renotice_floor" ] = 150; // ms: no round at a man sooner than this after he comes back into sight (bots_renotice); a person's limit, his cap
			row.tune[ "antic_now" ] = 0; // 1: pre-aiming a vanished target's spot may fire immediately on re-appearance; 0: enforce re-notice floor on fair difficulties
			row.tune[ "steps_range" ] = 60; // % of bots_senses_steps, the footstep radius
			row.tune[ "equip_trap" ] = 20; // weight in100 on an ordinary retreat/hold mine bid; never a roll
			row.tune[ "recoil_tol" ] = 100; // % of the trigger tolerance: how far off its rounds may land before it lets go
			row.tune[ "aim_lead" ] = 100; // % of bots_aim_lead_ms, the lead on a moving target
			row.tune[ "look_turn" ] = 300; // ms: the turn time of a LOOK that is no aim at a target (bots_look_side); under 220 buys nothing, the aim spring's stiffness is capped
			row.tune[ "look_rest" ] = 150; // ms the view rests on a side way; 50 is one tick of the sight test, which notices during the turn already
			row.tune[ "look_gap" ] = 100; // ms between two side ways looked at in a row
			row.tune[ "look_every" ] = 0; // ms, the least time from the end of one side look (or a chain of them) to the start of the next; 0: none
			row.tune[ "choose_react" ] = 600; // ms a cue is old before the what-now reads it (BOT-PATHING.md step 1); 1200 here is proposed, not ruled
			row.tune[ "held_corner_pct" ] = 30; // faster reaction at held corner (% of init_react_time)
			row.tune[ "held_corner_min_ms" ] = 200; // floor ms on shortened held-corner wait
			row.tune[ "pre_ads_min_prob_pct" ] = 85; // gun-up habit: minimum belief prob % to pre-ADS
			row.tune[ "pre_ads_all_arch" ] = 0; // gun-up habit: 1 unlocks pre-ADS for all personalities
			row.tune[ "tact_lowcover" ] = 15; // tactical low-cover habits scalar
			row.tune[ "tact_corners" ] = 10; // tactical corner-clear habits scalar
			row.tune[ "tact_covpath" ] = 0; // tactical cover-path game-sense scalar
			row.tune[ "tact_offangle" ] = 0; // Tactical v2 Game sense scalar (d-1202-192948-96c1)

			row.caps[ "equip_kill" ] = 1;
			row.caps[ "hear_steps" ] = 1;
			row.caps[ "ks_blind_fallback" ] = 1;
			row.caps[ "ks_checks_airspace" ] = 1;
			row.caps[ "ks_checks_clearance" ] = 1;
			row.caps[ "ks_reads_enemy_support" ] = 1;
			row.caps[ "read_uav" ] = 1;
			row.caps[ "reload_cancel" ] = 1;
			row.caps[ "revenge" ] = 1;
			row.caps[ "target_vehicle" ] = 1;
			row.caps[ "use_killstreaks" ] = 1;
			row.caps[ "use_turret" ] = 1;
			break;

		case "medium":
			// ---- copied from old band 4

			row.skill[ "aim_time" ] = 0.3;
			row.skill[ "init_react_time" ] = 600;
			row.skill[ "reaction_time" ] = 400;
			row.skill[ "no_trace_ads_time" ] = 1500;
			row.skill[ "no_trace_look_time" ] = 2000;
			row.skill[ "remember_time" ] = 3000;
			row.skill[ "fov" ] = 0.55;
			row.skill[ "dist_max" ] = 5000;
			row.skill[ "dist_start" ] = 3350;
			row.skill[ "spawn_time" ] = 0.35;
			row.skill[ "help_dist" ] = 1000;
			row.skill[ "semi_time" ] = 0.5;
			row.skill[ "shoot_after_time" ] = 0.5;
			row.skill[ "aim_offset_time" ] = 0.5;
			row.skill[ "aim_offset_amount" ] = 2;
			row.skill[ "recoil_comp" ] = 0.25; // steadier Medium follow-up rounds
			row.skill[ "fluster" ] = 1.0;
			row.skill[ "bone_update_interval" ] = 0.75;
			row.skill[ "bones" ] = "j_head,j_head,j_head,j_head,j_neck,j_spineupper,j_spineupper,j_spineupper,j_spinelower,j_spinelower,j_shoulder_le,j_shoulder_ri,j_elbow_le,j_elbow_ri,j_hip_le,j_hip_ri,j_knee_le,j_knee_ri";
			row.skill[ "ads_fov_multi" ] = 0.5;
			row.skill[ "ads_aimspeed_multi" ] = 0.5;

			row.behavior[ "strafe" ] = 30;
			row.behavior[ "nade" ] = 25;
			row.behavior[ "sprint" ] = 55;
			row.behavior[ "camp" ] = 5;
			row.behavior[ "follow" ] = 5;
			row.behavior[ "crouch" ] = 10;
			row.behavior[ "jump" ] = 35;

			row.tune[ "ks_harm_line" ] = 2;
			row.tune[ "ks_theta" ] = 120;
			row.tune[ "ks_tick" ] = 2000;
			row.tune[ "remote_boost" ] = 5000;
			row.tune[ "foot_step_error_pct" ] = 20; // once after a footwork choice; no knowledge or utility change
			row.tune[ "remote_furthest" ] = 8.0;
			row.tune[ "remote_speed" ] = 65;
			row.tune[ "semi_floor" ] = 0.25;
			row.tune[ "ks_target_spread" ] = 300;
			row.tune[ "intent_claim_sep" ] = 100;
			row.tune[ "intent_lead_use" ] = 100;
			row.tune[ "auto_torso_chance" ] = 0.75; // long-range automatic non-torso picks redirected to torso
			row.tune[ "recoil_feedback_delay" ] = 175;
			row.tune[ "recoil_feedback_rate" ] = 6;
			row.tune[ "harm_floor" ] = 150; // ms: harm from outside the view (a hit; a shot cracking past) is never reacted to sooner (_bot_reflex::bot_hit_react)
			row.tune[ "aim_error" ] = 100; // % of bots_aim_error_deg, the angular miss on a visible player
			row.tune[ "near_react" ] = 100; // % of the close-range speed-up of the reaction (bots_notice_react_pct)
			row.tune[ "renotice_floor" ] = 150; // ms: no round at a man sooner than this after he comes back into sight (bots_renotice); a person's limit, his cap
			row.tune[ "antic_now" ] = 0; // 1: pre-aiming a vanished target's spot may fire immediately on re-appearance; 0: enforce re-notice floor on fair difficulties
			row.tune[ "steps_range" ] = 100; // % of bots_senses_steps, the footstep radius
			row.tune[ "equip_trap" ] = 100; // weight in100 on an ordinary retreat/hold mine bid; never a roll
			row.tune[ "recoil_tol" ] = 100; // % of the trigger tolerance: how far off its rounds may land before it lets go
			row.tune[ "aim_lead" ] = 100; // % of bots_aim_lead_ms, the lead on a moving target
			row.tune[ "look_turn" ] = 200; // ms: the turn time of a LOOK that is no aim at a target (bots_look_side); under 220 buys nothing, the aim spring's stiffness is capped
			row.tune[ "look_rest" ] = 100; // ms the view rests on a side way; 50 is one tick of the sight test, which notices during the turn already
			row.tune[ "look_gap" ] = 0; // ms between two side ways looked at in a row
			row.tune[ "look_every" ] = 0; // ms, the least time from the end of one side look (or a chain of them) to the start of the next; 0: none
			row.tune[ "choose_react" ] = 600; // ms a cue is old before the what-now reads it (BOT-PATHING.md step 1)
			row.tune[ "held_corner_pct" ] = 40; // faster reaction at held corner (% of init_react_time)
			row.tune[ "held_corner_min_ms" ] = 200; // floor ms on shortened held-corner wait
			row.tune[ "pre_ads_min_prob_pct" ] = 55; // gun-up habit: minimum belief prob % to pre-ADS
			row.tune[ "pre_ads_all_arch" ] = 0; // gun-up habit: 1 unlocks pre-ADS for all personalities
			row.tune[ "tact_lowcover" ] = 50; // tactical low-cover habits scalar
			row.tune[ "tact_corners" ] = 50; // tactical corner-clear habits scalar
			row.tune[ "tact_covpath" ] = 45; // tactical cover-path game-sense scalar
			row.tune[ "tact_offangle" ] = 30; // Tactical v2 Game sense scalar (d-1202-192948-96c1)

			row.caps[ "equip_kill" ] = 1;
			row.caps[ "hear_steps" ] = 1;
			row.caps[ "ks_blind_fallback" ] = 0;
			row.caps[ "ks_checks_airspace" ] = 1;
			row.caps[ "ks_checks_clearance" ] = 1;
			row.caps[ "ks_reads_enemy_support" ] = 1;
			row.caps[ "read_uav" ] = 1;
			row.caps[ "reload_cancel" ] = 1;
			row.caps[ "revenge" ] = 1;
			row.caps[ "target_vehicle" ] = 1;
			row.caps[ "use_killstreaks" ] = 1;
			row.caps[ "use_turret" ] = 1;
			break;

		case "hard":
			// ---- copied from old band 6

			row.skill[ "aim_time" ] = 0.2;
			row.skill[ "init_react_time" ] = 250;
			row.skill[ "reaction_time" ] = 150;
			row.skill[ "no_trace_ads_time" ] = 2500;
			row.skill[ "no_trace_look_time" ] = 4000;
			row.skill[ "remember_time" ] = 5000;
			row.skill[ "fov" ] = 0.45;
			row.skill[ "dist_max" ] = 10000;
			row.skill[ "dist_start" ] = 7500;
			row.skill[ "spawn_time" ] = 0.2;
			row.skill[ "help_dist" ] = 2000;
			row.skill[ "semi_time" ] = 0.25;
			row.skill[ "shoot_after_time" ] = 0.25;
			row.skill[ "aim_offset_time" ] = 0.25;
			row.skill[ "aim_offset_amount" ] = 1;
			row.skill[ "recoil_comp" ] = 0.3;
			row.skill[ "fluster" ] = 0.65;
			row.skill[ "bone_update_interval" ] = 0.25;
			row.skill[ "bones" ] = "j_head,j_head,j_head,j_head,j_head,j_neck,j_neck,j_spineupper,j_spineupper,j_spinelower,j_shoulder_le,j_shoulder_ri";
			row.skill[ "ads_fov_multi" ] = 0.5;
			row.skill[ "ads_aimspeed_multi" ] = 0.5;

			row.behavior[ "strafe" ] = 50;
			row.behavior[ "nade" ] = 45;
			row.behavior[ "sprint" ] = 65;
			row.behavior[ "camp" ] = 5;
			row.behavior[ "follow" ] = 5;
			row.behavior[ "crouch" ] = 10;
			row.behavior[ "jump" ] = 75;

			row.tune[ "ks_harm_line" ] = 1;
			row.tune[ "ks_theta" ] = 85;
			row.tune[ "ks_tick" ] = 1250;
			row.tune[ "remote_boost" ] = 1000;
			row.tune[ "foot_step_error_pct" ] = 10; // once after a footwork choice; no knowledge or utility change
			row.tune[ "remote_furthest" ] = 10.0;
			row.tune[ "remote_speed" ] = 100;
			row.tune[ "semi_floor" ] = 0.15;
			row.tune[ "ks_target_spread" ] = 150;
			row.tune[ "intent_claim_sep" ] = 100;
			row.tune[ "intent_lead_use" ] = 100;
			row.tune[ "auto_torso_chance" ] = 0; // long-range automatic non-torso picks redirected to torso
			row.tune[ "recoil_feedback_delay" ] = 125;
			row.tune[ "recoil_feedback_rate" ] = 9;
			row.tune[ "harm_floor" ] = 150; // ms: harm from outside the view (a hit; a shot cracking past) is never reacted to sooner (_bot_reflex::bot_hit_react)
			row.tune[ "aim_error" ] = 100; // % of bots_aim_error_deg, the angular miss on a visible player
			row.tune[ "near_react" ] = 100; // % of the close-range speed-up of the reaction (bots_notice_react_pct)
			row.tune[ "renotice_floor" ] = 150; // ms: no round at a man sooner than this after he comes back into sight (bots_renotice); a person's limit, his cap
			row.tune[ "antic_now" ] = 0; // 1: pre-aiming a vanished target's spot may fire immediately on re-appearance; 0: enforce re-notice floor on fair difficulties
			row.tune[ "steps_range" ] = 100; // % of bots_senses_steps, the footstep radius
			row.tune[ "equip_trap" ] = 100; // weight in100 on an ordinary retreat/hold mine bid; never a roll
			row.tune[ "recoil_tol" ] = 100; // % of the trigger tolerance: how far off its rounds may land before it lets go
			row.tune[ "aim_lead" ] = 100; // % of bots_aim_lead_ms, the lead on a moving target
			row.tune[ "look_turn" ] = 200; // ms: the turn time of a LOOK that is no aim at a target (bots_look_side); under 220 buys nothing, the aim spring's stiffness is capped
			row.tune[ "look_rest" ] = 100; // ms the view rests on a side way; 50 is one tick of the sight test, which notices during the turn already
			row.tune[ "look_gap" ] = 0; // ms between two side ways looked at in a row
			row.tune[ "look_every" ] = 0; // ms, the least time from the end of one side look (or a chain of them) to the start of the next; 0: none
			row.tune[ "choose_react" ] = 600; // ms a cue is old before the what-now reads it (BOT-PATHING.md step 1)
			row.tune[ "held_corner_pct" ] = 100; // Hard unchanged (100%)
			row.tune[ "held_corner_min_ms" ] = 200; // floor ms on held-corner wait
			row.tune[ "pre_ads_min_prob_pct" ] = 35; // gun-up habit: minimum belief prob % to pre-ADS
			row.tune[ "pre_ads_all_arch" ] = 0; // gun-up habit: 1 unlocks pre-ADS for all personalities
			row.tune[ "tact_lowcover" ] = 70; // tactical low-cover habits scalar
			row.tune[ "tact_corners" ] = 68; // tactical corner-clear habits scalar
			row.tune[ "tact_covpath" ] = 68; // tactical cover-path game-sense scalar
			row.tune[ "tact_offangle" ] = 60; // Tactical v2 Game sense scalar (d-1202-192948-96c1)

			row.caps[ "equip_kill" ] = 1;
			row.caps[ "hear_steps" ] = 1;
			row.caps[ "ks_blind_fallback" ] = 0;
			row.caps[ "ks_checks_airspace" ] = 1;
			row.caps[ "ks_checks_clearance" ] = 1;
			row.caps[ "ks_reads_enemy_support" ] = 1;
			row.caps[ "read_uav" ] = 1;
			row.caps[ "reload_cancel" ] = 1;
			row.caps[ "revenge" ] = 1;
			row.caps[ "target_vehicle" ] = 1;
			row.caps[ "use_killstreaks" ] = 1;
			row.caps[ "use_turret" ] = 1;
			break;

		case "unfair":
			// ---- copied from old band 7

			row.skill[ "aim_time" ] = 0.1;
			row.skill[ "init_react_time" ] = 100;
			row.skill[ "reaction_time" ] = 50;
			row.skill[ "no_trace_ads_time" ] = 2500;
			row.skill[ "no_trace_look_time" ] = 4000;
			row.skill[ "remember_time" ] = 7500;
			row.skill[ "fov" ] = 0.4;
			row.skill[ "dist_max" ] = 15000;
			row.skill[ "dist_start" ] = 10000;
			row.skill[ "spawn_time" ] = 0.05;
			row.skill[ "help_dist" ] = 3000;
			row.skill[ "semi_time" ] = 0.1;
			row.skill[ "shoot_after_time" ] = 0;
			row.skill[ "aim_offset_time" ] = 0;
			row.skill[ "aim_offset_amount" ] = 0;
			row.skill[ "recoil_comp" ] = 0.5;
			row.skill[ "fluster" ] = 0.4;
			row.skill[ "bone_update_interval" ] = 0.05;
			row.skill[ "bones" ] = "j_head,j_head,j_head,j_neck,j_spineupper";
			row.skill[ "ads_fov_multi" ] = 0.5;
			row.skill[ "ads_aimspeed_multi" ] = 0.5;

			row.behavior[ "strafe" ] = 65;
			row.behavior[ "nade" ] = 65;
			row.behavior[ "sprint" ] = 70;
			row.behavior[ "camp" ] = 5;
			row.behavior[ "follow" ] = 5;
			row.behavior[ "crouch" ] = 5;
			row.behavior[ "jump" ] = 90;

			row.tune[ "ks_harm_line" ] = 1;
			row.tune[ "ks_theta" ] = 70;
			row.tune[ "ks_tick" ] = 1000;
			row.tune[ "remote_boost" ] = 500;
			row.tune[ "foot_step_error_pct" ] = 0; // once after a footwork choice; no knowledge or utility change
			row.tune[ "remote_furthest" ] = 15.0;
			row.tune[ "remote_speed" ] = 127;
			row.tune[ "semi_floor" ] = 0.1;
			row.tune[ "ks_target_spread" ] = 75;
			row.tune[ "intent_claim_sep" ] = 100;
			row.tune[ "intent_lead_use" ] = 100;
			row.tune[ "auto_torso_chance" ] = 0; // long-range automatic non-torso picks redirected to torso
			row.tune[ "recoil_feedback_delay" ] = 100;
			row.tune[ "recoil_feedback_rate" ] = 12;
			row.tune[ "harm_floor" ] = 0; // ms: harm from outside the view (a hit; a shot cracking past) is never reacted to sooner (_bot_reflex::bot_hit_react)
			row.tune[ "aim_error" ] = 100; // % of bots_aim_error_deg, the angular miss on a visible player
			row.tune[ "near_react" ] = 100; // % of the close-range speed-up of the reaction (bots_notice_react_pct)
			row.tune[ "renotice_floor" ] = 150; // ms: no round at a man sooner than this after he comes back into sight (bots_renotice); a person's limit, his cap
			row.tune[ "antic_now" ] = 1; // 1: pre-aiming a vanished target's spot may fire immediately on re-appearance (enabled only on Unfair)
			row.tune[ "steps_range" ] = 100; // % of bots_senses_steps, the footstep radius
			row.tune[ "equip_trap" ] = 100; // weight in100 on an ordinary retreat/hold mine bid; never a roll
			row.tune[ "recoil_tol" ] = 100; // % of the trigger tolerance: how far off its rounds may land before it lets go
			row.tune[ "aim_lead" ] = 100; // % of bots_aim_lead_ms, the lead on a moving target
			row.tune[ "look_turn" ] = 200; // ms: the turn time of a LOOK that is no aim at a target (bots_look_side); under 220 buys nothing, the aim spring's stiffness is capped
			row.tune[ "look_rest" ] = 50; // ms the view rests on a side way; 50 is one tick of the sight test, which notices during the turn already
			row.tune[ "look_gap" ] = 0; // ms between two side ways looked at in a row
			row.tune[ "look_every" ] = 0; // ms, the least time from the end of one side look (or a chain of them) to the start of the next; 0: none
			row.tune[ "choose_react" ] = 600; // ms a cue is old before the what-now reads it (BOT-PATHING.md step 1)
			row.tune[ "held_corner_pct" ] = 100; // Unfair unchanged (100%)
			row.tune[ "held_corner_min_ms" ] = 200; // floor ms on held-corner wait
			row.tune[ "pre_ads_min_prob_pct" ] = 25; // gun-up habit: minimum belief prob % to pre-ADS
			row.tune[ "pre_ads_all_arch" ] = 1; // gun-up habit: 1 unlocks pre-ADS for all personalities
			row.tune[ "tact_lowcover" ] = 96; // tactical low-cover habits scalar
			row.tune[ "tact_corners" ] = 96; // tactical corner-clear habits scalar
			row.tune[ "tact_covpath" ] = 96; // tactical cover-path game-sense scalar
			row.tune[ "tact_offangle" ] = 90; // Tactical v2 Game sense scalar (d-1202-192948-96c1)

			row.caps[ "equip_kill" ] = 1;
			row.caps[ "hear_steps" ] = 1;
			row.caps[ "ks_blind_fallback" ] = 0;
			row.caps[ "ks_checks_airspace" ] = 1;
			row.caps[ "ks_checks_clearance" ] = 1;
			row.caps[ "ks_reads_enemy_support" ] = 1;
			row.caps[ "read_uav" ] = 1;
			row.caps[ "reload_cancel" ] = 1;
			row.caps[ "revenge" ] = 1;
			row.caps[ "target_vehicle" ] = 1;
			row.caps[ "use_killstreaks" ] = 1;
			row.caps[ "use_turret" ] = 1;
			break;

		default:
			// A level added with no case above would be every cell zero,
			// which is a bot that cannot aim and never acts.  Refuse loudly
			// rather than shipping one.
			maps\mp\bots\_bot_utility::BotBuiltinPrintConsole(
				"Bot Warfare diff: REFUSED level " + id + " -- no cell block in diff_add" );
			return;
	}

	/* **The table is stored 0-based and read 1-based, and that is not fussiness.**

	   A level index is 1..N because that is what bots_skill holds and what a
	   person types.  The ARRAY is 0-based because every one of the ~570 array
	   appends in this mod and in the stock IW5 tree is a[ a.size ] = x, and
	   not one builds a 1-based array -- so how .size behaves on one is
	   untested here and would be untested by anything I can run without a
	   server.  diff_row() does the one subtraction; nothing else indexes this
	   array directly. */
	level.bot_diff[ level.bot_diff.size ] = row;
}


// ------------------------------------------------------------ reading it

/*
	How many levels there are.  NOTHING in this mod may write the level count
	as a literal; ask here.  Lazily builds the table, so no caller ever has to
	care whether init has run yet.
*/
diff_boot()
{
	if ( isdefined( level.bot_tables_status ) && level.bot_tables_status == "ok" &&
		isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v1" ] ) )
	{
		meta = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "datablock_diff_meta_v1", 1 );
		if ( isdefined( meta ) && meta.size >= 1 && meta[ 0 ] > 0 )
		{
			level.bot_diff_native = true;
			level.bot_diff_count = meta[ 0 ];
			level.bot_diff = undefined;
			return;
		}
	}
	level.bot_diff_native = false;
	diff_init();
}

diff_is_native()
{
	return isdefined( level.bot_diff_native ) && level.bot_diff_native &&
		isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v1" ] );
}

diff_title( band )
{
	if ( !isdefined( band ) ) band = 1;
	if ( diff_is_native() )
	{
		meta = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "datablock_diff_meta_v1", band );
		if ( isdefined( meta ) && meta.size >= 3 ) return meta[ 2 ];
	}
	return diff_row( band ).title;
}

diff_skill_val( band, key )
{
	if ( !isdefined( band ) ) band = 1;
	if ( diff_is_native() )
	{
		got = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "datablock_diff_get_v1", band, "skill", key );
		if ( isdefined( got ) && got.size >= 2 && got[ 0 ] ) return got[ 1 ];
		return 0;
	}
	row = diff_row( band );
	return row.skill[ key ];
}

diff_count()
{
	if ( !diff_is_native() && !isdefined( level.bot_diff ) )
	{
		diff_boot();
	}

	return level.bot_diff_count;
}

/*
	The row for a level index, clamped into the table.  Out of range is a
	clamp rather than an error because the alternative is an undefined row
	reaching thirty call sites.
*/
diff_row( band )
{
	if ( !isdefined( level.bot_diff ) )
	{
		diff_init();
	}

	if ( !isdefined( band ) )
	{
		band = 1;
	}

	// 1..N in, 0..N-1 out. The only place that conversion happens.
	return level.bot_diff[ int( clamp( band, 1, level.bot_diff_count ) ) - 1 ];
}

/*
	The level index an id string names, or -1 (NEVER silently 0 / mixed).
	Skill-sheet GSC seam: active ONLY when bots_skill_sheet >= 1.
	When bots_skill_sheet is 0 (default), bots_skill is untouched everywhere.
*/
diff_id( band )
{
	if ( !isdefined( band ) ) band = 1;
	if ( diff_is_native() )
	{
		meta = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "datablock_diff_meta_v1", band );
		if ( isdefined( meta ) && meta.size >= 2 ) return meta[ 1 ];
	}
	return diff_row( band ).id;
}

diff_sheet_active()
{
	return getdvarint( "bots_skill_sheet" ) >= 1;
}

diff_clamp( v, lo, hi )
{
	if ( v < lo ) return lo;
	if ( v > hi ) return hi;
	return v;
}

/*
	Difficulty v3.2 shared 3-point piecewise-linear curve (mirrors botskill::curve3 in botnav_skill_sheet.hpp).
	Regular (50) is permanently locked at v50: tuning Rookie (0..50) or Legend (50..100) never shifts Regular.
*/
diff_curve3( skill, v0, v50, v100 )
{
	s = skill;
	if ( s < 0.0 ) s = 0.0;
	if ( s <= 50.0 ) return v0 + ( v50 - v0 ) * ( s * 0.02 );
	return v50 + ( v100 - v50 ) * ( ( s - 50.0 ) * 0.02 );
}

diff_preset_from_legacy_band( band )
{
	if ( !isdefined( band ) ) return "regular";
	if ( band <= 1 ) return "casual";
	if ( band == 2 ) return "regular";
	if ( band == 3 ) return "veteran";
	return "unfair";
}

diff_preset_id( name )
{
	if ( !isdefined( name ) || name == "" ) return 2;
	needle = tolower( name );
	if ( needle == "rookie" || needle == "easiest" ) return 0;
	if ( needle == "casual" || needle == "easy" ) return 1;
	if ( needle == "regular" || needle == "medium" ) return 2;
	if ( needle == "veteran" || needle == "hard" ) return 3;
	if ( needle == "elite" ) return 4;
	if ( needle == "legend" || needle == "hardest" ) return 5;
	if ( needle == "unc" ) return 6;
	if ( needle == "unfair" ) return 7;
	if ( needle == "aim_only" || needle == "perfect aim, no brain" || needle == "perfect aim no brain" ) return 8;
	return 2;
}

diff_make_spec( name, label, band, r, a, h, g, st, calm, ntilts, sway, unc_ros, unfair_ov )
{
	s = spawnstruct();
	s.name = name;
	s.label = label;
	s.preset_id = diff_preset_id( name );
	s.legacy_band = band;
	s.reflexes = r;
	s.aim = a;
	s.habits = h;
	s.game_sense = g;
	s.steadiness = st;
	s.calm_feet = calm;
	s.no_corner_jump = calm;
	s.never_tilts = ntilts;
	s.whiskey_sway = sway;
	s.unc_roster = unc_ros;
	s.unfair_override = unfair_ov;
	s.ready_react_ms = int( diff_clamp( diff_curve3( r, 415.0, 270.0, 123.0 ), 123.0, 800.0 ) + 0.5 );
	if ( unfair_ov ) s.ready_react_ms = 50;
	// v3.2 tick-aligned baseline vision/aim fields (mirrors botnav_skill_sheet.hpp; Regular=50 locks at 580/270 ms, 0.30/0.50 s, 3000, 0.55, 3350, 5000).
	s.init_react_ms = int( diff_clamp( diff_curve3( r, 910.0, 580.0, 145.0 ), 100.0, 1500.0 ) + 0.5 );
	if ( unfair_ov ) s.init_react_ms = 55;
	s.aim_time_s = diff_clamp( diff_curve3( a, 0.55, 0.30, 0.14 ), 0.05, 1.50 );
	if ( unfair_ov ) s.aim_time_s = 0.05;
	s.shoot_after_time_s = diff_clamp( diff_curve3( h, 0.80, 0.50, 0.20 ), 0.0, 2.50 );
	if ( unfair_ov ) s.shoot_after_time_s = 0.0;
	s.remember_ms = int( diff_clamp( diff_curve3( g, 1400.0, 3000.0, 6500.0 ), 800.0, 10000.0 ) + 0.5 );
	s.fov_cos = diff_clamp( diff_curve3( g, 0.65, 0.55, 0.42 ), 0.25, 0.85 );
	s.dist_start_u = int( diff_clamp( diff_curve3( g, 1400.0, 3350.0, 9000.0 ), 800.0, 15000.0 ) + 0.5 );
	s.dist_max_u = int( diff_clamp( diff_curve3( g, 2800.0, 5000.0, 13000.0 ), 1500.0, 20000.0 ) + 0.5 );
	s.pre_ads_min_prob_pct = int( diff_clamp( diff_curve3( h, 99.0, 68.0, 24.0 ), 15.0, 100.0 ) + 0.5 );
	s.pre_ads_all_arch = 0;
	s.tact_lowcover = int( diff_clamp( diff_curve3( h, 0.0, 50.0, 100.0 ), 0.0, 100.0 ) + 0.5 );
	s.tact_corners = int( diff_clamp( diff_curve3( h, 0.0, 50.0, 100.0 ), 0.0, 100.0 ) + 0.5 );
	s.tact_covpath = int( diff_clamp( diff_curve3( g, 0.0, 45.0, 100.0 ), 0.0, 100.0 ) + 0.5 );
	s.tact_offangle = int( diff_clamp( diff_curve3( g, 0.0, 30.0, 95.0 ), 0.0, 100.0 ) + 0.5 );
	return s;
}

diff_find_name( name )
{
	if ( !isdefined( name ) || name == "" )
	{
		return -1;
	}

	needle = tolower( name );
	n = diff_count();

	for ( i = 1; i <= n; i++ )
	{
		if ( tolower( diff_id( i ) ) == needle || tolower( diff_title( i ) ) == needle )
		{
			return i;
		}
	}

	return -1;
}

/*
	Difficulty v3.2 named preset profile lookup (mirrors kAllPresets in botnav_skill_sheet.hpp).
	6 public ladder tiers (rookie/casual/regular/veteran/elite/legend) + unc + unfair + aim_only,
	plus legacy aliases (easiest/easy/medium/hard/hardest). Returns undefined on unknown name.
*/
diff_stage12_spec( name )
{
	if ( !isdefined( name ) || name == "" )
	{
		return undefined;
	}

	needle = tolower( name );
	if ( needle == "rookie" || needle == "easiest" )
		return diff_make_spec( "rookie", "Rookie", 1, 20, 15, 12, 10, 20, 0, 0, 0, 0, 0 );
	if ( needle == "casual" || needle == "easy" )
		return diff_make_spec( "casual", "Casual", 1, 35, 32, 30, 25, 35, 0, 0, 0, 0, 0 );
	if ( needle == "regular" || needle == "medium" )
		return diff_make_spec( "regular", "Regular", 2, 50, 50, 50, 50, 50, 0, 0, 0, 0, 0 );
	if ( needle == "veteran" || needle == "hard" )
		return diff_make_spec( "veteran", "Veteran", 3, 68, 66, 68, 66, 65, 0, 0, 0, 0, 0 );
	if ( needle == "elite" )
		return diff_make_spec( "elite", "Elite", 3, 82, 80, 84, 82, 80, 0, 0, 0, 0, 0 );
	if ( needle == "legend" || needle == "hardest" )
		return diff_make_spec( "legend", "Legend", 3, 95, 92, 95, 95, 90, 0, 0, 0, 0, 0 );
	if ( needle == "unc" )
		return diff_make_spec( "unc", "Unc", 2, 38, 48, 95, 95, 94, 1, 1, 1, 1, 0 );
	if ( needle == "unfair" )
		return diff_make_spec( "unfair", "Unfair", 4, 100, 100, 95, 95, 98, 0, 0, 0, 0, 1 );
	if ( needle == "aim_only" || needle == "perfect aim, no brain" || needle == "perfect aim no brain" )
		return diff_make_spec( "aim_only", "Perfect Aim No Brain", 3, 95, 100, 10, 10, 90, 0, 0, 0, 0, 0 );

	return undefined;
}

/*
	Canonical public menu ladders (single source of truth parsed by tools/botmenu.py).
*/
diff_menu_values()
{
	return [ "mixed", "rookie", "casual", "regular", "veteran", "elite", "legend", "unc", "unfair", "aim_only" ];
}

diff_own_team_values()
{
	return [ "same", "mixed", "rookie", "casual", "regular", "veteran", "elite", "legend", "unc", "unfair", "aim_only" ];
}

diff_is_integer_str( raw )
{
	if ( !isdefined( raw ) || raw == "" ) return false;
	start = 0;
	if ( getsubstr( raw, 0, 1 ) == "-" )
	{
		if ( raw.size == 1 ) return false;
		start = 1;
	}
	for ( i = start; i < raw.size; i++ )
	{
		if ( !issubstr( "0123456789", getsubstr( raw, i, i + 1 ) ) )
			return false;
	}
	return true;
}

/*
	Parses ANY difficulty setting value (public names, legacy aliases, or legacy integers 0..4).
	Returns struct { raw, canonical, band, spec, valid, is_num, num }:
	  - band == 0 -> mixed (weighted 6-tier + rare Unc cameo roll, or per-team counts)
	  - band 1..N -> fixed legacy band paired with spec (BotSkillProfile)
	  - valid == 0 -> unknown name or out-of-range integer (> diff_count()); falls back safely to Regular (band 2).
	Legacy numeric bots_skill 0..4 (0=mixed, 1=casual, 2=regular, 3=veteran, 4=unfair) and aliases
	(easiest/easy/medium/hard/hardest) remain backward compatible for existing configs and scripts.
*/
diff_resolve_raw( raw )
{
	res = spawnstruct();
	res.raw = "";
	res.canonical = "regular";
	res.band = 2;
	res.spec = diff_stage12_spec( "regular" );
	res.valid = 1;
	res.is_num = 0;
	res.num = 2;

	if ( !isdefined( raw ) || raw == "" )
		return res;

	text = "" + raw;
	res.raw = text;
	needle = tolower( text );

	if ( needle == "mixed" )
	{
		res.canonical = "mixed";
		res.band = 0;
		res.spec = undefined;
		res.valid = 1;
		return res;
	}

	spec = diff_stage12_spec( needle );
	if ( isdefined( spec ) )
	{
		res.canonical = spec.name;
		res.band = spec.legacy_band;
		res.spec = spec;
		res.valid = 1;
		return res;
	}

	if ( diff_is_integer_str( needle ) )
	{
		num = int( needle );
		res.is_num = 1;
		res.num = num;
		if ( num <= 0 )
		{
			res.canonical = "mixed";
			res.band = 0;
			res.spec = undefined;
			res.valid = 1;
			return res;
		}
		if ( num <= diff_count() )
		{
			res.band = num;
			res.canonical = diff_preset_from_legacy_band( num );
			res.spec = diff_stage12_spec( res.canonical );
			res.valid = 1;
			return res;
		}
		res.band = 2;
		res.canonical = "regular";
		res.spec = diff_stage12_spec( "regular" );
		res.valid = 0;
		return res;
	}

	idx = diff_find_name( text );
	if ( idx >= 1 )
	{
		res.band = idx;
		res.canonical = diff_id( idx );
		res.spec = diff_stage12_spec( res.canonical );
		res.valid = 1;
		return res;
	}

	res.band = 2;
	res.canonical = "regular";
	res.spec = diff_stage12_spec( "regular" );
	res.valid = 0;
	return res;
}

diff_is_mixed( raw )
{
	res = diff_resolve_raw( raw );
	return res.band < 1;
}

/*
	Returns the team ("allies" or "axis") that bots_skill_own_team applies to, or undefined when inactive:
	  - bots_skill_own_team == "" or "same" -> undefined
	  - teamless modes (FFA dm, Gun Game gun, OIC oic, Juggernaut jugg, or !level.teambased) -> undefined
	  - no human player on allies/axis -> undefined
	  - Infected (infect): applies to allies (survivors) while the human host is a survivor; any infected bot
	    on axis (and all bots once the host becomes infected) follows bots_skill (enemy-team level).
*/
diff_own_team_host_team()
{
	raw = getdvar( "bots_skill_own_team" );
	if ( !isdefined( raw ) || raw == "" || tolower( raw ) == "same" )
		return undefined;

	if ( !isdefined( level.teambased ) || !level.teambased )
		return undefined;

	gt = "";
	if ( isdefined( level.gametype ) )
		gt = tolower( level.gametype );
	if ( gt == "" )
		gt = tolower( getdvar( "g_gametype" ) );

	if ( gt == "dm" || gt == "gun" || gt == "oic" || gt == "jugg" )
		return undefined;

	if ( !isdefined( level.players ) )
		return undefined;

	host_team = undefined;
	first_human_team = undefined;
	for ( i = 0; i < level.players.size; i++ )
	{
		p = level.players[ i ];
		if ( !isdefined( p ) || p maps\mp\bots\_bot_utility::is_bot() )
			continue;
		pt = undefined;
		if ( isdefined( p.pers ) && isdefined( p.pers[ "team" ] ) )
			pt = p.pers[ "team" ];
		else if ( isdefined( p.team ) )
			pt = p.team;
		if ( !isdefined( pt ) || ( pt != "allies" && pt != "axis" ) )
			continue;
		if ( !isdefined( first_human_team ) )
			first_human_team = pt;
		if ( ( isdefined( p.pers ) && isdefined( p.pers[ "bot_host" ] ) && p.pers[ "bot_host" ] ) || p ishost() )
		{
			host_team = pt;
			break;
		}
	}

	target_team = host_team;
	if ( !isdefined( target_team ) )
		target_team = first_human_team;
	if ( !isdefined( target_team ) )
		return undefined;

	if ( gt == "infect" && target_team != "allies" )
		return undefined;

	return target_team;
}

/*
	Resolves the effective difficulty setting for this bot (bots_level > bots_skill_own_team > bots_skill).
*/
diff_effective_resolved()
{
	named = diff_resolve_level_text();
	if ( named.active )
		return named;

	own_team = diff_own_team_host_team();
	if ( isdefined( own_team ) )
	{
		bteam = undefined;
		if ( isdefined( self.pers ) && isdefined( self.pers[ "team" ] ) )
			bteam = self.pers[ "team" ];
		else if ( isdefined( self.team ) )
			bteam = self.team;
		if ( isdefined( bteam ) && bteam == own_team )
			return diff_resolve_raw( getdvar( "bots_skill_own_team" ) );
	}

	return diff_resolve_raw( getdvar( "bots_skill" ) );
}

diff_menu_step( raw, by )
{
	vals = diff_menu_values();
	res = diff_resolve_raw( raw );
	cur = res.canonical;
	idx = 3;
	for ( i = 0; i < vals.size; i++ )
	{
		if ( vals[ i ] == cur )
		{
			idx = i;
			break;
		}
	}
	next = ( idx + by + vals.size ) % vals.size;
	return vals[ next ];
}

diff_own_team_step( raw, by )
{
	vals = diff_own_team_values();
	cur = "same";
	if ( isdefined( raw ) && raw != "" && tolower( "" + raw ) != "same" )
	{
		res = diff_resolve_raw( raw );
		if ( res.valid ) cur = res.canonical;
	}
	idx = 0;
	for ( i = 0; i < vals.size; i++ )
	{
		if ( vals[ i ] == cur )
		{
			idx = i;
			break;
		}
	}
	next = ( idx + by + vals.size ) % vals.size;
	return vals[ next ];
}

/*
	Returns this bot's active v3.2 BotSkillProfile struct (always defined; Regular=50 fallback).
*/
diff_profile()
{
	lname = self bot_skill_get( "level_name" );
	if ( isdefined( lname ) && lname != "" )
	{
		spec = diff_stage12_spec( lname );
		if ( isdefined( spec ) ) return spec;
	}
	base = self bot_skill_get( "base" );
	return diff_stage12_spec( diff_preset_from_legacy_band( base ) );
}

/*
	Beat 2 Difficulty v3.2 lockstep: push this bot's PresetId (0..8 matching botnav_skill_sheet.hpp)
	via kBodySkillProfileV1 (307) on spawn & difficulty change when bots_skill_sheet == 1.
*/
diff_push_native_profile()
{
	if ( !diff_sheet_active() ) return;
	if ( !isplayer( self ) ) return;
	if ( !isdefined( level.bot_builtins ) || !isdefined( level.bot_builtins[ "botnav_op_v2" ] ) ) return;
	prof = self diff_profile();
	[[ level.bot_builtins[ "botnav_op_v2" ] ]]( 307 /* body_skill_profile_v1 */, self getentitynumber(), prof.preset_id );
}

/*
	True when Difficulty v3.2 unc_roster battledad personality filter applies to this bot.
*/
diff_bot_unc_roster()
{
	if ( !diff_sheet_active() ) return false;
	if ( isdefined( self.bot_unc_cameo ) && self.bot_unc_cameo ) return true;
	lname = self bot_skill_get( "level_name" );
	if ( isdefined( lname ) && lname != "" )
		return tolower( lname ) == "unc";
	res = self diff_effective_resolved();
	if ( isdefined( res.spec ) && res.spec.unc_roster ) return true;
	return false;
}

/*
	Difficulty v3.2 Mixed-lobby roll (bots_skill 0 / bots_level "mixed" when bots_skill_sheet == 1):
	Rolls across the 6 human ladder tiers + rare Unc cameos (max 2 battledads per match), NEVER Unfair.
*/
diff_unc_cameo_allowed()
{
	if ( !isdefined( level.bot_unc_allowed ) )
	{
		pct = int( clamp( getdvarint( "bots_skill_unc_cameo" ), 0, 100 ) );
		level.bot_unc_allowed = ( randomint( 100 ) < pct );
	}
	return level.bot_unc_allowed;
}

diff_roll_v32()
{
	if ( !isdefined( level.bot_unc_cameos ) ) level.bot_unc_cameos = 0;
	unc_w = 4;
	if ( !diff_unc_cameo_allowed() || level.bot_unc_cameos >= 2 ) unc_w = 0;
	// Weights: Rookie 12, Casual 20, Regular 30, Veteran 20, Elite 10, Legend 4, Unc cameo 0..4
	total = 12 + 20 + 30 + 20 + 10 + 4 + unc_w;
	r = randomint( total );
	if ( r < 12 ) return diff_stage12_spec( "rookie" );
	r -= 12;
	if ( r < 20 ) return diff_stage12_spec( "casual" );
	r -= 20;
	if ( r < 30 ) return diff_stage12_spec( "regular" );
	r -= 30;
	if ( r < 20 ) return diff_stage12_spec( "veteran" );
	r -= 20;
	if ( r < 10 ) return diff_stage12_spec( "elite" );
	r -= 10;
	if ( r < 4 ) return diff_stage12_spec( "legend" );
	level.bot_unc_cameos++;
	self.bot_unc_cameo = true;
	return diff_stage12_spec( "unc" );
}

/*
	Gun-up habit spec for this bot: minimum belief prob % to pre-ADS and whether all
	personalities may pre-ADS. Reads the named skill profile when bots_skill_sheet >= 1 and
	bots_level is active, otherwise reads the level's row.tune cells.
*/
diff_gun_up_spec()
{
	out = spawnstruct();
	if ( diff_sheet_active() )
	{
		lname = self bot_skill_get( "level_name" );
		if ( isdefined( lname ) && lname != "" )
		{
			spec = diff_stage12_spec( lname );
			if ( isdefined( spec ) )
			{
				out.min_prob_pct = spec.pre_ads_min_prob_pct;
				out.all_arch = spec.pre_ads_all_arch;
				return out;
			}
		}
	}

	out.min_prob_pct = self diff_val( "pre_ads_min_prob_pct" );
	out.all_arch = self diff_val( "pre_ads_all_arch" );
	return out;
}

/*
	Resolves bots_level (text setting) ONLY when bots_skill_sheet >= 1 and bots_level is non-empty.
	Returns a struct { active, raw, canonical, band, spec, valid }:
	  - active=0 -> bots_skill runs unchanged (legacy default when bots_skill_sheet == 0).
	  - active=1, valid=1 -> band is 0 (mixed) or 1..N, canonical is preset name ("mixed", spec.name, or band preset), spec is skill profile struct if named.
	  - active=1, valid=0 -> unknown bots_level name (NEVER silently 0 / mixed); fallback band is 2 (Regular).
*/
diff_resolve_level_text()
{
	res = spawnstruct();
	res.active = 0;
	res.raw = "";
	res.canonical = "";
	res.band = -1;
	res.spec = undefined;
	res.valid = 0;

	if ( !diff_sheet_active() )
	{
		return res;
	}

	raw = getdvar( "bots_level" );
	if ( !isdefined( raw ) || raw == "" )
	{
		return res;
	}

	res.active = 1;
	res.raw = raw;
	needle = tolower( raw );

	if ( needle == "mixed" )
	{
		res.canonical = "mixed";
		res.band = 0;
		res.valid = 1;
		return res;
	}

	spec = diff_stage12_spec( raw );
	if ( isdefined( spec ) )
	{
		res.canonical = spec.name;
		res.band = spec.legacy_band;
		res.spec = spec;
		res.valid = 1;
		return res;
	}

	idx = diff_find_name( raw );
	if ( idx >= 1 )
	{
		res.canonical = diff_preset_from_legacy_band( idx );
		res.band = idx;
		res.valid = 1;
		return res;
	}

	// Unknown bots_level name: NEVER silently 0 (mixed). Flag invalid and fall back safely to Regular (2).
	res.canonical = "regular";
	res.band = 2;
	res.valid = 0;
	return res;
}


/*
	This bot's level index.  Defaults to 1 rather than to undefined, because
	every caller of this is a gate and an undefined gate is a crash.
*/
bot_skill_get( key )
{
	if ( isdefined( self.bot_s4_tok ) )
	{
		return [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "s4_sb_get_v1", self.bot_s4_tok, 0, key );
	}
	p = self.pers;
	if ( !isdefined( p ) || !isdefined( p[ "bots" ] ) )
	{
		return undefined;
	}
	if ( maps\mp\bots\_bot_loadout::s4_ready() )
	{
		tok = self maps\mp\bots\_bot_loadout::s4_tok();
		if ( tok > 0 )
		{
			return [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "s4_sb_get_v1", tok, 0, key );
		}
		return undefined;
	}
	if ( !isdefined( p[ "bots" ][ "skill" ] ) )
	{
		return undefined;
	}
	return p[ "bots" ][ "skill" ][ key ];
}

bot_skill_set( key, val )
{
	if ( isdefined( self.bot_s4_tok ) )
	{
		[[ level.bot_builtins[ "botnav_op_v2" ] ]]( "s4_sb_set_v2", self.bot_s4_tok, 0, key, val );
		return;
	}
	p = self.pers;
	if ( !isdefined( p ) || !isdefined( p[ "bots" ] ) )
	{
		return;
	}
	if ( maps\mp\bots\_bot_loadout::s4_ready() )
	{
		tok = self maps\mp\bots\_bot_loadout::s4_tok();
		if ( tok > 0 )
		{
			[[ level.bot_builtins[ "botnav_op_v2" ] ]]( "s4_sb_set_v2", tok, 0, key, val );
		}
		return;
	}
	if ( !isdefined( p[ "bots" ][ "skill" ] ) )
	{
		self.pers[ "bots" ][ "skill" ] = [];
	}
	self.pers[ "bots" ][ "skill" ][ key ] = val;
}

bot_skill_has( key )
{
	return isdefined( self bot_skill_get( key ) );
}

bot_behav_get( key )
{
	if ( isdefined( self.bot_s4_tok ) )
	{
		return [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "s4_sb_get_v1", self.bot_s4_tok, 1, key );
	}
	p = self.pers;
	if ( !isdefined( p ) || !isdefined( p[ "bots" ] ) )
	{
		return undefined;
	}
	if ( maps\mp\bots\_bot_loadout::s4_ready() )
	{
		tok = self maps\mp\bots\_bot_loadout::s4_tok();
		if ( tok > 0 )
		{
			return [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "s4_sb_get_v1", tok, 1, key );
		}
		return undefined;
	}
	if ( !isdefined( p[ "bots" ][ "behavior" ] ) )
	{
		return undefined;
	}
	return p[ "bots" ][ "behavior" ][ key ];
}

bot_behav_set( key, val )
{
	if ( isdefined( self.bot_s4_tok ) )
	{
		[[ level.bot_builtins[ "botnav_op_v2" ] ]]( "s4_sb_set_v2", self.bot_s4_tok, 1, key, val );
		return;
	}
	p = self.pers;
	if ( !isdefined( p ) || !isdefined( p[ "bots" ] ) )
	{
		return;
	}
	if ( maps\mp\bots\_bot_loadout::s4_ready() )
	{
		tok = self maps\mp\bots\_bot_loadout::s4_tok();
		if ( tok > 0 )
		{
			[[ level.bot_builtins[ "botnav_op_v2" ] ]]( "s4_sb_set_v2", tok, 1, key, val );
		}
		return;
	}
	if ( !isdefined( p[ "bots" ][ "behavior" ] ) )
	{
		self.pers[ "bots" ][ "behavior" ] = [];
	}
	self.pers[ "bots" ][ "behavior" ][ key ] = val;
}

bot_behav_has( key )
{
	return isdefined( self bot_behav_get( key ) );
}

diff_band()
{
	v = self bot_skill_get( "base" );

	if ( !isdefined( v ) )
	{
		return 1;
	}

	return v;
}

/*
	A row.tune scalar for this bot's level -- the replacement for a per-band
	ladder function.

	A key the table does not define returns 0 AND SAYS SO ONCE.  Silence here
	would be a feature that quietly reads as off, which is the exact failure
	tools/dvars.py was written to catch in dvars.  tools/difficulty.py --check
	makes it a static error as well, which is the real guard; this print is
	what happens if someone skips the check.
*/
diff_val( key )
{
	if ( diff_is_native() )
	{
		got = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "datablock_diff_get_v1", self diff_band(), "tune", key );
		if ( !isdefined( got ) || got.size < 2 || !got[ 0 ] )
		{
			diff_complain( "tune", key );
			return 0;
		}
		return got[ 1 ];
	}
	row = diff_row( self diff_band() );

	if ( !isdefined( row.tune[ key ] ) )
	{
		diff_complain( "tune", key );
		return 0;
	}

	return row.tune[ key ];
}

/*
	A row.caps gate for this bot's level: 1 if this level may do the thing.

	Fails CLOSED on an unknown key, and complains.  Closed rather than open
	because a capability that silently switches ON is a behaviour change
	nobody asked for, while one that switches off shows up in any probe that
	counts the events.
*/
diff_cap( key )
{
	if ( diff_is_native() )
	{
		got = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "datablock_diff_get_v1", self diff_band(), "caps", key );
		if ( !isdefined( got ) || got.size < 2 || !got[ 0 ] )
		{
			diff_complain( "caps", key );
			return 0;
		}
		return got[ 1 ];
	}
	row = diff_row( self diff_band() );

	if ( !isdefined( row.caps[ key ] ) )
	{
		diff_complain( "caps", key );
		return 0;
	}

	return row.caps[ key ];
}

/*
	Once per bad key per map, not once per call: this sits inside gates that
	run every frame for every bot.
*/
diff_complain( kind, key )
{
	if ( !isdefined( level.bot_diff_complained ) )
	{
		level.bot_diff_complained = [];
	}

	if ( isdefined( level.bot_diff_complained[ kind + "." + key ] ) )
	{
		return;
	}

	level.bot_diff_complained[ kind + "." + key ] = true;

	maps\mp\bots\_bot_utility::BotBuiltinPrintConsole(
		"Bot Warfare diff: NO SUCH " + kind + " KEY " + key +
		" -- reading 0. Run python tools/difficulty.py --check" );
}

// ------------------------------------------------------------ stamping it

/*
	Writes this level's skill and behaviour cells onto the bot.  Called from
	_bot_script::bot_skill_stamps() in place of the seven-case switch it replaces.

	Only the keys the table carries are written, so anything else living in
	the bot's skill map -- quickscope, and any future skill axis -- is
	left alone, exactly as the switch left it alone.
*/
/*
	Stamps v3.2 baseline vision fields from this bot's active profile when bots_skill_sheet >= 1.
	Runs inside diff_stamp() immediately BEFORE _bot_personality::bot_apply_personality() so all
	archetype multipliers (react_mult, dist_mult, remember_mult, fov_add) and _bot_episode.gsc's
	cur_weap_dist_multi + ADS FOV narrowing compose cleanly on top of the exact v3.2 tier baseline.
*/
diff_stamp_v32_vision()
{
	if ( !diff_sheet_active() ) return;
	prof = self diff_profile();
	if ( !isdefined( prof ) ) return;
	self bot_skill_set( "init_react_time", prof.init_react_ms );
	self bot_skill_set( "remember_time", prof.remember_ms );
	self bot_skill_set( "fov", prof.fov_cos );
	self bot_skill_set( "dist_start", prof.dist_start_u );
	self bot_skill_set( "dist_max", prof.dist_max_u );
	self bot_skill_set( "aim_time", prof.aim_time_s );
	self bot_skill_set( "shoot_after_time", prof.shoot_after_time_s );
}

diff_stamp()
{
	if ( diff_is_native() )
	{
		band = self diff_band();
		pa = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "datablock_diff_section_v1", band, "skill", 0 );
		for ( i = 0; i + 1 < pa.size; i += 2 )
			self bot_skill_set( pa[ i ], pa[ i + 1 ] );
		pb = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "datablock_diff_section_v1", band, "behavior", 0 );
		for ( i = 0; i + 1 < pb.size; i += 2 )
			self bot_behav_set( pb[ i ], pb[ i + 1 ] );
		self diff_stamp_v32_vision();
		self diff_push_native_profile();
		return;
	}
	row = diff_row( self diff_band() );

	keys = getarraykeys( row.skill );

	for ( i = 0; i < keys.size; i++ )
	{
		self bot_skill_set( keys[ i ], row.skill[ keys[ i ] ] );
	}

	keys = getarraykeys( row.behavior );

	for ( i = 0; i < keys.size; i++ )
	{
		self bot_behav_set( keys[ i ], row.behavior[ keys[ i ] ] );
	}
	self diff_stamp_v32_vision();
	self diff_push_native_profile();
}

// ------------------------------------------------- the live dvar mirror

/*
	Every cell of every level is also a dvar, named bots_diff_<level>_<key>.

	force 0 registers only cells nobody has set, so a value already in
	server.cfg when the map loads WINS over this file.  force 1 overwrites,
	which is what bots_diff_reset does.
*/
diff_register( force )
{
	if ( !isdefined( force ) )
	{
		force = 0;
	}

	if ( diff_is_native() )
	{
		secs = [ "skill", "behavior", "tune", "caps" ];
		for ( i = 1; i <= diff_count(); i++ )
		{
			meta = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "datablock_diff_meta_v1", i );
			if ( !isdefined( meta ) || meta.size < 2 ) continue;
			id = meta[ 1 ];
			for ( s = 0; s < secs.size; s++ )
			{
				pairs = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "datablock_diff_section_v1", i, secs[ s ], 1 );
				for ( j = 0; j + 1 < pairs.size; j += 2 )
				{
					name = "bots_diff_" + id + "_" + pairs[ j ];
					if ( force || getdvar( name ) == "" ) setdvar( name, pairs[ j + 1 ] );
				}
			}
		}
		return;
	}
	for ( i = 1; i <= diff_count(); i++ )
	{
		row = diff_row( i );

		diff_register_map( row.id, row.skill, force );
		diff_register_map( row.id, row.behavior, force );
		diff_register_map( row.id, row.tune, force );
		diff_register_map( row.id, row.caps, force );
	}
}

diff_register_map( id, m, force )
{
	keys = getarraykeys( m );

	for ( i = 0; i < keys.size; i++ )
	{
		name = "bots_diff_" + id + "_" + keys[ i ];

		if ( force || getdvar( name ) == "" )
		{
			setdvar( name, m[ keys[ i ] ] );
		}
	}
}

/*
	Reads the dvars back into the table.  GSC arrays assign by value -- the
	reason _bot_personality::bot_apply_personality copies the skill map out,
	edits it and writes it back -- so each map is returned and reassigned
	rather than mutated in place.
*/
diff_refresh( only, force )
{
	if ( diff_is_native() ) return;
	for ( i = 1; i <= diff_count(); i++ )
	{
		// One level a step (diff_think): `only` is its index, undefined for all four.
		if ( isdefined( only ) && i != only )
		{
			continue;
		}

		// A spawnstruct is a reference, so writing row.skill here writes the
		// stored row -- which is what the array-by-value note above is about:
		// the MAPS need reassigning, the struct holding them does not.
		row = diff_row( i );

		row.skill = diff_refresh_map( row.id, row.skill, force );
		row.behavior = diff_refresh_map( row.id, row.behavior, force );
		row.tune = diff_refresh_map( row.id, row.tune, force );
		row.caps = diff_refresh_map( row.id, row.caps, force );
	}
}

/*
	**A cell is written only when its dvar differs from it**, unless `force`.
	m arrives by value, so the first write copies the whole map; before this every step wrote
	every cell and so copied all sixteen maps a second, on every server, for values that had
	not changed. `force` is the first step after a load, a switch-on or a reset: it writes
	every cell as every step used to, which is also what turns the authored ints into the
	floats every reader has met since the mirror existed. The name is the map's prefix plus
	the key, one join a cell where there were three.
*/
diff_refresh_map( id, m, force )
{
	keys = getarraykeys( m );
	pre = "bots_diff_" + id + "_";

	for ( i = 0; i < keys.size; i++ )
	{
		key = keys[ i ];
		name = pre + key;
		raw = getdvar( name );

		/* **An unset dvar reads "" and getdvarfloat() on it reads 0.**  That
		   is how a table cell becomes a silent zero, so an unset dvar keeps
		   the authored value instead of overwriting it with nothing.  It
		   should never happen -- diff_register ran first -- but the failure
		   is invisible and the guard is one comparison. */
		if ( raw == "" )
		{
			continue;
		}

		if ( isstring( m[ key ] ) )
		{
			if ( force || m[ key ] != raw )
			{
				m[ key ] = raw;
			}
		}
		else
		{
			v = getdvarfloat( name );

			if ( force || m[ key ] != v )
			{
				m[ key ] = v;
			}
		}
	}

	return m;
}

/*
	The live-tuning thread.  bots_diff_live is the seconds between its steps;
	0 switches the mirror off and the authored numbers stand. With it off
	nothing is re-read at all: a bots_diff_* value pushed mid-match, or set
	before the match loads, never reaches the table, and bots_diff_reset is
	not looked at.

	**One level a step, in turn.** The first step after a load,
	a switch-on or a reset re-reads all four levels and writes every cell, so
	a value set before the match loads wins as it always did. Every later
	step re-reads one level, and writes only what changed. It used to re-read
	all 252 cells every second and copy sixteen maps doing it, on every
	server, for a table nobody had touched.

	Worst case between typing a dvar and feeling it is four steps plus
	difficulty()'s own five seconds.
*/
diff_think()
{
	turn = 0; // the level the last step re-read
	fresh = true; // the next step re-reads all four and writes every cell

	for ( ;; )
	{
		period = getdvarfloat( "bots_diff_live" );

		if ( period <= 0 )
		{
			wait 1;
			continue;
		}

		wait( period );

		reset = getdvarint( "bots_diff_reset" );
		if ( reset )
		{
			setdvar( "bots_diff_reset", 0 );
			diff_boot();
			diff_register( 1 );

			maps\mp\bots\_bot_utility::BotBuiltinPrintConsole(
				"Bot Warfare diff: reset -- " + diff_count() +
				" levels reloaded from _bot_difficulty.gsc" );
			fresh = true;
		}

		if ( fresh )
		{
			diff_refresh( undefined, true );
			fresh = false;
			continue;
		}

		turn = turn % diff_count() + 1;
		diff_refresh( turn, false );
	}
}

// ------------------------------------------------------ picking a level

/*
	The level a bot starts on, called once from _bot_script::set_diff().

	bots_skill 1..N  that level, every bot.  This is the setting a player
	                 picks and it is the one promise this rework exists to
	                 keep: every bot plays at it, archetypes included.
	bots_skill 0     mixed.  Either the per-team counts in
	                 bots_skill_mix_axis / _allies, applied by
	                 _bot::diffBots_loop, or -- with no counts set -- one
	                 weighted roll per bot, here, which never changes again.
*/
diff_pick()
{
	res = self diff_effective_resolved();

	if ( res.band >= 1 )
	{
		self bot_skill_set( "base", res.band );
		if ( isdefined( res.spec ) )
		{
			self bot_skill_set( "level_name", res.spec.name );
			self.bot_never_tilts = res.spec.never_tilts;
			self.bot_skill_src = res.spec.name;
		}
		else if ( isdefined( res.valid ) && res.valid )
		{
			id = diff_id( res.band );
			self bot_skill_set( "level_name", id );
			self.bot_skill_src = id;
		}
		else
		{
			self bot_skill_set( "level_name", "regular" );
			self.bot_never_tilts = 0;
			self.bot_skill_src = "regular";
		}
		self diff_push_native_profile();
		return;
	}

	self.bot_skill_src = "mixed";
	if ( diff_sheet_active() )
	{
		sp = undefined;
		lobby_tier = self maps\mp\bots\_bot_identity::identity_lobby_tier();
		if ( isdefined( lobby_tier ) )
			sp = diff_stage12_spec( lobby_tier );
		if ( !isdefined( sp ) )
			sp = self diff_roll_v32();
		else if ( sp.unc_roster )
		{
			self.bot_unc_cameo = true;
			if ( !isdefined( level.bot_unc_cameos ) ) level.bot_unc_cameos = 0;
			level.bot_unc_cameos++;
		}
		self bot_skill_set( "base", sp.legacy_band );
		self bot_skill_set( "level_name", sp.name );
		self.bot_never_tilts = sp.never_tilts;
		if ( sp.unc_roster )
			self maps\mp\bots\_bot_personality::bot_unc_cameo_nudge();
		self diff_push_native_profile();
		return;
	}

	self bot_skill_set( "base", diff_roll() );
}

/*
	What a bots_skill value actually resolves to: a level 1..N, or 0 meaning
	mixed.  It is decided HERE, at the point of use, and the dvar is never
	rewritten -- which is what lets agentlab's readback compare what it asked
	for against what the server reports with no special case for this one dvar.

	**diff_announce() calls this too, and that is the whole point of it being a
	function.**  The boot line has to name what the bot will actually do; if it
	computed that separately the two could disagree, which is the specific way
	a status line becomes worse than no status line.  Anything at or below zero
	is mixed rather than an error, because that is what diff_pick does with it.
*/
diff_setting_level( setting )
{
	if ( setting < 1 )
	{
		return 0;
	}

	// Out-of-range values above the table are reported as errors rather than silently
	// clamped. The bots play the pack's default, Medium, the same 2 that _bot.gsc
	// writes when bots_skill is unset, and diff_announce says so as an ERROR on the console and on
	// every player's screen. Nothing is clamped to the top level any more.
	if ( setting > diff_count() )
	{
		return 2;
	}

	return int( setting );
}

/*
	One weighted roll over the levels, from bots_skill_mix.

	The shipped weights approximate what stock's bots_skill 0 did: a normal
	distribution with mean 3.5 and sd 1.75 over bands 1..7, which lands about
	26% in bands 1-2, 37% in 3-4, 31% in 5-6 and 7% on band 7.
*/
diff_roll()
{
	weights = diff_spec( getdvar( "bots_skill_mix" ), "bots_skill_mix" );
	total = 0;

	for ( i = 1; i <= diff_count(); i++ )
	{
		total = total + weights[ i ];
	}

	if ( total <= 0 )
	{
		return randomintrange( 1, diff_count() + 1 );
	}

	roll = randomint( total );

	for ( i = 1; i <= diff_count(); i++ )
	{
		roll = roll - weights[ i ];

		if ( roll < 0 )
		{
			return i;
		}
	}

	return diff_count();
}

/*
	Parses a comma list of N numbers into a 1..N array.  Short lists pad with
	zero, long ones are truncated, and either says so once -- a mix spec
	written for a different level count is precisely the thing that should
	not fail silently.
*/
diff_spec( raw, who )
{
	out = [];

	for ( i = 1; i <= diff_count(); i++ )
	{
		out[ i ] = 0;
	}

	if ( !isdefined( raw ) || raw == "" )
	{
		return out;
	}

	bits = strtok( raw, "," );

	if ( bits.size != diff_count() )
	{
		diff_complain( "spec", who + "=" + raw + " has " + bits.size +
			" entries for " + diff_count() + " levels" );
	}

	for ( i = 0; i < bits.size && i < diff_count(); i++ )
	{
		out[ i + 1 ] = int( bits[ i ] );
	}

	return out;
}

// --------------------------------------------------------- the old dvar

/*
	bots_skill used to hold four different things in one integer: 0 random,
	1..7 a band, 8 per-team custom, 9 complete random.  It now holds 0 or a
	level, and the two behaviours have their own dvars.

	**THIS DOES NOT MIGRATE A VALUE IN 1..N AND MUST NOT LEARN TO.** Silently
	rewriting numeric values behind a migration flag makes one dvar mean two things
	depending on prior state:

	  * A NEW config saying bots_skill 2, meaning medium, was read as "old band
	    2" and remapped to 1, easy.  Silently, and permanently, because the flag
	    assumed every config predated the change INCLUDING the ones written
	    after it.  There is no default for such a flag that is right: "new"
	    would have broken every existing config instead.  The flag was the
	    defect, so the flag is gone rather than corrected.
	  * The same number meant different things depending on HOW it arrived.
	    bots_skill 4 in server.cfg is read before init() and was remapped;
	    /set bots_skill 4 typed after boot was not.  One dvar, one value, two
	    levels, decided by delivery path.

	It also turned every batch in the lab INVALID within twenty minutes of
	shipping, because agentlab's readback compares what it asked for against
	what the server reports, and the server had quietly stopped reporting it.
	The gate was right and lowering it would have buried this.

	So: **1..N is literal, always, and bots_skill is never rewritten.**  What is
	left here is announcement. Legacy values 8 and 9 are no longer translated;
	they behave like any out-of-range value above the table.
*/
diff_announce()
{
	named = diff_resolve_level_text();
	if ( named.active )
	{
		if ( !named.valid )
		{
			diff_say( "ERROR: bots_level \"" + named.raw + "\" is not a known level name." );
			diff_say( "ERROR: valid names are mixed, rookie, casual, regular, veteran, elite, legend, unc, unfair, aim_only (aliases: easiest, easy, medium, hard, hardest)." );
			diff_say( "ERROR: bots play " + diff_title( named.band ) + " until bots_level is set to a valid name." );
			level thread diff_warn_level_screen( named.raw, named.band );
			return;
		}

		if ( named.band < 1 )
		{
			diff_say( "bots_level \"" + named.raw + "\" = Mixed (bots_skill_sheet 1)." );
			return;
		}

		if ( isdefined( named.spec ) )
		{
			diff_say( "bots_level \"" + named.raw + "\" = " + named.spec.label + " (" + named.spec.name +
				", R" + named.spec.reflexes + "/A" + named.spec.aim + "/H" + named.spec.habits +
				"/G" + named.spec.game_sense + "/S" + named.spec.steadiness + ", base band " + named.band + ")." );
			return;
		}

		diff_say( "bots_level \"" + named.raw + "\" = " + diff_title( named.band ) +
			" (level " + named.band + " of " + diff_count() + ")." );
		return;
	}

	raw = getdvar( "bots_skill" );
	res = diff_resolve_raw( raw );

	if ( !res.valid )
	{
		if ( res.is_num )
		{
			diff_say( "ERROR: bots_skill " + res.num + " is not a level." );
			diff_say( "ERROR: valid levels are mixed, rookie, casual, regular, veteran, elite, legend, unc, unfair, aim_only (or legacy 0 to " + diff_count() + ")." );
			diff_say( "ERROR: bots play level " + res.band + " (" + diff_title( res.band ) +
				") until it is set to a valid level." );
			level thread diff_warn_screen( res.num, res.band );
		}
		else
		{
			diff_say( "ERROR: bots_skill \"" + res.raw + "\" is not a known level." );
			diff_say( "ERROR: valid values are mixed, rookie, casual, regular, veteran, elite, legend, unc, unfair, aim_only (aliases: easiest, easy, medium, hard, hardest; or 0-" + diff_count() + ")." );
			diff_say( "ERROR: bots play Regular (level " + res.band + ") until bots_skill is set to a valid value." );
			level thread diff_warn_level_screen( res.raw, res.band );
		}
	}
	else if ( res.band < 1 )
	{
		if ( diff_sheet_active() )
		{
			diff_say( "bots_skill " + raw + " = Mixed. Each bot rolls once (6-tier ladder + rare Unc cameos, unless bots_skill_mix_axis or _allies set counts)." );
		}
		else
		{
			diff_say( "bots_skill " + raw + " = mixed. Each bot rolls once " +
				"against bots_skill_mix \"" + getdvar( "bots_skill_mix" ) +
				"\", unless bots_skill_mix_axis or _allies set counts." );
		}
	}
	else if ( diff_sheet_active() && isdefined( res.spec ) )
	{
		diff_say( "bots_skill " + raw + " = " + res.spec.label + " (" + res.spec.name +
			", R" + res.spec.reflexes + "/A" + res.spec.aim + "/H" + res.spec.habits +
			"/G" + res.spec.game_sense + "/S" + res.spec.steadiness + ", base band " + res.band + ")." );
	}
	else
	{
		diff_say( "bots_skill " + raw + " = " + diff_title( res.band ) +
			" (level " + res.band + " of " + diff_count() + ")." );
	}

	own_raw = getdvar( "bots_skill_own_team" );
	if ( isdefined( own_raw ) && own_raw != "" && tolower( own_raw ) != "same" )
	{
		own_res = diff_resolve_raw( own_raw );
		if ( !own_res.valid )
		{
			diff_say( "ERROR: bots_skill_own_team \"" + own_raw + "\" is not a known level (valid: same, mixed, rookie, casual, regular, veteran, elite, legend, unc, unfair, aim_only)." );
		}
		else
		{
			diff_say( "bots_skill_own_team \"" + own_raw + "\" = " + diff_own_team_label( own_raw ) +
				" (team-based modes only; auto-ignored in FFA/Gun Game/OIC; Infected follows enemy level once infected)." );
		}
	}
}

diff_say( what )
{
	maps\mp\bots\_bot_utility::BotBuiltinPrintConsole( "Bot Warfare diff: " + what );
}

/*
	The off-scale ERROR on every player's screen: four times, eight seconds apart, from the
	level's start, so a host who never reads the console sees it before the first fight. On
	the console it is printed once at boot (diff_announce). No switch: an error is not optional.
*/
diff_warn_screen( setting, band )
{
	level endon( "game_ended" );

	for ( i = 0; i < 4; i++ )
	{
		wait 8;
		iprintlnbold( "Bot difficulty ERROR: bots_skill " + setting + " is not a level." );
		iprintlnbold( "Levels: 0 mixed, 1 to " + diff_count() + ". Bots play " + diff_title( band ) + "." );
	}
}

diff_warn_level_screen( raw_name, fallback_band )
{
	level endon( "game_ended" );

	for ( i = 0; i < 4; i++ )
	{
		wait 8;
		iprintlnbold( "Bot difficulty ERROR: \"" + raw_name + "\" is not a known level." );
		iprintlnbold( "Valid: mixed, rookie, casual, regular, veteran, elite, legend, unc, unfair, aim_only. Playing " + diff_title( fallback_band ) + "." );
	}
}

// ------------------------------------------------------ the menu's cursor

/*
	Which level the in-game menu's mix rows are adjusting.  The eight rows
	this replaces named two bands in their own text ("hard bots on axis"),
	which is the shape that breaks the moment the levels change; one cursor
	plus one pair of rows says whatever the table says.
*/
diff_menu_sel()
{
	return int( clamp( getdvarint( "bots_skill_mix_sel" ), 1, diff_count() ) );
}

/*
	A team's mix spec, parsed.

	**BOTH DVAR NAMES ARE WRITTEN OUT IN FULL, on purpose.**  The obvious
	version of this builds the name by pasting the team onto a prefix, and
	tools/dvars.py cannot see a name built that way -- it would report both
	dvars as registered and never read, which is the state it exists to
	catch.  Two literals cost two lines and keep the dvar inventory honest.

	The same is true of the whole bots_diff_* family, which IS built by
	concatenation and is invisible to dvars.py for that reason.  Nothing can
	be done about that one -- there are four levels times forty cells of them
	-- so tools/difficulty.py covers that family instead, and dvars.py is not
	the place to look for them.
*/
diff_mix_spec( team )
{
	if ( team == "axis" )
	{
		return diff_spec( getdvar( "bots_skill_mix_axis" ), "bots_skill_mix_axis" );
	}

	return diff_spec( getdvar( "bots_skill_mix_allies" ), "bots_skill_mix_allies" );
}

/*
	One level's count out of a team's mix spec.
*/
diff_mix_count( team, band )
{
	spec = diff_mix_spec( team );

	if ( band < 1 || band > diff_count() )
	{
		return 0;
	}

	return spec[ band ];
}

/*
	Writes one level's count back into a team's mix spec, rebuilding the whole
	comma list so a spec that was empty or the wrong length comes back the
	right length.
*/
diff_mix_set( team, band, n )
{
	spec = diff_mix_spec( team );

	if ( band >= 1 && band <= diff_count() )
	{
		spec[ band ] = n;
	}

	out = "";

	for ( i = 1; i <= diff_count(); i++ )
	{
		if ( i > 1 )
		{
			out = out + ",";
		}

		out = out + spec[ i ];
	}

	// Literal names again, for the reason diff_mix_spec gives.
	if ( team == "axis" )
	{
		setdvar( "bots_skill_mix_axis", out );
	}
	else
	{
		setdvar( "bots_skill_mix_allies", out );
	}
}

// ---------------------------------------------------------------- labels

/*
	What the menu and the console call a bots_skill value.  Built from the
	table, so a level added below names itself everywhere.
*/
diff_label( setting )
{
	res = diff_resolve_raw( setting );
	if ( !res.valid )
	{
		if ( res.is_num )
			return "out of range (1-" + diff_count() + ")";
		return "invalid (" + res.raw + ")";
	}
	if ( res.band < 1 )
		return "Mixed";
	if ( isdefined( res.spec ) )
		return res.spec.label;
	return diff_title( res.band );
}

diff_own_team_label( setting )
{
	if ( !isdefined( setting ) || setting == "" || tolower( "" + setting ) == "same" )
		return "Same";
	return diff_label( setting );
}

