/** Bounded source log evidence; never filters or changes framing-gate inputs. */
export function framingEvidence(text) {
  const rows = text.split(/\r?\n/).filter(s => /AB_CAMSTAT|AB_PLAY|AB_CAM_INVALID/.test(s));
  return { totalLines: rows.length, truncated: rows.length > 80,
    lines: rows.slice(0, 80).map(s => s.slice(0, 2400)) };
}
