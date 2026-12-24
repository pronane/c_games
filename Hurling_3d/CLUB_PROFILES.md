# My club

The player can invent one club and play with it (#707, first piece of the creation suite). He can also name its fifteen players. This is not a full creation suite: there are no new competitions and no career, and a player's looks and ability cannot be changed.

## In the game

Main menu, **MY CLUB**. Everything works from the pad (D-pad, A, B) or the keyboard:

| Row | What it does |
|---|---|
| Plays in place of | The county the club stands in for, or nobody (club is off) |
| Name | Steps through invented place names; Enter or A lets you type your own, up to 13 letters |
| Main colour, second colour | Twelve colours; the two can never be the same |
| Jersey | Plain, hoops, stripes or sash |
| Players | Opens the fifteen: left and right step through surnames, never one already on the team; Enter or A types one, up to 13 letters |

The club then appears wherever the game names or colours that county: jerseys, flags, scoreboard, championship and league tables, replays and break screens. If the other side wears much the same colour, the club turns out in its change strip (the two colours swapped). The back of the jersey keeps a plain panel so the number can be read, and the club carries a plain quartered badge, not a county's.

It changes what is drawn and nothing else: the match runs with the county's team index, so results, replays and match traces are the same with or without it. Online matches show the usual counties, because the other player's game knows nothing of the club.

Only invent. Do not use real club or player names, crests or likenesses.

## Files

The club is saved as `my_club.profile` beside the game; `settings.txt` remembers whose place it takes (`club_slot`, -1 for off). A damaged file turns the club off and the game starts as usual.

```text
hurling_club_profile_v2=1
name=Heron Bay
primary=#0E4A2A
trim=#F4F4F8
pattern=hoops
```

Patterns are `plain`, `hoops`, `vertical` (stripes) and `sash`. Version 1 files, which have no pattern, load as `plain` and are upgraded when saved. Names in the file may be up to 31 characters (letters, digits, spaces, apostrophes, hyphens, underscores); the game shows the first 13. The loader refuses unknown or repeated fields, other versions and incomplete files without touching the club already loaded.

`--club-profile FILE` shows a saved club as the home team for one run, including in the match recorder.

The fifteen names are saved in `my_club.players`: the line `hurling_club_players_v1=1`, then one name a line from number 1 to number 15 (letters, spaces, hyphens and apostrophes). It is all fifteen or none: a damaged file leaves the names as they were. They show over the man on the ball, in captions, on the score card and in the scorers' table. The other counties' surnames are ordinary ones handed out at random, not a real panel.

## Tests

`make club-profile-tests` covers the file format; `make my-club-tests` covers the menu logic, the change strip, typing, saving and loading, a damaged file, and that nothing is shown online. Both run in `make test`.
