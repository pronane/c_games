# Gaelic football club profiles and kit patterns

The Gaelic Football 3D frontend supports independent fictional home and away club
profiles. Each profile stores a name, primary and trim colors, and one of four
patterns: `plain`, `hoops`, `vertical`, or `sash`.

## Create and use profiles

From `Gaelic_Football_3d/`:

```sh
./gaelic_football --create-club-profile harbour.profile "Harbour Gaelic Club" "#174E80" "#E6C75A" hoops
./gaelic_football --create-club-profile valley.profile "Fictional Valley" "#9B2F40" "#F1D8A8" sash
./gaelic_football --club-profile harbour.profile --away-club-profile valley.profile
```

The pattern is optional and defaults to `plain`. Loading a profile starts a local
exhibition with the custom identity and kit. Profiles are not used for online play,
training, scripted fixtures, benchmarks, motion baking, model dumps, or recordings;
competition and season records continue to use the game’s existing teams.

The versioned text format is `gaelic_club_profile_v2=1` with `name`, `primary`,
`trim`, and `pattern` fields. The loader accepts v1 files as `plain` and preserves
the destination profile if a load fails. Names and colors are validated; profiles
contain no logo, sponsor, or player-identity fields. `make test` covers validation,
legacy loading, pattern parsing, and independent file round-trips.

The pattern mask is applied over the existing atlas’s regions classified as primary
jersey fabric. The atlas packs multiple garment regions, so stripes may cross seams
or affect more than the torso. No graphics-backed human review has been completed;
these patterns are not yet visually accepted as authentic. Only use fictional club
identities and authorized assets.
