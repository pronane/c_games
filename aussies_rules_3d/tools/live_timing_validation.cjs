// Runner-side evidence validation. Never converts partial samples into a pass.
function validateTimingReport(report) {
  const phases = ['update', 'pose', 'renderSubmit', 'frameWork', 'rafInterval'];
  if (report?.schema !== 'afl-live-timing-v1' || report.players !== 36 || report.warmup !== 60 || report.samples?.length !== 180) throw new Error('Incomplete live timing evidence');
  for (const phase of phases) {
    if (report.samples.some(s => !Number.isFinite(s?.[phase]) || s[phase] < 0) ||
        !Number.isFinite(report.ms?.[phase]?.median) || !Number.isFinite(report.ms?.[phase]?.p95) ||
        report.ms[phase].median < 0 || report.ms[phase].p95 < 0) throw new Error(`Invalid live timing ${phase}`);
  }
  if (report.gpuMs !== null || report.settings?.seed !== 0x5eed5eed) throw new Error('Unexpected live timing configuration');
  return report;
}
module.exports = { validateTimingReport };
