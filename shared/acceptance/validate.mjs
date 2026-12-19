#!/usr/bin/env node
/**
 * #1007 slice 1 — fail-closed validator for the shared acceptance schemas.
 *
 * Validates scenario artifacts against shared/acceptance/schema:
 *   - <out>/suite.summary.json          -> result.schema.json#ScenarioSuiteSummary
 *   - <out>/<fixture>.summary.json      -> result.schema.json#FixtureSummary
 *   - <out>/<fixture>.telemetry.jsonl   -> telemetry.schema.json (every line)
 *
 * Zero dependencies: implements the JSON-Schema subset the schemas use
 * (type, required, properties, additionalProperties, items, enum, const,
 * pattern, minimum, maximum, minItems, oneOf, $ref into #/definitions).
 *
 * Exit codes: 0 valid, 2 invalid/missing (fail closed), 3 usage.
 */
import fs from 'node:fs';
import path from 'node:path';

function fail(msg) {
  console.error(`acceptance-schema: ${msg}`);
  process.exit(2);
}

// ------------------------------------------------------------ mini validator
function resolveRef(root, ref) {
  const m = /^#\/definitions\/(.+)$/.exec(ref);
  if (!m) fail(`unsupported $ref ${ref}`);
  return root.definitions[m[1]];
}

function validate(schema, root, value, where) {
  const errs = [];
  walk(schema, root, value, where, errs);
  return errs;
}

function walk(schema, root, value, where, errs) {
  if (schema.oneOf) {
    const all = schema.oneOf.map((s) => validate(s, root, value, where));
    if (!all.some((e) => e.length === 0)) errs.push(`${where}: no oneOf branch matched`);
    return;
  }
  if (schema.$ref) return walk(resolveRef(root, schema.$ref), root, value, where, errs);
  if (schema.const !== undefined) {
    if (value !== schema.const) errs.push(`${where}: expected const ${JSON.stringify(schema.const)}`);
    return;
  }
  if (schema.enum) {
    if (!schema.enum.includes(value)) errs.push(`${where}: ${JSON.stringify(value)} not in enum`);
    return;
  }
  const t = schema.type;
  const types = Array.isArray(t) ? t : t ? [t] : [];
  const actual = value === null ? 'null' : Array.isArray(value) ? 'array' : typeof value;
  const numbery = (x) => x === 'number' || x === 'integer';
  if (types.length && !types.some((x) => (x === 'number' && actual === 'number') || x === actual ||
      (x === 'integer' && actual === 'number' && Number.isInteger(value)))) {
    errs.push(`${where}: type ${actual} not in ${JSON.stringify(types)}`);
    return;
  }
  if (numbery(types[0]) || actual === 'number') {
    if (schema.minimum !== undefined && value < schema.minimum) errs.push(`${where}: ${value} < minimum`);
    if (schema.maximum !== undefined && value > schema.maximum) errs.push(`${where}: ${value} > maximum`);
  }
  if (actual === 'string') {
    if (schema.pattern && !new RegExp(schema.pattern).test(value)) errs.push(`${where}: pattern ${schema.pattern} failed`);
    if (schema.minLength !== undefined && value.length < schema.minLength) errs.push(`${where}: string too short`);
  }
  if (actual === 'array') {
    if (schema.minItems !== undefined && value.length < schema.minItems) errs.push(`${where}: array too short`);
    if (schema.items) value.forEach((v, i) => walk(schema.items, root, v, `${where}[${i}]`, errs));
  }
  if (actual === 'object') {
    for (const k of schema.required ?? []) {
      if (!(k in value)) errs.push(`${where}: missing required "${k}"`);
    }
    if (schema.properties) {
      for (const [k, v] of Object.entries(value)) {
        if (schema.properties[k]) walk(schema.properties[k], root, v, `${where}.${k}`, errs);
        else if (schema.additionalProperties === false) errs.push(`${where}: unexpected property "${k}"`);
        else if (schema.additionalProperties && typeof schema.additionalProperties === 'object') {
          walk(schema.additionalProperties, root, v, `${where}.${k}`, errs);
        }
      }
    } else if (schema.additionalProperties && typeof schema.additionalProperties === 'object') {
      for (const [k, v] of Object.entries(value)) walk(schema.additionalProperties, root, v, `${where}.${k}`, errs);
    }
  }
}

// ----------------------------------------------------------------- CLI
const outDir = process.argv[2] ?? 'scenario-artifacts';
if (!fs.existsSync(outDir)) {
  console.error(`usage: node shared/acceptance/validate.mjs <artifacts-dir> (got ${outDir})`);
  process.exit(3);
}
const here = path.dirname(new URL(import.meta.url).pathname);
const resultSchema = JSON.parse(fs.readFileSync(path.join(here, 'schema/result.schema.json'), 'utf8'));
const telemetrySchema = JSON.parse(fs.readFileSync(path.join(here, 'schema/telemetry.schema.json'), 'utf8'));

let errors = 0;
const check = (schema, root, value, where) => {
  for (const e of validate(schema, root, value, where)) {
    console.error(`acceptance-schema: ${e}`);
    errors++;
  }
};

const suiteSchema = resultSchema.definitions.ScenarioSuiteSummary;
const fixtureSchema = resultSchema.definitions.FixtureSummary;

const suitePath = path.join(outDir, 'suite.summary.json');
if (!fs.existsSync(suitePath)) fail(`missing ${suitePath}`);
check(suiteSchema, resultSchema, JSON.parse(fs.readFileSync(suitePath, 'utf8')), 'suite.summary.json');

for (const f of fs.readdirSync(outDir).sort()) {
  if (f.endsWith('.summary.json') && f !== 'suite.summary.json') {
    check(fixtureSchema, resultSchema, JSON.parse(fs.readFileSync(path.join(outDir, f), 'utf8')), f);
  }
  if (f.endsWith('.telemetry.jsonl')) {
    const lines = fs.readFileSync(path.join(outDir, f), 'utf8').split('\n').filter(Boolean);
    lines.forEach((l, i) => {
      let rec;
      try { rec = JSON.parse(l); } catch { console.error(`acceptance-schema: ${f}:${i + 1} invalid JSON`); errors++; return; }
      check(telemetrySchema, telemetrySchema, rec, `${f}:${i + 1}`);
    });
    if (lines.length === 0) { console.error(`acceptance-schema: ${f} is empty`); errors++; }
  }
}

if (errors) fail(`${errors} schema violation(s)`);
console.log(`acceptance-schema: ok (${outDir} matches shared/acceptance/schema)`);
