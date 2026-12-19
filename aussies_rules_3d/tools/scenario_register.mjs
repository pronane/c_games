/**
 * #924: registers the raw-text loader hooks (scenario_raw_hooks.mjs) so the
 * scenario CLI can import the Vite-style `*.txt?raw` imports of the game sim.
 * Usage: node --import tsx --import ./tools/scenario_register.mjs tools/scenario_runner.ts
 */
import { register } from 'node:module';

register('./scenario_raw_hooks.mjs', import.meta.url);
