import { useState } from 'react';
import { vimGolfRoute } from '../router';
import { formatRatio, OUTCOMES, outcomeNames, scoreRatio, type Outcome } from '../utils/vimgolf';

export function VimGolfPage() {
  const data = vimGolfRoute.useLoaderData();
  const [filter, setFilter] = useState<Outcome | number | null>(null);
  const [query, setQuery] = useState('');
  const [order, setOrder] = useState('lowest');
  if (!data) return (
    <>
      <h1>VimGolf</h1>
      <p>The latest comparison is unavailable.</p>
    </>
  );

  const { total, outcomes, bands, compared, matched, withinTwo } = data;
  const stats = [
    ['Challenges scored', `${outcomes.Scored} / ${total}`],
    ['Median vs. best', formatRatio(data.median)],
    ['Matched best', matched],
    ['Within 2× best', withinTwo],
  ];
  const needle = query.trim().toLowerCase();
  const rows = data.challenges.filter(row =>
    (filter === null || row.outcome === filter || row.band === filter) &&
    (row.title.toLowerCase().includes(needle) || row.id.toLowerCase().includes(needle))
  ).sort((a, b) => {
    if (order === 'title') return a.title.localeCompare(b.title);
    const x = scoreRatio(a), y = scoreRatio(b);
    if (x === undefined || y === undefined) return Number(x === undefined) - Number(y === undefined);
    return order === 'lowest' ? x - y : y - x;
  });

  function bar(key: Outcome | number, label: string, count: number, denominator: number) {
    const active = filter === key;
    return (
      <button type="button" key={key} aria-pressed={active} aria-controls="challenges" disabled={!count}
        onClick={() => setFilter(active ? null : key)}
        className={`grid w-full grid-cols-[9rem_1fr_2.2rem] gap-2 items-center px-2 py-1.5 rounded text-sm text-left
          cursor-pointer hover:bg-blue-50 disabled:cursor-default disabled:text-muted disabled:hover:bg-transparent
          ${active ? 'bg-blue-50 font-semibold text-blue-800 ring-1 ring-brand' : ''}`}>
        <span>{label}</span>
        <span className="bg-gray-100 h-2.5 rounded-sm">
          {count > 0 && <span className="block h-full min-w-px bg-brand rounded-sm" style={{ width: `${100 * count / denominator}%` }} />}
        </span>
        <span className="text-right font-semibold tabular-nums">{count}</span>
      </button>
    );
  }

  return (
    <>
      <h1>VimGolf</h1>
      <p className="text-[#555]">Vimficiency’s keystroke count compared with the best score on each challenge</p>
      {data.generated && (
        <p className="mt-2 text-sm text-[#666]">
          {new Date(data.generated).toLocaleDateString(undefined, { dateStyle: 'medium' })} ·{' '}
          <a className="link-brand" href={data.runUrl}>CI run for {data.commit?.slice(0, 8)}</a>
        </p>
      )}

      <dl className="card grid grid-cols-2 sm:grid-cols-4 gap-y-5 my-6 py-5 text-center">
        {stats.map(([label, value]) => (
          <div key={label} className="flex flex-col-reverse">
            <dt className="text-sm text-[#555]">{label}</dt>
            <dd className="text-2xl font-extrabold tabular-nums">{value}</dd>
          </div>
        ))}
      </dl>

      <p className="text-sm text-[#555] mb-2">Select a bar to filter the challenges below.</p>
      <div className="grid md:grid-cols-2 gap-4">
        <section className="card p-4">
          <h2 className="mb-0 text-lg">Keystrokes vs. best</h2>
          <p className="mb-3 text-sm text-[#666]">{compared} challenges with both scores · Lower is better</p>
          {bands.map(({ label, count }, i) => bar(i, label, count, compared))}
        </section>
        <section className="card p-4">
          <h2 className="mb-0 text-lg">Search outcomes</h2>
          <p className="mb-3 text-sm text-[#666]">All {total} challenges · {data.deadlineMs.toLocaleString()} ms search budget each</p>
          {outcomeNames.map(key => bar(key, OUTCOMES[key], outcomes[key], total))}
        </section>
      </div>
      <p className="text-sm text-[#555] mt-4 mx-auto max-w-3xl">
        Vimficiency counts keys using its Neovim model. The count includes a final <code>ZZ</code>, which the
        sequences below leave out, and allows any final cursor position.
        These sequences haven’t been verified by replaying them in Vim.
      </p>

      <section id="challenges" className="mt-9">
        <h2>Challenges</h2>
        <div className="flex flex-wrap gap-3 items-center mb-3 text-sm">
          <input type="search" value={query} onChange={e => setQuery(e.target.value)}
            placeholder="Search challenges" aria-label="Search challenges" className="card px-3 py-2 grow min-w-0 max-sm:w-full" />
          <select aria-label="Order challenges" value={order} onChange={e => setOrder(e.target.value)} className="card px-3 py-2">
            <option value="lowest">Lowest ratio first</option>
            <option value="highest">Highest ratio first</option>
            <option value="title">Title A–Z</option>
          </select>
          {filter !== null && (
            <button type="button" onClick={() => setFilter(null)} aria-label="Clear filter" className="explore-btn">
              {typeof filter === 'number' ? bands[filter]?.label : OUTCOMES[filter]} ×
            </button>
          )}
          <span role="status">{rows.length} of {total}</span>
        </div>
        <div className="card overflow-x-auto">
          <table className="w-full text-sm text-left tabular-nums max-sm:block">
            <thead className="bg-gray-50 text-[#555] max-sm:sr-only">
              <tr>
                <th className="p-3">Challenge</th>
                <th className="p-3 text-right">Best</th>
                <th className="p-3 text-right">Vimficiency</th>
                <th className="p-3 text-right">Ratio</th>
                <th className="p-3">Outcome</th>
              </tr>
            </thead>
            <tbody className="max-sm:block">
              {rows.map(row => (
                <tr key={row.id} className="border-t border-border-light hover:bg-gray-50 max-sm:grid max-sm:grid-cols-3">
                  <td className="p-3 min-w-44 max-w-md wrap-anywhere max-sm:col-span-3">
                    <a className="link-brand" href={`https://www.vimgolf.com/challenges/${row.id}`}>{row.title}</a>
                    {row.sequence && (
                      <details className="mt-1">
                        <summary className="cursor-pointer text-xs text-[#666]">Sequence</summary>
                        <code className="block mt-1 p-2 max-h-60 overflow-y-auto rounded bg-gray-100 text-xs break-all">{row.sequence}</code>
                      </details>
                    )}
                  </td>
                  <MetricCell label="Best" value={row.best} />
                  <MetricCell label="Vimficiency" value={row.keys} />
                  <MetricCell label="Ratio" value={formatRatio(scoreRatio(row))} />
                  <td className="p-3 min-w-32 max-w-xs wrap-anywhere max-sm:col-span-3">
                    {OUTCOMES[row.outcome]}
                    {row.detail && <span className="block text-xs text-[#666]">{row.detail}</span>}
                  </td>
                </tr>
              ))}
            </tbody>
          </table>
          {!rows.length && <p className="p-6 text-[#555]">No challenges match these filters.</p>}
        </div>
      </section>
    </>
  );
}

function MetricCell({ label, value }: { label: string; value: string | number | undefined }) {
  return (
    <td data-label={label} className="px-3 sm:py-3 sm:text-right max-sm:before:block max-sm:before:text-xs
      max-sm:before:text-[#666] max-sm:before:content-[attr(data-label)]">
      {value ?? '—'}
    </td>
  );
}
