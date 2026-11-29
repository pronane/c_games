// Capture wall-clock budget is independent of simulation/playback cadence.
function captureBudget(total = 220000, stall = 60000) {
  if (!Number.isInteger(total) || total < 1000 || total > 840000) throw new Error('Invalid capture timeout');
  if (!Number.isInteger(stall) || stall < 1000 || stall > total) throw new Error('Invalid capture stall timeout');
  return { total, stall };
}
function deadlineReason(now, started, lastProgress, budget) {
  if (now - started >= budget.total) return 'CAPTURE_TOTAL_TIMEOUT';
  if (now - lastProgress >= budget.stall) return 'CAPTURE_STALLED';
  return null;
}
module.exports = { captureBudget, deadlineReason };
