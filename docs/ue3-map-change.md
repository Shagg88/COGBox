# UE3 map changes in Judgment (GitHub #556)

Our own notes from reading the recompiled Judgment TU4 executable (addresses are guest addresses in the TU4 image; names
are the engine's own names for the functions, from its native-function tables or from the strings each one uses). No game
code is kept here.

## What a section end does

Kismet in `SP_01_University_Defence_S` (the end of the first section):
ChapterComplete -> gate -> camera fade (1 s delay) -> GiveGatingAwards -> audio fade -> remote event "PlayMovie".
In `SP_01_University_P`, "PlayMovie" -> PrepareMapChange(`SP_01_University_Transition_P`) -> ToggleCinematicMode ->
CommitMapChange. No timers between them. `SP_01_University_Transition_P` then plays the chapter outro movie and does the
same for `SP_02_Mansion_P`.

The script side works in the #556 logs: the awards, stats and profile save happen, and the loading movie starts at the
moment PrepareMapChange runs. No package is opened afterwards, ever.

## The engine side (GameEngine)

| Address | Function | What it does |
|---|---|---|
| 0x82548890 | AWorldInfo::execPrepareMapChange | script entry: checks GEngine is a GameEngine, calls PrepareMapChange |
| 0x8255CA50 | UGameEngine::PrepareMapChange | refuses while a map change is pending (failure text "Current map change still in progress"), else lists the levels and starts their async loads |
| 0x8255CCF0 | UGameEngine::ConditionalCommitMapChange | when "commit when ready" is set and a change is pending: if not every level is loaded yet, flushes async loading, then commits |
| 0x8255CD90 | UGameEngine::CommitMapChange | "No map change is being prepared" (none pending) / "Map change is not ready yet" (loaded != pending), else swaps the world |
| 0x8255E128 | UGameEngine::CancelPendingMapChange | empties both lists, clears the failure text and the commit flag |
| 0x8255A9F8 | UGameEngine::LoadMap | cancels a pending change too |
| 0x82557B60 | UGameEngine::Exec | console commands (can start a map change) |
| 0x82A6FD18 | Gears checkpoint restore (ApplyCheckpointRecord) | cancels any pending change first, then Prepare -> flush async loading -> Commit |
| 0x82A6ABB0 | Gears chapter / checkpoint travel ("chapter=", "loadcheckpoint") | Prepare and Commit |

GameEngine object, TU4 offsets (script properties of GameEngine where named):

| Offset | Field |
|---|---|
| +1724 | flags (bit: commit the pending change when ready) |
| +1780 / +1784 / +1788 | LevelsToLoadForPendingMapChange (data / count / max), FNames |
| +1792 / +1796 / +1800 | LoadedLevelsForPendingMapChange (data / count / max) |
| +1804 | PendingMapChangeFailureDescription (FString) |

The rule: a change commits only when the loaded count equals the pending count. While a change is pending, every new
PrepareMapChange is refused and loads nothing - exactly the endless loading movie of #556. So #556 means an earlier map
change was left pending with loads that were never counted. The checkpoint restore cannot be it (it cancels first and
flushes before committing).

## The probe (0.7.2, `ue3::MapChangeState`)

From 20 s into a loading screen that does not end, Judgment's loading watchdog logs every 10 s:

    gowj_loading_fps: pending map change (GameEngine XXXXXXXX, script properties): N level(s) pending, M loaded [names], failure '...'

The level names say which map change is stuck; the failure text says whether the new one was refused.

## Gears 3

The same engine functions are named in Gears 3 TU6 (its native table has the names: AWorldInfo::execPrepareMapChange
0x8253A968, execCommitMapChange 0x8253AB38, execCancelPendingMapChange 0x8253AAF8). Gears 1 and 2 do not keep the names
as text; their natives are named in game (each function object holds its code address).
