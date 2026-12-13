/*
	_bot_weaponcal
	Weapon calibration: what the bots know about a *modified* weapon.

	Every weapon-dependent decision in the mod keys off weaponclass() and
	nothing else -- so a gun edited in Weapon Lab is fought with exactly as its
	stock class was.  Give a shotgun 750 units of range and the bots still
	refuse to fire past 500; halve a rifle's recoil and bot_recoil_kick still
	charges the same heat per shot.  That is what this file is for.

	The design in one line: **a profile per weapon, never a ranking.**  Each
	field is a multiplier where 1.0 means "stock for this weapon's class", so an
	unmodified game is bit-identical to the mod without this file, and only what
	the user actually edited moves.  Nothing here decides that one gun is best;
	it moves soft boundaries.

	  range   how far the bot will fight with it, and how close it wants to be
	  hip     how far out it is willing to shoot without aiming down sights
	  kick    heat per shot in the scripted recoil model
	  weight  configured carry preference, a deterministic suitability component
	  head    how often it goes for the head, as a lean on whatever the bot's
	          difficulty level already chose (a shotgun with no headshot bonus
	          should not be aiming at the smallest target on the model)
	  reload  how long it takes to get back into a fight, so a belt-fed backs
	          out of the line to reload and a shotgun does not
	  refill  full magazine over first round -- 1.0 for a box mag, four to eight
	          for a shotgun, which is how the mod tells the two apart
	  need    rounds it takes to kill where this gun fights, so a bot part-way
	          through a shell-by-shell reload knows when it has enough

	The numbers come from _bot_weapondata.gsc, which Weapon Lab generates and
	overwrites wholesale.  This file is hand-written and never generated, which
	is the entire reason the two are separate.

	Consumed by canAds and bot_weapon_in_range (_bot_internal), bot_preferred_range
	(_bot_movement), bot_recoil_kick and bot_sway_offset (_bot_recoil),
	bot_choose_primary_of (_bot_personality) and bot_reload_think
	(_bot_reflex).  Every one of those reads bot_cal_current(), not bot_cal --
	see the note on that function.

	Everything is behind bots_cal and with that off nothing is even built.
*/

#include common_scripts\utility;
#include maps\mp\_utility;
#include maps\mp\bots\_bot_utility;

/*
	Called from _bot::init.
*/
init()
{
	if ( getdvar( "bots_cal" ) == "" )
	{
		setdvar( "bots_cal", true ); // master switch for everything in this file
	}

	if ( getdvar( "bots_cal_pick" ) == "" )
	{
		setdvar( "bots_cal_pick", true ); // let the table lean which guns get carried
	}



	if ( getdvar( "bots_cal_exclude" ) == "" )
	{
		setdvar( "bots_cal_exclude", true ); // honour the blocklists in the table
	}

	// 0 off, 1 the level-load self test.  Off by default: it is a diagnostic.
	// Any non-zero value enables the self-test.
	if ( getdvar( "bots_cal_probe" ) == "" )
	{
		setdvar( "bots_cal_probe", 0 ); // console-check that the table resolves
	}

	// Shared and read-only.  Every unknown weapon is handed this same struct
	// rather than a fresh one -- a spawnstruct in a level field is a reference,
	// so anything that scaled it in place would silently retune every weapon
	// the table does not cover.  Compose a new row instead; see
	// bot_cal_apply_attachments.
	level.bot_cal_default = bot_cal_row( 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0 );

	// The one field that is not a multiplier.  A caller cannot otherwise tell
	// "this weapon has no row" from "this weapon's row happens to be all ones",
	// and that distinction is the entire naming-trap failure: when every lookup
	// missed, every caller got this struct back and nothing looked wrong.
	// Comparing structs with == would answer it too, but a marker is one field
	// and needs no assumption about what == means for a struct in this dialect.
	level.bot_cal_default.is_default = true;

	level thread bot_cal_build_ready();
}

bot_cal_builtin_ready()
{
	return isdefined( level.bot_builtins ) && isdefined( level.bot_builtins[ "botnav_op_v1" ] );
}

/*
	ORDER-INDEPENDENT OPEN (verified by
	job 20261105-wdorder).  A native table is answered through
	level.bot_builtins[ "botnav_op_v1" ], which a loose adapter fills in its own
	init(), and nothing says Plutonium calls that before this file's: the mod
	starts from scripts/mp/bots.gsc inside the pack, the adapter is a loose file
	under another name, and Bot-Play places its own.  Opened too early, the stub
	would decide "no DLL" and keep that for the level.  So the build waits for
	the registration: not at all when it is already there (a thread runs until
	its first wait, so the build then runs inside init, as it always did), else
	to the end of this frame, else one server frame more.  Bots join later than
	that.  Until then the table is empty, never undefined.  One line a level
	says which case it was.
*/
bot_cal_build_ready()
{
	when = "at init";
	status = "legacy";

	if ( !bot_cal_builtin_ready() )
	{
		bot_cal_build( true );
		waittillframeend;
		when = "by the frame's end";

		if ( !bot_cal_builtin_ready() )
		{
			wait 0.05;
			when = "after one frame";

			if ( !bot_cal_builtin_ready() )
			{
				when = "never";
			}
		}
	}

	bot_cal_build();

	if ( isdefined( level.bot_wd_status ) )
	{
		status = level.bot_wd_status;
	}

	logprint( "Bot Warfare: weapon table " + status + ", builtin registered " + when + "\n" );
	maps\mp\bots\_bot_loadout_native::kit_direct_seed();
}

/*
	One profile.  Every field is a multiplier on a baseline; 1.0 means "leave
	the mod's own number alone".

	Built through a function rather than written as a struct literal at every
	call site so the generated file stays one line per weapon, and so a field
	added here cannot leave older generated rows undefined -- which is what the
	isdefined tests are for.  GSC hands an omitted argument in as undefined
	rather than erroring, so a table generated before a field existed still
	loads and simply has no opinion about it.  Without these, adding a field
	here would turn every previously exported table into a runtime error on the
	first bot that read one.
*/
bot_cal_row( range, hip, kick, weight, head, reload, refill, need, reach, as1, as2, ayaw, hs1, hs2, hyaw, rec, zoom, twoshot )
{
	row = spawnstruct();

	row.range = range;
	row.hip = hip;
	row.kick = kick;
	row.weight = weight;
	row.head = head;

	row.reload = 1.0;
	row.refill = 1.0;
	row.need = 1.0;
	row.reach = 1.0;

	if ( isdefined( reload ) )
	{
		row.reload = reload;
	}

	if ( isdefined( refill ) )
	{
		row.refill = refill;
	}

	if ( isdefined( need ) )
	{
		row.need = need;
	}

	// Section 15.1's shotgun reach.  Defaulted like the three above, which is
	// what lets a table exported before this field existed keep loading -- and
	// it is why adding the field could not disturb an installed build: an
	// eight-argument row reads reach as 1.0 and every site behaves exactly as
	// it did.
	if ( isdefined( reach ) )
	{
		row.reach = reach;
	}

	// BOT-RECOIL-AND-NOTICING.md concept A: the gun's own recoil climb in DEGREES,
	// not a multiplier -- botcal.RecoilCurve.  Left undefined on a row that has
	// none (a table exported before this existed, the shared default, anything
	// the generator did not measure), and _bot_recoil then keeps the heat model
	// for that weapon rather than inventing a curve.
	if ( isdefined( rec ) )
	{
		row.rc = spawnstruct();
		row.rc.as1 = as1;
		row.rc.as2 = as2;
		row.rc.ayaw = ayaw;
		row.rc.hs1 = hs1;
		row.rc.hs2 = hs2;
		row.rc.hyaw = hyaw;
		row.rc.rec = rec;
	}

	// The gun's best ADS field of view in whole DEGREES (botcal.best_zoom; lower is
	// more zoom: about 15 for a sniper scope, 50 for a rifle's iron sight). Not a
	// multiplier. Set only when the row carries one, so legacy tables and guns
	// without a figure read 0 through bot_cal_zoom_of.
	if ( isdefined( zoom ) && zoom > 0 )
	{
		row.zoom = zoom;
	}

	// The furthest distance in world units at which two torso hits kill
	// (botcal.two_shot_reach), 0 for a gun that needs three or more point blank.
	// Not a multiplier. 0 is a figure here; a row without it (a table generated
	// before C5, a gun the files give no kill figures) leaves it undefined, and
	// bot_cal_long_reach_of then answers the gun's range.
	if ( isdefined( twoshot ) )
	{
		row.twoshot = twoshot;
	}

	return row;
}

/*
	Is this weapon's reload fed round by round?

	No builtin reports segmentedReload, and weaponisboltaction -- which does
	exist -- answers a different question: the Striker is segmented and not
	bolt-action, the MSR is bolt-action and not segmented.  So it comes off the
	table, as the ratio between filling the magazine and getting the first
	round into it.  A box mag is exactly 1.0 by construction; every stock
	shotgun is between 4.4 and 7.8, so the threshold is nowhere near either.

	It matters because a segmented reload is a different tactical object: it
	can be abandoned half done and still leave the bot able to shoot, and the
	engine cancels it the moment the trigger goes down.
*/
bot_cal_segmented( row )
{
	if ( !isdefined( row ) || !isdefined( row.refill ) )
	{
		return false;
	}

	return ( row.refill > 1.5 );
}

/*
	Loads the generated table once per level.

	The generator clamps every value, so nothing is re-validated here -- but an
	absent or empty table is an expected state, not an error: it is what an
	unmodified game looks like.

	empty_only (bot_cal_build_ready, while it waits for the native table's
	builtin): set the empty table and return, so nothing that asks in the
	level's first frame finds the fields undefined.
*/
bot_cal_build( empty_only )
{
	level.bot_cal_table = [];
	level.bot_cal_atts = [];
	level.bot_cal_excl = [];
	level.bot_cal_excl_n = 0;
	level.bot_cal_stamp = "off";
	level.bot_cal_zoom_class = [];

	if ( isdefined( empty_only ) )
	{
		return;
	}

	// The early return this replaced skipped the self test as well, and "off"
	// is one of the two answers it exists to report.
	if ( getdvarint( "bots_cal" ) )
	{
		level.bot_cal_table = maps\mp\bots\_bot_weapondata::bot_weapondata_table();
		level.bot_cal_atts = maps\mp\bots\_bot_weapondata::bot_weapondata_attachments();
		level.bot_cal_stamp = maps\mp\bots\_bot_weapondata::bot_weapondata_stamp();

		// Loaded last and separately switchable, because it is the only part of
		// the table that can *remove* something a bot would otherwise have had
		// -- so it wants its own A/B, and leaving the array empty when it is
		// off means the pool filters cost nothing at all rather than testing a
		// dvar per item.
		if ( getdvarint( "bots_cal_exclude" ) )
		{
			maps\mp\bots\_bot_weapondata::bot_weapondata_exclusions();
		}

		bot_cal_zoom_medians();
	}

	bot_cal_selftest();
}

/*
	Each class's median zoom (bot_cal_class_of; whole degrees; the lower median
	of the class's rows that carry a figure), from the table's own rows. A gun
	with no figure counts as its class's median in the sight-line lean
	(_bot_loadout::kit_zoom_factor), so a gun the Lab could not measure is
	neither credited nor penalised against its own class.
	A table without zoom figures leaves level.bot_cal_zoom_class empty.
*/
bot_cal_zoom_medians()
{
	by = [];
	keys = getarraykeys( level.bot_cal_table );

	for ( i = 0; i < keys.size; i++ )
	{
		row = level.bot_cal_table[ keys[ i ] ];

		if ( !isdefined( row.zoom ) || maps\mp\bots\_bot_personality::bot_weapon_type( keys[ i ] ) == "" )
		{
			continue;
		}

		cls = bot_cal_class_of( keys[ i ] );

		if ( !isdefined( by[ cls ] ) )
		{
			by[ cls ] = [];
		}

		// Arrays are copied on assignment: sort into the copy, then store it back.
		list = by[ cls ];
		j = list.size;

		while ( j > 0 )
		{
			if ( list[ j - 1 ] <= row.zoom )
			{
				break;
			}

			list[ j ] = list[ j - 1 ];
			j--;
		}

		list[ j ] = row.zoom;
		by[ cls ] = list;
	}

	classes = getarraykeys( by );

	for ( i = 0; i < classes.size; i++ )
	{
		list = by[ classes[ i ] ];
		level.bot_cal_zoom_class[ classes[ i ] ] = list[ int( ( list.size - 1 ) / 2 ) ];
	}
}

/*
	The neutral zoom for a gun with no figure: its class's median
	(bot_cal_zoom_medians), or 0 when the class has none.
*/
bot_cal_zoom_class( weap )
{
	if ( !isdefined( level.bot_cal_zoom_class ) )
	{
		return 0;
	}

	cls = bot_cal_class_of( weap );

	if ( isdefined( level.bot_cal_zoom_class[ cls ] ) )
	{
		return level.bot_cal_zoom_class[ cls ];
	}

	return 0;
}

/*
	Does the table actually resolve, from the names the engine really uses?

	Weapon-table validation's first check, and it gates the rest of that
	list: 1.1's semi-auto fix reads cal.kick, bot_weapon_in_range reads cal.reach,
	bot_recoil_kick reads cal.kick.  If the lookups miss, everything downstream
	is measuring the all-ones default and no part of it looks broken.

	**It has to go through the asset spelling.**  The table is keyed on
	statstable names -- `iw5_ksg` -- and every lookup during a match arrives as
	`iw5_ksg_mp`, plus `+acog` and friends.  That mismatch is exactly the trap
	section 5 found, where every row in the file missed its lookup and the mod
	behaved as though the table did not exist.  So this appends `_mp` and asks
	bot_cal, which is the same path a bot takes -- rather than reading the array
	directly, which would prove nothing.

	tools/check.py already round-trips the keys, but it does it against Python's
	model of getbaseweaponname.  This one asks the engine.

	Prints the same string the menu readout shows, so a log says which table was
	live without anyone having to remember.
*/
bot_cal_selftest()
{
	// The stamp goes out BEFORE the probe gate, because it is provenance and
	// not a probe.  It is the only per-run record of WHICH weapon table the
	// run used, which is the silence H-022 was about; gating it on
	// bots_cal_probe meant that turning the probe off to quieten the console
	// also, silently, stopped recording what the run was calibrated against.
	// One line, printed once from init, so it is not the noise.
	BotBuiltinPrintConsole( "Bot Warfare cal: " + bot_cal_status() );

	if ( !getdvarint( "bots_cal_probe" ) )
	{
		return;
	}

	if ( !getdvarint( "bots_cal" ) )
	{
		return;
	}

	keys = getarraykeys( level.bot_cal_table );

	if ( !keys.size )
	{
		BotBuiltinPrintConsole( "Bot Warfare cal: FAIL -- table is empty" );
		return;
	}

	hit = 0;
	misses = "";
	shown = 0;

	for ( i = 0; i < keys.size; i++ )
	{
		row = bot_cal( keys[ i ] + "_mp" );

		if ( isdefined( row ) && !isdefined( row.is_default ) )
		{
			hit++;
			continue;
		}

		if ( shown < 6 )
		{
			if ( misses != "" )
			{
				misses += ", ";
			}

			misses += keys[ i ];
			shown++;
		}
	}

	// **What getbaseweaponname actually does, asked rather than assumed.**
	// The first probe run produced a line the stock GSC source cannot explain:
	// `alt_mk14_mp_hybrid_xmags_camo13` resolved to the iw5_mk14 row, when that
	// source's `alt` branch returns var_1[1] + "_" + var_1[2] -- `mk14_mp`,
	// which is not a key in the table.  Either what runs is not what that file
	// says, or the reading was wrong.  bot_cal_class_of_held and bot_cal both
	// depend on this function, so it gets asked directly instead of inferred.
	BotBuiltinPrintConsole( "Bot Warfare cal: getbaseweaponname" +
		"  iw5_mk14_mp_hybrid -> " + getbaseweaponname( "iw5_mk14_mp_hybrid" ) +
		"  |  alt_mk14_mp_hybrid -> " + getbaseweaponname( "alt_mk14_mp_hybrid" ) +
		"  |  iw5_dragunov_mp_acog_camo07 -> " +
		getbaseweaponname( "iw5_dragunov_mp_acog_camo07" ) );

	if ( hit == keys.size )
	{
		BotBuiltinPrintConsole( "Bot Warfare cal: PASS -- all " + keys.size +
			" rows resolve from the engine's own weapon names" );
		return;
	}

	BotBuiltinPrintConsole( "Bot Warfare cal: FAIL -- only " + hit + " of " +
		keys.size + " rows resolve; missing " + misses );
}

/*
	The level-load self-test above verifies directly against the engine that
	every generated table row resolves cleanly.
*/

/*
	The profile for a weapon as the bot is holding it, attachments included.

	Two lookups, because IW5 spells attachments into the weapon name: the base
	name picks the row, then every attachment token found in the full name
	multiplies it.  Enumerating composed names instead would be combinatorial
	and would still miss any combo the generator had not seen.

	Returns the all-1.0 default for an unknown weapon, so a caller never has to
	test whether a profile exists.
*/
bot_cal( weap )
{
	// Self-initialising, because the alternative failure is nasty out of
	// proportion to the check.  _bot::init returns early when bots_main is 0 or
	// the builtins are missing, and if anything ever reaches this before
	// init() has run, handing back an undefined struct means the *caller*
	// errors on cal.hip and takes its whole thread with it.  One isdefined per
	// call buys a module that cannot be used wrong.
	if ( !isdefined( level.bot_cal_default ) )
	{
		level.bot_cal_default = bot_cal_row( 1.0, 1.0, 1.0, 1.0, 1.0 );
		level.bot_cal_default.is_default = true;
	}

	if ( !isdefined( level.bot_cal_table ) || !isdefined( weap ) || weap == "" || weap == "none" )
	{
		return level.bot_cal_default;
	}

	base = getbaseweaponname( weap );

	if ( !isdefined( base ) || base == "" )
	{
		return level.bot_cal_default;
	}

	if ( !isdefined( level.bot_cal_table[ base ] ) )
	{
		return level.bot_cal_default;
	}

	row = level.bot_cal_table[ base ];

	if ( base == weap || !level.bot_cal_atts.size )
	{
		return row;
	}

	return bot_cal_apply_attachments( row, weap );
}

/*
	The profile for whatever the bot is holding right now.  **Use this, not
	bot_cal, from anything that runs per frame.**

	bot_cal is not free: getbaseweaponname is not a builtin but a stock GSC
	function (maps\mp\_utility) doing a strtok and an array index -- so it
	allocates too -- and the attachment pass allocates again (getarraykeys) and
	substring-tests every entry in it.
	The callers that want it -- canAds, bot_weapon_in_range, bot_preferred_range,
	bot_sway_offset, bot_recoil_kick -- are all on the 20 Hz aim and recoil
	loops, several times a tick, times eighteen bots.  Recomputing an answer
	that only changes when the bot swaps weapons is the wrong shape.

	So the profile is composed once in bot_weapon_cache, beside cur_weap_dist_multi
	and is_cur_sniper, which exist for exactly the same reason.  The fallback is
	for the frames before that has fired and for anything calling this off a bot.
*/
bot_cal_current()
{
	if ( isdefined( self.bot ) && isdefined( self.bot.cur_weap_cal ) )
	{
		return self.bot.cur_weap_cal;
	}

	return bot_cal( self getcurrentweapon() );
}

/*
	Multiplies a base row by every attachment token present in the weapon name.

	Composed into a fresh row rather than mutated: spawnstruct values inside a
	level array are references, so scaling the stored row would permanently
	change the base profile for every other bot holding that gun.
*/
bot_cal_apply_attachments( row, weap )
{
	range = row.range;
	hip = row.hip;
	kick = row.kick;
	reach = row.reach;

	keys = getarraykeys( level.bot_cal_atts );

	for ( i = 0; i < keys.size; i++ )
	{
		if ( !issubstr( weap, keys[ i ] ) )
		{
			continue;
		}

		att = level.bot_cal_atts[ keys[ i ] ];

		range *= att.range;
		hip *= att.hip;
		kick *= att.kick;
		reach *= att.reach;
	}

	// weight, head and the three reload fields are properties of the gun, not
	// of what is bolted to it: no attachment changes what a headshot is worth,
	// pick rate is decided before attachments are rolled at all, and nothing in
	// IW5's attachment set touches a reload time or a magazine's shape.
	// (Sleight of Hand is a perk, and extended mags change the count rather
	// than the seconds -- which this measures in class-relative terms anyway.)
	//
	// reach IS carried, and was missed when 15.1 added it.  This function
	// composed eight of bot_cal_row's nine arguments, so the ninth fell back
	// to the 1.0 default -- and not only for an attached weapon: stock
	// getbaseweaponname strips _mp, so base != weap for every name a bot
	// actually holds, and the loop above can match nothing and still return
	// through here.  So the first non-empty attachment table would have
	// dropped all four calibrated shotguns to the flat 500-unit gate at
	// _bot_internal::bot_weapon_in_range, silently, while the row count, the stamp and
	// every check still read green.  Accumulated in the loop like range, hip
	// and kick rather than passed through as row.reach, so an attachment's
	// own reach multiplier is live rather than dead the same way.
	out = bot_cal_row( range, hip, kick, row.weight, row.head,
		row.reload, row.refill, row.need, reach );

	// The recoil curve rides along as the same read-only struct.  It is measured
	// on the bare weapon, and the grip substring in _bot_recoil is still the only
	// attachment effect on recoil -- which a per-attachment curve would replace.
	// Dropped here, it would silently turn every held gun back to the heat model,
	// because base != weap for every name a bot actually holds.
	if ( isdefined( row.rc ) )
	{
		out.rc = row.rc;
	}

	// The zoom rides along for the same reason: dropped here, every name a bot
	// holds would read no figure. Measures the base sight only.
	if ( isdefined( row.zoom ) )
	{
		out.zoom = row.zoom;
	}

	// The two-shot reach too: the base gun's, which no attachment changes here.
	if ( isdefined( row.twoshot ) )
	{
		out.twoshot = row.twoshot;
	}

	return out;
}

/*
	Where a *candidate* weapon would want to be fought at, in world units.

	The same number bot_preferred_range produces for the gun in a bot's hands,
	but answerable about a weapon nobody is holding -- which is what loadout
	selection needs.  Class baseline times the calibration correction, so a
	shotgun given real reach reads as a mid-range weapon here and can qualify
	for an archetype that would never have looked at a shotgun.

	**The class comes from the statstable, not from weaponclass().**  Loadout
	selection only ever holds a name out of getPrimaries()/getSecondaries(),
	which is a statstable name with no `_mp` suffix, and the engine's weapon
	assets all have one -- so weaponclass( "iw5_ak47" ) does not resolve and
	returns "none".  Going through it made every candidate in the game read as
	the 800-unit default, which emptied bot_profile_fits and the secondary
	coverage pass without either of them looking broken.  Section 10.4's rule
	again: weaponclass() for combat, statstable for loadout.
*/
bot_range_for_class( cls )
{
	want = 800;

	switch ( cls )
	{
		case "spread":
			want = 240;
			break;

		case "rocketlauncher":
			want = 800;
			break;

		case "smg":
			want = 450;
			break;

		case "pistol":
			want = 380;
			break;

		case "rifle":
			want = 850;
			break;

		case "mg":
			want = 1050;
			break;

		case "sniper":
			want = 1900;
			break;
	}

	return want;
}

bot_cal_range_of( weap )
{
	cal = bot_cal( weap );

	return bot_range_for_class(
		bot_cal_class_of( weap ) ) * cal.range;
}

/*
	A gun's best ADS field of view in whole degrees from the table (bot_cal_row's
	zoom), or 0 when the table has no figure for it. The class roles planner reads
	it as a lean (_bot_loadout::kit_zoom_factor), never as a need.
*/
bot_cal_zoom_of( weap )
{
	cal = bot_cal( weap );

	if ( isdefined( cal.zoom ) )
	{
		return cal.zoom;
	}

	return 0;
}

/*
	The reach a long floor reads (the long job, the sniper types: _bot_loadout::
	kit_need_score and _bot_personality::bot_profile_fits), in world units: the
	gun's two-shot reach from the table (bot_cal_row's twoshot), or its range
	(bot_cal_range_of) when the table has no figure for it: what makes a gun
	qualify for sniper-type roles is killing in two hits at long range. Nothing
	else reads it: where a bot fights, how far it sees and every reach band stay on range.
*/
bot_cal_long_reach_of( weap )
{
	cal = bot_cal( weap );

	if ( isdefined( cal.twoshot ) )
	{
		return cal.twoshot;
	}

	return bot_cal_range_of( weap );
}

/*
	The six seconds the dry-gun choice weighs for the gun a bot HOLDS (botcal.weapon_times, read from the mod's
	weapon files with the attachments it carries): reload (empty; a segmented reload's usable figure),
	reload_quick (Sleight of Hand), drop, raise, drop_quick and raise_quick (the quick timers, taken to be
	Sleight of Hand Pro's). Undefined when the table has no answer for that gun, and then the caller keeps its
	fixed-worth offers: no time is ever made up here. Where the table carries them, kill[ 0 .. 4 ] are the gun's
	seconds to kill a torso at full health at the distances bot_weapondata_killdist() answers (bot_cal_kill_at).
*/
bot_cal_times( held )
{
	if ( !isdefined( held ) || held == "" || held == "none" )
	{
		return undefined;
	}

	t = maps\mp\bots\_bot_weapondata::bot_weapondata_times( held );

	if ( !isdefined( t ) || !isdefined( t[ 0 ] ) || !t[ 0 ] )
	{
		return undefined;
	}

	s = spawnstruct();
	s.reload = t[ 1 ];
	s.reload_quick = t[ 2 ];
	s.drop = t[ 3 ];
	s.raise = t[ 4 ];
	s.drop_quick = t[ 5 ];
	s.raise_quick = t[ 6 ];

	if ( isdefined( t[ 11 ] ) )
	{
		s.kill = [];

		for ( i = 0; i < 5; i++ )
		{
			s.kill[ i ] = t[ 7 + i ];
		}
	}

	return s;
}

/*
	Seconds to kill a torso at full health with the gun as held, at a distance in game units: the table's
	kill times straight between the two distances either side, the last one beyond them. Undefined where the
	answer carries none.
*/
bot_cal_kill_at( s, d )
{
	if ( !isdefined( s ) || !isdefined( s.kill ) )
	{
		return undefined;
	}

	at = maps\mp\bots\_bot_weapondata::bot_weapondata_killdist();

	if ( d <= at[ 0 ] )
	{
		return s.kill[ 0 ];
	}

	for ( i = 1; i < at.size; i++ )
	{
		if ( d <= at[ i ] )
		{
			return s.kill[ i - 1 ] + ( s.kill[ i ] - s.kill[ i - 1 ] ) * ( d - at[ i - 1 ] ) / ( at[ i ] - at[ i - 1 ] );
		}
	}

	return s.kill[ at.size - 1 ];
}

/*
	A weaponclass()-style class string for a weapon nobody is holding.

	Maps the statstable weapon type onto the enum weaponclass() returns, so both
	sides of the mod can ask "what kind of gun is this" and get the same answer
	whichever name they happen to have.  Machine pistols map to "smg" because
	that is genuinely what weaponclass() says about them -- the disagreement in
	section 10.4 is about which slot they go in, not about how they are fought
	with, and quietly resolving it differently here would be a second opinion
	nobody asked for.
*/
bot_cal_class_of( weap )
{
	switch ( maps\mp\bots\_bot_personality::bot_weapon_type( weap ) )
	{
		case "weapon_assault":
		case "weapon_riot":
			return "rifle";

		case "weapon_smg":
		case "weapon_machine_pistol":
			return "smg";

		case "weapon_lmg":
			return "mg";

		case "weapon_sniper":
			return "sniper";

		case "weapon_shotgun":
			return "spread";

		case "weapon_pistol":
			return "pistol";

		case "weapon_projectile":
			return "rocketlauncher";
	}

	// Not in the statstable at all -- a killstreak weapon, or a held weapon
	// that arrived here by mistake.  weaponclass() is the right answer for
	// those and the wrong one for the case above, so try it last rather than
	// first.
	return weaponclass( weap );
}

/*
	The same answer about a weapon a bot is **holding**.

	bot_cal_class_of above takes a statstable name.  A held weapon is an asset
	name -- `iw5_dragunov_mp`, and `+acog` and friends on top of it -- and the
	statstable spells neither suffix, so handing one straight to it misses
	every time and falls through to weaponclass(), which is the answer this
	exists to avoid.  getbaseweaponname strips both, and it is the same call
	bot_cal already makes to find a row, so the two agree by construction.

	**The weaponclass() fallback deliberately keeps the held name.**  A
	killstreak weapon, the riot shield's alt token, an akimbo spelling -- none
	of those are in the statstable, and weaponclass() can only resolve the
	spelling with the `_mp` on it.  Passing the base name here would turn a
	miss into "none" and cost the caller the engine's correct answer.

	**Not for the 20 Hz path.**  getbaseweaponname is stock GSC, not a builtin:
	a strtok and an array index, so it allocates.  bot_cal_current exists for
	the per-frame callers; this is for the once-per-shot ones.
*/
bot_cal_class_of_held( weap )
{
	if ( !isdefined( weap ) || weap == "" || weap == "none" )
	{
		return "none";
	}

	base = getbaseweaponname( weap );

	if ( isdefined( base ) && base != "" &&
		maps\mp\bots\_bot_personality::bot_weapon_type( base ) != "" )
	{
		return bot_cal_class_of( base );
	}

	return weaponclass( weap );
}

/*
	Item exclusions (mod-wide or per-weapon blocklists).

	A weapon edit can make some item absurd: Range on a gun already given 4000
	units of reach, Akimbo on one given 200 damage a shot, Overkill in a mod
	where every primary is a cannon.  So Weapon Lab can blocklist an item
	mod-wide or for one gun, and the generated table carries the list.

	**Filtering the pool is the whole design, and rejecting inside the picker
	would be a hang.**  chooseRandomPerk, chooseRandomTactical,
	chooseRandomGrenade and chooseRandomAttachmentComboForGun are every one of
	them `while ( true ) { pick; if ( bad ) continue; }`, so a blocklist that
	empties what a bot's rank has unlocked spins that thread forever -- inside
	setClasses, on a bot that is connecting.  The pools are filtered instead
	(getPerks, getAttachmentsForGun, chooseRandomBuff) and those loops have
	been given bounds as well, which is belt and braces on purpose: a filter
	that leaves a pool non-empty can still leave nothing in it that passes the
	slot's own validity test.  getPerks( "equipment" ) feeds both the lethal
	and the tactical slot and each rejects the other's items, so blocking the
	four lethals empties chooseRandomGrenade with nine items still in the pool.

	Two tokens are never excludable, refused in the app and again here: "none"
	and "specialty_null" are what an empty slot *is*, so blocking them would
	take away the answer everything falls back to.

	**Weapons are deliberately not excludable** -- that is what the pick weight
	is for, and the fork's twelve-try give-up floors it on purpose so that no
	weapon can be removed from the game by a control in an editor.  Perks and
	equipment take mod-wide exclusions only: the perk slot belongs to the class
	rather than to a gun, and a bot with Overkill carries two, so "which
	weapon's blocklist applies" has no answer.  Attachments and proficiencies
	are already asked about one named gun, so those take both scopes.
*/

/*
	Records one exclusion.  Called once per pair by the generated table.

	Writes into the level field rather than composing and returning an array,
	which is the idiom _bot_banter::addline already proves works for an array
	nested inside an array -- the alternative reads better and has never been
	run here.
*/
bot_cal_exclude( scope, item )
{
	if ( !isdefined( level.bot_cal_excl ) )
	{
		level.bot_cal_excl = [];
		level.bot_cal_excl_n = 0;
	}

	if ( !isdefined( level.bot_cal_excl[ scope ] ) )
	{
		level.bot_cal_excl[ scope ] = [];
	}

	if ( !isdefined( level.bot_cal_excl[ scope ][ item ] ) )
	{
		level.bot_cal_excl_n++;
	}

	level.bot_cal_excl[ scope ][ item ] = true;
}

/*
	Is this item blocked, for this weapon or for the whole mod?

	Exact match on the token, never a substring: "pistol" is inside
	"machine_pistol" and that mistake has already cost this project a bug (see
	bot_prefers, and NOTES section 8).  A blocklist is the one place where a
	fragment matching too much would silently take items away rather than
	merely miss a lean, so it is a keyed lookup and the key is the whole token.

	`weap` may be undefined, which is how the perk and equipment pools ask for
	the mod-wide list alone.
*/
bot_cal_excluded( weap, item )
{
	if ( !isdefined( level.bot_cal_excl ) || !isdefined( item ) )
	{
		return false;
	}

	if ( item == "none" || item == "specialty_null" || item == "" )
	{
		return false;
	}

	if ( isdefined( level.bot_cal_excl[ "*" ] ) &&
		isdefined( level.bot_cal_excl[ "*" ][ item ] ) )
	{
		return true;
	}

	if ( !isdefined( weap ) || weap == "" || weap == "none" )
	{
		return false;
	}

	// The same lookup key bot_cal uses, for the same reason -- the pools hold
	// statstable names and a bot's held weapon has attachments spelled into it.
	base = getbaseweaponname( weap );

	if ( !isdefined( base ) || !isdefined( level.bot_cal_excl[ base ] ) )
	{
		return false;
	}

	return isdefined( level.bot_cal_excl[ base ][ item ] );
}

/*
	A pool with every blocked item taken out.

	Returns the pool untouched when there is nothing to do, so the common case
	allocates nothing.  `weap` undefined means mod-wide exclusions only.
*/
bot_cal_excl_filter( pool, weap )
{
	if ( !isdefined( pool ) || !isdefined( level.bot_cal_excl ) ||
		!level.bot_cal_excl.size )
	{
		return pool;
	}

	out = [];

	for ( i = 0; i < pool.size; i++ )
	{
		if ( bot_cal_excluded( weap, pool[ i ] ) )
		{
			continue;
		}

		out[ out.size ] = pool[ i ];
	}

	return out;
}

/*
	How many exclusions are loaded, for the menu readout.  A blocklist that did
	not make it into the .iwd is invisible in game otherwise: the symptom of a
	missing one is a bot happily carrying the thing you blocked, which reads as
	the feature not working rather than as the table being stale.
*/
bot_cal_excl_count()
{
	if ( !isdefined( level.bot_cal_excl_n ) )
	{
		return 0;
	}

	return level.bot_cal_excl_n;
}

/*
	How many weapons the table knows about, for the menu readout.  Kept here
	rather than in _menu so the menu never reaches into level fields this file
	owns.
*/
bot_cal_count()
{
	if ( !isdefined( level.bot_cal_table ) )
	{
		return 0;
	}

	return level.bot_cal_table.size;
}

/*
	One line describing the loaded table, for the menu readout.  A stale or
	missing table should be visible rather than silent -- the failure mode this
	avoids is tuning a weapon for an hour against a table that was never
	exported.
*/
bot_cal_status()
{
	if ( !getdvarint( "bots_cal" ) )
	{
		return "calibration off (bots_cal 0)";
	}

	if ( !bot_cal_count() )
	{
		return "no weapon data loaded -- " + level.bot_cal_stamp;
	}

	return bot_cal_count() + " weapons, " + level.bot_cal_atts.size +
		" attachments, " + bot_cal_excl_count() + " exclusions -- " +
		level.bot_cal_stamp;
}
