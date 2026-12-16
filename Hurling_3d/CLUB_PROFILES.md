# Fictional club profile v2

This is an initial file-backed creation primitive for #707, not a full creation suite. A profile supplies one fictional club name, primary/trim kit colors, and a simple kit pattern. Home and away profiles are independent files; either side can be customized, and the unconfigured side keeps its built-in fictional team. Profiles change team labels, HUD swatches, and the textured player kit in an offline exhibition. They do not create logos, new player rosters, competition entries, or season/career state.

## Create and use

From `Hurling_3d/`:

```sh
./hurling_3d --create-club-profile harbour.profile "Harbour Hurling Club" "#174E80" "#E6C75A" hoops
./hurling_3d --create-club-profile valley.profile "Fictional Valley" "#9B2F40" "#F1D8A8" sash
./hurling_3d --club-profile harbour.profile --away-club-profile valley.profile
```

The pattern argument is optional and defaults to `plain`. Supported options: `plain`, `hoops`, `vertical`, and `sash`. `--club-profile` sets the home side and `--away-club-profile` sets the away side. Loading either starts directly in an offline exhibition so the custom identities are active for the match. Pressing Escape to return to the main menu disables loaded profiles for subsequent modes; the profile files remain persisted. Profile mode is intentionally incompatible with online matches, training, scripted shot fixtures, custom player models, benchmarking, and recording modes. Profiles are not synchronized over netplay or substituted into season standings, which continue to use the existing competition teams.

## Versioned format

New saves use v2:

```text
hurling_club_profile_v2=1
name=Harbour Hurling Club
primary=#174E80
trim=#E6C75A
pattern=hoops
```

The loader remains compatible with v1 files; v1 profiles load with the `plain` pattern. Loading then saving upgrades them to v2. Names are 1–31 characters, restricted to ASCII letters, digits, spaces, apostrophes, hyphens and underscores; colors are exactly six hexadecimal digits after `#`. The loader rejects unknown/duplicate fields, malformed versions, and incomplete data without changing the destination profile. `make test` covers v1 compatibility, v2 pattern parsing, and independent home/away file round-trips.

Patterns are deterministic color-band masks over the existing kit texture atlas. They have not received graphics-backed visual review; some UV islands may show the bands differently from a real kit design. Profiles have no logo/image field. Only create fictional identities; do not use real club/player names, marks, or likenesses without authorization. This slice does not yet provide a graphical editor, kit customization beyond simple patterns, player creation, club competitions, career progression, or human play-through acceptance.
