/*
	_bot_chat
	Author: INeedGames (upstream); rewritten for Bot Warfare Reborn.
	Does bot chatter.

	Upstream canned chat handlers are replaced by the native banter system.
	Upstream had one handler
	per bot_event, each a switch of canned lines rolled through BotDoChat with
	no cooldown and no probe, and most of them narrated the bot's own internals.
	What is left here is plumbing: the per-bot threads, the event router that
	hands the fork's events to _bot_banter, the kill and death watches that
	feed it, BotDoChat as the one emit, and the few upstream moments worth
	keeping (killstreak calls, care packages, teabags, grenade throwbacks,
	anti-air, start and end of match, an incoming nuke), which speak through
	banter pools with its cooldowns and probe. bots_chat_upstream no longer
	exists. The upstream bot_event notifies elsewhere in the mod are ignored
	here, except the five the ports read.
*/

#include common_scripts\utility;
#include maps\mp\_utility;
#include maps\mp\gametypes\_hud_util;
#include maps\mp\bots\_bot_utility;

/*
	Init
*/


/*
	Rounds won so far by a team, from stock's game["roundsWon"] (see
	_utility::getroundswon), or -1 where the mode keeps no such count yet.
	Read-only.
*/

/*
	Bot connected
*/


/*
	The one emit. BotSay has already rolled a banter line and sends it at 100;
	bot_team_callout sends at 100 with isTeam. randomint is still drawn only in
	the case the original one-line condition drew it: mod above 0, chance
	under 100 and mod under 100.
*/


/*
	The upstream events worth keeping, as banter events: a killstreak call, a
	care package taken from or by someone, a teabag, a grenade thrown back, and
	a bot starting on an air streak. The arguments are the router's, so a
	is always the state.
*/


/*
	Start of match: start_<gametype>, falling back to start. The pick prints
	whether or not the roll lets it out.
*/


/*
	The highest scorer on a team, not counting this bot. Undefined when there
	is nobody else on it.
*/

/*
	Who won, at the moment "game_ended" fires.

	**Not getwinningteam().** That compares game["teamScores"] only, and in a
	round-based mode the round's score is not in there yet when the notify
	fires: in round-based modes like Demolition it returned "none" at round end,
	so bots on the team that had just WON the round said
	the draw line. level.finalkillcam_winner is set to the winning team, or
	"none", by every stock end path before the notify -- _gamelogic's
	default_ondeadevent, default_ontimelimit and forfeit, and each gametype's
	own, such as dd_endgame -- so it is the one to read. Confirmed against
	stock's own round-win count at 9 of 9 Demolition round ends
	(runs/20260915T073515-chat-*). The score comparison stays as the fallback
	for a path that leaves it unset.
*/


/*
	End of match. **One line per team per round**, so a decided round reads as
	one winner's line and one loser's, never a chorus of identical lines from
	multiple bots on the same team. Level state
	resets with the round, so the mark does too.

	Named lines only ever name the right side: end_win_mvp the best scorer on
	the bot's OWN team, end_lose_blame the best scorer of the team that won.
*/

/*
	A nuke is incoming: nuke_self, nuke_mate or nuke_foe by who owns it, so a
	teammate's nuke is never called hacking.
*/


/*
	Threads for bots
*/


/*
	Nuke gets called
*/


/*
	death
*/


/*
	start_endgame_watch
*/


/*
	Got a kill
*/


/*
	Hands each bot_event to whatever speaks for it: the ports above, the
	player-chat reply, or the fork's banter handlers. Every other event name
	-- the rest of upstream's, fired from _bot_script.gsc and _bot_internal.gsc
	-- is ignored.
*/


/*
	When another player chats
*/


/*
	Start of match
*/


/*
	End of match. The 0-10 s wait stays: at 9 of 9 Demolition round ends every
	bot still reached the port before the level restarted.
*/


/*
	Say killed stuff
*/


/*
	Does death chat
*/


bot_chat_stock_winner()
{
    return maps\mp\gametypes\_gamescore::getwinningteam();
}
