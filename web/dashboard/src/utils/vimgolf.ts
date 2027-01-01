export const OUTCOMES = {
  Scored: 'Scored',
  NoResult: 'No result',
  Unsupported: 'Unsupported',
  TooLarge: 'Too large',
  Missing: 'Missing input',
  Crashed: 'Crashed',
  TimedOut: 'Timed out',
};
export type Outcome = keyof typeof OUTCOMES;
export const outcomeNames = Object.keys(OUTCOMES) as Outcome[];

export interface Challenge {
  id: string;
  title: string;
  best?: number;
  keys?: number;
  sequence?: string;
  band?: number;
  outcome: Outcome;
  detail?: string;
}

export interface VimGolfData {
  commit?: string;
  generated?: number;
  runUrl?: string;
  deadlineMs: number;
  median?: number;
  bands: string[];
  challenges: Challenge[];
}

export function summarizeVimGolf(data: VimGolfData) {
  if (!Array.isArray(data.challenges) || !data.challenges.length || !Array.isArray(data.bands)
    || !data.bands.length || !data.bands.every(label => typeof label === 'string') || !positiveInteger(data.deadlineMs)) {
    throw new Error('Missing VimGolf challenges, score bands or deadline');
  }
  const outcomes = Object.fromEntries(outcomeNames.map(key => [key, 0])) as Record<Outcome, number>;
  const bands = data.bands.map(label => ({ label, count: 0 }));
  let compared = 0, matched = 0, withinTwo = 0;
  for (const row of data.challenges) {
    if (!row || typeof row.title !== 'string' || typeof row.id !== 'string' || !/^[a-zA-Z0-9]{24}$/.test(row.id)
      || (row.detail !== undefined && typeof row.detail !== 'string')
      || !outcomeNames.includes(row.outcome)
      || (row.outcome === 'Scored') !== (row.keys !== undefined)
      || (row.keys !== undefined && !positiveInteger(row.keys))
      || (row.sequence !== undefined && (typeof row.sequence !== 'string' || row.outcome !== 'Scored'))
      || (row.best !== undefined && !positiveInteger(row.best))) {
      throw new Error(`Invalid VimGolf challenge ${row?.id}`);
    }
    outcomes[row.outcome]++;
    if (row.best === undefined || row.keys === undefined) {
      if (row.band !== undefined) throw new Error(`Unexpected VimGolf score band for ${row.id}`);
      continue;
    }
    const band = row.band === undefined ? undefined : bands[row.band];
    if (!Number.isInteger(row.band) || !band) {
      throw new Error(`Invalid VimGolf score band for ${row.id}`);
    }
    band.count++;
    compared++;
    if (row.keys === row.best) matched++;
    if (row.keys <= 2 * row.best) withinTwo++;
  }
  if (compared ? !Number.isFinite(data.median) : data.median !== undefined) throw new Error('Invalid VimGolf median');
  return { ...data, total: data.challenges.length, outcomes, bands, compared, matched, withinTwo };
}

function positiveInteger(value: number) {
  return Number.isInteger(value) && value > 0;
}

export function scoreRatio(row: Challenge) {
  return row.keys !== undefined && row.best !== undefined ? row.keys / row.best : undefined;
}

export function formatRatio(ratio: number | undefined) {
  return ratio === undefined ? '—' : `${ratio.toFixed(2)}×`;
}
