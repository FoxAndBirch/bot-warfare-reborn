/*
	_bot_personality
	Gives every bot a fixed archetype for the whole match, plus a mood that
	drifts with how the match is going for it.

	Bot Warfare's difficulty() re-stamps every skill and behaviour value from
	the difficulty table once every five seconds, so anything written onto a
	bot from the outside is gone within five seconds.  This module is
	therefore driven *from inside* that loop: difficulty() calls
	bot_apply_personality() the moment it has finished writing the baseline, and
	we scale that baseline.  Doing it anywhere else does not survive.

	AN ARCHETYPE NEVER MOVES A BOT TO A DIFFERENT DIFFICULTY LEVEL.  It says
	what kind of player this bot is by scaling the level's own numbers, and
	the level the server picked is the level every bot plays at.  See
	DIFFICULTY.md, "What belongs to the level and what belongs to the
	archetype".
*/

#include common_scripts\utility;
#include maps\mp\_utility;
#include maps\mp\bots\_bot_utility;

/*
	Called from _bot::init.
*/
init()
{
	if ( getdvar( "bots_personality" ) == "" )
	{
		setdvar( "bots_personality", 1 ); // 0 off, 1 random per bot, 2 forced to bots_personality_force
	}

	if ( getdvar( "bots_personality_force" ) == "" )
	{
		setdvar( "bots_personality_force", "rusher" ); // used by all-same mode and the selected-bot action
	}

	if ( getdvar( "bots_personality_mood" ) == "" )
	{
		setdvar( "bots_personality_mood", 1 ); // bots get hot/tilted/cocky as the match goes
	}

	if ( getdvar( "bots_personality_streamer" ) == "" )
	{
		setdvar( "bots_personality_streamer", 50 ); // % of matches that get a Streamer at all
	}

	if ( getdvar( "bots_personality_actualbot" ) == "" )
	{
		setdvar( "bots_personality_actualbot", 50 ); // % of matches that get an Actual Bot at all; the debug roster leaves it out whatever this says
	}

	if ( getdvar( "bots_personality_announce" ) == "" )
	{
		setdvar( "bots_personality_announce", 1 ); // log each bot's archetype to the console
	}

	if ( getdvar( "bots_personality_names" ) == "" )
	{
		setdvar( "bots_personality_names", 1 ); // a bot's name biases which archetype it gets
	}

	if ( getdvar( "bots_personality_names_stable" ) == "" )
	{
		setdvar( "bots_personality_names_stable", 0 ); // 1: the same name always gets the same one; off, since every fresh boot deals the same names
	}

	if ( getdvar( "bots_personality_roster" ) == "" )
	{
		setdvar( "bots_personality_roster", 0 ); // debug: one of each archetype, in order
	}

	if ( isdefined( level.bot_tables_status ) && level.bot_tables_status == "ok" &&
		isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v1" ] ) )
	{
		build_personalities_native();
		level.bot_name_leans = undefined;
		level.bot_name_leans_native = true;
		level.bot_name_alphabet = strtok( "a,b,c,d,e,f,g,h,i,j,k,l,m,n,o,p,q,r,s,t,u,v,w,x,y,z,0,1,2,3,4,5,6,7,8,9,_,-,., ", "," );
	}
	else
	{
		level.bot_personalities_native = false;
		build_personalities();
		level.bot_name_leans_native = false;
		build_name_leans();
	}
}

/*
	Makes one archetype and files it under its id.

	Everything a personality can carry is set here, so nothing downstream ever
	has to test whether a field exists.
*/
add_personality( id, title, weight )
{
	p = spawnstruct();

	p.id = id;
	p.title = title;
	p.weight = weight;

	// skill, as multipliers on whatever the difficulty level just wrote
	p.aim_mult = 1.0;      // aim_time -- how long it takes to swing onto a target
	p.react_mult = 1.0;    // init_react_time and reaction_time
	p.offset_mult = 1.0;   // aim_offset_amount -- how far off its first shots land
	p.dist_mult = 1.0;     // dist_start / dist_max -- how far away it bothers engaging
	p.remember_mult = 1.0; // remember_time / no_trace_look_time -- how long it holds an angle
	p.semi_mult = 1.0;     // semi_time -- trigger speed on semi autos
	// Scales the OUT-OF-COMBAT top-up threshold only, never the in-fight one.
	// Below 1.0 is a bot willing to walk around with a part-full magazine.  See
	// _bot_reflex::bot_reload_think for why only that half is personalised.
	p.reload_mult = 1.0;
	p.fov_add = 0.0;       // added to fov: higher is a narrower cone, so less aware

	/* **There is no skill_add and there must not be one again.**  It was an
	   integer here that moved the bot to a different difficulty LEVEL --
	   Sweat +1, Actual Bot -2 -- so a player who chose a difficulty met bots
	   that did not adhere to that difficulty.

	   THE MULTIPLIERS ABOVE ARE HOW AN ARCHETYPE EXPRESSES ITSELF.  Both
	   archetypes that used skill_add already carried large ones -- Sweat
	   0.55 aim / 0.5 react, Actual Bot 2.1 / 2.6 -- so the band shift was
	   a second, coarser copy of the same identity and the only half of it
	   that broke the player's choice.  See DIFFICULTY.md, "What belongs to
	   the level and what belongs to the archetype". */

	// behaviour, absolute 0-100 percentages; -1 leaves the difficulty value alone
	p.b_strafe = -1;
	p.b_nade = -1;
	p.b_sprint = -1;
	p.b_camp = -1;
	p.b_follow = -1;
	p.b_crouch = -1;
	p.b_jump = -1;
	p.quickscope = false;

	// **Acting on information about an enemy nobody can see.**  Every channel --
	// a footstep, an unsilenced shot, the minimap, a flag going hot -- arrives
	// through _bot_memory::bot_note_intel carrying a confidence, and these two
	// decide what this archetype does with it.
	//
	// `intel` is appetite: how often it acts at all.  `intel_pick` is how much
	// it insists the information be GOOD -- at 0 the archetype does not care how
	// solid the tip is, at 100 its appetite scales straight down with the
	// confidence.  Two numbers rather than one because "throws at everything"
	// and "throws only at good info" are different axes, and an archetype can
	// sit anywhere on both.
	p.intel = 35;
	p.intel_pick = 50;

	/* **What to do when contact is lost**, H-047 options 2 and 3. Three axes
	   rather than one mode, for the same reason intel has two: "chases" and
	   "chases the long way round" are different questions, and so are "holds"
	   and "leaves".

	   `push` is whether to go after them at all. `flank` is how -- at 100 it
	   always takes a route across the angle rather than into it. `bail` is
	   what it does INSTEAD of holding when it has decided not to go: at 0 it
	   plants and watches, at 100 it puts ground between itself and whatever
	   it just lost. */
	p.push = 45;
	p.flank = 35;
	p.bail = 20;

	/* **Lost-target decision weights out of 1000** -- push, flank,
	   bail, hold -- read as direct probabilities (bots_lost_weights 2).
	   These defaults serve Loudmouth, Streamer and Gremlin. Low health is a
	   gate before the roll, so an archetype can sit at bail 0 and still break
	   off when hurt. push / flank / bail above stay for modes 0 and 1. */
	p.w_push = 300;
	p.w_flank = 200;
	p.w_bail = 150;
	p.w_hold = 350;

	/* **Cooked frag gamble.** How much missing confidence
	   this archetype bets a live grenade on: at a reposition it pulls the pin
	   and walks with it cooking when a roll lands under this AND this plus the
	   confidence the target is still there reaches 100. 0 never cooks on a
	   guess; 90 cooks on almost nothing. See _bot_internal::bot_nade_repos_think. */
	p.gamble = 20;

	// loadout leanings.  Comma-separated fragments matched against the
	// statstable weapon type / the equipment name; empty means no preference
	// and the stock random pick stands.
	p.weapons = "";
	p.lethal = "";
	// BOT-EQUIPMENT.md E, read only under bots_equip_loadout. p.tactical is the
	// tactical slot's taste, re-rolled like p.lethal. p.lethal_equip is a lethal
	// taste used only where p.lethal states none, so an archetype can want mines
	// (the Sniper covering its back) without moving H-057's measured mix while
	// the switch is off.
	p.tactical = "";
	p.lethal_equip = "";
	p.secondary = "";  // character only; coverage is the default and needs no string
	p.prim_atts = "";  // preferred attachment token on the primary
	p.sec_atts = "";   // preferred attachment token on the sidearm

	// What the archetype is trying to *do*, as comma-separated intents.
	// Perks and proficiencies are scored against these rather than being
	// listed per archetype, so an archetype says "I want to be close and
	// mobile" once and every slot works it out. See intent_perks().
	p.intents = "";

	// Appetite for Overkill: a second primary instead of a sidearm.  This is
	// a *shape* decision, not a perk preference -- it changes what the second
	// slot is and how many attachments it keeps -- so it is settled before
	// either. 20 is roughly the stock rate of landing on it by chance.
	p.overkill = 20;

	// What the archetype actually wants out of a gun, as opposed to which gun
	// it has been told to want.  Used only to let a weapon the weapon mod has
	// changed enough qualify for an archetype whose `weapons` string does not
	// name its class -- an assault rifle given shotgun-close reach and real
	// hipfire is a Rusher's gun whatever the stringtable calls it.
	//
	// want_range 0 means "no profile opinion", which is the default and leaves
	// the class match as the only test.  want_hip is a floor on the calibrated
	// hipfire multiplier, so it can only ever be met by a gun somebody buffed.
	p.want_range = 0;    // world units the archetype likes to fight at
	p.range_tol = 0.25;  // fraction either side that still counts
	p.want_hip = 0;      // minimum cal.hip for a cross-class pick
	// p.reach_min, p.sight: set only on sniper-type archetypes (bot_reach_floor),
	// so the other archetypes carry no field for them.

	// antics and voice
	p.talk = 1.0;        // multiplies every chat chance this bot rolls
	p.pool = "generic";  // which flavour of line it draws from
	p.tilt = 25;         // how readily a losing streak sends it into a meltdown
	p.grudge = 25;       // how readily it starts hunting whoever keeps killing it
	p.tbag = 10;         // teabagging the people it kills
	p.spin = 0;          // 360s before a shot
	p.melee = 0;         // dropping the gun and charging with a knife
	// Whether it picks the knife over a *loaded gun already pointed at
	// somebody* in reach -- a different statement from p.melee, which gates
	// the antics charge from up to 1600 units and is the far bigger
	// commitment.  -1 means "no opinion", i.e. use bots_reflex_knife_pct;
	// p.melee still floors whatever this says, so Knife Rambo needs nothing
	// here.  See _bot_reflex::bot_knife_wants.
	p.knife = -1;
	p.panic = 20;        // flailing when badly hurt
	p.adapts = 45;       // willingness to rebuild its class to counter the enemy
	p.peek = 25;         // jiggle-peeking a corner instead of standing in it
	p.envy = 30;         // stealing the gun that keeps killing it
	p.squad = 35;        // teaming up with a teammate, bot or human
	p.lead = 35;         // chance weight when a joiner picks among bot leaders (BOT-SQUADS.md I)

	// **What a teammate's death costs a route through that ground** (BOT-PATHING.md step 3,
	// design B): a percent weight on the team's baked exposure, read only while
	// bots_path_heat is 1. 0 walks through danger as if it were not there (escalate); 150
	// routes well round it (avoid). Tuned per archetype below.
	p.w_exp = 0;
	p.press = 45;        // walking in on someone it is already shooting at
	p.trigger = 50;      // trigger discipline: how early it lets recoil settle
	p.max_alive = 0;     // 0 for no limit; 1 makes it at most one per match

	// The idle layer's role appetites (_bot_intent::bot_intent_appetite; IDLE-CONCEPT-
	// INTEGRATION.md B12). -1 derives each from the axes above when it is read -- hunt from
	// w_push, hold from w_hold and b_camp, flank from w_flank, support from squad and the
	// aware/sustain intents, scout flat -- so no archetype needs one. Set one to override
	// the derivation for that archetype.
	p.r_hunt = -1;
	p.r_hold = -1;
	p.r_flank = -1;
	p.r_support = -1;
	p.r_scout = -1;

	level.bot_personalities[ id ] = p;
	level.bot_personality_ids[ level.bot_personality_ids.size ] = id;

	return p;
}

/*
	The roster.  Each one should be recognisable within about ten seconds of
	watching it play -- that is the whole point, so the numbers are deliberately
	further apart than anything the difficulty levels do.
*/
build_personalities()
{
	level.bot_personalities = [];
	level.bot_personality_ids = [];

	// Rolled once for the whole match rather than per bot: a capped archetype
	// that is merely rare still turns up in most matches once twelve bots have
	// each had a roll at it.
	level.bot_streamer_allowed = ( randomint( 100 ) < getdvarint( "bots_personality_streamer" ) );
	level.bot_actualbot_allowed = ( randomint( 100 ) < getdvarint( "bots_personality_actualbot" ) );
	level.bot_femboy_allowed = ( randomint( 100 ) < getdvarint( "bots_personality_femboy" ) );

	p = add_personality( "rusher", "Rusher", 11 );
	p.w_push = 650;
	p.w_flank = 200;
	p.w_bail = 0;
	p.w_hold = 150;
	p.intel = 45;
	p.intel_pick = 45;  // throws to open the push, then goes through it
	p.push = 85;        // the whole identity: contact lost means contact renewed
	p.flank = 15;
	p.bail = 5;
	p.gamble = 60;     // pulls the pin before he knows where they went
	p.reload_mult = 0.55;  // runs at people and does not stop to top up
	p.knife = 45;   // closing is the plan, and in reach the knife is the fast kill
	p.overkill = 10;
	p.intents = "close,mobile";
	p.aim_mult = 0.85;
	p.react_mult = 0.8;
	p.dist_mult = 0.55;   // will not fight at range, only closes
	p.remember_mult = 0.5;
	p.b_sprint = 100;
	p.b_camp = 0;
	p.b_crouch = 0;
	p.b_jump = 85;
	p.b_strafe = 85;
	p.b_follow = 10;
	p.tactical = "flash,concussion";
	p.weapons = "smg,shotgun";
	p.secondary = "machine_pistol";  // something to keep spraying with
	p.want_range = 380;   // an AR with real hipfire and close reach counts
	p.want_hip = 1.25;
	p.peek = 15;    // does not peek, arrives
	p.envy = 20;
	p.squad = 25;
	p.lead = 70;
	p.w_exp = 0; // proposal: escalate: walks into the fight
	p.adapts = 40;
	p.press = 95;
	p.trigger = 20;
	p.pool = "rusher";
	p.talk = 1.3;
	p.tilt = 45;
	p.grudge = 40;
	p.panic = 5;

	p = add_personality( "camper", "Camper", 9 );
	p.w_push = 50;
	p.w_flank = 50;
	p.w_bail = 100;
	p.w_hold = 800;
	p.intel = 55;
	p.intel_pick = 40;  // the approach to his angle is worth a grenade on a hunch
	p.push = 15;        // he does not chase, he waits for you to come back
	p.flank = 20;
	p.bail = 10;
	p.gamble = 5;      // a live grenade is not a decision he makes on a guess
	p.reload_mult = 1.00;  // sitting still is exactly when you reload
	p.overkill = 5;
	p.intents = "hold,quiet";
	p.dist_mult = 1.6;
	p.remember_mult = 2.5;  // holds an angle long after you have left
	p.react_mult = 0.7;     // fast on anything walking into its lane
	p.b_camp = 95;
	p.b_sprint = 10;
	p.b_crouch = 80;
	p.b_jump = 0;
	p.b_strafe = 5;
	p.b_nade = 20;
	p.weapons = "lmg,sniper";
	p.tactical = "radar,trophy,scrambler";
	p.lethal = "claymore,betty,bouncing";
	// "weapon_pistol", not "pistol": bot_prefers is a substring test and the
	// statstable calls machine pistols "weapon_machine_pistol", which contains
	// "pistol" -- so the short fragment handed the Camper a G18 or an FMG9
	// about 45% of the time (measured in the section 5 simulator).  That is the
	// Rusher's sidearm, and the Rusher's own "machine_pistol" excludes plain
	// pistols, so the two archetypes overlapped in one direction only.
	// "weapon_pistol" is not a substring of "weapon_machine_pistol", so the
	// longer fragment separates them without leaving the substring idiom.
	p.secondary = "weapon_pistol";
	p.sec_atts = "silencer";   // a Camper that gives its corner away is not one
	p.want_range = 1300;  // anything that holds a lane, whatever its class
	p.range_tol = 0.25;   // tight: at 0.45 this swallowed every assault rifle
	p.peek = 80;    // the whole point of holding a corner
	p.envy = 15;
	p.squad = 5;    // works alone
	p.lead = 10;
	p.w_exp = 150; // proposal: avoid: routes well round where people die
	p.adapts = 10;
	p.press = 5;
	p.trigger = 65;
	p.pool = "camper";
	p.talk = 0.7;
	p.tilt = 15;
	p.tbag = 0;
	p.panic = 35;

	p = add_personality( "sniper", "Sniper", 8 );
	p.w_push = 0;
	p.w_flank = 50;
	p.w_bail = 500;
	p.w_hold = 450;
	p.intel = 10;
	p.intel_pick = 70;  // will not give the nest away for a maybe
	p.push = 5;         // never chases
	p.flank = 10;
	p.bail = 35;        // but relocates rather than holding a burnt angle
	p.gamble = 5;
	p.reload_mult = 0.95;  // a bolt gun is reloaded between shots anyway
	p.knife = 15;   // caught at knife range it has already lost; it is not its answer
	p.overkill = 45;
	p.intents = "hold,quiet";
	/* **1.5 was slow enough to lose fights it should win** (even against a
	   stationary target up close). The slow swing IS the character and it pays
	   off at range, where dist_mult 2.2 puts this archetype; up close it is
	   simply death, and a sniper that cannot punish a mistake in front of it
	   is not a sniper, it is scenery. Eased rather than removed. */
	p.aim_mult = 1.1;      // deliberate, but no longer helpless up close
	p.offset_mult = 0.4;   // but it lands them
	p.dist_mult = 2.2;
	p.semi_mult = 1.2;     // was 1.4; it was paying the slow tax twice
	p.remember_mult = 1.8;
	p.b_camp = 60;
	p.b_crouch = 65;
	p.b_sprint = 25;
	p.b_jump = 0;
	p.b_strafe = 10;
	p.tactical = "radar,smoke";
	p.lethal = "claymore,betty,bouncing";
	// No gun class locks: any gun that kills in two hits
	// at long range (bot_cal_long_reach_of), leaning to the scope's zoom
	// (_bot_loadout::kit_zoom_factor), not "sniper".
	p.reach_min = 1500;  // kitjobs.LONG_REACH, the long job's floor
	p.sight = true;
	p.peek = 70;
	p.envy = 10;
	p.squad = 15;
	p.lead = 20;
	p.w_exp = 150; // proposal: avoid
	p.adapts = 0;
	p.press = 0;
	p.trigger = 90;
	p.pool = "sniper";
	p.talk = 0.8;
	p.spin = 5;

	p = add_personality( "quickscoper", "Quickscoper", 5 );
	p.max_alive = 1;
	p.w_push = 550;
	p.w_flank = 150;
	p.w_bail = 50;
	p.w_hold = 250;
	p.intel = 15;
	p.intel_pick = 60;  // wants the duel, not the trade
	p.push = 70;        // re-peeks for the rematch
	p.flank = 25;
	p.bail = 10;
	p.gamble = 35;
	p.reload_mult = 0.95;  // as the sniper
	p.intents = "mobile";
	p.aim_mult = 0.8;
	p.offset_mult = 0.6;
	p.dist_mult = 1.3;
	p.semi_mult = 0.4;
	p.quickscope = true;
	p.b_jump = 100;
	p.b_strafe = 95;
	p.b_sprint = 95;
	p.b_camp = 0;
	p.b_crouch = 10;
	p.tactical = "flash,concussion";
	p.reach_min = 1500;  // as the sniper: a two-hit kill at range, leaning to the scope
	p.sight = true;
	p.peek = 45;
	p.envy = 25;
	p.squad = 10;
	p.lead = 30;
	p.w_exp = 60; // proposal: comes at it from another angle
	p.adapts = 5;
	p.press = 65;
	p.trigger = 75;
	p.pool = "quickscoper";
	p.talk = 1.6;
	p.tbag = 70;
	p.spin = 55;      // the 360 is the entire personality
	p.tilt = 35;

	p = add_personality( "demolitionist", "Demolition", 8 );
	p.w_push = 200;
	p.w_flank = 350;
	p.w_bail = 100;
	p.w_hold = 350;
	p.intel = 95;
	p.intel_pick = 30;  // the whole identity; b_nade is already 100
	p.push = 55;
	p.flank = 45;       // comes round the side, having shelled the front
	p.bail = 15;
	p.gamble = 80;     // the reason he carries explosives at all
	p.reload_mult = 0.85;  // the gun is the backup; slightly less fussy
	p.overkill = 60;
	p.intents = "close,sustain";
	p.b_nade = 100;
	p.b_camp = 20;
	p.b_sprint = 55;
	p.dist_mult = 1.1;
	p.weapons = "assault";
	p.tactical = "trophy"; // EMP excluded from tactical draw
	p.lethal = "c4,semtex,frag";
	p.peek = 35;
	p.envy = 30;
	p.squad = 45;
	p.lead = 45;
	p.w_exp = 80; // proposal: shells the front, walks round it
	p.adapts = 60;
	p.press = 40;
	p.trigger = 45;
	p.pool = "demolitionist";
	p.talk = 1.2;
	p.tbag = 20;

	p = add_personality( "rambo", "Knife Rambo", 5 );
	p.max_alive = 1;
	p.w_push = 450;
	p.w_flank = 500;
	p.w_bail = 0;
	p.w_hold = 50;
	p.intel = 25;
	p.intel_pick = 35;  // a flash to close the gap is on-brand, a frag is not
	p.push = 90;        // has to close, always
	p.flank = 55;       // and the sideways route is how a knife gets there
	p.bail = 0;
	p.gamble = 15;
	p.reload_mult = 0.55;  // barely cares what is in the gun
	p.overkill = 0;
	p.intents = "close,mobile,quiet";
	p.aim_mult = 1.2;
	p.offset_mult = 1.6;   // genuinely cannot shoot
	p.dist_mult = 0.4;
	p.react_mult = 0.7;
	p.b_sprint = 100;
	p.b_camp = 0;
	p.b_crouch = 0;
	p.b_nade = 0;
	p.b_jump = 70;
	p.b_strafe = 60;
	p.weapons = "smg,shotgun";
	p.tactical = "smoke,concussion";
	p.lethal = "knife";
	p.peek = 0;
	p.envy = 0;     // wants no gun at all
	p.squad = 5;
	p.lead = 50;
	p.w_exp = 0; // proposal: escalate: the knife goes where the fight is
	p.adapts = 0;
	p.press = 100;
	p.trigger = 5;
	p.pool = "rambo";
	p.talk = 1.4;
	p.melee = 85;
	p.tbag = 50;
	p.tilt = 30;
	p.panic = 0;

	p = add_personality( "sweat", "Sweat", 8 );
	p.w_push = 50;
	p.w_flank = 550;
	p.w_bail = 150;
	p.w_hold = 250;
	p.intel = 40;
	p.intel_pick = 90;  // acts on high-confidence information almost exclusively
	p.push = 60;
	p.flank = 75;       // never walks into the angle he just lost somebody in
	p.bail = 20;
	p.gamble = 45;     // calculated rather than reckless
	p.reload_mult = 0.60;  // always moving to the next fight
	p.intents = "mobile,aware";
	p.aim_mult = 0.8; // still quick; 0.55 made the faster spring nearly instant
	p.react_mult = 0.7; // quick reactions without halving Medium delays
	p.offset_mult = 0.5;
	p.semi_mult = 0.5;
	p.dist_mult = 1.4;
	p.fov_add = -0.15;     // wider cone: notices more
	p.b_jump = 100;
	p.b_strafe = 95;
	p.b_sprint = 90;
	p.b_camp = 5;
	p.b_crouch = 25;
	p.tactical = "flash,concussion"; // EMP excluded from tactical draw
	p.weapons = "smg,assault";
	p.peek = 60;    // jump-peeks, because b_jump is 100
	p.envy = 55;    // will absolutely take your gun
	p.squad = 20;
	p.lead = 80;    // the one the others end up following
	p.w_exp = 70; // proposal: hunts round it
	p.adapts = 70;
	p.press = 80;
	p.trigger = 85;
	p.pool = "sweat";
	p.talk = 1.5;
	p.tbag = 90;
	p.tilt = 55;
	p.grudge = 60;
	p.panic = 0;

	/* **Rare, and excluded from the debug coverage roster.** Kept rare like the
	   Streamer (low weight, max 1 alive, per-match roll) so it does not skew
	   typical lobby pacing or telemetry. */
	p = add_personality( "bot", "Actual Bot", 4 );
	p.max_alive = 1;
	p.w_push = 850;
	p.w_flank = 0;
	p.w_bail = 0;
	p.w_hold = 150;
	p.intel = 85;
	p.intel_pick = 0;  // throws at everything, and pick 0 means it truly does not care
	p.push = 75;        // straight at it, every time, which is the joke
	p.flank = 5;
	p.bail = 5;
	p.gamble = 30;
	p.reload_mult = 1.18;  // reloads after almost every shot, which on a segmented weapon clamps to 'whenever it is not full' -- the characterful extreme of this field
	p.knife = 10;   // Actual Bot does the unimpressive thing, and a knife kill is not that
	/* **Meant to be bad, not helpless.** 2 kills to 11 deaths, and every
	   behaviour built this month -- the response menu, the prediction, the
	   grenade work -- makes the archetype that opts out of all of it
	   relatively worse. A small nudge so it is still visibly the worst and
	   still occasionally kills somebody. */
	p.aim_mult = 2.1;      // was 2.4
	p.react_mult = 2.6;
	p.offset_mult = 2.6;   // was 3.0, same reason as aim_mult above
	p.dist_mult = 0.6;
	p.remember_mult = 0.4;
	p.semi_mult = 2.0;
	p.fov_add = 0.2;       // narrow cone: walks past you
	p.b_jump = 0;
	p.b_strafe = 15;
	p.b_sprint = 35;
	p.b_camp = 15;
	p.peek = 10;
	p.envy = 60;    // copies whatever just worked on it
	p.squad = 70;   // follows anyone who looks like they know what they are doing
	p.lead = 35;
	p.w_exp = 30; // proposal: mostly ignores it
	p.adapts = 80;
	p.press = 15;
	p.trigger = 5;
	p.pool = "bot";
	p.talk = 1.4;
	p.tilt = 85;
	p.grudge = 15;
	p.tbag = 0;
	p.panic = 90;

	p = add_personality( "teamplayer", "Team Player", 9 );
	p.w_push = 300;
	p.w_flank = 250;
	p.w_bail = 150;
	p.w_hold = 300;
	p.intel = 60;
	p.intel_pick = 55;  // acts on what the team called out
	p.push = 50;
	p.flank = 40;
	p.bail = 25;
	p.gamble = 25;
	p.reload_mult = 1.00;  // unremarkable, deliberately
	p.intents = "aware,sustain";
	p.b_follow = 70;
	p.b_camp = 15;
	p.b_sprint = 65;
	p.dist_mult = 1.1;
	p.tactical = "trophy,smoke"; // EMP excluded from tactical draw
	p.weapons = "assault,lmg";
	p.peek = 40;
	p.envy = 20;
	p.squad = 95;   // the entire personality
	p.lead = 25;    // sticks with you rather than making you stick with it
	p.w_exp = 60; // proposal: careful
	p.adapts = 90;
	p.press = 45;
	p.trigger = 60;
	p.pool = "teamplayer";
	p.talk = 1.3;
	p.tilt = 5;
	p.tbag = 0;
	p.grudge = 10;

	p = add_personality( "coward", "Coward", 5 );
	p.max_alive = 1;
	p.w_push = 0;
	p.w_flank = 50;
	p.w_bail = 850;
	p.w_hold = 100;

	// Losing sight of somebody is, for this one, a reason to be elsewhere.
	p.push = 10;
	p.flank = 30;
	p.bail = 85;
	p.gamble = 5;      // the last thing he wants is a live one in his own hand
	p.intel = 50;
	p.intel_pick = 35;  // throws INSTEAD of pushing, which is the character
	p.reload_mult = 1.10;  // nervous: tops up more than it needs to
	p.knife = 10;   // breaks contact rather than committing to anything
	p.overkill = 5;
	p.intents = "quiet,mobile";
	p.dist_mult = 0.7;
	p.react_mult = 1.4;
	p.offset_mult = 1.5;
	p.b_sprint = 95;
	p.b_camp = 55;
	p.b_crouch = 55;
	p.b_follow = 45;
	p.b_jump = 10;
	p.b_nade = 70;         // throws everything before it runs
	p.tactical = "smoke,radar";
	p.weapons = "shotgun,smg";
	p.lethal = "claymore,betty,bouncing";
	p.peek = 90;    // will not step out without checking twice
	p.envy = 35;
	p.squad = 85;   // safety in numbers
	p.lead = 5;
	p.w_exp = 200; // proposal: avoids it hardest
	p.adapts = 70;
	p.press = 10;
	p.trigger = 35;
	p.pool = "coward";
	p.talk = 1.2;
	p.tilt = 60;
	p.tbag = 0;
	p.panic = 100;

	p = add_personality( "loudmouth", "Loudmouth", 5 );
	p.max_alive = 1;
	p.intel = 70;
	p.gamble = 55;
	p.intel_pick = 25;  // announces himself anyway, so nothing is given away
	p.reload_mult = 0.70;  // busy talking
	p.adapts = 50;
	p.press = 55;
	p.trigger = 25;
	p.pool = "loudmouth";
	p.peek = 30;
	p.envy = 40;
	p.squad = 30;
	p.lead = 60;
	p.w_exp = 20; // proposal: barely notices
	p.talk = 4.0;          // the entire gimmick
	p.tilt = 70;
	p.grudge = 70;
	p.tbag = 60;
	p.b_strafe = 70;

	// At most one per match, and only in matches that rolled for one at all --
	// the joke does not survive two of them narrating over each other, and it
	// lands much harder when it is not a fixture.
	p = add_personality( "streamer", "Streamer", 4 );
	p.intel = 65;
	p.gamble = 70;     // the clip is worth the risk
	p.intel_pick = 20;  // it is content whether or not it works
	p.reload_mult = 0.70;  // busy performing
	p.max_alive = 1;
	p.aim_mult = 0.9;
	p.b_jump = 60;
	p.b_strafe = 70;
	p.b_camp = 10;
	p.weapons = "smg,assault";
	p.adapts = 50;
	p.press = 70;
	p.trigger = 50;
	p.pool = "streamer";
	p.talk = 3.0;
	p.tilt = 60;
	p.grudge = 55;
	p.tbag = 45;
	p.peek = 40;
	p.envy = 45;
	p.squad = 25;
	p.lead = 55;
	p.w_exp = 30; // proposal: plays for the camera

	p = add_personality( "gremlin", "Gremlin", 5 );
	p.max_alive = 1;
	p.intel = 90;
	p.gamble = 90;     // chaos, and now and then genius
	p.intel_pick = 10;  // chaos, and pick 10 makes it chaos on purpose
	p.reload_mult = 0.60;  // erratic and always moving
	p.adapts = 60;
	p.pool = "gremlin";
	p.talk = 2.0;
	p.tilt = 50;
	p.grudge = 50;
	p.tbag = 50;
	p.spin = 30;
	p.melee = 30;
	p.panic = 50;
	p.lead = 40;    // not re-rolled by roll_gremlin
	p.w_exp = 40; // proposal: middling
	// its numbers are re-rolled every spawn, see roll_gremlin()

	p = add_personality( "rifleman", "Rifleman", 15 );
	p.weapons = "assault";
	p.tactical = "flash,smoke";
	p.lethal = "frag,semtex";
	p.intents = "hold,aware";
	p.dist_mult = 1.05;
	p.peek = 60;
	p.press = 50;
	p.trigger = 70;
	p.b_sprint = 65;
	p.b_camp = 25;
	p.pool = "rifleman";

	p = add_personality( "lurker", "Lurker", 11 );
	p.weapons = "smg,assault";
	p.prim_atts = "silencer";
	p.secondary = "usp45,p99,fiveseven";
	p.sec_atts = "silencer";
	p.tactical = "smoke,concussion";
	p.intents = "quiet,mobile";
	p.dist_mult = 0.85;
	p.w_flank = 600;
	p.w_exp = 140;
	p.b_sprint = 80;
	p.b_camp = 10;
	p.peek = 45;
	p.press = 60;
	p.pool = "lurker";

	p = add_personality( "pointman", "Pointman", 11 );
	p.weapons = "assault,smg";
	p.tactical = "flash,concussion,trophy";
	p.lethal = "frag,semtex";
	p.intents = "mobile,aware";
	p.dist_mult = 0.95;
	p.lead = 85;
	p.squad = 75;
	p.press = 70;
	p.b_sprint = 85;
	p.b_strafe = 75;
	p.b_camp = 15;
	p.pool = "pointman";

	p = add_personality( "heavy", "Heavy", 8 );
	p.weapons = "lmg";
	p.tactical = "trophy,smoke";
	p.lethal = "frag,semtex";
	p.intents = "hold,sustain";
	p.dist_mult = 1.25;
	p.trigger = 35;
	p.b_crouch = 70;
	p.b_sprint = 35;
	p.b_camp = 55;
	p.b_jump = 0;
	p.b_strafe = 20;
	p.peek = 55;
	p.press = 35;
	p.pool = "heavy";

	p = add_personality( "marksman", "Marksman", 8 );
	p.weapons = "";
	p.reach_min = 650;
	p.want_range = 850;
	p.range_tol = 0.15;
	p.sight = false;
	p.tactical = "radar,smoke";
	p.lethal = "frag,claymore";
	p.intents = "hold,aware";
	p.dist_mult = 1.50;
	p.semi_mult = 0.70;
	p.offset_mult = 0.65;
	p.peek = 75;
	p.trigger = 85;
	p.b_crouch = 50;
	p.b_camp = 45;
	p.b_sprint = 40;
	p.pool = "marksman";

	p = add_personality( "rat", "Corner Rat", 5 );
	p.max_alive = 1;
	p.weapons = "shotgun";
	p.lethal = "claymore,betty,bouncing";
	p.tactical = "concussion,radar";
	p.intents = "close,quiet";
	p.dist_mult = 0.45;
	p.b_camp = 85;
	p.b_crouch = 75;
	p.b_sprint = 25;
	p.b_jump = 10;
	p.peek = 85;
	p.press = 15;
	p.squad = 10;
	p.lead = 10;
	p.w_exp = 130;
	p.pool = "rat";

	p = add_personality( "femboy", "Furry Femboy", 4 );
	p.max_alive = 1;
	p.weapons = "smg,shotgun";
	p.tactical = "flash,concussion";
	p.intents = "close,mobile";
	p.aim_mult = 0.85;
	p.react_mult = 0.75;
	p.offset_mult = 0.60;
	p.b_jump = 95;
	p.b_strafe = 95;
	p.b_sprint = 90;
	p.b_camp = 5;
	p.peek = 55;
	p.press = 85;
	p.adapts = 75;
	p.envy = 50;
	p.tbag = 80;
	p.tilt = 15;
	p.panic = 0;
	p.talk = 4.0;
	p.pool = "femboy";

	/* **The debug roster's cast, which is NOT the full roster.**  Actual Bot is
	   left out of coverage mode intentionally.  That is a
	   deliberate exception to the rule stated at pick_personality_id's roster
	   branch, which otherwise ignores every availability mechanism there is:
	   coverage is the point of that mode, but an archetype whose defining
	   behaviour is that it plays badly moves the average of every arm that runs
	   under it, and its rework is still outstanding.

	   Only this list is filtered.  level.bot_personality_ids keeps all thirteen,
	   so the weighted roll, bots_personality_force and the menu's archetype
	   cycle all still reach Actual Bot. */
	level.bot_roster_ids = [];

	for ( i = 0; i < level.bot_personality_ids.size; i++ )
	{
		if ( level.bot_personality_ids[ i ] == "bot" )
		{
			continue;
		}

		level.bot_roster_ids[ level.bot_roster_ids.size ] = level.bot_personality_ids[ i ];
	}
}

/*
	Weighted pick over the roster.
*/
pick_personality_id()
{
	// Debug roster: one of each archetype, handed out in registration order,
	// so a lobby is a known cast rather than a draw.  Everything about testing
	// this fork is comparing two matches, and that is only sound if the
	// population is the same in both -- with the weighted roll it is not, and
	// with names_stable it is repeatable but arbitrary (the shipped first seven
	// names happen to contain three Knife Rambos, so six archetypes never
	// appear at all).
	//
	// The slot is claimed once and kept on the bot, which matters because
	// bot_repick_on_name calls this a second time after the platform hands the
	// client its name.  Incrementing a counter here instead would give a bot a
	// different archetype on the re-pick and burn two slots per bot.
	//
	// Deliberately ignores the name leanings, the weights, max_alive and the
	// Streamer's per-match coin -- the point is coverage, not plausibility.
	//
	// The ONE exception is Actual Bot, which is not in level.bot_roster_ids at
	// all; see the note where that list is built.  Everything else about this
	// mode is unchanged, including that the Streamer IS handed out here despite
	// its coin, because the Streamer plays, and Actual Bot is the one archetype
	// whose point is that it does not.
	if ( getdvarint( "bots_personality_roster" ) )
	{
		if ( !isdefined( self.bot_roster_slot ) )
		{
			if ( !isdefined( level.bot_roster_next ) )
			{
				level.bot_roster_next = 0;
			}

			self.bot_roster_slot = level.bot_roster_next;
			level.bot_roster_next++;
		}

		// The size guard is not decoration: a filtered list that ever emptied
		// would be a modulo by zero, which in GSC is a script error on a
		// connecting bot rather than a bad pick.
		if ( level.bot_roster_ids.size )
		{
			return level.bot_roster_ids[ self.bot_roster_slot % level.bot_roster_ids.size ];
		}

		return level.bot_personality_ids[ self.bot_roster_slot % level.bot_personality_ids.size ];
	}

	mode = getdvarint( "bots_personality" );

	if ( mode == 2 )
	{
		forced = getdvar( "bots_personality_force" );

		if ( bot_personality_exists( forced ) )
		{
			return forced;
		}
	}

	if ( self bot_is_femboy_name() && getdvarint( "bots_personality_femboy" ) > 0 && self bot_personality_available( "femboy" ) )
	{
		return "femboy";
	}

	total = 0;

	for ( i = 0; i < level.bot_personality_ids.size; i++ )
	{
		id = level.bot_personality_ids[ i ];

		if ( !bot_personality_available( id ) )
		{
			continue;
		}

		total += self bot_personality_weight( id );
	}

	if ( total <= 0 )
	{
		return level.bot_personality_ids[ 0 ];
	}

	roll = randomint( total );

	// A name that always plays the same way is worth more than one that is
	// merely biased: two sessions in and you know that whoever is called
	// MoistTowelette is the one holding the corner.  Same leanings either
	// way -- this only decides whether they are re-rolled each match.
	if ( getdvarint( "bots_personality_names_stable" ) && isdefined( self.bot_name_hash ) )
	{
		roll = self.bot_name_hash % total;
	}

	for ( i = 0; i < level.bot_personality_ids.size; i++ )
	{
		id = level.bot_personality_ids[ i ];

		if ( !bot_personality_available( id ) )
		{
			continue;
		}

		roll -= self bot_personality_weight( id );

		if ( roll < 0 )
		{
			return id;
		}
	}

	return level.bot_personality_ids[ 0 ];
}

/*
	Whether another bot may take this archetype right now.  Only capped
	archetypes can answer no, and the count is taken live off level.bots rather
	than tracked, for the same reason the grudge cap is: a tracked count that
	leaks on a disconnect silently retires the archetype for the whole match.
*/
bot_chem_id()
{
	cid = 0;

	if ( isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v1" ] ) )
	{
		res = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( 405 /* brain_chem_v1 */, "id" );
		if ( isdefined( res ) && !isarray( res ) )
		{
			cid = int( res );
		}
		else
		{
			arr = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( 405 /* brain_chem_v1 */ );
			if ( isdefined( arr ) && isarray( arr ) && arr.size > 0 )
			{
				cid = int( arr[ 0 ] );
			}
		}
	}

	return cid;
}

bot_chem_team_id( team )
{
	if ( !isdefined( team ) )
	{
		return 0;
	}
	if ( team == "axis" )
	{
		return 1;
	}
	if ( team == "allies" )
	{
		return 2;
	}
	return 0;
}

bot_arch_bit( id )
{
	if ( !isdefined( id ) )
	{
		return 0;
	}
	switch ( id )
	{
		case "rusher":        return 1;
		case "camper":        return 2;
		case "sniper":        return 4;
		case "quickscoper":   return 8;
		case "demolitionist": return 16;
		case "rambo":         return 32;
		case "sweat":         return 64;
		case "bot":           return 128;
		case "teamplayer":    return 256;
		case "coward":        return 512;
		case "loudmouth":     return 1024;
		case "streamer":      return 2048;
		case "gremlin":       return 4096;
		case "rifleman":      return 8192;
		case "lurker":        return 16384;
		case "pointman":      return 32768;
		case "heavy":         return 65536;
		case "marksman":      return 131072;
		case "rat":           return 262144;
		case "femboy":        return 524288;
	}
	return 0;
}

bot_chem_theme_lifted()
{
	if ( isdefined( level.bot_chem_v2_old_dll ) && level.bot_chem_v2_old_dll )
	{
		return 0;
	}

	if ( isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v1" ] ) )
	{
		res = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( 405 /* brain_chem_v1 */, "theme_lifted" );
		if ( isdefined( res ) && !isarray( res ) )
		{
			m = int( res );
			// Old DLLs without v2 keys return 1.0f on unknown strings (bit 0 = rusher is never cap-lifted).
			if ( m == 1 )
			{
				level.bot_chem_v2_old_dll = true;
				return 0;
			}
			if ( m > 0 )
			{
				return m;
			}
		}
	}

	return 0;
}

bot_chem_camper_cap( team )
{
	// Probe once to guard against pre-v2 DLLs returning 1.0f for unknown op 405 keys.
	bot_chem_theme_lifted();
	if ( isdefined( level.bot_chem_v2_old_dll ) && level.bot_chem_v2_old_dll )
	{
		return 2;
	}

	if ( isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v1" ] ) )
	{
		tid = bot_chem_team_id( team );
		res = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( 405 /* brain_chem_v1 */, "camper_cap", tid );
		if ( isdefined( res ) && !isarray( res ) )
		{
			cap = int( res );
			if ( cap >= 1 && cap <= 3 )
			{
				return cap;
			}
		}
	}

	return 2;
}

bot_chem_banter_scale( team )
{
	if ( isdefined( level.bot_chem_v2_old_dll ) && level.bot_chem_v2_old_dll )
	{
		return 1.0;
	}

	if ( isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v1" ] ) )
	{
		tid = bot_chem_team_id( team );
		if ( tid > 0 )
		{
			res = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( 405 /* brain_chem_v1 */, "banter_scale", tid );
		}
		else
		{
			res = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( 405 /* brain_chem_v1 */, "banter_scale" );
		}
		if ( isdefined( res ) && !isarray( res ) )
		{
			s = res + 0.0;
			if ( s <= 0.0 )
			{
				return 0.0;
			}
			if ( s < 0.5 )
			{
				s = 0.5;
			}
			if ( s > 1.8 )
			{
				s = 1.8;
			}
			return s;
		}
	}

	return 1.0;
}

bot_is_unc_battledad( id )
{
	return id == "camper" || id == "sniper" || id == "demolitionist" || id == "teamplayer" ||
		id == "rifleman" || id == "lurker" || id == "heavy" || id == "marksman" || id == "rat" ||
		id == "pointman";
}

bot_is_unc_excluded( id )
{
	return id == "quickscoper" || id == "rambo" || id == "streamer" || id == "gremlin" ||
		id == "femboy" || id == "bot" || id == "sweat";
}

bot_unc_cameo_nudge()
{
	if ( getdvarint( "bots_skill_sheet" ) < 1 ) return;
	if ( getdvarint( "bots_personality" ) == 2 || isdefined( self.bot_forced_personality ) ) return;
	if ( !isdefined( self.pers ) || !isdefined( self.pers[ "bots" ] ) ) return;
	cur = self.pers[ "bots" ][ "personality" ];
	if ( isdefined( cur ) && bot_is_unc_excluded( cur ) )
	{
		self.pers[ "bots" ][ "personality" ] = self pick_personality_id();
	}
}

bot_is_tdm_hard_camper( id )
{
	return isdefined( id ) && ( id == "camper" || id == "sniper" || id == "rat" || id == "coward" );
}

bot_tdm_camper_cap_active()
{
	return isdefined( level.gametype ) && level.gametype == "war";
}

bot_team_hard_camper_count( team, skip_bot )
{
	if ( !isdefined( team ) || ( team != "allies" && team != "axis" ) )
	{
		return 0;
	}

	if ( !isdefined( level.bots ) )
	{
		return 0;
	}

	n = 0;
	i = 0;
	bot = undefined;
	id = undefined;

	for ( i = 0; i < level.bots.size; i++ )
	{
		bot = level.bots[ i ];

		if ( !isdefined( bot ) || ( isdefined( skip_bot ) && bot == skip_bot ) )
		{
			continue;
		}

		if ( !isdefined( bot.team ) || bot.team != team )
		{
			continue;
		}

		if ( !isdefined( bot.pers ) || !isdefined( bot.pers[ "bots" ] ) )
		{
			continue;
		}

		id = bot.pers[ "bots" ][ "personality" ];

		if ( isdefined( id ) && id == "gremlin" )
		{
			if ( isdefined( bot.bot_gremlin_arch ) && bot_is_tdm_hard_camper( bot.bot_gremlin_arch ) )
			{
				n++;
			}
			continue;
		}

		if ( bot_is_tdm_hard_camper( id ) )
		{
			n++;
		}
	}

	return n;
}

bot_tdm_enforce_team_cap()
{
	if ( !bot_tdm_camper_cap_active() )
	{
		return false;
	}

	if ( !isdefined( self.team ) || ( self.team != "allies" && self.team != "axis" ) )
	{
		return false;
	}

	if ( !isdefined( self.pers ) || !isdefined( self.pers[ "bots" ] ) )
	{
		return false;
	}

	if ( getdvarint( "bots_personality_roster" ) || getdvarint( "bots_personality" ) == 2 || isdefined( self.bot_forced_personality ) )
	{
		return false;
	}

	was = self.pers[ "bots" ][ "personality" ];

	if ( !isdefined( was ) )
	{
		return false;
	}

	if ( was == "gremlin" )
	{
		if ( isdefined( self.bot_gremlin_arch ) && bot_is_tdm_hard_camper( self.bot_gremlin_arch ) &&
			bot_team_hard_camper_count( self.team, self ) >= bot_chem_camper_cap( self.team ) )
		{
			self.bot_gremlin_arch = undefined;
			self.bot_gremlin_life = undefined;
			self.bot_gremlin_team = undefined;
			return true;
		}
		return false;
	}

	if ( !bot_is_tdm_hard_camper( was ) )
	{
		return false;
	}

	if ( bot_team_hard_camper_count( self.team, self ) < bot_chem_camper_cap( self.team ) )
	{
		return false;
	}

	had_mult = isdefined( self.bot_name_mult );

	if ( !had_mult && isdefined( self.name ) )
	{
		self.bot_name_mult = self bot_name_multi_table();
	}

	next_id = self pick_personality_id();

	if ( !had_mult )
	{
		self.bot_name_mult = undefined;
	}

	if ( next_id == was || bot_is_tdm_hard_camper( next_id ) )
	{
		return false;
	}

	self.pers[ "bots" ][ "personality" ] = next_id;

	if ( isdefined( self.bot_classes_built ) )
	{
		self.bot_kit_build_reason = "archetype";
		self maps\mp\bots\_bot_script::setClasses();
		self.bot_change_class = undefined;
	}

	if ( getdvarint( "bots_personality_announce" ) && isdefined( self.name ) )
	{
		BotBuiltinPrintConsole( "bot personality: " + self.name + " is a " +
			bot_personality_title( next_id ) );
	}

	return true;
}

bot_tdm_team_cap_watch()
{
	if ( !bot_tdm_camper_cap_active() )
	{
		return;
	}

	self notify( "bot_tdm_cap_watch_start" );
	self endon( "bot_tdm_cap_watch_start" );
	self endon( "disconnect" );
	level endon( "game_ended" );

	self.bot_tdm_cap_watch = true;

	if ( isdefined( self.team ) && ( self.team == "allies" || self.team == "axis" ) )
	{
		self bot_tdm_enforce_team_cap();
	}

	for ( ;; )
	{
		self waittill_any( "joined_team", "spawned_player" );
		self bot_tdm_enforce_team_cap();
	}
}

bot_effective_lean_name()
{
	if ( !isdefined( self.name ) || self.name == "" )
	{
		return "";
	}

	tag = "";
	if ( isdefined( self.bot_clantag ) && self.bot_clantag != "" )
	{
		tag = self.bot_clantag;
	}
	else if ( isdefined( self.pers ) && isdefined( self.pers[ "bot_clantag" ] ) && self.pers[ "bot_clantag" ] != "" )
	{
		tag = self.pers[ "bot_clantag" ];
		self.bot_clantag = tag;
	}
	else
	{
		lobby = self maps\mp\bots\_bot_identity::identity_lobby_lookup();
		if ( isdefined( lobby ) && isdefined( lobby.clantag ) && lobby.clantag != "" )
		{
			tag = lobby.clantag;
			self.bot_clantag = tag;
			if ( isdefined( self.pers ) )
			{
				self.pers[ "bot_clantag" ] = tag;
			}
		}
	}

	if ( tag != "" && !maps\mp\bots\_bot_identity::identity_name_has_clantag_prefix( self.name, tag ) )
	{
		return "[" + tag + "] " + self.name;
	}

	return self.name;
}

personality_lobby_archetypes_stale()
{
	if ( getdvar( "bw_lobby_bot1" ) == "" )
	{
		return true;
	}

	// Match-1-only guard: game[] survives multi-round map_restart(true) (S&D/Demo/Sab)
	// and clears on Match 2+ map load, while bw_lobby_arch_consumed persists on the server.
	if ( !isdefined( game[ "bw_lobby_arch_match1" ] ) )
	{
		if ( getdvarint( "bw_lobby_arch_consumed" ) )
		{
			game[ "bw_lobby_arch_match1" ] = false;
		}
		else
		{
			game[ "bw_lobby_arch_match1" ] = true;
			setdvar( "bw_lobby_arch_consumed", 1 );
		}
	}

	if ( !game[ "bw_lobby_arch_match1" ] )
	{
		return true;
	}

	if ( getdvarint( "bots_lobby_arch_stale" ) )
	{
		return true;
	}

	cur_map = tolower( getdvar( "mapname" ) );
	cur_gt = tolower( getdvar( "g_gametype" ) );
	if ( isdefined( level.gametype ) && level.gametype != "" )
	{
		cur_gt = tolower( level.gametype );
	}
	exp_map = tolower( getdvar( "bw_lobby_chem_map" ) );
	exp_gt = tolower( getdvar( "bw_lobby_chem_gt" ) );
	if ( exp_map != "" && cur_map != "" && exp_map != cur_map )
	{
		setdvar( "bots_lobby_arch_stale", 1 );
		return true;
	}
	if ( exp_gt != "" && cur_gt != "" && exp_gt != cur_gt )
	{
		setdvar( "bots_lobby_arch_stale", 1 );
		return true;
	}

	cur_pm = "" + getdvarint( "bots_personality" );
	cur_chem = getdvar( "bots_brain_chemistry" );
	if ( cur_chem == "" ) cur_chem = "-1";
	cur_skill = tolower( getdvar( "bots_skill" ) );
	if ( getdvar( "bots_lobby_init_pmode" ) == "" )
		setdvar( "bots_lobby_init_pmode", cur_pm );
	if ( getdvar( "bots_lobby_init_chem" ) == "" )
		setdvar( "bots_lobby_init_chem", cur_chem );
	if ( getdvar( "bots_lobby_init_arch_skill" ) == "" )
		setdvar( "bots_lobby_init_arch_skill", cur_skill );

	if ( getdvar( "bots_lobby_init_pmode" ) != cur_pm ||
		getdvar( "bots_lobby_init_chem" ) != cur_chem ||
		tolower( getdvar( "bots_lobby_init_arch_skill" ) ) != cur_skill )
	{
		setdvar( "bots_lobby_arch_stale", 1 );
		return true;
	}

	return false;
}

personality_lobby_archetype()
{
	if ( getdvarint( "bots_personality_roster" ) )
	{
		return undefined;
	}
	if ( getdvarint( "bots_personality" ) != 1 )
	{
		return undefined;
	}
	if ( isdefined( self.bot_forced_personality ) || isdefined( self.bot_hash_offset ) )
	{
		return undefined;
	}
	if ( personality_lobby_archetypes_stale() )
	{
		return undefined;
	}

	lobby = self maps\mp\bots\_bot_identity::identity_lobby_lookup();
	if ( !isdefined( lobby ) || !isdefined( lobby.archetype ) || lobby.archetype == "" )
	{
		return undefined;
	}

	arch = lobby.archetype;
	if ( !bot_personality_exists( arch ) )
	{
		return undefined;
	}

	if ( getdvarint( "bots_skill_sheet" ) >= 1 && self maps\mp\bots\_bot_difficulty::diff_bot_unc_roster() && bot_is_unc_excluded( arch ) )
	{
		return undefined;
	}

	if ( arch == "femboy" && ( getdvarint( "bots_personality_femboy" ) == 0 || !self bot_is_femboy_name() ) )
	{
		return undefined;
	}

	if ( arch == "bot" && getdvarint( "bots_skill_sheet" ) >= 1 )
	{
		prof = undefined;
		lname = self maps\mp\bots\_bot_difficulty::bot_skill_get( "level_name" );
		if ( isdefined( lname ) && lname != "" )
		{
			prof = self maps\mp\bots\_bot_difficulty::diff_profile();
		}
		else
		{
			res = self maps\mp\bots\_bot_difficulty::diff_effective_resolved();
			if ( isdefined( res ) && isdefined( res.spec ) )
			{
				prof = res.spec;
			}
			else
			{
				prof = self maps\mp\bots\_bot_difficulty::diff_profile();
			}
		}
		if ( isdefined( prof ) && prof.preset_id > 2 )
		{
			return undefined;
		}
	}

	return arch;
}

bot_is_ascii_alpha( ch )
{
	return ch.size == 1 && issubstr( "abcdefghijklmnopqrstuvwxyz", ch );
}

bot_match_short_femboy_frag( low, frag )
{
	flen = frag.size;
	nlen = low.size;
	if ( flen <= 0 || nlen < flen )
	{
		return false;
	}
	for ( pos = 0; pos + flen <= nlen; pos++ )
	{
		if ( getsubstr( low, pos, pos + flen ) != frag )
		{
			continue;
		}
		if ( pos > 0 && bot_is_ascii_alpha( getsubstr( low, pos - 1, pos ) ) )
		{
			continue;
		}
		if ( frag == "nya" )
		{
			return true;
		}
		end = pos + flen;
		if ( end >= nlen || !bot_is_ascii_alpha( getsubstr( low, end, end + 1 ) ) )
		{
			return true;
		}
		tail = getsubstr( low, end, nlen );
		if ( ( tail.size >= 3 && getsubstr( tail, 0, 3 ) == "boy" ) ||
			( tail.size >= 4 && getsubstr( tail, 0, 4 ) == "girl" ) )
		{
			return true;
		}
		if ( frag == "cat" )
		{
			c0 = getsubstr( tail, 0, 1 );
			if ( ( c0 == "s" || c0 == "z" ) &&
				( tail.size == 1 || !bot_is_ascii_alpha( getsubstr( tail, 1, 2 ) ) ) )
			{
				return true;
			}
		}
		if ( frag == "fox" )
		{
			c0 = getsubstr( tail, 0, 1 );
			if ( c0 == "y" && ( tail.size == 1 || !bot_is_ascii_alpha( getsubstr( tail, 1, 2 ) ) ) )
			{
				return true;
			}
			if ( tail.size >= 2 )
			{
				t2 = getsubstr( tail, 0, 2 );
				if ( ( t2 == "ie" || t2 == "es" ) &&
					( tail.size == 2 || !bot_is_ascii_alpha( getsubstr( tail, 2, 3 ) ) ) )
				{
					return true;
				}
			}
		}
	}
	return false;
}

bot_contains_lean_frag( low, frag )
{
	if ( frag == "fox" || frag == "cat" || frag == "nya" )
	{
		return bot_match_short_femboy_frag( low, frag );
	}
	return issubstr( low, frag );
}

bot_is_femboy_name()
{
	raw = self bot_effective_lean_name();
	if ( raw == "" )
	{
		return false;
	}

	n = tolower( raw );

	return issubstr( n, "uwu" ) || issubstr( n, "owo" ) || issubstr( n, "_boy" ) ||
		issubstr( n, "nasenbluten" ) ||
		bot_match_short_femboy_frag( n, "fox" ) ||
		bot_match_short_femboy_frag( n, "cat" ) ||
		bot_match_short_femboy_frag( n, "nya" );
}

bot_personality_available( id )
{
	max_alive = BotPF( id, "max_alive" );

	// Difficulty v3.2 unc_roster filter (strictly gated on bots_skill_sheet >= 1; forced personalities bypass pick_personality_id).
	if ( getdvarint( "bots_skill_sheet" ) >= 1 && self maps\mp\bots\_bot_difficulty::diff_bot_unc_roster() && bot_is_unc_excluded( id ) )
	{
		return false;
	}

	// TDM flow: cap combined hard-campers (camper/sniper/rat/coward) using live per-team chemistry cap (1..3).
	if ( bot_tdm_camper_cap_active() && bot_is_tdm_hard_camper( id ) &&
		isdefined( self.team ) && ( self.team == "allies" || self.team == "axis" ) &&
		bot_team_hard_camper_count( self.team, self ) >= bot_chem_camper_cap( self.team ) )
	{
		return false;
	}

	if ( id == "streamer" && !level.bot_streamer_allowed )
	{
		return false;
	}

	// This also settles the five name leans that point at Actual Bot (noob, npc,
	// lag, potato, afk): a lean only multiplies a weight, and both weight loops
	// above ask this function first, so a match without the coin cannot be
	// talked into one by a name.
	if ( id == "bot" )
	{
		if ( !level.bot_actualbot_allowed )
		{
			return false;
		}
		// Reaction-time polish v2.2: restrict Actual Bot auto-rolls to Rookie/Casual/Regular (preset_id <= 2).
		// Explicit bots_personality_force / bot_forced_personality still bypasses bot_personality_available().
		if ( getdvarint( "bots_skill_sheet" ) >= 1 )
		{
			prof = undefined;
			lname = self maps\mp\bots\_bot_difficulty::bot_skill_get( "level_name" );
			if ( isdefined( lname ) && lname != "" )
			{
				prof = self maps\mp\bots\_bot_difficulty::diff_profile();
			}
			else
			{
				res = self maps\mp\bots\_bot_difficulty::diff_effective_resolved();
				if ( isdefined( res ) && isdefined( res.spec ) )
				{
					prof = res.spec;
				}
				else
				{
					prof = self maps\mp\bots\_bot_difficulty::diff_profile();
				}
			}
			if ( isdefined( prof ) && prof.preset_id > 2 )
			{
				return false;
			}
		}
	}

	if ( id == "femboy" )
	{
		if ( getdvarint( "bots_personality_femboy" ) == 0 )
		{
			return false;
		}

		if ( !self bot_is_femboy_name() )
		{
			return false;
		}

		return true;
	}

	if ( !isdefined( max_alive ) || max_alive <= 0 )
	{
		return true;
	}

	cap = max_alive;
	if ( cap == 1 && id != "streamer" && id != "bot" && id != "femboy" )
	{
		if ( bot_chem_id() == 3 || ( ( bot_chem_theme_lifted() & bot_arch_bit( id ) ) != 0 ) )
		{
			cap = 2;
		}
	}

	n = 0;

	for ( i = 0; i < level.bots.size; i++ )
	{
		bot = level.bots[ i ];

		if ( !isdefined( bot ) || bot == self || !isdefined( bot.pers ) || !isdefined( bot.pers[ "bots" ] ) )
		{
			continue;
		}

		// Skip throwaway pre-name Frame-0 rolls so they cannot squat max_alive slots.
		if ( !isdefined( bot.bot_name_picked ) )
		{
			continue;
		}

		if ( isdefined( bot.pers[ "bots" ][ "personality" ] ) &&
			bot.pers[ "bots" ][ "personality" ] == id )
		{
			n++;
		}
	}

	return ( n < cap );
}

/*
	Called once from _bot::added, so a bot keeps the same archetype across
	rounds of a multi-round gametype.
*/
bot_assign_personality()
{
	if ( !( isdefined( level.bot_personalities_native ) && level.bot_personalities_native ) && !isdefined( level.bot_personalities ) )
	{
		return;
	}

	if ( isdefined( self.bot_forced_personality ) &&
		bot_personality_exists( self.bot_forced_personality ) )
	{
		self.pers[ "bots" ][ "personality" ] = self.bot_forced_personality;
		self.bot_name_picked = true;
		self thread bot_repick_on_name();
		return;
	}

	// An unbiased pick first, so BotPersonality() is never undefined for
	// longer than it takes addtestclient to produce a name -- everything
	// downstream tolerates undefined, but difficulty() would spend those
	// seconds stamping an unmodified baseline.
	self.pers[ "bots" ][ "personality" ] = pick_personality_id();

	self thread bot_repick_on_name();
	self thread bot_tdm_team_cap_watch();
}

/*
	The name is what picks the archetype, so the pick has to wait for it.

	This is the wrong way round from how it was first sketched -- personality
	chooses a name -- and it is the way round that works.  Bot names come from
	Plutonium, out of storage/iw5/bots.txt, and are assigned by the platform
	inside addtestclient(); nothing in GSC picks or changes them.  But self.name
	is readable a few frames later, and the archetype roll is ours, so pointing
	the causality the other way gets the same result with no rename capability
	at all.

	addtestclient returns before the name lands, which is why the existing
	announce line guards on isdefined( self.name ).  Three seconds is warmup.
*/
bot_repick_on_name()
{
	self endon( "disconnect" );

	for ( i = 0; i < 60 && !isdefined( self.name ); i++ )
	{
		wait 0.05;
	}

	if ( isdefined( self.name ) )
	{
		was = self.pers[ "bots" ][ "personality" ];

		self.bot_name_mult = self bot_name_multi_table();
		self.bot_name_hash = self bot_name_hash();

		if ( !isdefined( self.bot_forced_personality ) )
		{
			lobby_arch = self personality_lobby_archetype();
			if ( isdefined( lobby_arch ) )
			{
				self.pers[ "bots" ][ "personality" ] = lobby_arch;
			}
			else
			{
				self.pers[ "bots" ][ "personality" ] = pick_personality_id();
			}
		}

		self.bot_name_picked = true;
		self.bot_name_mult = undefined;

		// **The loadout was built from the roll this just replaced.**
		// _bot::added assigns an unbiased archetype and then threads this
		// function, which has to wait for the platform to hand the client a
		// name (addtestclient returns before it does).  _bot_script::added is
		// threaded immediately after and calls setClasses within the frame, so
		// by the time the name arrives all five classes exist and they were
		// built for a *different* archetype -- and nothing rebuilt them:
		// classWatch only chooses which of the five to spawn with.
		//
		// Two independent draws over thirteen weighted archetypes agree about
		// 8% of the time, so roughly nine bots in ten were playing as one
		// archetype while carrying another's guns, perks and sidearm.  Every
		// character statement in the loadout half -- p.weapons, p.secondary,
		// p.intents, p.overkill -- was landing on the wrong bot.
		//
		// Rebuilt rather than reordered: setClasses cannot simply be moved
		// after this, because it also seeds the rank and the unlock rolls that
		// difficulty() and the antics read, and three seconds of a bot with no
		// classes at all is a worse failure than the one being fixed.  Clearing
		// bot_change_class is what makes classWatch re-pick, which is the same
		// mechanism weapon envy uses.
		if ( self.pers[ "bots" ][ "personality" ] != was &&
			isdefined( self.bot_classes_built ) )
		{
			self.bot_kit_build_reason = "archetype";
			self maps\mp\bots\_bot_script::setClasses();
			self.bot_change_class = undefined;
		}
	}

	if ( getdvarint( "bots_personality_announce" ) && isdefined( self.name ) )
	{
		BotBuiltinPrintConsole( "bot personality: " + self.name + " is a " +
			bot_personality_title( self.pers[ "bots" ][ "personality" ] ) );
	}
}

/*
	This archetype's weight for this bot, after the name has had its say.
*/
bot_personality_weight( id )
{
	w = BotPF( id, "weight" );

	if ( isdefined( self.bot_name_mult ) && isdefined( self.bot_name_mult[ id ] ) )
	{
		w = int( w * self.bot_name_mult[ id ] );
	}

	if ( isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v1" ] ) )
	{
		tid = 0;
		if ( isdefined( self.team ) )
		{
			if ( self.team == "axis" ) tid = 1;
			else if ( self.team == "allies" ) tid = 2;
		}
		if ( tid > 0 )
			cm = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( 405 /* brain_chem_v1 */, id, tid );
		else
			cm = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( 405 /* brain_chem_v1 */, id );
		if ( isdefined( cm ) && cm > 0 )
		{
			w = int( w * cm + 0.5 );
		}
	}

	if ( getdvarint( "bots_skill_sheet" ) >= 1 && self maps\mp\bots\_bot_difficulty::diff_bot_unc_roster() && bot_is_unc_battledad( id ) )
	{
		w = w * 4;
	}

	if ( w < 0 )
	{
		w = 0;
	}

	return w;
}

/*
	The archetype struct, or undefined when personalities are off or the bot
	has not been assigned one yet.
*/
BotPersonality()
{
	if ( !getdvarint( "bots_personality" ) && !isdefined( self.bot_forced_personality ) )
	{
		return undefined;
	}

	if ( !( isdefined( level.bot_personalities_native ) && level.bot_personalities_native ) && !isdefined( level.bot_personalities ) )
	{
		return undefined;
	}

	if ( !isdefined( self.pers ) || !isdefined( self.pers[ "bots" ] ) )
	{
		return undefined;
	}

	id = self.pers[ "bots" ][ "personality" ];

	if ( !isdefined( id ) || !bot_personality_exists( id ) )
	{
		return undefined;
	}

	return id;
}
build_personalities_native()
{
	level.bot_personalities = undefined;
	level.bot_personalities_native = true;
	level.bot_streamer_allowed = ( randomint( 100 ) < getdvarint( "bots_personality_streamer" ) );
	level.bot_actualbot_allowed = ( randomint( 100 ) < getdvarint( "bots_personality_actualbot" ) );
	level.bot_femboy_allowed = ( randomint( 100 ) < getdvarint( "bots_personality_femboy" ) );
	level.bot_personality_ids = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "datablock_persona_ids_v1" );
	level.bot_roster_ids = [];
	for ( i = 0; i < level.bot_personality_ids.size; i++ )
	{
		if ( level.bot_personality_ids[ i ] == "bot" )
		{
			continue;
		}
		level.bot_roster_ids[ level.bot_roster_ids.size ] = level.bot_personality_ids[ i ];
	}
}

bot_personality_exists( id )
{
	if ( !isdefined( id ) || id == "" )
	{
		return false;
	}
	if ( isdefined( level.bot_personalities_native ) && level.bot_personalities_native &&
		isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v1" ] ) )
	{
		return [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "datablock_persona_exists_v1", id ) != 0;
	}
	return isdefined( level.bot_personalities ) && isdefined( level.bot_personalities[ id ] );
}

bot_personality_title( id )
{
	t = BotPF( id, "title" );
	if ( isdefined( t ) )
	{
		return t;
	}
	return id;
}

BotPF( id, field )
{
	if ( !isdefined( id ) )
	{
		return undefined;
	}
	if ( field == "id" )
	{
		return id;
	}
	if ( isdefined( level.bot_personalities_native ) && level.bot_personalities_native &&
		isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v1" ] ) )
	{
		res = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "datablock_persona_get_v1", id, field );
		if ( isdefined( res ) && res.size >= 2 && res[ 0 ] )
		{
			return res[ 1 ];
		}
		return undefined;
	}
	if ( !isdefined( level.bot_personalities ) || !isdefined( level.bot_personalities[ id ] ) )
	{
		return undefined;
	}
	return persona_struct_field( level.bot_personalities[ id ], field );
}

persona_struct_field( s, field )
{
	switch ( field )
	{
		case "id": return s.id;
		case "title": return s.title;
		case "weight": return s.weight;
		case "aim_mult": return s.aim_mult;
		case "react_mult": return s.react_mult;
		case "offset_mult": return s.offset_mult;
		case "dist_mult": return s.dist_mult;
		case "remember_mult": return s.remember_mult;
		case "semi_mult": return s.semi_mult;
		case "reload_mult": return s.reload_mult;
		case "fov_add": return s.fov_add;
		case "b_strafe": return s.b_strafe;
		case "b_nade": return s.b_nade;
		case "b_sprint": return s.b_sprint;
		case "b_camp": return s.b_camp;
		case "b_follow": return s.b_follow;
		case "b_crouch": return s.b_crouch;
		case "b_jump": return s.b_jump;
		case "quickscope": return s.quickscope;
		case "intel": return s.intel;
		case "intel_pick": return s.intel_pick;
		case "push": return s.push;
		case "flank": return s.flank;
		case "bail": return s.bail;
		case "w_push": return s.w_push;
		case "w_flank": return s.w_flank;
		case "w_bail": return s.w_bail;
		case "w_hold": return s.w_hold;
		case "gamble": return s.gamble;
		case "weapons": return s.weapons;
		case "lethal": return s.lethal;
		case "tactical": return s.tactical;
		case "lethal_equip": return s.lethal_equip;
		case "secondary": return s.secondary;
		case "sec_atts": return s.sec_atts;
		case "intents": return s.intents;
		case "overkill": return s.overkill;
		case "want_range": return s.want_range;
		case "range_tol": return s.range_tol;
		case "want_hip": return s.want_hip;
		case "reach_min": return s.reach_min;
		case "sight": return s.sight;
		case "talk": return s.talk;
		case "pool": return s.pool;
		case "tilt": return s.tilt;
		case "grudge": return s.grudge;
		case "tbag": return s.tbag;
		case "spin": return s.spin;
		case "melee": return s.melee;
		case "knife": return s.knife;
		case "panic": return s.panic;
		case "adapts": return s.adapts;
		case "peek": return s.peek;
		case "envy": return s.envy;
		case "squad": return s.squad;
		case "lead": return s.lead;
		case "w_exp": return s.w_exp;
		case "press": return s.press;
		case "trigger": return s.trigger;
		case "max_alive": return s.max_alive;
		case "r_hunt": return s.r_hunt;
		case "r_hold": return s.r_hold;
		case "r_flank": return s.r_flank;
		case "r_support": return s.r_support;
		case "r_scout": return s.r_scout;
		case "ks": return s.ks;
	}
	return undefined;
}


/*
	Effective archetype pushed to the native DLL Brain & Body:
	- returns neutral "bot" when personalities are off (prevents bots_personality 0 leak)
	- for "gremlin", rolls a real roster archetype once per life so every spawn plays differently.
*/
bot_effective_personality()
{
	p = self BotPersonality();

	if ( !isdefined( p ) )
	{
		return "bot";
	}

	if ( p != "gremlin" )
	{
		return p;
	}

	life = -1;
	if ( isdefined( self.lastspawntime ) )
	{
		life = self.lastspawntime;
	}

	cur_team = "";
	if ( isdefined( self.team ) )
	{
		cur_team = self.team;
	}

	tdm_cap = bot_chem_camper_cap( cur_team );

	tdm_gremlin_stale = false;
	if ( bot_tdm_camper_cap_active() && ( cur_team == "allies" || cur_team == "axis" ) &&
		isdefined( self.bot_gremlin_arch ) && bot_is_tdm_hard_camper( self.bot_gremlin_arch ) &&
		( !isdefined( self.bot_gremlin_team ) || self.bot_gremlin_team != cur_team ) &&
		bot_team_hard_camper_count( cur_team, self ) >= tdm_cap )
	{
		tdm_gremlin_stale = true;
	}

	if ( !isdefined( self.bot_gremlin_arch ) || !isdefined( self.bot_gremlin_life ) || self.bot_gremlin_life != life || tdm_gremlin_stale )
	{
		pool = [];
		i = 0;
		id = undefined;
		tdm_cap_hit = ( bot_tdm_camper_cap_active() && ( cur_team == "allies" || cur_team == "axis" ) &&
			bot_team_hard_camper_count( cur_team, self ) >= tdm_cap );

		if ( isdefined( level.bot_roster_ids ) )
		{
			for ( i = 0; i < level.bot_roster_ids.size; i++ )
			{
				id = level.bot_roster_ids[ i ];

				if ( id != "gremlin" && id != "bot" && ( !tdm_cap_hit || !bot_is_tdm_hard_camper( id ) ) )
				{
					pool[ pool.size ] = id;
				}
			}
		}

		if ( pool.size > 0 )
		{
			self.bot_gremlin_arch = pool[ randomint( pool.size ) ];
		}
		else
		{
			self.bot_gremlin_arch = "rusher";
		}

		self.bot_gremlin_life = life;
		self.bot_gremlin_team = cur_team;
	}

	return self.bot_gremlin_arch;
}

/*
	Called from _bot_script::bot_skill_stamps, immediately after it has written the
	difficulty baseline.  Scaling anything here is safe precisely because the
	baseline was just re-written; see the header note about bots_skill 9.
*/
bot_apply_personality()
{
	if ( bot_tdm_camper_cap_active() && !isdefined( self.bot_tdm_cap_watch ) )
	{
		self thread bot_tdm_team_cap_watch();
	}

	p = self BotPersonality();

	if ( !isdefined( p ) )
	{
		return;
	}

	aim_mult = BotPF( p, "aim_mult" );
	dist_mult = BotPF( p, "dist_mult" );

	// Skill half.  difficulty() re-writes the baseline on every pass before this,
	// so these multipliers always scale a fresh baseline.
	// Moods are strictly read-only (zero aim scaling).
	react_mult = BotPF( p, "react_mult" );
	rem_mult = BotPF( p, "remember_mult" );

	// Enforce soft tier-envelope react_mult & aim_mult clamps when bots_skill_sheet >= 1
	// (mirrors botnav_skill_sheet.hpp:865-868 & botnav_skill_script.hpp:237-244; Actual Bot exempt from slow clamp, Unfair exempt from fast clamp).
	if ( getdvarint( "bots_skill_sheet" ) >= 1 )
	{
		dprof = self maps\mp\bots\_bot_difficulty::diff_profile();
		if ( isdefined( dprof ) )
		{
			r_min = maps\mp\bots\_bot_difficulty::diff_clamp( maps\mp\bots\_bot_difficulty::diff_curve3( dprof.reflexes, 0.90, 0.84, 0.78 ), 0.75, 0.95 );
			r_max = maps\mp\bots\_bot_difficulty::diff_clamp( maps\mp\bots\_bot_difficulty::diff_curve3( dprof.reflexes, 1.28, 1.22, 1.18 ), 1.10, 1.35 );
			if ( !dprof.unfair_override && react_mult < r_min )
			{
				react_mult = r_min;
			}
			if ( p != "bot" && react_mult > r_max )
			{
				react_mult = r_max;
			}
			a_min = maps\mp\bots\_bot_difficulty::diff_clamp( maps\mp\bots\_bot_difficulty::diff_curve3( dprof.aim, 0.90, 0.82, 0.76 ), 0.72, 0.95 );
			a_max = maps\mp\bots\_bot_difficulty::diff_clamp( maps\mp\bots\_bot_difficulty::diff_curve3( dprof.aim, 1.32, 1.24, 1.18 ), 1.10, 1.40 );
			if ( !dprof.unfair_override && aim_mult < a_min )
			{
				aim_mult = a_min;
			}
			if ( p != "bot" && aim_mult > a_max )
			{
				aim_mult = a_max;
			}
		}
	}

	v_aim = self maps\mp\bots\_bot_difficulty::bot_skill_get( "aim_time" ) * aim_mult;
	if ( v_aim < 0.02 ) v_aim = 0.02;
	self maps\mp\bots\_bot_difficulty::bot_skill_set( "aim_time", v_aim );
	self maps\mp\bots\_bot_difficulty::bot_skill_set( "init_react_time", int( self maps\mp\bots\_bot_difficulty::bot_skill_get( "init_react_time" ) * react_mult ) );
	self maps\mp\bots\_bot_difficulty::bot_skill_set( "reaction_time", int( self maps\mp\bots\_bot_difficulty::bot_skill_get( "reaction_time" ) * react_mult ) );
	self maps\mp\bots\_bot_difficulty::bot_skill_set( "aim_offset_amount", self maps\mp\bots\_bot_difficulty::bot_skill_get( "aim_offset_amount" ) * BotPF( p, "offset_mult" ) );
	v_semi = self maps\mp\bots\_bot_difficulty::bot_skill_get( "semi_time" ) * BotPF( p, "semi_mult" );
	if ( v_semi < 0.05 ) v_semi = 0.05;
	self maps\mp\bots\_bot_difficulty::bot_skill_set( "semi_time", v_semi );
	self maps\mp\bots\_bot_difficulty::bot_skill_set( "dist_start", int( self maps\mp\bots\_bot_difficulty::bot_skill_get( "dist_start" ) * dist_mult ) );
	self maps\mp\bots\_bot_difficulty::bot_skill_set( "dist_max", int( self maps\mp\bots\_bot_difficulty::bot_skill_get( "dist_max" ) * dist_mult ) );
	self maps\mp\bots\_bot_difficulty::bot_skill_set( "remember_time", int( self maps\mp\bots\_bot_difficulty::bot_skill_get( "remember_time" ) * rem_mult ) );
	self maps\mp\bots\_bot_difficulty::bot_skill_set( "no_trace_look_time", int( self maps\mp\bots\_bot_difficulty::bot_skill_get( "no_trace_look_time" ) * rem_mult ) );

	// fov is a cone dot: -1 sees everything, 1 sees nothing.
	self maps\mp\bots\_bot_difficulty::bot_skill_set( "fov", clamp( self maps\mp\bots\_bot_difficulty::bot_skill_get( "fov" ) + BotPF( p, "fov_add" ), -1, 0.95 ) );

	/* **THE BOT'S DIFFICULTY LEVEL IS NOT TOUCHED HERE, AND THAT IS THE
	   POINT.**  This function used to end by shifting ["base"] -- the level
	   itself -- by p.skill_add, which is how a Sweat ended up a band above
	   the server's setting and an Actual Bot two below it.  It was also the
	   only place in the mod that wrote ["base"] outside the difficulty
	   system, and it carried its own idempotency bookkeeping
	   (self.bot_skill_shifted_to) to survive difficulty() rewriting the
	   baseline underneath it.

	   All of that is gone.  Everything above this line scales the level's
	   numbers; nothing moves the level. */
}

// ---------------------------------------------------------------- loadouts

/*
	Weapon type for a weapon name, out of the same stringtable getPrimaries
	reads.  Built once and cached on level, because it is 160 table lookups and
	setClasses asks about five classes for every bot in the lobby.
*/
bot_weapon_type( weapon )
{
	if ( isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v1" ] ) )
	{
		if ( !isdefined( level.bot_weapon_types_native ) || !level.bot_weapon_types_native )
		{
			[[ level.bot_builtins[ "botnav_op_v1" ] ]]( "datablock_wtype_reset_v1" );
			for ( i = 0; i < 160; i++ )
			{
				name = tablelookupbyrow( "mp/statstable.csv", i, 4 );
				if ( !isdefined( name ) || name == "" ) continue;
				[[ level.bot_builtins[ "botnav_op_v1" ] ]]( "datablock_wtype_set_v1", name, tablelookupbyrow( "mp/statstable.csv", i, 2 ) );
			}
			level.bot_weapon_types_native = true;
			level.bot_weapon_types = undefined;
		}
		if ( !isdefined( weapon ) ) return "";
		return [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "datablock_wtype_get_v1", weapon );
	}
	if ( !isdefined( level.bot_weapon_types ) )
	{
		level.bot_weapon_types = [];

		for ( i = 0; i < 160; i++ )
		{
			name = tablelookupbyrow( "mp/statstable.csv", i, 4 );

			if ( !isdefined( name ) || name == "" )
			{
				continue;
			}

			level.bot_weapon_types[ name ] = tablelookupbyrow( "mp/statstable.csv", i, 2 );
		}
	}

	if ( !isdefined( level.bot_weapon_types[ weapon ] ) )
	{
		return "";
	}

	return level.bot_weapon_types[ weapon ];
}

/*
	True when any comma-separated fragment of `wants` appears in `thing`.
	Substring rather than equality on purpose: it lets a personality say
	"sniper" without this file having to know that the stringtable spells it
	weapon_sniper, or that MW3 files the bouncing betty under a name nothing
	else in the mod refers to.
*/
bot_prefers( thing, wants )
{
	if ( wants == "" || !isdefined( thing ) || thing == "" )
	{
		return false;
	}

	frags = strtok( wants, "," );

	for ( i = 0; i < frags.size; i++ )
	{
		if ( issubstr( thing, frags[ i ] ) )
		{
			return true;
		}
	}

	return false;
}

/*
	Re-rolls the stock random pick until it matches the archetype, then gives
	up.  Bounded rather than filtered: chooseRandomPrimary loops until it finds
	something the bot's rank has unlocked, so a Sniper at rank 1 with no sniper
	unlocked would spin forever against a hard filter.  Twelve tries is enough
	that a preference almost always lands, and giving up quietly is much better
	than the alternative.
*/
/*
	The weapon every bot is being made to carry for a test, or "" for normal
	play.  TESTING ONLY -- see bots_loadout_force_primary in _bot::init.

	**The statstable test is the whole safety story.**  An unknown name returns
	"" from bot_weapon_type, so a typo is a no-op rather than a lobby handed a
	weapon chooseRandomAttachmentComboForGun knows nothing about.

	Read in two places, which is why it is a function: the primary itself, and
	bot_choose_perk2, which has to stop handing out Overkill while a force is
	on -- see the comment there.
*/
/*
	The weapons a class token stands for, or an empty array if it is not a token.

	`bots_loadout_force_primary` takes one statstable name, which pins the WEAPON
	and therefore also pins everything about it: one magazine size, one reload
	time, one range. That is right for "does this gun do the thing" and wrong for
	"how does this MECHANISM behave", because a single weapon cannot tell a
	property of the mechanism from a property of that gun.

	Section 11 is the worked example. Shell banking never fired once on a KSG in
	~154 reloads and fired reproducibly on the 1887 -- the difference being 12
	rounds against 7, which is a fact about magazines, not about banking. A
	KSG-only arm would have concluded the mechanism was dead.

	So a token forces a CLASS and lets the lobby spread across it. Tokens:

	  segmented   the shell-fed weapons: 1887, KSG, SPAS-12, Striker.

	The membership is a QUERY, not a list -- bot_cal_segmented is `refill > 1.5`
	over the shipped calibration table -- so a retuned table moves this with it
	and there is no second list to forget to update. Note the AA-12 and USAS-12
	are shotguns and are correctly NOT here; they are box-fed.

	An unknown token returns an empty array, which bot_forced_primary treats
	exactly as it treats an unknown weapon name: as no force at all.
*/
bot_forced_class_weapons( token )
{
	out = [];

	if ( !isdefined( token ) || token == "" )
	{
		return out;
	}

	if ( !isdefined( level.bot_cal_table ) )
	{
		return out;
	}

	keys = getarraykeys( level.bot_cal_table );

	for ( i = 0; i < keys.size; i++ )
	{
		row = level.bot_cal_table[ keys[ i ] ];

		if ( token == "segmented" &&
			maps\mp\bots\_bot_weaponcal::bot_cal_segmented( row ) )
		{
			out[ out.size ] = keys[ i ];
		}
	}

	return out;
}

/*
	Whether a weapon suits this archetype on its *measured* profile, regardless
	of what class the stringtable files it under.

	This is the one place eligibility crosses a class boundary, and it is
	deliberately the only one.  Desirability never does: pick weight is
	normalised within class precisely so that a strong gun cannot drain the
	lobby.  What crosses here is a *shape* judgement -- an assault rifle given
	shotgun-close reach and real hipfire genuinely is a Rusher's gun, and the
	roster reads better for letting it be one.

	The gate is that the weapon must have been **moved by the weapon mod**:
	cal.range of exactly 1.0 means the table has nothing to say about it, and a
	weapon nobody edited has no business qualifying for an archetype that was
	not written for it.  So cross-class picks are something the *mod* creates,
	never something the archetypes do on their own, and an unmodified game
	behaves exactly as it did before this existed.

	want_hip is an additional requirement where it makes sense -- a Rusher
	closing to shotgun range wants a gun it can shoot from the hip -- and is
	left at 0 for archetypes it means nothing to, like the Camper.
*/
bot_profile_fits( weapon )
{
	p = self BotPersonality();

	// A reach floor (sniper-type archetypes) is met by any gun that kills
	// in two hits that far (bot_cal_long_reach_of), with no moved-by-the-mod
	// gate: it replaced a class list, so there is no class boundary to guard.
	if ( bot_reach_floor( p ) )
	{
		if ( maps\mp\bots\_bot_weaponcal::bot_cal_long_reach_of( weapon ) < BotPF( p, "reach_min" ) )
		{
			return false;
		}

		wr = BotPF( p, "want_range" );
		if ( isdefined( wr ) && wr > 0 )
		{
			reach = maps\mp\bots\_bot_weaponcal::bot_cal_range_of( weapon );
			slack = wr * BotPF( p, "range_tol" );
			return ( reach >= wr - slack && reach <= wr + slack );
		}

		return true;
	}

	wr = BotPF( p, "want_range" );
	if ( !isdefined( p ) || !isdefined( wr ) || wr <= 0 )
	{
		return false;
	}

	cal = maps\mp\bots\_bot_weaponcal::bot_cal( weapon );

	// "Moved by the mod" has to mean *meaningfully* moved.  Testing against
	// exactly 1.0 is not enough: a weapon can carry a row for some other reason
	// -- a head lean, a recoil change -- and still have a range within a
	// fraction of a percent of stock.  Measured: at `== 1` the Camper accepted
	// the ACR on a cal.range of 0.996, which is not an opinion about anything.
	if ( cal.range > 0.9 && cal.range < 1.1 )
	{
		return false;
	}

	wh = BotPF( p, "want_hip" );
	if ( isdefined( wh ) && wh > 0 && cal.hip < wh )
	{
		return false;
	}

	reach = maps\mp\bots\_bot_weaponcal::bot_cal_range_of( weapon );
	slack = wr * BotPF( p, "range_tol" );

	return ( reach >= wr - slack && reach <= wr + slack );
}

/*
	Does this archetype pick its primary by a reach floor (p.reach_min, sniper-type
	archetypes) rather than a class list? Then the loadout
	planner scores its guns by need (_bot_loadout::kit_need_score) and no team
	counter fallback stands in for its empty `weapons`.
*/
bot_reach_floor( p )
{
	rm = BotPF( p, "reach_min" );
	return isdefined( rm ) && rm > 0;
}





/*
	H-057's loadout probe: one line per lethal decision, with the same fields
	at all three sites so one pattern reads them.

	  pick     bot_choose_lethal, once per class slot. `draw` is the stock
	           chooseRandomGrenade result the archetype's re-rolls started from
	           ("forced" under bots_loadout_force_lethal), `rolls` how many
	           re-rolls ran, `met` 1 when the result matches p.lethal, 0 when
	           twelve re-rolls ran out, -1 when nothing was being matched.
	  spawn    _bot_utility::botGiveLoadout, what the bot CARRIES this life
	           after the stock validation, with the class it spawned as. A stock
	           default class (class0-4: rank under 4, or 2% of class picks)
	           never passes through the pick, so only this line can see it.
	  counter  _bot_antics::bot_adopt_counter, the counter lean's rebuild,
	           which writes the lethal slot of all five classes without the
	           pick and without its force. `draw` is the fragment list it asked
	           for.

	`ent` is there because setClasses runs before the platform has named the
	bot, so the first round of pick lines reads `unnamed` and joins to the
	bot's later lines by entity number. Those picks were built for the
	pre-rename archetype and bot_repick_on_name rebuilds them when the roll
	changes -- `arch` says which roll each line belongs to.

	Nothing in the line may depend on the personality existing.

	`tac` (BOT-EQUIPMENT.md step 0) is the tactical the life carries, at the
	spawn site only; pick and counter choose no tactical and print "-". Stock
	botGiveLoadout hands the offhand out AFTER this report, in the same frame,
	so the spawn line is printed one frame later and reads what the bot holds.
*/
bot_lethal_report( site, item, draw, rolls, met, class )
{
	if ( !getdvarint( "bots_loadout_debug" ) )
	{
		return;
	}

	name = "unnamed";

	if ( isdefined( self.name ) )
	{
		name = self.name;
	}

	if ( !isdefined( item ) )
	{
		item = "none";
	}

	if ( !isdefined( draw ) )
	{
		draw = "none";
	}

	arch = "none";
	want = "none";
	p = self BotPersonality();

	if ( isdefined( p ) )
	{
		arch = p;
		pleth = BotPF( p, "lethal" );
		pletheq = BotPF( p, "lethal_equip" );

		if ( pleth != "" )
		{
			want = pleth;
		}
		// BOT-EQUIPMENT.md step 1: the taste the pick actually matched against.
		else if ( pletheq != "" && getdvarint( "bots_equip_loadout" ) )
		{
			want = pletheq;
		}
	}

	// tpick (BOT-EQUIPMENT.md step 1): the tactical slot's pick, reported in the
	// lethal line's own shape. want is p.tactical under bots_equip_loadout.
	if ( site == "tpick" )
	{
		want = "none";
		ptac = BotPF( p, "tactical" );

		if ( isdefined( ptac ) && ptac != "" && getdvarint( "bots_equip_loadout" ) )
		{
			want = ptac;
		}
	}

	lean = "none";

	if ( isdefined( self.bot_counter_lean ) )
	{
		lean = self.bot_counter_lean;
	}

	forced = 0;

	if ( getdvar( "bots_loadout_force_lethal" ) != "" )
	{
		forced = 1;
	}

	if ( site == "tpick" )
	{
		forced = 0;

		if ( getdvar( "bots_loadout_force_tactical" ) != "" )
		{
			forced = 1;
		}
	}

	msg = "Bot Warfare lethal: " + name +
		" ent " + self getentitynumber() +
		" site " + site +
		" item " + item +
		" draw " + draw +
		" rolls " + rolls +
		" met " + met +
		" class " + class +
		" arch " + arch +
		" want " + want +
		" rank " + self maps\mp\gametypes\_rank::getrankforxp( self getplayerdata( "experience" ) ) +
		" forced " + forced +
		" lean " + lean;

	if ( site == "spawn" )
	{
		self thread bot_lethal_report_late( msg );
		return;
	}

	if ( site == "tpick" )
	{
		BotBuiltinPrintConsole( msg + " tac " + item );
		return;
	}

	BotBuiltinPrintConsole( msg + " tac -" );
}

/*
	The spawn line, one frame after the loadout gave the offhand. Print-only.
*/
bot_lethal_report_late( msg )
{
	self endon( "disconnect" );

	wait 0.05;

	BotBuiltinPrintConsole( msg + " tac " + self bot_tactical_carried() );
}

/*
	The tactical this player holds, or "none". The trophy, radar, scrambler and
	tactical insertion are perks that give a weapon of the same name.
*/
bot_tactical_carried()
{
	tacs = [];
	tacs[ tacs.size ] = "flash_grenade_mp";
	tacs[ tacs.size ] = "concussion_grenade_mp";
	tacs[ tacs.size ] = "emp_grenade_mp";
	tacs[ tacs.size ] = "smoke_grenade_mp";
	tacs[ tacs.size ] = "trophy_mp";
	tacs[ tacs.size ] = "portable_radar_mp";
	tacs[ tacs.size ] = "scrambler_mp";
	tacs[ tacs.size ] = "flare_mp";

	for ( i = 0; i < tacs.size; i++ )
	{
		if ( self hasweapon( tacs[ i ] ) )
		{
			return tacs[ i ];
		}
	}

	return "none";
}






// ----------------------------------------------------------- intents

/*
	What each intent is worth reaching for, as **fragments** matched against
	whatever perk tokens the game's own perktable actually contains.

	Fragments rather than exact tokens on purpose.  A fragment that matches
	nothing never fires, so it costs a missed lean and never a broken pick --
	which is what made the first version of this table safe while a third of it
	was dead.

	**The token list is no longer a guess.**  getPerks() reads mp/perktable.csv
	at runtime and that table is in Weapon Lab's import cache, so the whole
	selectable set is known.  These fifteen are every perk1/perk2/perk3 row MW3
	ships:

	  perk1  longersprint (Extreme Conditioning), fastreload (Sleight of Hand),
	         scavenger, blindeye, paint (Recon)
	  perk2  hardline, coldblooded (Assassin), quickdraw, twoprimaries
	         (Overkill), _specialty_blastshield  <- note the leading underscore
	  perk3  detectexplosive (Sitrep), autospot (Marksman),
	         bulletaccuracy (Steady Aim), quieter (Dead Silence), stalker

	Five of the fragments this table used to carry matched none of them, and the
	names are why: **MW3 does not spell its perks the way it displays them.**
	Sitrep is `detectexplosive`, Recon is `paint`, Sleight of Hand is `fastreload`,
	Dead Silence is `quieter` and Assassin is `coldblooded` -- and Local Jammer
	is not a perk at all, it is `specialty_scrambler` in the equipment slot.
	So `sitrep`, `recon`, `sleight`, `deadsilence`, `assassin`, `localjammer`
	and `extraammo` were all dead.  The `aware` intent -- Team Player and Sweat
	-- was the casualty: it asked for Sitrep and Recon, got neither, and was
	left leaning on one perk out of five.

	The game's perk table (tables/mp/perktable.csv) keys detectexplosive
	PERKS_BOMB_SQUAD with the Pro selectivehearing, and autospot PERKS_IRON_LUNGS with the Pro
	holdbreath; stock's autospot Pro challenge counts only while holding breath aimed down the
	sights (_missions.gsc ch_autospot_pro). Read by the Weapon Lab and second by behaviours.

	The section 5 simulator reports any fragment that matches nothing, so this
	cannot rot again silently.
*/
intent_perks( intent )
{
	switch ( intent )
	{
		// Extreme Conditioning, Steady Aim, Stalker.
		case "close":
			return "longersprint,bulletaccuracy,stalker";

		// Quickdraw, Stalker, Extreme Conditioning, Lightweight (prof).
		case "mobile":
			return "quickdraw,stalker,longersprint,lightweight";

		// Sleight of Hand, Blast Shield, Sitrep.
		case "hold":
			return "fastreload,blastshield,detectexplosive";

		// Dead Silence, Assassin.
		case "quiet":
			return "quieter,coldblooded";

		// Sitrep, Recon, Marksman.
		case "aware":
			return "detectexplosive,paint,autospot";

		// Blind Eye.
		case "air":
			return "blindeye";

		// Scavenger, Reduced Sway (prof).  Scavenger Pro *is* Extra Ammo, so
		// there is nothing else to reach for.
		case "sustain":
			return "scavenger,reducedsway";
	}

	return "";
}

bot_add_intent( list, intent )
{
	if ( list == "" )
	{
		return intent;
	}

	return list + "," + intent;
}








// ------------------------------------------------------------- names

/*
	Names bias which archetype a bot gets.

	The causality runs name -> personality rather than the other way round, and
	that is forced rather than chosen: bot names come from Plutonium, out of
	storage/iw5/bots.txt, assigned by the platform inside addtestclient().  No
	GSC builtin on IW5 is confirmed to set a client's name, so the mod cannot
	pick one.  It can read self.name a few frames after connect, though, and
	the archetype roll belongs to it -- so pointing the arrow the other way
	produces exactly the effect wanted, with nothing to rename.

	Matching is on *fragments*, not on whole names, which is the part that makes
	it worth doing.  A table of literal names would go stale the moment anyone
	edited bots.txt; a table of fragments keeps working, because it is reading
	what a name looks like rather than which name it is.  xXSn1p3rXx playing
	like a quickscoper is not a coincidence anybody had to arrange.

	Overlap and exclusion both fall out of it.  A lean multiplies weights, so
	two fragments that share an archetype both push it up; a deny zeroes them,
	so a name that says "camper" can be told it will never be a Rusher.  Deny
	wins over lean whatever order they are applied in, which is what makes the
	exclusions legible.
*/
build_name_leans()
{
	level.bot_name_leans = [];

	// strtok on a comma list is how to get at single characters: GSC has
	// issubstr but nothing confirmed for indexing into a string, and
	// getsubstr is on the not-verified list in NOTES section 8.
	level.bot_name_alphabet = strtok( "a,b,c,d,e,f,g,h,i,j,k,l,m,n,o,p,q,r,s,t,u,v,w,x,y,z,0,1,2,3,4,5,6,7,8,9,_,-,., ", "," );

	add_name_lean( "ttv", "streamer,loudmouth", 20 );
	add_name_lean( "twitch", "streamer,loudmouth", 20 );
	add_name_lean( "yt_", "streamer,loudmouth", 14 );
	add_name_lean( "_live", "streamer", 12 );
	add_name_lean( "kick.", "streamer", 12 );
	add_name_lean( "snip", "sniper,quickscoper", 8 );
	add_name_lean( "sn1p", "quickscoper,sniper", 8 );
	add_name_lean( "scope", "quickscoper,sniper", 8 );
	add_name_lean( "quick", "quickscoper", 8 );
	add_name_lean( "360", "quickscoper", 10 );
	add_name_lean( "clips", "quickscoper,streamer", 6 );
	add_name_lean( "xx", "sweat,quickscoper,loudmouth", 4 );
	add_name_lean( "420", "sweat,loudmouth,gremlin", 3 );
	add_name_lean( "1337", "sweat,gremlin", 4 );
	add_name_lean( "leet", "sweat,gremlin", 4 );
	add_name_lean( "sweat", "sweat", 10 );
	add_name_lean( "tryhard", "sweat", 10 );
	add_name_lean( "_pro", "sweat", 7 );
	add_name_lean( "pro_", "sweat", 7 );
	add_name_lean( "goat", "sweat,loudmouth", 5 );
	add_name_lean( "beast", "sweat,rusher", 5 );
	add_name_lean( "camp", "camper,coward", 9 );
	add_name_lean( "afk", "camper,bot", 9 );
	add_name_lean( "zzz", "camper,coward", 7 );
	add_name_lean( "chill", "camper,teamplayer", 5 );
	add_name_lean( "cozy", "camper,coward", 6 );
	add_name_lean( "rush", "rusher,rambo", 8 );
	add_name_lean( "blitz", "rusher", 8 );
	add_name_lean( "yolo", "rusher,rambo,gremlin", 6 );
	add_name_lean( "send", "rusher", 5 );
	add_name_lean( "knife", "rambo", 14 );
	add_name_lean( "stab", "rambo", 14 );
	add_name_lean( "shank", "rambo", 14 );
	add_name_lean( "blade", "rambo", 10 );
	add_name_lean( "melee", "rambo", 10 );
	add_name_lean( "boom", "demolitionist", 10 );
	add_name_lean( "nade", "demolitionist", 12 );
	add_name_lean( "_c4", "demolitionist", 12 );
	add_name_lean( "demo", "demolitionist", 10 );
	add_name_lean( "bomb", "demolitionist", 10 );
	add_name_lean( "frag", "demolitionist", 8 );
	add_name_lean( "noob", "bot", 9 );
	add_name_lean( "npc", "bot", 12 );
	add_name_lean( "lag", "bot", 7 );
	add_name_lean( "potato", "bot,gremlin", 8 );
	add_name_lean( "clan", "teamplayer", 6 );
	add_name_lean( "team", "teamplayer", 8 );
	add_name_lean( "squad", "teamplayer", 8 );
	add_name_lean( "unit", "teamplayer", 6 );
	add_name_lean( "medic", "teamplayer,coward", 7 );
	add_name_lean( "loud", "loudmouth", 10 );
	add_name_lean( "mic", "loudmouth", 8 );
	add_name_lean( "rage", "loudmouth", 8 );
	add_name_lean( "toxic", "loudmouth", 10 );
	add_name_lean( "spam", "loudmouth,demolitionist", 6 );
	add_name_lean( "gremlin", "gremlin", 14 );
	add_name_lean( "goblin", "gremlin", 14 );
	add_name_lean( "chaos", "gremlin", 10 );
	add_name_lean( "uwu", "femboy,gremlin", 8 );
	add_name_lean( "owo", "femboy,gremlin", 8 );
	add_name_lean( "nya", "femboy", 10 );
	add_name_lean( "fox", "femboy", 8 );
	add_name_lean( "cat", "femboy", 8 );
	add_name_lean( "_boy", "femboy", 8 );
	add_name_lean( "nasenbluten", "femboy", 20 );
	add_name_lean( "rifle", "rifleman", 8 );
	add_name_lean( "lurk", "lurker", 10 );
	add_name_lean( "ghost", "lurker", 8 );
	add_name_lean( "silent", "lurker", 8 );
	add_name_lean( "point", "pointman", 8 );
	add_name_lean( "breach", "pointman", 10 );
	add_name_lean( "heavy", "heavy", 10 );
	add_name_lean( "tank", "heavy", 8 );
	add_name_lean( "marksman", "marksman", 10 );
	add_name_lean( "dmr", "marksman", 10 );
	add_name_lean( "rat", "rat", 10 );


	add_name_deny( "snip", "rusher,rambo" );
	add_name_deny( "sn1p", "rusher,rambo" );  // "snip" does not match xXSn1p3rXx, which rolled Knife Rambo
	add_name_deny( "scope", "rusher,rambo" );
	add_name_deny( "camp", "rusher,rambo,quickscoper" );
	add_name_deny( "afk", "sweat,quickscoper" );
	add_name_deny( "rush", "camper,sniper" );
	add_name_deny( "yolo", "camper,sniper" );
	add_name_deny( "knife", "sniper,camper" );
	add_name_deny( "npc", "sweat,quickscoper,streamer" );
	add_name_deny( "tryhard", "bot,coward" );
	add_name_deny( "ttv", "bot" );
	add_name_deny( "nasenbluten", "rusher,camper,sniper,quickscoper,demolitionist,rambo,sweat,bot,teamplayer,coward,loudmouth,streamer,gremlin,rifleman,lurker,pointman,heavy,marksman,rat" );
}

add_name_lean( frag, ids, mult )
{
	l = spawnstruct();
	l.frag = frag;
	l.ids = strtok( ids, "," );
	l.mult = mult;
	l.deny = false;

	level.bot_name_leans[ level.bot_name_leans.size ] = l;
}

add_name_deny( frag, ids )
{
	l = spawnstruct();
	l.frag = frag;
	l.ids = strtok( ids, "," );
	l.mult = 0;
	l.deny = true;

	level.bot_name_leans[ level.bot_name_leans.size ] = l;
}

/*
	One weight multiplier per archetype for this bot's name.  Built once, when
	the name arrives, and cached -- pick_personality_id walks the roster twice
	and this is sixty-odd substring tests.
*/
bot_name_multi_table()
{
	mult = [];

	for ( i = 0; i < level.bot_personality_ids.size; i++ )
	{
		mult[ level.bot_personality_ids[ i ] ] = 1.0;
	}

	raw = self bot_effective_lean_name();
	if ( !getdvarint( "bots_personality_names" ) || raw == "" )
	{
		return mult;
	}

	name = tolower( raw );

	if ( isdefined( level.bot_name_leans_native ) && level.bot_name_leans_native &&
		isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v1" ] ) )
	{
		ids_csv = "";
		for ( i = 0; i < level.bot_personality_ids.size; i++ )
		{
			if ( i > 0 ) ids_csv = ids_csv + ",";
			ids_csv = ids_csv + level.bot_personality_ids[ i ];
		}
		vals = [[ level.bot_builtins[ "botnav_op_v1" ] ]]( "datablock_name_mult_v1", name, ids_csv );
		for ( i = 0; i < level.bot_personality_ids.size && i < vals.size; i++ )
			mult[ level.bot_personality_ids[ i ] ] = vals[ i ];
		return mult;
	}

	for ( i = 0; i < level.bot_name_leans.size; i++ )
	{
		l = level.bot_name_leans[ i ];

		if ( !bot_contains_lean_frag( name, l.frag ) )
		{
			continue;
		}

		for ( j = 0; j < l.ids.size; j++ )
		{
			id = l.ids[ j ];

			if ( !isdefined( mult[ id ] ) )
			{
				continue;
			}

			if ( l.deny )
			{
				mult[ id ] = 0;
				continue;
			}

			// A zero is a deny that has already landed; multiplying it back up
			// would let rule order decide, which is worse than either answer.
			if ( mult[ id ] > 0 )
			{
				mult[ id ] = mult[ id ] * l.mult;
			}
		}
	}

	return mult;
}

/*
	A stable number for a name, so the same name lands on the same archetype
	every match.

	Deliberately not a real hash: with no way to index a string, this is the
	weighted set of characters the name contains plus how many distinct ones
	there are.  Two different names with the same letters and the same count
	collide, and the consequence of a collision is that they lean the same
	way -- which is not a bug worth a better hash.
*/
bot_name_hash()
{
	raw = self bot_effective_lean_name();
	if ( raw == "" )
	{
		return undefined;
	}

	name = tolower( raw );

	h = 0;
	hits = 0;

	for ( i = 0; i < level.bot_name_alphabet.size; i++ )
	{
		if ( issubstr( name, level.bot_name_alphabet[ i ] ) )
		{
			h += ( i + 1 ) * ( i + 7 );
			hits++;
		}
	}

	// The manual reroll's offset, which is what makes that menu item work at
	// all under bots_personality_names_stable 1.  Without it the
	// archetype is a pure function of the name, so "Reroll everyone's
	// personality" recomputed the identical hash, picked the identical
	// archetype, and printed "Rerolled 7 bot personalities" having changed
	// nothing.
	//
	// Folded in here rather than applied at the pick, because
	// pick_personality_id runs **twice** for a reroll -- once from
	// bot_assign_personality and again from bot_repick_on_name, which
	// recomputes this hash from the name.  A flag consumed by the first call
	// would let the second one revert to the plain hash and undo the reroll;
	// shifting the hash itself makes both calls agree, which is also what lets
	// the `personality != was` test below rebuild the classes correctly.
	//
	// Stability is preserved, just re-based: after a reroll the bot keeps its
	// new archetype for the rest of the match.
	if ( isdefined( self.bot_hash_offset ) )
	{
		return h + hits * 977 + self.bot_hash_offset;
	}

	return h + hits * 977;
}

// Validated explicit experiment pools. Reading a pool does not draw an item.
// Their exact historical whitelist membership remains deliberate and unchanged.
bot_forced_pool( slot )
{
    raw = "";
    if ( slot == "primary" ) raw = getdvar( "bots_loadout_force_primary" );
    else if ( slot == "secondary" ) raw = getdvar( "bots_loadout_force_secondary" );
    else if ( slot == "tactical" ) raw = getdvar( "bots_loadout_force_tactical" );
    else if ( slot == "lethal" ) raw = getdvar( "bots_loadout_force_lethal" );
    out = []; known = []; wanted = [];
    bad = []; found = false; i = 0; k = 0; type = ""; fallback = "normal";
    maps\mp\bots\_bot_loadout::kit_force_state( slot, raw );
    if ( !isdefined( raw ) || raw == "" ) return out;
    if ( slot == "primary" || slot == "secondary" )
    {
        if ( slot == "primary" && raw == "segmented" )
        {
            out = bot_forced_class_weapons( raw );
            if ( !out.size ) maps\mp\bots\_bot_loadout::kit_refuse( slot, raw, raw, "empty_pool", "normal" );
            return out;
        }
        if ( slot == "secondary" && raw == "launcher" )
        {
            out = strtok( "iw5_smaw,rpg,xm25,m320", "," );
            return out;
        }
        type = bot_weapon_type( raw );
        if ( maps\mp\bots\_bot_loadout::kit_weapon_slot( type, slot ) )
        {
            out[ 0 ] = raw;
            return out;
        }
        maps\mp\bots\_bot_loadout::kit_refuse( slot, raw, raw,
            maps\mp\bots\_bot_loadout::kit_force_bad_kind( raw, slot ), "normal" );
        return out;
    }
    if ( slot == "tactical" )
        known = strtok( "flash_grenade_mp,concussion_grenade_mp,emp_grenade_mp,smoke_grenade_mp,trophy_mp,specialty_portable_radar,specialty_scrambler,specialty_tacticalinsertion", "," );
    if ( slot == "lethal" )
        known = strtok( "frag_grenade_mp,semtex_mp,flash_grenade_mp,concussion_grenade_mp,smoke_grenade_mp,throwingknife_mp,c4_mp,claymore_mp", "," );
    wanted = strtok( raw, "," );
    for ( i = 0; i < wanted.size; i++ )
    {
        found = false;
        for ( k = 0; k < known.size; k++ )
        {
            if ( wanted[ i ] == known[ k ] ) { out[ out.size ] = known[ k ]; found = true; }
        }
        if ( !found ) bad[ bad.size ] = wanted[ i ];
    }
    if ( out.size ) fallback = "valid_members";
    for ( i = 0; i < bad.size; i++ )
        maps\mp\bots\_bot_loadout::kit_refuse( slot, raw, bad[ i ],
            maps\mp\bots\_bot_loadout::kit_force_bad_kind( bad[ i ], slot ), fallback );
    if ( !wanted.size ) maps\mp\bots\_bot_loadout::kit_refuse( slot, raw, raw, "no_tokens", "normal" );
    return out;
}
