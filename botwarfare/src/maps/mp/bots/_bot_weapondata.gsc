/*
	_bot_weapondata
	GENERATED FILE -- DO NOT EDIT BY HAND.

	Written by Weapon Lab from a weapon mod for Bot Warfare Reborn.  Everything
	hand-written lives in _bot_weaponcal.gsc, which is why the two are separate:
	regenerating the numbers must never be able to touch the code that reads them.

	Each row is one *base* weapon name (getbaseweaponname, so no attachment
	suffix) mapped to a profile:

	  bot_cal_row( range, hip, kick, weight, head, reload, refill, need, reach,
	               as1, as2, ayaw, hs1, hs2, hyaw, rec, zoom, twoshot )

	The seven after reach are the gun's own recoil in DEGREES and seconds, not
	multipliers (BOT-RECOIL-AND-NOTICING.md concept A, botcal.RecoilCurve):
	aimed and hipfire climb per round over the first five rounds and the next
	ten, sideways drift per round, and seconds to recover a ten-round climb.
	Every weapon a bot can carry has them, so every such weapon has a row.

	zoom is the gun's best ADS field of view in whole DEGREES (lower is more
	zoom: about 15 for a sniper scope, 50 for a rifle's iron sight), read from
	its base sight: a scoped gun counts at its iron sights until the Lab reads
	attachment definitions. Missing or 0 means no figure.

	twoshot, the last, is the furthest distance in whole world units at which two
	torso hits kill (100 health), from the base gun's damage falloff; 0 for a gun
	that needs three or more hits point blank. Missing means no figure, and the
	long job's reach floor then reads the gun's range instead.

	The first nine are multipliers and every one is already clamped -- range, hip,
	kick to [0.4, 2.5], weight to [0.15, 3.0], head to [0.5, 1.8],
	reload to [0.25, 4.0], refill to [1.0, 8.0], need to [0.3, 3.0],
	reach to [0.4, 2.5] --
	so this file can be trusted without re-validating a single row.

	1.0 means unchanged from the stock game for range, hip and
	kick, so a mod that touched none of those emits nothing for them.
	The exceptions are head, reload, refill and need, which are
	measured against the stock game's own norms in either mode --
	whether a headshot pays and how long a reload takes are facts
	about a gun rather than deltas, and the mod is wrong about them
	on an untouched game too.  So this file is not empty on stock;
	bots_cal 0 is the A/B.

	A weapon with no curve appears only if its multipliers differ, and bot_cal
	falls back to all-1.0 and the heat model for anything not listed.

	Asked with the name a bot HOLDS, bot_weapondata_table( name ) answers for
	that gun WITH its attachments: element 0 is 1, elements 1 to 15 are the
	engine's kick numbers (the fifteenth the fire time, in seconds).  Each
	answer is one call of bot_weapondata_kickrow, which builds that array.
	Element 16, where a table carries it, is a TIME and not a kick: refire,
	the seconds from one trigger pull's first round to the earliest next
	pull's first round, already clamped to [0.05, 3.0]; the gun's figure and
	no press pace.  This generator leaves it out until a reader of it is
	offered with it (TABLE_REFIRE), so a reader tests isdefined.

	bot_weapondata_times( name ), asked the same way, answers the six seconds
	the dry-gun choice weighs (botcal.weapon_times): element 0 is 1, then the
	empty reload, the same under Sleight of Hand, the drop, the raise, and the
	quick drop and raise, then the gun's five kill times (seconds to kill a
	torso at full health at the distances bot_weapondata_killdist() answers;
	15 where it cannot); or element 0 is 0.  Always present, because
	_bot_weaponcal calls it.

	source:  mw3-mod-1
	version: 49
	mode:    relative
	form:    c6842a9e32de
*/

#include maps\mp\bots\_bot_weaponcal;

bot_weapondata_table( raw )
{
	t = [];
	if ( isdefined( raw ) )
	{
		t[ 0 ] = 0;
		tokens = strtok( raw, "_" );
		if ( tokens.size < 2 || tokens[ 0 ] != "iw5" )
		{
			return t;
		}
		m = bot_weapondata_kickmask( tokens );
		t = bot_weapondata_kick0( tokens[ 1 ], m );
		if ( t[ 0 ] )
		{
			return t;
		}
		t = bot_weapondata_kick1( tokens[ 1 ], m );
		if ( t[ 0 ] )
		{
			return t;
		}
		t = bot_weapondata_kick2( tokens[ 1 ], m );
		if ( t[ 0 ] )
		{
			return t;
		}
		t = bot_weapondata_kick3( tokens[ 1 ], m );
		if ( t[ 0 ] )
		{
			return t;
		}
		return t;
	}
	t[ "iw5_1887" ] = bot_cal_row( 1.064, 1.333, 1.000, 1.000, 0.696, 1.000, 4.429, 1.000, 1.253, 1.8659, 0.0001, 0.0000, 1.6757, 0.0000, 0.0000, 0.880, 55, 790 );
	t[ "iw5_44magnum" ] = bot_cal_row( 1.000, 0.972, 1.000, 1.000, 0.696, 1.583, 1.000, 1.000, 1.000, 1.6471, 0.0872, 0.0602, 1.6471, 0.0872, 0.0602, 0.540, 65, 810 );
	t[ "iw5_aa12" ] = bot_cal_row( 1.399, 2.000, 1.000, 1.000, 0.696, 1.833, 1.000, 1.000, 1.221, 1.7967, 0.0299, 0.0429, 1.7967, 0.0299, 0.0429, 0.535, 55, 610 );
	t[ "iw5_acr" ] = bot_cal_row( 0.996, 1.575, 1.000, 1.000, 0.696, 1.000, 1.000, 1.000, 1.000, 0.1988, 0.1617, 0.0888, 0.0184, 0.0000, 0.0112, 0.235, 50, 0 );
	t[ "iw5_ak47" ] = bot_cal_row( 0.900, 1.442, 1.000, 1.000, 0.783, 1.000, 1.000, 0.667, 1.000, 0.1199, 0.0481, 0.1485, 0.0177, 0.0000, 0.0106, 0.255, 50, 560 );
	t[ "iw5_as50" ] = bot_cal_row( 1.000, 1.221, 1.000, 1.000, 0.696, 1.000, 1.000, 1.000, 1.000, 0.0608, 0.0000, 0.0525, 0.0608, 0.0000, 0.0525, 0.455, 15, 4000 );
	t[ "iw5_barrett" ] = bot_cal_row( 1.000, 1.637, 1.000, 1.000, 0.696, 1.293, 1.000, 1.000, 1.000, 0.7260, 0.2936, 0.0774, 0.7260, 0.2936, 0.0774, 0.605, 15, 4000 );
	t[ "iw5_cm901" ] = bot_cal_row( 0.970, 1.463, 1.000, 1.000, 0.783, 1.000, 1.000, 0.667, 1.000, 0.0234, 0.0099, 0.1200, 0.0385, 0.0000, 0.0320, 0.310, 50, 680 );
	t[ "iw5_deserteagle" ] = bot_cal_row( 0.951, 0.972, 1.008, 1.000, 0.696, 1.000, 1.000, 1.000, 1.000, 1.7966, 0.0115, 0.0338, 1.8776, 0.0002, 0.0084, 0.540, 65, 750 );
	t[ "iw5_dragunov" ] = bot_cal_row( 1.000, 2.130, 1.000, 1.000, 0.696, 1.000, 1.000, 0.333, 1.000, 1.1018, 0.4268, 0.0354, 0.1074, 0.0261, 0.1284, 0.725, 15, 4000 );
	t[ "iw5_fad" ] = bot_cal_row( 1.000, 1.766, 1.000, 1.000, 1.391, 1.315, 1.000, 1.333, 1.000, 0.1277, 0.0859, 0.0669, 0.0745, 0.0355, 0.0534, 0.230, 50, 0 );
	t[ "iw5_fmg9" ] = bot_cal_row( 0.998, 1.758, 0.762, 1.000, 1.000, 1.000, 1.000, 1.000, 1.000, 0.2678, 0.2360, 0.2169, 0.5988, 0.5558, 0.3253, 0.250, 55, 0 );
	t[ "iw5_fnfiveseven" ] = bot_cal_row( 1.042, 1.534, 1.000, 1.000, 1.000, 1.000, 1.000, 1.000, 1.000, 0.4045, 0.3769, 0.1932, 0.6863, 0.6060, 0.3785, 0.395, 65, 0 );
	t[ "iw5_g18" ] = bot_cal_row( 1.134, 2.258, 0.825, 1.000, 1.000, 1.000, 1.000, 1.000, 1.000, 0.2351, 0.1925, 0.2632, 0.7193, 0.5781, 0.2148, 0.275, 55, 0 );
	t[ "iw5_g36c" ] = bot_cal_row( 1.000, 1.676, 1.000, 1.000, 1.000, 1.000, 1.000, 1.000, 1.000, 0.1950, 0.1454, 0.0223, 0.0902, 0.0241, 0.1661, 0.280, 50, 0 );
	t[ "iw5_ksg" ] = bot_cal_row( 1.139, 1.429, 1.000, 1.000, 0.696, 1.000, 6.439, 1.000, 1.302, 1.4262, 0.0000, 0.0000, 1.4262, 0.0000, 0.0000, 0.595, 55, 800 );
	t[ "iw5_l96a1" ] = bot_cal_row( 1.000, 1.190, 1.000, 1.000, 0.696, 1.000, 1.000, 1.000, 1.000, 1.7851, 0.0188, 0.7252, 1.8072, 0.0000, 0.0018, 0.795, 15, 4000 );
	t[ "iw5_m16" ] = bot_cal_row( 1.000, 1.176, 1.000, 1.000, 0.696, 1.000, 1.000, 0.667, 1.000, 0.1802, 0.0000, 0.0578, 0.2429, 0.0000, 0.0725, 0.180, 50, 1000 );
	t[ "iw5_m4" ] = bot_cal_row( 1.044, 1.693, 1.086, 1.000, 1.000, 1.000, 1.000, 1.000, 1.000, 0.1628, 0.0978, 0.0604, 0.0549, 0.0061, 0.0369, 0.260, 50, 0 );
	t[ "iw5_m60" ] = bot_cal_row( 1.000, 1.000, 1.000, 1.000, 0.783, 1.000, 1.000, 0.667, 1.000, 0.1882, 0.1274, 0.2841, 0.0810, 0.0029, 0.1338, 0.255, 55, 700 );
	t[ "iw5_m9" ] = bot_cal_row( 1.053, 1.844, 1.000, 1.000, 1.000, 1.000, 1.000, 1.000, 1.000, 0.2248, 0.1927, 0.2302, 0.1441, 0.1066, 0.1498, 0.270, 55, 0 );
	t[ "iw5_mg36" ] = bot_cal_row( 1.000, 1.404, 1.000, 1.000, 1.000, 0.463, 1.000, 1.000, 1.000, 0.0866, 0.0261, 0.3745, 0.1151, 0.0497, 0.2002, 0.195, 55, 0 );
	t[ "iw5_mk14" ] = bot_cal_row( 1.000, 1.271, 1.000, 1.000, 1.391, 1.000, 1.000, 0.667, 1.000, 0.1954, 0.0882, 0.0537, 0.1954, 0.0882, 0.0537, 0.300, 50, 1960 );
	t[ "iw5_mk46" ] = bot_cal_row( 1.000, 1.000, 1.000, 1.000, 1.000, 1.000, 1.000, 1.000, 1.000, 0.0452, 0.0015, 0.1186, 0.0452, 0.0015, 0.1186, 0.155, 55, 0 );
	t[ "iw5_mp412" ] = bot_cal_row( 0.944, 1.364, 0.803, 1.000, 0.696, 2.195, 1.000, 1.000, 1.000, 1.0049, 0.4361, 0.0240, 1.8092, 0.0314, 0.0580, 0.555, 65, 690 );
	t[ "iw5_mp5" ] = bot_cal_row( 1.116, 1.937, 0.875, 1.000, 1.000, 1.000, 1.000, 1.000, 1.000, 0.1955, 0.1303, 0.0822, 0.1901, 0.1276, 0.3265, 0.250, 55, 0 );
	t[ "iw5_mp7" ] = bot_cal_row( 1.137, 1.885, 1.503, 1.000, 1.000, 1.000, 1.000, 1.000, 1.000, 0.4302, 0.3942, 0.0317, 0.0345, 0.0000, 0.0716, 0.310, 55, 0 );
	t[ "iw5_mp9" ] = bot_cal_row( 0.846, 2.039, 1.000, 1.000, 1.391, 1.000, 1.000, 1.333, 1.000, 0.3144, 0.2679, 0.1196, 0.4135, 0.3713, 0.4201, 0.235, 55, 0 );
	t[ "iw5_msr" ] = bot_cal_row( 1.000, 1.637, 1.000, 1.000, 0.696, 0.748, 1.000, 1.000, 1.000, 1.9131, 0.0401, 0.9317, 1.9932, 0.0000, 0.0000, 0.780, 15, 4000 );
	t[ "iw5_p90" ] = bot_cal_row( 1.053, 1.901, 1.000, 1.000, 1.000, 1.000, 1.000, 1.000, 1.000, 0.1065, 0.0443, 0.1695, 0.0978, 0.0366, 0.1587, 0.215, 55, 0 );
	t[ "iw5_p99" ] = bot_cal_row( 1.055, 1.546, 1.000, 1.000, 1.000, 1.000, 1.000, 1.000, 1.000, 0.6623, 0.5984, 0.3425, 0.6623, 0.5984, 0.3425, 0.565, 65, 0 );
	t[ "iw5_pecheneg" ] = bot_cal_row( 1.000, 1.401, 0.972, 1.000, 1.000, 1.000, 1.000, 1.000, 1.000, 0.1594, 0.1083, 0.1568, 0.0284, 0.0000, 0.0901, 0.215, 55, 0 );
	t[ "iw5_pp90m1" ] = bot_cal_row( 1.126, 1.855, 1.000, 1.000, 1.000, 1.000, 1.000, 1.000, 1.000, 0.0721, 0.0425, 0.2122, 0.0976, 0.0624, 0.0627, 0.230, 55, 0 );
	t[ "iw5_rsass" ] = bot_cal_row( 1.000, 2.169, 1.000, 1.000, 1.391, 1.000, 1.000, 2.000, 1.000, 0.7724, 0.5790, 0.1149, 0.1676, 0.1166, 0.1465, 0.640, 15, 4000 );
	t[ "iw5_sa80" ] = bot_cal_row( 1.000, 1.000, 1.000, 1.000, 1.000, 0.466, 1.000, 1.000, 1.000, 0.0382, 0.0006, 0.0589, 0.3657, 0.3359, 0.3106, 0.150, 55, 0 );
	t[ "iw5_scar" ] = bot_cal_row( 1.029, 1.715, 1.000, 1.000, 1.000, 1.000, 1.000, 1.000, 1.000, 0.0869, 0.0514, 0.1148, 0.0221, 0.0000, 0.0743, 0.215, 50, 0 );
	t[ "iw5_skorpion" ] = bot_cal_row( 0.869, 1.978, 0.882, 1.000, 1.333, 1.000, 1.000, 1.333, 1.000, 0.4274, 0.3764, 0.0773, 0.0659, 0.0221, 0.0213, 0.265, 55, 0 );
	t[ "iw5_spas12" ] = bot_cal_row( 1.142, 1.667, 1.000, 1.000, 0.696, 0.667, 6.662, 1.000, 1.416, 0.0211, 0.0000, 0.0000, 0.0211, 0.0000, 0.0000, 0.455, 55, 860 );
	t[ "iw5_striker" ] = bot_cal_row( 1.043, 1.111, 1.000, 1.000, 0.696, 1.000, 7.770, 1.000, 1.221, 1.7891, 0.0000, 0.0816, 1.7891, 0.0000, 0.0816, 0.565, 55, 640 );
	t[ "iw5_type95" ] = bot_cal_row( 1.000, 1.171, 1.000, 1.000, 0.696, 1.000, 1.000, 0.667, 1.000, 0.1353, 0.0000, 0.0582, 0.6058, 0.0000, 0.0772, 0.185, 50, 970 );
	t[ "iw5_ump45" ] = bot_cal_row( 1.125, 1.841, 1.103, 1.000, 1.000, 1.000, 1.000, 1.000, 1.000, 0.2382, 0.1632, 0.1873, 0.1935, 0.1228, 0.1144, 0.295, 55, 0 );
	t[ "iw5_usas12" ] = bot_cal_row( 1.049, 1.250, 1.000, 1.000, 0.696, 2.133, 1.000, 1.000, 1.221, 1.7295, 0.0000, 0.0000, 1.7295, 0.0000, 0.0000, 0.570, 55, 630 );
	t[ "iw5_usp45" ] = bot_cal_row( 1.000, 1.521, 1.000, 1.000, 1.000, 1.000, 1.000, 1.000, 1.000, 0.6805, 0.6044, 0.3697, 0.6805, 0.6044, 0.3697, 0.575, 65, 0 );

	return t;
}

bot_weapondata_kickmask( tokens )
{
	m = 0;
	for ( i = 2; i < tokens.size; i++ )
	{
		switch ( tokens[ i ] )
		{
			case "grip":
				m = m | 1;
				break;
			case "rof":
				m = m | 2;
				break;
		}
	}
	return m;
}

bot_weapondata_kick0( name, m )
{
	t = [];
	if ( name == "1887" )
	{
		if ( ( m & 0 ) == 0 )
		{
			return bot_weapondata_kickrow( 95, 100, 0, 0, 1000, 0, 0, 45, 65, -55, -65, 400, 0, 0, 0.25 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "44magnum" )
	{
		if ( ( m & 0 ) == 0 )
		{
			return bot_weapondata_kickrow( 60, 80, -40, -50, 1100, 0, 100, 60, 80, -40, -50, 1100, 0, 0, 0.18 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "aa12" )
	{
		if ( ( m & 1 ) == 0 )
		{
			return bot_weapondata_kickrow( 65, 75, -45, 45, 1100, 0, 0, 65, 75, -45, 45, 1100, 0, 0, 0.16 );
		}
		if ( ( m & 1 ) == 1 )
		{
			return bot_weapondata_kickrow( 58.499998, 67.499998, -40.499999, 40.499999, 1375, 0, 0, 58.499998, 67.499998, -40.499999, 40.499999, 1375, 0, 0, 0.16 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "acr" )
	{
		if ( ( m & 0 ) == 0 )
		{
			return bot_weapondata_kickrow( -20, 40, 30, -30, 1500, 0, 0, 32, 34, 50, -50, 1350, 0, 40, 0.085 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "ak47" )
	{
		if ( ( m & 0 ) == 0 )
		{
			return bot_weapondata_kickrow( -20, 40, 30, -30, 1500, 0, 0, -30, 60, 60, -60, 1400, 0, 40, 0.086 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "as50" )
	{
		if ( ( m & 0 ) == 0 )
		{
			return bot_weapondata_kickrow( 80, 95, -80, -95, 1000, 0, 0, 80, 95, -80, -95, 1000, 0, 0, 0.45 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "barrett" )
	{
		if ( ( m & 0 ) == 0 )
		{
			return bot_weapondata_kickrow( 80, 95, -80, -95, 1000, 0, 0, 80, 95, -80, -95, 1000, 0, 0, 0.4 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "cm901" )
	{
		if ( ( m & 0 ) == 0 )
		{
			return bot_weapondata_kickrow( -30, 50, 40, -40, 1500, 0, 0, -60, 65, 60, -60, 1450, 0, 40, 0.09 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "deserteagle" )
	{
		if ( ( m & 0 ) == 0 )
		{
			return bot_weapondata_kickrow( 60, 80, -40, -50, 700, 0, 100, 60, 92, 17, -52, 1100, 0, 0, 0.18 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "dragunov" )
	{
		if ( ( m & 0 ) == 0 )
		{
			return bot_weapondata_kickrow( -35, 55, 50, -55, 1000, 0, 0, 20, 55, -25, 25, 600, 0, 0, 0.12 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "fad" )
	{
		if ( ( m & 0 ) == 0 )
		{
			return bot_weapondata_kickrow( -30, 50, 40, -40, 1500, 0, 0, -20, 50, 40, -40, 1350, 0, 40, 0.059 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "fmg9" )
	{
		if ( ( m & 0 ) == 0 )
		{
			return bot_weapondata_kickrow( 25, 65, 70, -70, 1500, 0, 0, 27, 40, 40, -70, 1500, 0, 40, 0.057 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "fnfiveseven" )
	{
		if ( ( m & 0 ) == 0 )
		{
			return bot_weapondata_kickrow( 25, 45, 55, -55, 750, 0, 100, 25, 45, 55, -55, 1000, 0, 0, 0.107 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "g18" )
	{
		if ( ( m & 0 ) == 0 )
		{
			return bot_weapondata_kickrow( 20, 76, 62, -61, 1500, 0, 0, -12, 61, -42, 76, 1500, 0, 40, 0.059 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "g36c" )
	{
		if ( ( m & 0 ) == 0 )
		{
			return bot_weapondata_kickrow( -35, 60, 65, -65, 1600, 0, 0, -35, 75, 35, -35, 1600, 1, 40, 0.078 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "ksg" )
	{
		if ( ( m & 1 ) == 0 )
		{
			return bot_weapondata_kickrow( 85, 95, -55, 55, 1000, 0, 0, 85, 95, -55, 55, 1000, 0, 0, 0.365 );
		}
		if ( ( m & 1 ) == 1 )
		{
			return bot_weapondata_kickrow( 76.499998, 85.499998, -49.499999, 49.499999, 1250, 0, 0, 76.499998, 85.499998, -49.499999, 49.499999, 1250, 0, 0, 0.365 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "l96a1" )
	{
		if ( ( m & 0 ) == 0 )
		{
			return bot_weapondata_kickrow( 80, 100, -50, -55, 500, 0, 0, 30, 85, 70, -75, 500, 0, 0, 0.266 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "m16" )
	{
		if ( ( m & 2 ) == 0 )
		{
			return bot_weapondata_kickrow( -30, 60, 45, -45, 1200, 0, 0, -30, 60, 45, -45, 1475, 0, 40, 0.066 );
		}
		if ( ( m & 2 ) == 2 )
		{
			return bot_weapondata_kickrow( -30, 60, 45, -45, 1200, 0, 0, -30, 60, 45, -45, 1475, 0, 40, 0.052800001 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "m4" )
	{
		if ( ( m & 0 ) == 0 )
		{
			return bot_weapondata_kickrow( -30, 50, 40, -40, 1500, 0, 0, -20, 57, 40, -45, 1350, 0, 40, 0.076 );
		}
		t[ 0 ] = 0;
		return t;
	}
	t[ 0 ] = 0;
	return t;
}

bot_weapondata_kick1( name, m )
{
	t = [];
	if ( name == "m60" )
	{
		if ( ( m & 3 ) == 0 )
		{
			return bot_weapondata_kickrow( -30, 60, 65, -65, 1500, 0, 0, 10, 60, -80, 80, 1500, 0, 40, 0.1 );
		}
		if ( ( m & 3 ) == 1 )
		{
			return bot_weapondata_kickrow( -26.999999, 53.999999, 58.499998, -58.499998, 1875, 0, 0, 8.9999998, 53.999999, -71.999998, 71.999998, 1875, 0, 40, 0.1 );
		}
		if ( ( m & 3 ) == 2 )
		{
			return bot_weapondata_kickrow( -30, 60, 65, -65, 1500, 0, 0, 10, 60, -80, 80, 1500, 0, 40, 0.080000001 );
		}
		if ( ( m & 3 ) == 3 )
		{
			return bot_weapondata_kickrow( -26.999999, 53.999999, 58.499998, -58.499998, 1875, 0, 0, 8.9999998, 53.999999, -71.999998, 71.999998, 1875, 0, 40, 0.080000001 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "m9" )
	{
		if ( ( m & 2 ) == 0 )
		{
			return bot_weapondata_kickrow( -30, 60, 55, -55, 1600, 0, 0, -30, 70, 65, -65, 1650, 0, 40, 0.054 );
		}
		if ( ( m & 2 ) == 2 )
		{
			return bot_weapondata_kickrow( -30, 60, 55, -55, 1600, 0, 0, -30, 70, 65, -65, 1650, 0, 40, 0.043200001 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "mg36" )
	{
		if ( ( m & 3 ) == 0 )
		{
			return bot_weapondata_kickrow( -30, 60, 65, -65, 1500, 0, 0, -10, 50, -80, 80, 1500, 0, 40, 0.078 );
		}
		if ( ( m & 3 ) == 1 )
		{
			return bot_weapondata_kickrow( -26.999999, 53.999999, 58.499998, -58.499998, 1875, 0, 0, -8.9999998, 44.999999, -71.999998, 71.999998, 1875, 0, 40, 0.078 );
		}
		if ( ( m & 3 ) == 2 )
		{
			return bot_weapondata_kickrow( -30, 60, 65, -65, 1500, 0, 0, -10, 50, -80, 80, 1500, 0, 40, 0.062400001 );
		}
		if ( ( m & 3 ) == 3 )
		{
			return bot_weapondata_kickrow( -26.999999, 53.999999, 58.499998, -58.499998, 1875, 0, 0, -8.9999998, 44.999999, -71.999998, 71.999998, 1875, 0, 40, 0.062400001 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "mk14" )
	{
		if ( ( m & 2 ) == 0 )
		{
			return bot_weapondata_kickrow( -20, 70, 50, -50, 1400, 0, 0, -20, 70, 50, -50, 1400, 0, 75, 0.109 );
		}
		if ( ( m & 2 ) == 2 )
		{
			return bot_weapondata_kickrow( -20, 70, 50, -50, 1400, 0, 0, -20, 70, 50, -50, 1400, 0, 75, 0.087200001 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "mk46" )
	{
		if ( ( m & 3 ) == 0 )
		{
			return bot_weapondata_kickrow( -30, 50, -60, 60, 1700, 0, 0, -30, 50, -60, 60, 1700, 0, 40, 0.07 );
		}
		if ( ( m & 3 ) == 1 )
		{
			return bot_weapondata_kickrow( -26.999999, 44.999999, -53.999999, 53.999999, 2125, 0, 0, -26.999999, 44.999999, -53.999999, 53.999999, 2125, 0, 40, 0.07 );
		}
		if ( ( m & 3 ) == 2 )
		{
			return bot_weapondata_kickrow( -30, 50, -60, 60, 1700, 0, 0, -30, 50, -60, 60, 1700, 0, 40, 0.056000001 );
		}
		if ( ( m & 3 ) == 3 )
		{
			return bot_weapondata_kickrow( -26.999999, 44.999999, -53.999999, 53.999999, 2125, 0, 0, -26.999999, 44.999999, -53.999999, 53.999999, 2125, 0, 40, 0.056000001 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "mp412" )
	{
		if ( ( m & 0 ) == 0 )
		{
			return bot_weapondata_kickrow( 60, 80, -40, -50, 1100, 0, 100, 51, 61, -34, -39, 1100, 0, 0, 0.15 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "mp5" )
	{
		if ( ( m & 2 ) == 0 )
		{
			return bot_weapondata_kickrow( -30, 70, 80, -80, 1700, 0, 0, -30, 73, 59, -50, 1800, 0, 75, 0.067 );
		}
		if ( ( m & 2 ) == 2 )
		{
			return bot_weapondata_kickrow( -30, 70, 80, -80, 1700, 0, 0, -30, 73, 59, -50, 1800, 0, 75, 0.053600001 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "mp7" )
	{
		if ( ( m & 2 ) == 0 )
		{
			return bot_weapondata_kickrow( -25, 45, 50, -50, 1700, 0, 0, 30, 57, -45, 29, 1650, 0, 75, 0.067 );
		}
		if ( ( m & 2 ) == 2 )
		{
			return bot_weapondata_kickrow( -25, 45, 50, -50, 1700, 0, 0, 30, 57, -45, 29, 1650, 0, 75, 0.053600001 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "mp9" )
	{
		if ( ( m & 0 ) == 0 )
		{
			return bot_weapondata_kickrow( 38, 46, -86, 78, 1580, 0, 0, 40, 50, -70, 60, 2000, 0, 75, 0.067 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "msr" )
	{
		if ( ( m & 0 ) == 0 )
		{
			return bot_weapondata_kickrow( 80, 100, -50, -55, 500, 0, 0, 30, 85, 70, -75, 500, 0, 0, 0.05 );
		}
		t[ 0 ] = 0;
		return t;
	}
	t[ 0 ] = 0;
	return t;
}

bot_weapondata_kick2( name, m )
{
	t = [];
	if ( name == "p90" )
	{
		if ( ( m & 2 ) == 0 )
		{
			return bot_weapondata_kickrow( -30, 60, 60, -70, 1700, 0, 0, -30, 60, 60, -70, 1650, 0, 75, 0.07 );
		}
		if ( ( m & 2 ) == 2 )
		{
			return bot_weapondata_kickrow( -30, 60, 60, -70, 1700, 0, 0, -30, 60, 60, -70, 1650, 0, 75, 0.056000001 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "p99" )
	{
		if ( ( m & 0 ) == 0 )
		{
			return bot_weapondata_kickrow( 25, 45, 55, -55, 750, 0, 100, 25, 45, 55, -55, 750, 0, 0, 0.115 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "pecheneg" )
	{
		if ( ( m & 3 ) == 0 )
		{
			return bot_weapondata_kickrow( -30, 50, -60, 60, 1700, 0, 0, 15, 56, -72, 68, 1700, 0, 40, 0.085 );
		}
		if ( ( m & 3 ) == 1 )
		{
			return bot_weapondata_kickrow( -26.999999, 44.999999, -53.999999, 53.999999, 2125, 0, 0, 13.5, 50.399999, -64.799998, 61.199998, 2125, 0, 40, 0.085 );
		}
		if ( ( m & 3 ) == 2 )
		{
			return bot_weapondata_kickrow( -30, 50, -60, 60, 1700, 0, 0, 15, 56, -72, 68, 1700, 0, 40, 0.068000001 );
		}
		if ( ( m & 3 ) == 3 )
		{
			return bot_weapondata_kickrow( -26.999999, 44.999999, -53.999999, 53.999999, 2125, 0, 0, 13.5, 50.399999, -64.799998, 61.199998, 2125, 0, 40, 0.068000001 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "pp90m1" )
	{
		if ( ( m & 2 ) == 0 )
		{
			return bot_weapondata_kickrow( -40, 60, 45, -45, 1600, 0, 0, -45, 60, 65, -65, 1650, 0, 40, 0.059 );
		}
		if ( ( m & 2 ) == 2 )
		{
			return bot_weapondata_kickrow( -40, 60, 45, -45, 1600, 0, 0, -45, 60, 65, -65, 1650, 0, 40, 0.047200001 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "rsass" )
	{
		if ( ( m & 0 ) == 0 )
		{
			return bot_weapondata_kickrow( -30, 50, 40, -45, 750, 0, 0, 20, 50, -20, -40, 700, 0, 0, 0.11 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "sa80" )
	{
		if ( ( m & 3 ) == 0 )
		{
			return bot_weapondata_kickrow( 20, 65, -80, 80, 1700, 0, 0, -30, 50, -50, 50, 1700, 0, 40, 0.075 );
		}
		if ( ( m & 3 ) == 1 )
		{
			return bot_weapondata_kickrow( 18, 58.499998, -71.999998, 71.999998, 2125, 0, 0, -26.999999, 44.999999, -44.999999, 44.999999, 2125, 0, 40, 0.075 );
		}
		if ( ( m & 3 ) == 2 )
		{
			return bot_weapondata_kickrow( 20, 65, -80, 80, 1700, 0, 0, -30, 50, -50, 50, 1700, 0, 40, 0.060000001 );
		}
		if ( ( m & 3 ) == 3 )
		{
			return bot_weapondata_kickrow( 18, 58.499998, -71.999998, 71.999998, 2125, 0, 0, -26.999999, 44.999999, -44.999999, 44.999999, 2125, 0, 40, 0.060000001 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "scar" )
	{
		if ( ( m & 0 ) == 0 )
		{
			return bot_weapondata_kickrow( -20, 40, 50, -50, 1500, 0, 0, -5, 40, 25, -50, 1100, 1, 40, 0.079 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "skorpion" )
	{
		if ( ( m & 0 ) == 0 )
		{
			return bot_weapondata_kickrow( 10, 45, -10, 40, 1800, 0, 0, 43, 64, -70, 60, 2200, 0, 75, 0.07 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "spas12" )
	{
		if ( ( m & 1 ) == 0 )
		{
			return bot_weapondata_kickrow( 85, 95, -45, 45, 1000, 0, 0, 85, 95, -45, 45, 1000, 0, 0, 0.469 );
		}
		if ( ( m & 1 ) == 1 )
		{
			return bot_weapondata_kickrow( 76.499998, 85.499998, -40.499999, 40.499999, 1250, 0, 0, 76.499998, 85.499998, -40.499999, 40.499999, 1250, 0, 0, 0.469 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "striker" )
	{
		if ( ( m & 1 ) == 0 )
		{
			return bot_weapondata_kickrow( 85, 95, -55, 55, 1000, 0, 0, 85, 95, -55, 55, 1000, 0, 0, 0.2 );
		}
		if ( ( m & 1 ) == 1 )
		{
			return bot_weapondata_kickrow( 76.499998, 85.499998, -49.499999, 49.499999, 1250, 0, 0, 76.499998, 85.499998, -49.499999, 49.499999, 1250, 0, 0, 0.2 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "type95" )
	{
		if ( ( m & 2 ) == 0 )
		{
			return bot_weapondata_kickrow( 15, 50, 40, -40, 900, 0, 0, -30, 50, 40, -40, 1200, 0, 40, 0.059 );
		}
		if ( ( m & 2 ) == 2 )
		{
			return bot_weapondata_kickrow( 15, 50, 40, -40, 900, 0, 0, -30, 50, 40, -40, 1200, 0, 40, 0.047200001 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "ump45" )
	{
		if ( ( m & 2 ) == 0 )
		{
			return bot_weapondata_kickrow( -40, 75, 60, -60, 1600, 0, 0, -40, 82, 71, -71, 1700, 0, 75, 0.079 );
		}
		if ( ( m & 2 ) == 2 )
		{
			return bot_weapondata_kickrow( -40, 75, 60, -60, 1600, 0, 0, -40, 82, 71, -71, 1700, 0, 75, 0.063200001 );
		}
		t[ 0 ] = 0;
		return t;
	}
	t[ 0 ] = 0;
	return t;
}

bot_weapondata_kick3( name, m )
{
	t = [];
	if ( name == "usas12" )
	{
		if ( ( m & 1 ) == 0 )
		{
			return bot_weapondata_kickrow( 85, 95, -45, 45, 1000, 0, 0, 85, 95, -45, 45, 1000, 0, 0, 0.23 );
		}
		if ( ( m & 1 ) == 1 )
		{
			return bot_weapondata_kickrow( 76.499998, 85.499998, -40.499999, 40.499999, 1250, 0, 0, 76.499998, 85.499998, -40.499999, 40.499999, 1250, 0, 0, 0.23 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "usp45" )
	{
		if ( ( m & 0 ) == 0 )
		{
			return bot_weapondata_kickrow( 25, 45, 55, -55, 750, 0, 0, 25, 45, 55, -55, 750, 0, 0, 0.109 );
		}
		t[ 0 ] = 0;
		return t;
	}
	t[ 0 ] = 0;
	return t;
}

bot_weapondata_kickrow( n1, n2, n3, n4, n5, n6, n7, n8, n9, n10, n11, n12, n13, n14, n15 )
{
	t = [];
	t[ 0 ] = 1;
	t[ 1 ] = n1;
	t[ 2 ] = n2;
	t[ 3 ] = n3;
	t[ 4 ] = n4;
	t[ 5 ] = n5;
	t[ 6 ] = n6;
	t[ 7 ] = n7;
	t[ 8 ] = n8;
	t[ 9 ] = n9;
	t[ 10 ] = n10;
	t[ 11 ] = n11;
	t[ 12 ] = n12;
	t[ 13 ] = n13;
	t[ 14 ] = n14;
	t[ 15 ] = n15;
	return t;
}

bot_weapondata_killdist()
{
	d = [];
	d[ 0 ] = 0;
	d[ 1 ] = 500;
	d[ 2 ] = 1000;
	d[ 3 ] = 1500;
	d[ 4 ] = 2500;
	return d;
}

bot_weapondata_times( raw )
{
	t = [];
	t[ 0 ] = 0;
	if ( !isdefined( raw ) )
	{
		return t;
	}
	tokens = strtok( raw, "_" );
	if ( tokens.size < 2 || tokens[ 0 ] != "iw5" )
	{
		return t;
	}
	m = bot_weapondata_timemask( tokens );
	t = bot_weapondata_time0( tokens[ 1 ], m );
	if ( t[ 0 ] )
	{
		return t;
	}
	t = bot_weapondata_time1( tokens[ 1 ], m );
	if ( t[ 0 ] )
	{
		return t;
	}
	t = bot_weapondata_time2( tokens[ 1 ], m );
	if ( t[ 0 ] )
	{
		return t;
	}
	t = bot_weapondata_time3( tokens[ 1 ], m );
	if ( t[ 0 ] )
	{
		return t;
	}
	t = bot_weapondata_time4( tokens[ 1 ], m );
	if ( t[ 0 ] )
	{
		return t;
	}
	t = bot_weapondata_time5( tokens[ 1 ], m );
	if ( t[ 0 ] )
	{
		return t;
	}
	return t;
}

bot_weapondata_timemask( tokens )
{
	m = 0;
	for ( i = 2; i < tokens.size; i++ )
	{
		switch ( tokens[ i ] )
		{
			case "akimbo":
				m = m | 1;
				break;
			case "grip":
				m = m | 2;
				break;
			case "rof":
				m = m | 4;
				break;
			case "silencer":
				m = m | 8;
				break;
			case "silencer02":
				m = m | 16;
				break;
			case "silencer03":
				m = m | 32;
				break;
		}
	}
	return m;
}

bot_weapondata_time0( name, m )
{
	t = [];
	if ( name == "1887" )
	{
		if ( ( m & 1 ) == 0 )
		{
			return bot_weapondata_timerow( 1.5, 1.5, 0.75, 1.233, 0.25, 0.75, 0.474, 0.474, 15, 15, 15 );
		}
		if ( ( m & 1 ) == 1 )
		{
			return bot_weapondata_timerow( 1.5, 1.5, 0.75, 1.233, 0.25, 0.75, 0.543, 0.543, 15, 15, 15 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "44magnum" )
	{
		if ( ( m & 17 ) == 0 )
		{
			return bot_weapondata_timerow( 3, 3, 0.449, 0.55, 0.25, 0.25, 0.437, 0.437, 0.671, 1.139, 1.139 );
		}
		if ( ( m & 17 ) == 1 )
		{
			return bot_weapondata_timerow( 3, 3, 0.449, 0.55, 0.25, 0.25, 0.436, 0.436, 0.668, 1.133, 1.133 );
		}
		if ( ( m & 17 ) == 16 )
		{
			return bot_weapondata_timerow( 3, 3, 0.449, 0.55, 0.25, 0.25, 0.437, 0.437, 0.905, 1.372, 1.372 );
		}
		if ( ( m & 17 ) == 17 )
		{
			return bot_weapondata_timerow( 3, 3, 0.449, 0.55, 0.25, 0.25, 0.436, 0.436, 0.901, 1.365, 1.365 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "aa12" )
	{
		if ( ( m & 2 ) == 0 )
		{
			return bot_weapondata_timerow( 3.582, 3.582, 0.6, 1, 0.25, 0.75, 0.248, 0.455, 15, 15, 15 );
		}
		if ( ( m & 2 ) == 2 )
		{
			return bot_weapondata_timerow( 3.582, 3.582, 0.6, 1, 0.25, 0.75, 0.243, 0.446, 15, 15, 15 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "acr" )
	{
		if ( ( m & 8 ) == 0 )
		{
			return bot_weapondata_timerow( 2.5, 2.5, 0.6, 0.75, 0.25, 0.75, 0.518, 0.518, 0.619, 0.619, 0.619 );
		}
		if ( ( m & 8 ) == 8 )
		{
			return bot_weapondata_timerow( 2.5, 2.5, 0.6, 0.75, 0.25, 0.75, 0.619, 0.619, 0.72, 0.82, 0.82 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "ak47" )
	{
		if ( ( m & 8 ) == 0 )
		{
			return bot_weapondata_timerow( 3.25, 3.25, 0.6, 1.149, 0.25, 0.75, 0.428, 0.428, 0.534, 0.641, 0.641 );
		}
		if ( ( m & 8 ) == 8 )
		{
			return bot_weapondata_timerow( 3.25, 3.25, 0.6, 1.149, 0.25, 0.75, 0.534, 0.534, 0.641, 0.748, 0.748 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "as50" )
	{
		if ( ( m & 0 ) == 0 )
		{
			return bot_weapondata_timerow( 4.46, 4.46, 0.93, 1.23, 0.25, 0.75, 0.591, 0.591, 0.591, 0.591, 0.591 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "barrett" )
	{
		if ( ( m & 0 ) == 0 )
		{
			return bot_weapondata_timerow( 4.25, 4.25, 0.699, 1, 0.25, 0.75, 0.569, 0.569, 0.569, 0.569, 0.569 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "cm901" )
	{
		if ( ( m & 8 ) == 0 )
		{
			return bot_weapondata_timerow( 2.7, 2.7, 0.449, 0.75, 0.25, 0.75, 0.444, 0.444, 0.561, 0.561, 0.677 );
		}
		if ( ( m & 8 ) == 8 )
		{
			return bot_weapondata_timerow( 2.7, 2.7, 0.449, 0.75, 0.25, 0.75, 0.561, 0.561, 0.561, 0.677, 0.794 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "deserteagle" )
	{
		if ( ( m & 16 ) == 0 )
		{
			return bot_weapondata_timerow( 2.099, 2.099, 0.449, 0.55, 0.25, 0.25, 0.438, 0.438, 0.672, 0.907, 0.907 );
		}
		if ( ( m & 16 ) == 16 )
		{
			return bot_weapondata_timerow( 2.099, 2.099, 0.449, 0.55, 0.25, 0.25, 0.438, 0.672, 0.907, 1.141, 1.141 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "dragunov" )
	{
		if ( ( m & 32 ) == 0 )
		{
			return bot_weapondata_timerow( 3.549, 3.549, 0.85, 1.149, 0.25, 0.75, 0.424, 0.424, 0.424, 0.424, 0.424 );
		}
		if ( ( m & 32 ) == 32 )
		{
			return bot_weapondata_timerow( 3.549, 3.549, 0.85, 1.149, 0.25, 0.75, 0.598, 0.598, 0.598, 0.598, 0.598 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "fad" )
	{
		if ( ( m & 8 ) == 0 )
		{
			return bot_weapondata_timerow( 3.559, 3.559, 0.66, 1.1, 0.3, 0.66, 0.469, 0.469, 0.469, 0.469, 0.469 );
		}
		if ( ( m & 8 ) == 8 )
		{
			return bot_weapondata_timerow( 3.559, 3.559, 0.66, 1.1, 0.3, 0.66, 0.538, 0.538, 0.538, 0.608, 0.608 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "fmg9" )
	{
		if ( ( m & 16 ) == 0 )
		{
			return bot_weapondata_timerow( 3.299, 3.299, 0.66, 0.66, 0.25, 0.349, 0.348, 0.348, 0.552, 0.552, 0.552 );
		}
		if ( ( m & 16 ) == 16 )
		{
			return bot_weapondata_timerow( 3.299, 3.299, 0.66, 0.66, 0.25, 0.349, 0.416, 0.416, 0.689, 0.689, 0.689 );
		}
		t[ 0 ] = 0;
		return t;
	}
	t[ 0 ] = 0;
	return t;
}

bot_weapondata_time1( name, m )
{
	t = [];
	if ( name == "fnfiveseven" )
	{
		if ( ( m & 16 ) == 0 )
		{
			return bot_weapondata_timerow( 2.5, 2.5, 0.46, 0.46, 0.46, 0.46, 0.491, 0.491, 1.031, 1.031, 1.031 );
		}
		if ( ( m & 16 ) == 16 )
		{
			return bot_weapondata_timerow( 2.5, 2.5, 0.46, 0.46, 0.46, 0.46, 0.671, 0.671, 1.392, 1.392, 1.392 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "g18" )
	{
		if ( ( m & 16 ) == 0 )
		{
			return bot_weapondata_timerow( 2.759, 2.759, 0.5, 0.55, 0.25, 0.25, 0.356, 0.427, 0.57, 0.57, 0.57 );
		}
		if ( ( m & 16 ) == 16 )
		{
			return bot_weapondata_timerow( 2.759, 2.759, 0.5, 0.55, 0.25, 0.25, 0.427, 0.499, 0.713, 0.713, 0.713 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "g36c" )
	{
		if ( ( m & 8 ) == 0 )
		{
			return bot_weapondata_timerow( 3.466, 3.466, 0.3, 0.5, 0.25, 0.432, 0.511, 0.511, 0.511, 0.607, 0.607 );
		}
		if ( ( m & 8 ) == 8 )
		{
			return bot_weapondata_timerow( 3.466, 3.466, 0.3, 0.5, 0.25, 0.432, 0.607, 0.607, 0.607, 0.703, 0.799 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "ksg" )
	{
		if ( ( m & 2 ) == 0 )
		{
			return bot_weapondata_timerow( 1.5, 1.5, 0.829, 0.959, 0.25, 0.629, 0.577, 0.577, 15, 15, 15 );
		}
		if ( ( m & 2 ) == 2 )
		{
			return bot_weapondata_timerow( 1.5, 1.5, 0.829, 0.959, 0.25, 0.629, 0.539, 0.539, 15, 15, 15 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "l96a1" )
	{
		if ( ( m & 0 ) == 0 )
		{
			return bot_weapondata_timerow( 4.3, 4.3, 0.8, 1.25, 0.25, 0.75, 0.762, 0.762, 0.762, 0.762, 0.762 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "m16" )
	{
		if ( ( m & 12 ) == 0 )
		{
			return bot_weapondata_timerow( 2.359, 2.359, 0.449, 0.75, 0.25, 0.75, 0.412, 0.412, 0.412, 0.567, 0.771 );
		}
		if ( ( m & 12 ) == 4 )
		{
			return bot_weapondata_timerow( 2.359, 2.359, 0.449, 0.75, 0.25, 0.75, 0.393, 0.393, 0.393, 0.532, 0.72 );
		}
		if ( ( m & 12 ) == 8 )
		{
			return bot_weapondata_timerow( 2.359, 2.359, 0.449, 0.75, 0.25, 0.75, 0.567, 0.567, 0.567, 0.771, 1.067 );
		}
		if ( ( m & 12 ) == 12 )
		{
			return bot_weapondata_timerow( 2.359, 2.359, 0.449, 0.75, 0.25, 0.75, 0.532, 0.532, 0.532, 0.72, 0.984 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "m4" )
	{
		if ( ( m & 8 ) == 0 )
		{
			return bot_weapondata_timerow( 2.359, 2.359, 0.449, 0.75, 0.25, 0.75, 0.496, 0.496, 0.496, 0.587, 0.587 );
		}
		if ( ( m & 8 ) == 8 )
		{
			return bot_weapondata_timerow( 2.359, 2.359, 0.449, 0.75, 0.25, 0.75, 0.587, 0.587, 0.587, 0.768, 0.768 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "m60" )
	{
		if ( ( m & 14 ) == 0 )
		{
			return bot_weapondata_timerow( 9.3, 9.3, 0.532, 0.829, 0.25, 0.75, 0.548, 0.548, 0.673, 0.673, 0.673 );
		}
		if ( ( m & 14 ) == 2 )
		{
			return bot_weapondata_timerow( 9.3, 9.3, 0.532, 0.829, 0.25, 0.75, 0.544, 0.544, 0.665, 0.665, 0.665 );
		}
		if ( ( m & 14 ) == 4 )
		{
			return bot_weapondata_timerow( 9.3, 9.3, 0.532, 0.829, 0.25, 0.75, 0.519, 0.519, 0.618, 0.618, 0.618 );
		}
		if ( ( m & 14 ) == 6 )
		{
			return bot_weapondata_timerow( 9.3, 9.3, 0.532, 0.829, 0.25, 0.75, 0.515, 0.515, 0.612, 0.612, 0.612 );
		}
		if ( ( m & 14 ) == 8 )
		{
			return bot_weapondata_timerow( 9.3, 9.3, 0.532, 0.829, 0.25, 0.75, 0.673, 0.673, 0.797, 0.797, 0.797 );
		}
		if ( ( m & 14 ) == 10 )
		{
			return bot_weapondata_timerow( 9.3, 9.3, 0.532, 0.829, 0.25, 0.75, 0.665, 0.665, 0.787, 0.787, 0.787 );
		}
		if ( ( m & 14 ) == 12 )
		{
			return bot_weapondata_timerow( 9.3, 9.3, 0.532, 0.829, 0.25, 0.75, 0.618, 0.618, 0.717, 0.717, 0.717 );
		}
		t[ 0 ] = 0;
		return t;
	}
	t[ 0 ] = 0;
	return t;
}

bot_weapondata_time2( name, m )
{
	t = [];
	if ( name == "m9" )
	{
		if ( ( m & 12 ) == 0 )
		{
			return bot_weapondata_timerow( 4.13, 4.13, 0.419, 1.233, 0.25, 0.55, 0.351, 0.419, 0.488, 0.488, 0.488 );
		}
		if ( ( m & 12 ) == 4 )
		{
			return bot_weapondata_timerow( 4.13, 4.13, 0.419, 1.233, 0.25, 0.55, 0.321, 0.376, 0.43, 0.43, 0.43 );
		}
		if ( ( m & 12 ) == 8 )
		{
			return bot_weapondata_timerow( 4.13, 4.13, 0.419, 1.233, 0.25, 0.55, 0.419, 0.488, 0.625, 0.625, 0.625 );
		}
		if ( ( m & 12 ) == 12 )
		{
			return bot_weapondata_timerow( 4.13, 4.13, 0.419, 1.233, 0.25, 0.55, 0.376, 0.43, 0.54, 0.54, 0.54 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "mg36" )
	{
		if ( ( m & 14 ) == 0 )
		{
			return bot_weapondata_timerow( 4.53, 4.53, 0.532, 0.829, 0.25, 0.75, 0.588, 0.588, 0.588, 0.588, 0.588 );
		}
		if ( ( m & 14 ) == 2 )
		{
			return bot_weapondata_timerow( 4.53, 4.53, 0.532, 0.829, 0.25, 0.75, 0.583, 0.583, 0.583, 0.583, 0.583 );
		}
		if ( ( m & 14 ) == 4 )
		{
			return bot_weapondata_timerow( 4.53, 4.53, 0.532, 0.829, 0.25, 0.75, 0.546, 0.546, 0.546, 0.546, 0.546 );
		}
		if ( ( m & 14 ) == 6 )
		{
			return bot_weapondata_timerow( 4.53, 4.53, 0.532, 0.829, 0.25, 0.75, 0.542, 0.542, 0.542, 0.542, 0.542 );
		}
		if ( ( m & 14 ) == 8 )
		{
			return bot_weapondata_timerow( 4.53, 4.53, 0.532, 0.829, 0.25, 0.75, 0.683, 0.683, 0.683, 0.683, 0.683 );
		}
		if ( ( m & 14 ) == 10 )
		{
			return bot_weapondata_timerow( 4.53, 4.53, 0.532, 0.829, 0.25, 0.75, 0.676, 0.676, 0.676, 0.676, 0.676 );
		}
		if ( ( m & 14 ) == 12 )
		{
			return bot_weapondata_timerow( 4.53, 4.53, 0.532, 0.829, 0.25, 0.75, 0.623, 0.623, 0.623, 0.623, 0.623 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "mk14" )
	{
		if ( ( m & 8 ) == 0 )
		{
			return bot_weapondata_timerow( 3.5, 3.5, 0.449, 1.129, 0.25, 0.75, 0.518, 0.518, 0.518, 0.518, 0.702 );
		}
		if ( ( m & 8 ) == 8 )
		{
			return bot_weapondata_timerow( 3.5, 3.5, 0.449, 1.129, 0.25, 0.75, 0.518, 0.518, 0.518, 0.702, 0.702 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "mk46" )
	{
		if ( ( m & 14 ) == 0 )
		{
			return bot_weapondata_timerow( 8.67, 8.67, 0.6, 1.25, 0.4, 0.949, 0.587, 0.587, 0.587, 0.587, 0.587 );
		}
		if ( ( m & 14 ) == 2 )
		{
			return bot_weapondata_timerow( 8.67, 8.67, 0.6, 1.25, 0.4, 0.949, 0.583, 0.583, 0.583, 0.583, 0.583 );
		}
		if ( ( m & 14 ) == 4 )
		{
			return bot_weapondata_timerow( 8.67, 8.67, 0.6, 1.25, 0.4, 0.949, 0.55, 0.55, 0.55, 0.55, 0.55 );
		}
		if ( ( m & 14 ) == 6 )
		{
			return bot_weapondata_timerow( 8.67, 8.67, 0.6, 1.25, 0.4, 0.949, 0.546, 0.546, 0.546, 0.546, 0.546 );
		}
		if ( ( m & 14 ) == 8 )
		{
			return bot_weapondata_timerow( 8.67, 8.67, 0.6, 1.25, 0.4, 0.949, 0.673, 0.673, 0.673, 0.673, 0.673 );
		}
		if ( ( m & 14 ) == 10 )
		{
			return bot_weapondata_timerow( 8.67, 8.67, 0.6, 1.25, 0.4, 0.949, 0.667, 0.667, 0.667, 0.667, 0.667 );
		}
		if ( ( m & 14 ) == 12 )
		{
			return bot_weapondata_timerow( 8.67, 8.67, 0.6, 1.25, 0.4, 0.949, 0.619, 0.619, 0.619, 0.619, 0.619 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "mp412" )
	{
		if ( ( m & 16 ) == 0 )
		{
			return bot_weapondata_timerow( 4.159, 4.159, 0.449, 0.55, 0.25, 0.25, 0.372, 0.372, 0.558, 0.93, 0.93 );
		}
		if ( ( m & 16 ) == 16 )
		{
			return bot_weapondata_timerow( 4.159, 4.159, 0.449, 0.55, 0.25, 0.25, 0.372, 0.558, 0.744, 1.116, 1.116 );
		}
		t[ 0 ] = 0;
		return t;
	}
	t[ 0 ] = 0;
	return t;
}

bot_weapondata_time3( name, m )
{
	t = [];
	if ( name == "mp5" )
	{
		if ( ( m & 12 ) == 0 )
		{
			return bot_weapondata_timerow( 3.029, 3.029, 0.5, 0.829, 0.25, 0.75, 0.385, 0.385, 0.469, 0.553, 0.553 );
		}
		if ( ( m & 12 ) == 4 )
		{
			return bot_weapondata_timerow( 3.029, 3.029, 0.5, 0.829, 0.25, 0.75, 0.348, 0.348, 0.415, 0.482, 0.482 );
		}
		if ( ( m & 12 ) == 8 )
		{
			return bot_weapondata_timerow( 3.029, 3.029, 0.5, 0.829, 0.25, 0.75, 0.469, 0.469, 0.553, 0.721, 0.721 );
		}
		if ( ( m & 12 ) == 12 )
		{
			return bot_weapondata_timerow( 3.029, 3.029, 0.5, 0.829, 0.25, 0.75, 0.415, 0.415, 0.482, 0.617, 0.617 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "mp7" )
	{
		if ( ( m & 12 ) == 0 )
		{
			return bot_weapondata_timerow( 3.63, 3.63, 0.419, 0.8, 0.25, 0.55, 0.374, 0.374, 0.455, 0.535, 0.535 );
		}
		if ( ( m & 12 ) == 4 )
		{
			return bot_weapondata_timerow( 3.63, 3.63, 0.419, 0.8, 0.25, 0.55, 0.339, 0.339, 0.404, 0.468, 0.468 );
		}
		if ( ( m & 12 ) == 8 )
		{
			return bot_weapondata_timerow( 3.63, 3.63, 0.419, 0.8, 0.25, 0.55, 0.455, 0.455, 0.535, 0.615, 0.696 );
		}
		if ( ( m & 12 ) == 12 )
		{
			return bot_weapondata_timerow( 3.63, 3.63, 0.419, 0.8, 0.25, 0.55, 0.404, 0.404, 0.468, 0.532, 0.597 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "mp9" )
	{
		if ( ( m & 16 ) == 0 )
		{
			return bot_weapondata_timerow( 2.933, 2.933, 0.419, 0.8, 0.349, 0.55, 0.468, 0.468, 0.635, 0.635, 0.635 );
		}
		if ( ( m & 16 ) == 16 )
		{
			return bot_weapondata_timerow( 2.933, 2.933, 0.419, 0.8, 0.349, 0.55, 0.552, 0.552, 0.803, 0.803, 0.803 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "msr" )
	{
		if ( ( m & 0 ) == 0 )
		{
			return bot_weapondata_timerow( 3.867, 3.867, 0.8, 1, 0.25, 0.75, 0.677, 0.677, 0.677, 0.677, 0.677 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "p90" )
	{
		if ( ( m & 12 ) == 0 )
		{
			return bot_weapondata_timerow( 3.5, 3.5, 0.8, 0.759, 0.25, 0.75, 0.393, 0.393, 0.568, 0.568, 0.568 );
		}
		if ( ( m & 12 ) == 4 )
		{
			return bot_weapondata_timerow( 3.5, 3.5, 0.8, 0.759, 0.25, 0.75, 0.354, 0.354, 0.494, 0.494, 0.494 );
		}
		if ( ( m & 12 ) == 8 )
		{
			return bot_weapondata_timerow( 3.5, 3.5, 0.8, 0.759, 0.25, 0.75, 0.48, 0.48, 0.743, 0.743, 0.743 );
		}
		if ( ( m & 12 ) == 12 )
		{
			return bot_weapondata_timerow( 3.5, 3.5, 0.8, 0.759, 0.25, 0.75, 0.424, 0.424, 0.634, 0.634, 0.634 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "p99" )
	{
		if ( ( m & 16 ) == 0 )
		{
			return bot_weapondata_timerow( 2.099, 2.099, 0.532, 0.565, 0.532, 0.565, 0.491, 0.491, 1.031, 1.031, 1.031 );
		}
		if ( ( m & 16 ) == 16 )
		{
			return bot_weapondata_timerow( 2.099, 2.099, 0.532, 0.565, 0.532, 0.565, 0.491, 0.491, 1.392, 1.392, 1.392 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "pecheneg" )
	{
		if ( ( m & 14 ) == 0 )
		{
			return bot_weapondata_timerow( 8.659, 8.659, 0.6, 1.36, 0.4, 0.949, 0.628, 0.628, 0.628, 0.628, 0.628 );
		}
		if ( ( m & 14 ) == 2 )
		{
			return bot_weapondata_timerow( 8.659, 8.659, 0.6, 1.36, 0.4, 0.949, 0.622, 0.622, 0.622, 0.622, 0.622 );
		}
		if ( ( m & 14 ) == 4 )
		{
			return bot_weapondata_timerow( 8.659, 8.659, 0.6, 1.36, 0.4, 0.949, 0.582, 0.582, 0.582, 0.582, 0.582 );
		}
		if ( ( m & 14 ) == 6 )
		{
			return bot_weapondata_timerow( 8.659, 8.659, 0.6, 1.36, 0.4, 0.949, 0.578, 0.578, 0.578, 0.578, 0.578 );
		}
		if ( ( m & 14 ) == 8 )
		{
			return bot_weapondata_timerow( 8.659, 8.659, 0.6, 1.36, 0.4, 0.949, 0.732, 0.732, 0.732, 0.732, 0.732 );
		}
		if ( ( m & 14 ) == 10 )
		{
			return bot_weapondata_timerow( 8.659, 8.659, 0.6, 1.36, 0.4, 0.949, 0.725, 0.725, 0.725, 0.725, 0.725 );
		}
		if ( ( m & 14 ) == 12 )
		{
			return bot_weapondata_timerow( 8.659, 8.659, 0.6, 1.36, 0.4, 0.949, 0.666, 0.666, 0.666, 0.666, 0.666 );
		}
		t[ 0 ] = 0;
		return t;
	}
	t[ 0 ] = 0;
	return t;
}

bot_weapondata_time4( name, m )
{
	t = [];
	if ( name == "pp90m1" )
	{
		if ( ( m & 12 ) == 0 )
		{
			return bot_weapondata_timerow( 3.97, 3.97, 0.66, 1.332, 0.25, 0.56, 0.367, 0.367, 0.517, 0.517, 0.517 );
		}
		if ( ( m & 12 ) == 4 )
		{
			return bot_weapondata_timerow( 3.97, 3.97, 0.66, 1.332, 0.25, 0.56, 0.333, 0.333, 0.454, 0.454, 0.454 );
		}
		if ( ( m & 12 ) == 8 )
		{
			return bot_weapondata_timerow( 3.97, 3.97, 0.66, 1.332, 0.25, 0.56, 0.442, 0.442, 0.592, 0.667, 0.667 );
		}
		if ( ( m & 12 ) == 12 )
		{
			return bot_weapondata_timerow( 3.97, 3.97, 0.66, 1.332, 0.25, 0.56, 0.393, 0.393, 0.514, 0.574, 0.574 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "rsass" )
	{
		if ( ( m & 0 ) == 0 )
		{
			return bot_weapondata_timerow( 2.93, 2.93, 0.55, 0.899, 0.25, 0.5, 0.598, 0.598, 0.598, 0.598, 0.598 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "sa80" )
	{
		if ( ( m & 14 ) == 0 )
		{
			return bot_weapondata_timerow( 3.759, 3.759, 0.75, 1.029, 0.25, 0.75, 0.576, 0.576, 0.576, 0.576, 0.576 );
		}
		if ( ( m & 14 ) == 2 )
		{
			return bot_weapondata_timerow( 3.759, 3.759, 0.75, 1.029, 0.25, 0.75, 0.571, 0.571, 0.571, 0.571, 0.571 );
		}
		if ( ( m & 14 ) == 4 )
		{
			return bot_weapondata_timerow( 3.759, 3.759, 0.75, 1.029, 0.25, 0.75, 0.537, 0.537, 0.537, 0.537, 0.537 );
		}
		if ( ( m & 14 ) == 6 )
		{
			return bot_weapondata_timerow( 3.759, 3.759, 0.75, 1.029, 0.25, 0.75, 0.533, 0.533, 0.533, 0.533, 0.533 );
		}
		if ( ( m & 14 ) == 8 )
		{
			return bot_weapondata_timerow( 3.759, 3.759, 0.75, 1.029, 0.25, 0.75, 0.667, 0.667, 0.667, 0.667, 0.667 );
		}
		if ( ( m & 14 ) == 10 )
		{
			return bot_weapondata_timerow( 3.759, 3.759, 0.75, 1.029, 0.25, 0.75, 0.661, 0.661, 0.661, 0.661, 0.661 );
		}
		if ( ( m & 14 ) == 12 )
		{
			return bot_weapondata_timerow( 3.759, 3.759, 0.75, 1.029, 0.25, 0.75, 0.609, 0.609, 0.609, 0.609, 0.609 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "scar" )
	{
		if ( ( m & 8 ) == 0 )
		{
			return bot_weapondata_timerow( 2.68, 2.68, 0.449, 0.75, 0.25, 0.75, 0.49, 0.49, 0.49, 0.579, 0.579 );
		}
		if ( ( m & 8 ) == 8 )
		{
			return bot_weapondata_timerow( 2.68, 2.68, 0.449, 0.75, 0.25, 0.75, 0.579, 0.579, 0.579, 0.669, 0.758 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "skorpion" )
	{
		if ( ( m & 16 ) == 0 )
		{
			return bot_weapondata_timerow( 3.23, 3.23, 0.419, 0.66, 0.349, 0.55, 0.588, 0.588, 0.767, 0.767, 0.767 );
		}
		if ( ( m & 16 ) == 16 )
		{
			return bot_weapondata_timerow( 3.23, 3.23, 0.419, 0.66, 0.349, 0.55, 0.677, 0.677, 0.945, 0.945, 0.945 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "spas12" )
	{
		if ( ( m & 34 ) == 0 )
		{
			return bot_weapondata_timerow( 1, 1, 0.829, 1.075, 0.25, 0.75, 0.54, 0.54, 15, 15, 15 );
		}
		if ( ( m & 34 ) == 2 )
		{
			return bot_weapondata_timerow( 1, 1, 0.829, 1.075, 0.25, 0.75, 0.506, 0.506, 15, 15, 15 );
		}
		if ( ( m & 34 ) == 32 )
		{
			return bot_weapondata_timerow( 1, 1, 0.829, 1.075, 0.25, 0.75, 0.54, 1.815, 15, 15, 15 );
		}
		if ( ( m & 34 ) == 34 )
		{
			return bot_weapondata_timerow( 1, 1, 0.829, 1.075, 0.25, 0.75, 0.506, 1.747, 15, 15, 15 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "striker" )
	{
		if ( ( m & 2 ) == 0 )
		{
			return bot_weapondata_timerow( 1.146, 1.146, 0.829, 1, 0.25, 0.25, 0.276, 0.552, 15, 15, 15 );
		}
		if ( ( m & 2 ) == 2 )
		{
			return bot_weapondata_timerow( 1.146, 1.146, 0.829, 1, 0.25, 0.25, 0.268, 0.536, 15, 15, 15 );
		}
		t[ 0 ] = 0;
		return t;
	}
	t[ 0 ] = 0;
	return t;
}

bot_weapondata_time5( name, m )
{
	t = [];
	if ( name == "type95" )
	{
		if ( ( m & 12 ) == 0 )
		{
			return bot_weapondata_timerow( 3.299, 3.299, 0.66, 0.829, 0.25, 0.75, 0.396, 0.396, 0.536, 0.536, 0.845 );
		}
		if ( ( m & 12 ) == 4 )
		{
			return bot_weapondata_timerow( 3.299, 3.299, 0.66, 0.829, 0.25, 0.75, 0.38, 0.38, 0.506, 0.506, 0.787 );
		}
		if ( ( m & 12 ) == 8 )
		{
			return bot_weapondata_timerow( 3.299, 3.299, 0.66, 0.829, 0.25, 0.75, 0.536, 0.536, 0.536, 0.734, 1.169 );
		}
		if ( ( m & 12 ) == 12 )
		{
			return bot_weapondata_timerow( 3.299, 3.299, 0.66, 0.829, 0.25, 0.75, 0.506, 0.506, 0.506, 0.69, 1.082 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "ump45" )
	{
		if ( ( m & 12 ) == 0 )
		{
			return bot_weapondata_timerow( 3.029, 3.029, 0.8, 0.759, 0.25, 0.55, 0.432, 0.432, 0.432, 0.639, 0.639 );
		}
		if ( ( m & 12 ) == 4 )
		{
			return bot_weapondata_timerow( 3.029, 3.029, 0.8, 0.759, 0.25, 0.55, 0.385, 0.385, 0.385, 0.551, 0.551 );
		}
		if ( ( m & 12 ) == 8 )
		{
			return bot_weapondata_timerow( 3.029, 3.029, 0.8, 0.759, 0.25, 0.55, 0.432, 0.432, 0.535, 0.743, 0.846 );
		}
		if ( ( m & 12 ) == 12 )
		{
			return bot_weapondata_timerow( 3.029, 3.029, 0.8, 0.759, 0.25, 0.55, 0.385, 0.385, 0.468, 0.634, 0.717 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "usas12" )
	{
		if ( ( m & 2 ) == 0 )
		{
			return bot_weapondata_timerow( 3.93, 3.93, 0.93, 1.159, 0.465, 0.933, 0.283, 0.597, 15, 15, 15 );
		}
		if ( ( m & 2 ) == 2 )
		{
			return bot_weapondata_timerow( 3.93, 3.93, 0.93, 1.159, 0.465, 0.933, 0.275, 0.58, 15, 15, 15 );
		}
		t[ 0 ] = 0;
		return t;
	}
	if ( name == "usp45" )
	{
		if ( ( m & 16 ) == 0 )
		{
			return bot_weapondata_timerow( 1.917, 1.917, 0.449, 0.55, 0.25, 0.25, 0.591, 0.591, 1.131, 1.131, 1.131 );
		}
		if ( ( m & 16 ) == 16 )
		{
			return bot_weapondata_timerow( 1.917, 1.917, 0.449, 0.55, 0.25, 0.25, 0.771, 0.771, 1.492, 1.492, 1.492 );
		}
		t[ 0 ] = 0;
		return t;
	}
	t[ 0 ] = 0;
	return t;
}

bot_weapondata_timerow( n1, n2, n3, n4, n5, n6, n7, n8, n9, n10, n11 )
{
	t = [];
	t[ 0 ] = 1;
	t[ 1 ] = n1;
	t[ 2 ] = n2;
	t[ 3 ] = n3;
	t[ 4 ] = n4;
	t[ 5 ] = n5;
	t[ 6 ] = n6;
	t[ 7 ] = n7;
	t[ 8 ] = n8;
	t[ 9 ] = n9;
	t[ 10 ] = n10;
	t[ 11 ] = n11;
	return t;
}

bot_weapondata_attachments()
{
	t = [];

	return t;
}

bot_weapondata_exclusions()
{
	// nothing blocked in this mod
}

bot_weapondata_stamp()
{
	return "mw3-mod-1 v49 [relative/flat] (2026-11-08 10:23)";
}
