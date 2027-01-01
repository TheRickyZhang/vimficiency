import { expect, test } from 'bun:test';
import { formatRatio, scoreRatio, summarizeVimGolf, type VimGolfData } from '../src/utils/vimgolf';

const data: VimGolfData = {
  deadlineMs: 2000,
  bands: ['Below best', 'Matched best', 'Over 1 to 2×', 'Over 2×'],
  median: 1.5,
  challenges: [
    { title: 'Tie', id: '1'.repeat(24), best: 4, keys: 4, sequence: 'JJ', band: 1, outcome: 'Scored' },
    { title: 'Fewer', id: '2'.repeat(24), best: 8, keys: 7, band: 0, outcome: 'Scored' },
    { title: 'Double', id: '3'.repeat(24), best: 7, keys: 14, band: 2, outcome: 'Scored' },
    { title: 'Long', id: '4'.repeat(24), best: 3, keys: 12, band: 3, outcome: 'Scored' },
    { title: 'No best', id: '5'.repeat(24), keys: 5, outcome: 'Scored' },
    { title: 'No input', id: '6'.repeat(24), best: 9, outcome: 'Missing' },
    { title: 'No sequence', id: '7'.repeat(24), best: 9, outcome: 'NoResult', detail: 'deadline' },
  ],
};

test('only challenges with both scores contribute to ratios', () => {
  const summary = summarizeVimGolf(data);
  expect(summary.total).toBe(7);
  expect(summary.outcomes).toMatchObject({ Scored: 5, Missing: 1, NoResult: 1, TimedOut: 0 });
  expect(summary.compared).toBe(4);
  expect(summary.matched).toBe(1);
  expect(summary.withinTwo).toBe(3);
  expect(summary.bands.map(band => band.count)).toEqual([1, 1, 1, 1]);
  expect(summary.challenges.map(row => formatRatio(scoreRatio(row))))
    .toEqual(['1.00×', '0.88×', '2.00×', '4.00×', '—', '—', '—']);
});

test('unscored challenges remain visible without a median', () => {
  const summary = summarizeVimGolf({ ...data, median: undefined, challenges: data.challenges.slice(5) });
  expect(summary.total).toBe(2);
  expect(summary.compared).toBe(0);
  expect(formatRatio(summary.median)).toBe('—');
});

test('empty and inconsistent snapshots fail explicitly', () => {
  expect(() => summarizeVimGolf({ ...data, challenges: [] })).toThrow('Missing VimGolf');
  expect(() => summarizeVimGolf({ ...data, median: undefined })).toThrow('median');
  expect(() => summarizeVimGolf({ ...data, bands: ['Below best'] })).toThrow('score band');
  expect(() => summarizeVimGolf({ ...data, challenges: [{ ...data.challenges[0]!, keys: undefined }] }))
    .toThrow('Invalid VimGolf challenge');
  expect(() => summarizeVimGolf({ ...data, challenges: [{ ...data.challenges[5]!, sequence: 'JJ' }] }))
    .toThrow('Invalid VimGolf challenge');
});
