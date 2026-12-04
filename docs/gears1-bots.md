# Gears 1 Versus bots (GitHub #308) - design notes

Our own notes from the player's decompiled Gears 1 TU5 script (WarfareGame, and WarfareGameContent, which is cooked
into every multiplayer map). No game code is kept here.

## What is already there

- **The engine starts bots by itself.** At match start the base game info restarts every controller that counts as a
  player but is not a PlayerController (StartBots). So a bot only has to exist, count as a player, have a player
  replication info and be on a team: the game then spawns its pawn like any player's, every round.
- **The campaign AI can drive a multiplayer pawn.** The Locust drone AI (WarAI_Drone, ~440 script functions, and
  WarAI_COGGear on top of it) on possessing a pawn records the pawn class in its PRI, asks the game for the default
  inventory (Versus: the TDM loadout) and starts its enemy / cover / squad timers.
- **The maps have the AI's data.** MP_WarMachine, for example: 5,173 reach specs, 247 cover links, 266 mantle and
  155 swat-turn specs, 17 team player starts. The campaign's pathing and cover code has what it needs.
- **Rounds count bots.** The round flow (pre-round, kill remaining players, last man standing, end conditions) walks
  every controller or the teams' member lists, not only human players.

## What is missing

- Nothing ever creates the AI controllers in Versus: there is no AddBot as in Gears 2 / 3.
- Team seeding at the start of a round only places human players (WarPC); a bot has to be put on a team itself
  (the team's AddToTeam).
- The pawn class comes from the PRI (Versus character choice); a bot needs one set (a COG / Locust MP pawn class).
- The minimum-player check counts human players only, so bots do not start a match on their own.

## Plan

1. **Where:** the Versus game's StartMatch (first round). Its first statement calls a developers' console command of
   WarGame (never called in play, in the always-loaded WarfareGame package) whose bytecode is rewritten in place with
   the bot block - no new memory, so nothing the engine later frees when the map's package unloads.
   Also found in review: the engine's StartBots restarts bots only in a standalone game (a hosted one sends them to a
   state label no Gears 1 class has), so that test is jumped over.
2. **What it adds, once per match:** for each bot - spawn the AI controller, mark it a player, give it a PRI and a
   name, put it on the smaller team (or the launcher's COG / Locust split), set its PRI pawn class. StartBots then
   spawns it with everyone else.
3. **Options:** `--ue3_bots` (count), `--ue3_bots_cog` (split), a difficulty if the campaign AI's skill settings
   carry over; the launcher's Versus page as in Gears 2 / 3.
4. **Test order:** private match on War Machine with one bot - does it spawn, move, take cover, shoot; then rounds,
   then a full team.
