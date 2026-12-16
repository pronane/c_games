import { describe, expect, it } from 'vitest';
import * as THREE from 'three';
import { BallTrace, BallTraceHistory } from '../src/render/ballTrace';

/**
 * The trail exists to make a 12-degree peel on a 5 m/s ball visible as a path rather
 * than a number (#694). What it has to get right is small: keep enough of the path to
 * read, drop the samples that are the same dot twice, and never draw a stale tail.
 */
describe('ball trace history', () => {
  it('keeps the path, oldest first', () => {
    const history = new BallTraceHistory(10, 0.01);
    history.push(0, 1, 0);
    history.push(0.5, 1, 0);
    history.push(1, 0.5, 0);
    expect(history.length).toBe(3);
    expect(history.points()).toEqual([0, 1, 0, 0.5, 1, 0, 1, 0.5, 0]);
  });

  it('drops a sample that has not moved a dot-width', () => {
    const history = new BallTraceHistory(10, 0.05);
    expect(history.push(0, 1, 0)).toBe(true);
    expect(history.push(0.01, 1, 0)).toBe(false);
    expect(history.push(0.06, 1, 0)).toBe(true);
    expect(history.length).toBe(2);
  });

  it('forgets the oldest dots rather than growing without bound', () => {
    const history = new BallTraceHistory(3, 0);
    for (let i = 0; i < 5; i++) history.push(i, 0, 0);
    expect(history.length).toBe(3);
    expect(history.points()).toEqual([2, 0, 0, 3, 0, 0, 4, 0, 0]);
  });

  it('ignores non-finite samples instead of poisoning the buffer', () => {
    const history = new BallTraceHistory(4, 0);
    expect(history.push(Number.NaN, 0, 0)).toBe(false);
    expect(history.push(0, 0, 0)).toBe(true);
    expect(history.points()).toEqual([0, 0, 0]);
  });

  it('rejects a capacity it cannot draw a path with', () => {
    expect(() => new BallTraceHistory(1, 0.1)).toThrow();
    expect(() => new BallTraceHistory(4, -1)).toThrow();
  });

  it('clears back to nothing, including the spacing anchor', () => {
    const history = new BallTraceHistory(4, 0.5);
    history.push(0, 0, 0);
    history.clear();
    expect(history.length).toBe(0);
    // A point 0.1 m away is accepted again: the cleared buffer has no last point.
    expect(history.push(0.1, 0, 0)).toBe(true);
  });
});

describe('ball trace drawing', () => {
  const trace = (capacity = 8) => {
    const scene = new THREE.Scene();
    return { scene, trace: new BallTrace(scene, { capacity, minSpacing: 0.01 }) };
  };

  it('draws exactly the dots it has kept', () => {
    const { trace: trail } = trace();
    trail.push({ x: 0, y: 1, z: 0 });
    trail.push({ x: 0.5, y: 1.2, z: 0 });
    trail.push({ x: 1, y: 0.2, z: 0 });
    expect(trail.length).toBe(3);
    expect(trail.points.geometry.drawRange.count).toBe(3);
    // Float32 storage, so compare with a tolerance rather than to the bit.
    const attribute = trail.points.geometry.getAttribute('position');
    expect(attribute.getX(2)).toBeCloseTo(1, 6);
    expect(attribute.getY(2)).toBeCloseTo(0.2, 6);
    expect(attribute.getZ(2)).toBe(0);
  });

  it('adds itself to the scene and takes itself out again', () => {
    const { scene, trace: trail } = trace();
    expect(scene.children).toContain(trail.points);
    trail.dispose();
    expect(scene.children).not.toContain(trail.points);
  });

  it('starts empty: no dots, nothing drawn', () => {
    const { trace: trail } = trace();
    expect(trail.length).toBe(0);
    expect(trail.points.geometry.drawRange.count).toBe(0);
    expect(trail.push({ x: 0, y: 0, z: 0 })).toBe(true);
  });
});
