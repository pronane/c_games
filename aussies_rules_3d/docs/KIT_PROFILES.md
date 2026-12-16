# Fictional club guernsey profiles

The match selector uses fictional club identities and generic color palettes. The
settings panel can create and save additional profiles in browser local storage; each
entry carries a unique name, `primary`, `secondary`, and `pattern` value used to paint
its sleeveless guernsey procedurally at runtime. Supported patterns are `solid`,
`vstripes`, `hstripes`, and `sash`; the texture also paints collar lacing and a
high-contrast squad number. The home and away selections are independent. Custom
profiles are validated and capped at 24 per browser; there is no logo or player identity field.

The procedural canvas and chest/back UV projection are covered by
`tests/guernsey.spec.ts` and `tests/jerseyUvs.spec.ts`. Those tests verify geometry
and UV math, not the final appearance on every player pose or at stadium distance.
The textures remain generic and contain no real club crests, sponsors, or player
likenesses. A graphics-backed human review is still required before claiming the
patterns look authentic on the shipped models.
