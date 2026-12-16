// SPDX-License-Identifier: GPL-3.0-or-later
// Exact display formats (scene-bindings-conditions-timeline-v1 §"Permitted text formats"):
// durations as H:MM:SS (whole seconds truncate, hours do not wrap); points and percent
// with 0 decimals, rounded half-to-even. All arithmetic is bigint, never floating point.

// H:MM:SS of a nonnegative millisecond count.
export function formatDuration(ms: bigint): string {
  const seconds = ms / 1000n;
  const hours = seconds / 3600n;
  const minutes = (seconds / 60n) % 60n;
  const rest = seconds % 60n;
  return `${hours}:${String(minutes).padStart(2, '0')}:${String(rest).padStart(2, '0')}`;
}

// numerator / denominator rounded half-to-even, for numerator >= 0 and denominator > 0.
export function roundHalfEven(numerator: bigint, denominator: bigint): bigint {
  const quotient = numerator / denominator;
  const twiceRest = 2n * (numerator % denominator);
  if (twiceRest > denominator || (twiceRest === denominator && quotient % 2n === 1n))
    return quotient + 1n;
  return quotient;
}

// The exact ratio earned / span as a whole percentage, e.g. `50%`.
export function formatPercent(earned: bigint, span: bigint): string {
  return `${roundHalfEven(earned * 100n, span)}%`;
}

// Micro-points as whole points (micro / 1,000,000), e.g. `750`.
export function formatPoints(micro: bigint): string {
  return String(roundHalfEven(micro, 1_000_000n));
}
