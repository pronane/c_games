// Per-game relay settings. Pick ids must match what each client sends in {t:'pick'}.
const path = require('path');

const root = path.join(__dirname, '..', '..', '..');

const hdFighter = {
  name: 'hd-fighter',
  // The six originals plus the Padel Wars trio imported by
  // HD_Fighter/tools/import_padel_fighters.py — a pick the server rejects never reaches the fight.
  picks: ['kairo', 'lyra', 'naomi', 'brutus', 'void', 'zap', 'mike', 'daragh', 'dec'],
  pickLabel: 'fighter',
  inputKeys: [
    'left', 'right', 'up', 'down', 'jump',
    'lp', 'hp', 'lk', 'hk', 'block', 'throw',
    'special1', 'special2', 'super',
  ],
  histMax: 6400, // a little over a 99 s round at 60 Hz
};

// Picks are the index into the character grid ("0".."6"). Bits: see egyptian_fighter/src/online.c.
const egyptianFighter = {
  name: 'egyptian-fighter',
  picks: ['0', '1', '2', '3', '4', '5', '6'],
  pickLabel: 'fighter',
  inputKeys: ['left', 'right', 'up', 'down', 'punch', 'kick', 'special1', 'special2', 'block', 'throw', 'taunt'],
  histMax: 6400,
};

// Picks are "<character>:<track>" so both players agree on the track; slot 0's track is used.
// Bits: see TurboTumble64/src/online.c (5-bit steer + buttons).
const turboTumble = {
  name: 'turbotumble64',
  picks: null,
  pickLabel: 'racer',
  inputKeys: [],
  histMax: 60 * 60 * 6, // six minutes of race
};

const hurling3d = {
  name: 'hurling-3d',
  picks: ['0', '1', '2', '3'],
  pickLabel: 'county',
  inputKeys: [
    'up', 'down', 'left', 'right', 'sprint', 'handpass', 'kick', 'kick_low',
    'kick_long', 'solo', 'pickup', 'tackle', 'jockey', 'switch', 'high_field', 'special',
  ],
  histMax: 60 * 60 * 12,
};

const gaelicFootball3d = {
  name: 'gaelic-football-3d',
  picks: ['0', '1', '2', '3'],
  pickLabel: 'county',
  inputKeys: [
    'up', 'down', 'left', 'right', 'sprint', 'handpass', 'kick', 'kick_low',
    'kick_long', 'solo', 'pickup', 'tackle', 'jockey', 'switch', 'high_field', 'special',
  ],
  histMax: 60 * 60 * 12,
};

// Arena FC is a different kind of game: its authoritative server is the .NET program in arena-fc/Server,
// not a lockstep relay. The hub serves its browser build and proxies /arena/ws to that server.
// Opt-in: set ARENA_BACKEND (e.g. ws://127.0.0.1:7777) so existing deployments keep their exact routes.
// Two modes. ARENA_BACKEND=ws://... proxies to the .NET server. ARENA_NATIVE=1 runs the server in this
// process (arena/server.js, a Node port of the browser edition's match), so no .NET is needed at all.
const arenaWeb = [{ route: '/', dir: process.env.ARENA_WEB_DIR || path.join(root, 'arena-fc', 'build', 'web') }];
const arenaFc = process.env.ARENA_BACKEND ? {
  path: '/arena',
  name: 'arena-fc',
  proxy: { target: process.env.ARENA_BACKEND, wsPath: '/ws' },
  static: arenaWeb,
} : (process.env.ARENA_NATIVE === '1' ? {
  path: '/arena',
  name: 'arena-fc',
  native: { wsPath: '/ws' },
  static: arenaWeb,
} : null);

const hubGames = [
  {
    path: '/',
    game: hdFighter,
    static: [
      { route: '/', dir: path.join(root, 'HD_Fighter', 'multiplayer', 'public') },
      { route: '/assets', dir: path.join(root, 'HD_Fighter', 'assets_hd') },
    ],
  },
  { path: '/egyptian', game: egyptianFighter, static: [{ route: '/', dir: path.join(root, 'shared', 'netplay', 'server', 'egyptian-public') }] },
  { path: '/turbo', game: turboTumble, static: [{ route: '/', dir: require('path').join(require('path').join(__dirname, '..', '..', '..'), 'shared', 'netplay', 'server', 'turbo-public') }] },
  { path: '/hurling', game: hurling3d, static: [] },
  { path: '/gaelic', game: gaelicFootball3d, static: [] },
].concat(arenaFc ? [arenaFc] : []);

module.exports = { hdFighter, egyptianFighter, turboTumble, hurling3d, gaelicFootball3d, hubGames };
