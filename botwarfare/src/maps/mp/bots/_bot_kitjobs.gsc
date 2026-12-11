/*
	_bot_kitjobs
	GENERATED FILE -- DO NOT EDIT BY HAND.

	Written by codlab/games/iw5/kitjobs.py (python -m codlab.games.iw5.kitjobs --write), which Weapon Lab's
	lobbysim also reads, so the Lab plans a bot's classes exactly as the game does. tools/check.py fails when this
	file is not that table rendered.

	The job classes of the frozen class set, read at bots_loadout_roles 1 by _bot_loadout::kit_job_context:
	kit_job( n ) answers class index n (custom n+1); 0 is the general class, 1..jobs the jobs. Every answer
	carries the counts: jobs (custom2..) and variations (after the jobs). An empty field keeps the personality's
	own value.
*/

kit_job( n )
{
	j = spawnstruct();
	j.jobs = 8; j.variations = 4;
	j.name = ""; j.types = ""; j.reach = 0; j.hip = 0; j.intents = "";
	j.tactical = ""; j.lethal = ""; j.atts = ""; j.secondary = ""; j.mag = 0; j.mag_req = 0;
	j.reach_min = 0; j.sight = 0; j.perk1 = "";
	switch ( n )
	{
	case 0:
		j.name = "general";
		break;
	case 1:
		j.name = "close";
		j.intents = "close,mobile";
		j.tactical = "flash,concussion";
		j.reach = 400;
		break;
	case 2:
		j.name = "long";
		j.intents = "hold,aware";
		j.lethal = "claymore,betty,bouncing";
		j.reach_min = 1500;
		j.sight = 1;
		break;
	case 3:
		j.name = "sneaky";
		j.intents = "quiet,mobile";
		j.tactical = "smoke";
		j.atts = "silencer";
		break;
	case 4:
		j.name = "runner";
		j.intents = "mobile";
		j.tactical = "concussion";
		j.reach = 600;
		j.hip = 1.25;
		break;
	case 5:
		j.name = "support";
		j.intents = "sustain,hold";
		j.tactical = "trophy,smoke";
		j.reach = 1000;
		j.mag = 75;
		break;
	case 6:
		j.name = "antiair";
		j.intents = "air";
		j.secondary = "stinger";
		j.perk1 = "specialty_blindeye";
		j.mag = 75;
		j.mag_req = 1;
		break;
	case 7:
		j.name = "defend";
		j.intents = "hold,aware";
		j.tactical = "trophy";
		j.lethal = "claymore,betty,bouncing";
		j.reach = 900;
		j.mag = 75;
		break;
	case 8:
		j.name = "scout";
		j.intents = "aware,mobile";
		j.tactical = "radar";
		j.reach = 800;
		break;
	}
	return j;
}
