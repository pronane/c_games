#!/usr/bin/env node
/**
 * Zero-dependency manifest validator for #1030 match recordings.
 *
 * Validates a manifest against shared/acceptance/schema/capture.schema.json
 * (using the JSON-Schema keywords present in that file: type, required, properties,
 * items, minItems, minimum, maximum, minLength, pattern, enum) AND enforces the
 * #1030 recording truthfulness contract:
 *  - complete === true iff missing[] is empty; partial/failure manifests have complete:false, missing non-empty;
 *  - humanReview is always "pending" and humanReviewApproved is always false (#708 / #1030 human approval boundary);
 *  - continuousUnedited === true (original MP4 is the source evidence);
 *  - decode accounting is consistent (decodedFrames, uniqueFrames, duplicateFrames);
 *  - requireComplete (--complete / {requireComplete:true}) additionally requires full sim ticks, full decoded
 *    frame count, 64-hex simTraceSha256/eventTraceSha256 and non-empty assetHashes.
 *
 * Usage:
 *   node shared/acceptance/validate_capture_manifest.mjs [--complete] <manifest.json> [...]
 */
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const HERE = path.dirname(fileURLToPath(import.meta.url));
export const DEFAULT_CAPTURE_SCHEMA_PATH = path.join(HERE, 'schema', 'capture.schema.json');

export function loadCaptureSchema(schemaPath = DEFAULT_CAPTURE_SCHEMA_PATH) {
  return JSON.parse(fs.readFileSync(schemaPath, 'utf8'));
}

function isInteger(v) {
  return typeof v === 'number' && Number.isInteger(v);
}

function checkType(v, typeName) {
  if (typeName === 'null') return v === null;
  if (typeName === 'object') return v !== null && typeof v === 'object' && !Array.isArray(v);
  if (typeName === 'array') return Array.isArray(v);
  if (typeName === 'integer') return isInteger(v);
  if (typeName === 'number') return typeof v === 'number' && Number.isFinite(v);
  if (typeName === 'string') return typeof v === 'string';
  if (typeName === 'boolean') return typeof v === 'boolean';
  return true;
}

function validateSchemaNode(value, node, where, errors) {
  if (!node || typeof node !== 'object') return;
  if (node.type !== undefined) {
    const types = Array.isArray(node.type) ? node.type : [node.type];
    if (!types.some(t => checkType(value, t))) {
      errors.push(`${where}: expected type ${types.join('|')}, got ${value === null ? 'null' : Array.isArray(value) ? 'array' : typeof value}`);
      return; // further checks are meaningless on wrong type
    }
  }
  if (node.enum && !node.enum.some(e => JSON.stringify(e) === JSON.stringify(value))) {
    errors.push(`${where}: value ${JSON.stringify(value)} not in enum ${JSON.stringify(node.enum)}`);
  }
  if (typeof value === 'string') {
    if (node.minLength !== undefined && value.length < node.minLength) {
      errors.push(`${where}: string shorter than minLength ${node.minLength}`);
    }
    if (node.pattern !== undefined) {
      const re = new RegExp(node.pattern);
      if (!re.test(value)) errors.push(`${where}: string ${JSON.stringify(value)} fails pattern ${node.pattern}`);
    }
  }
  if (typeof value === 'number' && Number.isFinite(value)) {
    if (node.minimum !== undefined && value < node.minimum) errors.push(`${where}: ${value} < minimum ${node.minimum}`);
    if (node.maximum !== undefined && value > node.maximum) errors.push(`${where}: ${value} > maximum ${node.maximum}`);
  }
  if (Array.isArray(value)) {
    if (node.minItems !== undefined && value.length < node.minItems) {
      errors.push(`${where}: array has ${value.length} items, minItems ${node.minItems}`);
    }
    if (node.items) value.forEach((el, i) => validateSchemaNode(el, node.items, `${where}[${i}]`, errors));
  }
  if (value !== null && typeof value === 'object' && !Array.isArray(value)) {
    if (Array.isArray(node.required)) {
      for (const k of node.required) {
        if (!Object.prototype.hasOwnProperty.call(value, k) || value[k] === undefined) {
          errors.push(`${where}: missing required property '${k}'`);
        }
      }
    }
    if (node.properties) {
      for (const [k, sub] of Object.entries(node.properties)) {
        if (Object.prototype.hasOwnProperty.call(value, k) && value[k] !== undefined) {
          validateSchemaNode(value[k], sub, `${where}.${k}`, errors);
        }
      }
    }
  }
}

export function validateCaptureManifest(m, opts = {}) {
  const { requireComplete = false, schema = loadCaptureSchema() } = opts;
  const errors = [];
  validateSchemaNode(m, schema, 'manifest', errors);
  if (!m || typeof m !== 'object' || Array.isArray(m)) return { ok: false, errors };

  const H64 = /^[0-9a-f]{64}$/;

  // Hard truthfulness invariants (apply on complete and partial manifests alike).
  if (m.humanReview !== 'pending') errors.push(`humanReview must be 'pending' (got ${JSON.stringify(m.humanReview)})`);
  if (m.humanReviewApproved !== false) errors.push('humanReviewApproved must be false (human approval is never granted by tooling)');
  if (m.human_visual_approval === true) errors.push('human_visual_approval must not be true');
  if (m.continuousUnedited !== true) errors.push('continuousUnedited must be true (original MP4 is source evidence)');
  if (typeof m.complete !== 'boolean') errors.push('complete must be a boolean');
  if (Array.isArray(m.missing)) {
    if (m.complete === true && m.missing.length !== 0) errors.push(`complete:true requires missing[] empty (got ${m.missing.length} entries)`);
    if (m.complete === false && m.missing.length === 0) errors.push('complete:false requires non-empty missing[] explaining what failed');
  }

  for (const k of ['simTicks', 'requestedSimTicks', 'decodedFrames', 'capturedFrames', 'expectedEncodedFrames', 'uniqueFrames', 'duplicateFrames', 'ticksPerFrame', 'simHz']) {
    if (m[k] !== undefined && (!isInteger(m[k]) || m[k] < 0)) errors.push(`${k} must be a non-negative integer (got ${JSON.stringify(m[k])})`);
  }
  if (isInteger(m.decodedFrames) && isInteger(m.uniqueFrames) && isInteger(m.duplicateFrames)) {
    if (m.uniqueFrames + m.duplicateFrames !== m.decodedFrames) {
      errors.push(`uniqueFrames (${m.uniqueFrames}) + duplicateFrames (${m.duplicateFrames}) != decodedFrames (${m.decodedFrames})`);
    }
  }
  if (m.seed !== undefined && (!isInteger(m.seed) || m.seed < 0)) errors.push('seed must be a non-negative integer');
  for (const k of ['durationSeconds', 'simulatedMatchSeconds', 'wallClockSeconds']) {
    if (m[k] !== undefined && (typeof m[k] !== 'number' || !Number.isFinite(m[k]) || m[k] < 0)) errors.push(`${k} must be a finite number >= 0`);
  }
  if (m.actualEncodedFps !== undefined && (typeof m.actualEncodedFps !== 'number' || !Number.isFinite(m.actualEncodedFps) || m.actualEncodedFps < 0)) {
    errors.push('actualEncodedFps must be a finite number >= 0');
  }
  if (m.assetHashes !== undefined) {
    if (!m.assetHashes || typeof m.assetHashes !== 'object' || Array.isArray(m.assetHashes)) errors.push('assetHashes must be an object');
  }

  if (requireComplete) {
    if (m.complete !== true) errors.push('requireComplete: complete must be true');
    if (m.simTicks !== m.requestedSimTicks || !(m.simTicks > 0)) {
      errors.push(`requireComplete: simTicks (${m.simTicks}) must equal requestedSimTicks (${m.requestedSimTicks}) and be > 0`);
    }
    if (!(m.capturedFrames > 0) || m.capturedFrames !== m.expectedEncodedFrames || m.decodedFrames !== m.capturedFrames) {
      errors.push(`requireComplete: expected ${m.expectedEncodedFrames}, captured ${m.capturedFrames}, decoded ${m.decodedFrames} must be equal and > 0`);
    }
    if (!(m.uniqueFrames > 0) || m.uniqueFrames > m.decodedFrames) {
      errors.push(`requireComplete: uniqueFrames (${m.uniqueFrames}) must be in (0, decodedFrames=${m.decodedFrames}]`);
    }
    if (m.pixelFormat !== 'yuv420p') errors.push(`requireComplete: pixelFormat must be 'yuv420p' (got ${JSON.stringify(m.pixelFormat)})`);
    for (const k of ['simTraceSha256', 'eventTraceSha256']) {
      if (typeof m[k] !== 'string' || !H64.test(m[k])) errors.push(`requireComplete: ${k} must be a 64-char lowercase hex sha256`);
    }
    if (!m.assetHashes || typeof m.assetHashes !== 'object' || Object.keys(m.assetHashes).length < 1) {
      errors.push('requireComplete: assetHashes must be non-empty');
    } else {
      for (const [ak, av] of Object.entries(m.assetHashes)) {
        if (typeof av !== 'string' || !H64.test(av)) errors.push(`assetHashes['${ak}'] must be a 64-char hex sha256`);
      }
    }
  }
  return { ok: errors.length === 0, errors };
}

// CLI
if (process.argv[1] && path.resolve(process.argv[1]) === path.resolve(fileURLToPath(import.meta.url))) {
  const args = process.argv.slice(2);
  const requireComplete = args.includes('--complete');
  const files = args.filter(a => a !== '--complete');
  if (files.length === 0) {
    console.error('usage: node validate_capture_manifest.mjs [--complete] <manifest.json> [...]');
    process.exit(2);
  }
  const schema = loadCaptureSchema();
  let bad = 0;
  for (const f of files) {
    try {
      const m = JSON.parse(fs.readFileSync(f, 'utf8'));
      const r = validateCaptureManifest(m, { requireComplete, schema });
      if (r.ok) console.log(`OK ${f}`);
      else { bad++; for (const e of r.errors) console.error(`FAIL ${f}: ${e}`); }
    } catch (err) {
      bad++;
      console.error(`FAIL ${f}: ${err && err.message ? err.message : String(err)}`);
    }
  }
  process.exit(bad ? 1 : 0);
}
