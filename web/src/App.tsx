import { useCallback, useEffect, useMemo, useRef, useState } from 'react';

interface Metrics {
  schema_version: number;
  generated_ms: number;
  mode: string;
  symbol: string;
  events_processed: number;
  malformed_rows: number;
  signals_generated: number;
  orders_submitted: number;
  risk_rejected: number;
  fills_this_run: number;
  latency_ns: { median: number; p99: number };
  position_btc: number;
  realized_pnl_usdt: number;
  unrealized_pnl_usdt: number;
  total_pnl_usdt: number;
  // Net (total_pnl_usdt) already has fees deducted. Gross and fees are
  // optional so older metrics files still validate, but when present the
  // dashboard shows the fee drag explicitly.
  fee_bps?: number;
  fees_usdt?: number;
  gross_pnl_usdt?: number;
  starting_cash_usdt: number;
  ending_cash_usdt: number;
  last_price: number;
  last_event_ms: number;
  trading_halted: boolean;
  runtime_error: string;
  audit_valid: boolean;
  audit_error: string;
  stage_timing_ns?: Record<string, StageStats>;
  spike_attribution?: SpikeRow[];
  // Cost-floor gate and fee-stack economics. All optional: older metrics
  // files do not carry them and the guard above ignores them.
  bps_gate_enabled?: boolean;
  bps_gate_blocked?: number;
  bps_current?: number;
  bps_min_observed?: number;
  bps_p50?: number;
  // Only present when the run reports it. The empty states fall back to a
  // phrasing without the edge number rather than inventing a value.
  bps_edge_bps?: number;
  fee_stack?: string;
  fee_stacked?: boolean;
  fee_unverified_layer?: boolean;
  fee_venue_counterfactual?: boolean;
  fee_venue_note?: string;
  data_source?: string;
  strategy?: string;
  ladder_levels?: number;
  // Safety counters and their limits. Optional so older metrics files and
  // runs with the filters disabled still validate.
  regime_filtered?: number;
  inventory_capped?: number;
  forced_flatten?: number;
  bps_gate_allowed?: number;
  regime_filter_enabled?: boolean;
  regime_min_move_bps?: number;
  regime_max_trend_bps?: number;
  max_inventory_notional_usdt?: number;
}

interface StageStats {
  total_ns: number;
  max_ns: number;
  mean_ns: number;
}

interface SpikeRow {
  sample_index: number;
  total_ns: number;
  market_update_ns: number;
  risk_checks_ns: number;
  signal_path_ns: number;
}

interface OrderRow {
  client_id: string;
  symbol: string;
  side: string;
  type: string;
  price: number;
  qty: number;
  status: string;
  filled_qty: number;
  avg_price: number;
  created_ms: number;
  updated_ms: number;
}

interface FillRow {
  client_id: string;
  qty: number;
  price: number;
  ts_ms: number;
}

interface AuditRow {
  seq: number;
  ts_ms: number;
  event: string;
  payload: Record<string, unknown>;
  hash: string;
}

interface DashboardData {
  metrics: Metrics | null;
  orders: OrderRow[];
  fills: FillRow[];
  audit: AuditRow[];
  latency: number[];
}

const emptyData: DashboardData = {
  metrics: null,
  orders: [],
  fills: [],
  audit: [],
  latency: [],
};

const base = import.meta.env.BASE_URL;

function jsonUrl(name: string): string {
  return `${base}${name}?v=${Date.now()}`;
}

async function fetchJson<T>(name: string): Promise<T> {
  const response = await fetch(jsonUrl(name), { cache: 'no-store' });
  if (!response.ok) {
    throw new Error(`${name} returned HTTP ${response.status}`);
  }
  return (await response.json()) as T;
}

function isMetrics(value: unknown): value is Metrics {
  if (typeof value !== 'object' || value === null) {
    return false;
  }
  const m = value as Partial<Metrics>;
  const numericFields: Array<keyof Metrics> = [
    'events_processed', 'orders_submitted', 'risk_rejected', 'fills_this_run',
    'position_btc', 'realized_pnl_usdt', 'unrealized_pnl_usdt', 'total_pnl_usdt',
    'last_price', 'generated_ms',
  ];
  return numericFields.every((key) => typeof m[key] === 'number' && Number.isFinite(m[key] as number)) &&
    typeof m.mode === 'string' && typeof m.symbol === 'string' &&
    typeof m.latency_ns === 'object' && m.latency_ns !== null &&
    typeof m.latency_ns.median === 'number' && typeof m.latency_ns.p99 === 'number';
}

function formatNumber(value: number | undefined, digits = 2): string {
  if (value === undefined || Number.isNaN(value)) {
    return '-';
  }
  return value.toLocaleString('en-US', {
    minimumFractionDigits: digits,
    maximumFractionDigits: digits,
  });
}

function formatTime(ms: number | undefined): string {
  if (ms === undefined || !Number.isFinite(ms)) {
    return '-';
  }
  return `${new Date(ms).toISOString().replace('T', ' ').slice(0, 23)} UTC`;
}

// Explains a zero-order run stopped by the cost-floor gate or the regime
// filter. Returns null when neither applied, so callers keep their wording.
function gatedEmptyText(m: Metrics | null): string | null {
  if (!m || m.orders_submitted !== 0) {
    return null;
  }
  const blocked = m.bps_gate_blocked ?? 0;
  const filtered = m.regime_filtered ?? 0;
  if (blocked <= 0 && filtered <= 0) {
    return null;
  }
  const reasons: string[] = [];
  if (blocked > 0) {
    const detail: string[] = [];
    if (m.fee_bps !== undefined) {
      detail.push(`${formatNumber(m.fee_bps, 1)} bps cost`);
    }
    if (m.bps_edge_bps !== undefined) {
      detail.push(`${formatNumber(m.bps_edge_bps, 1)} bps edge`);
    }
    const suffix = detail.length > 0 ? ` (${detail.join(' vs ')})` : '';
    reasons.push(`All ${blocked} signals blocked by the cost gate${suffix}`);
  }
  if (filtered > 0) {
    const limits = m.regime_min_move_bps !== undefined && m.regime_max_trend_bps !== undefined
      ? ` (minimum ${m.regime_min_move_bps} bps move, maximum ${m.regime_max_trend_bps} bps trend)`
      : '';
    reasons.push(`All ${filtered} signals filtered by the regime filter${limits}`);
  }
  return reasons.join('; ');
}

function percentile(values: number[], q: number): number {
  if (values.length === 0) {
    return 0;
  }
  const sorted = [...values].sort((a, b) => a - b);
  return sorted[Math.min(sorted.length - 1, Math.floor(q * (sorted.length - 1)))];
}

function LatencyChart({ samples }: { samples: number[] }) {
  if (samples.length === 0) {
    return <div className="empty">No latency samples</div>;
  }
  const p50 = percentile(samples, 0.5);
  const p99 = percentile(samples, 0.99);
  const max = Math.max(p99 * 1.5, p50 * 4, 100);
  const points = samples
    .map((raw, index) => {
      const value = Math.min(raw, max);
      const x = (index / Math.max(samples.length - 1, 1)) * 600;
      const y = 108 - (value / max) * 96;
      return `${x.toFixed(1)},${y.toFixed(1)}`;
    })
    .join(' ');
  const lineY = (value: number) => 108 - (Math.min(value, max) / max) * 96;
  return (
    <div>
      <svg viewBox="0 0 600 130" className="chart" role="img" aria-label="Latency samples in nanoseconds">
        <line x1="0" y1="108" x2="600" y2="108" className="axis" />
        <line x1="0" y1={lineY(p50)} x2="600" y2={lineY(p50)} className="guide" />
        <line x1="0" y1={lineY(p99)} x2="600" y2={lineY(p99)} className="guide-warn" />
        <polyline points={points} className="series" fill="none" />
        <text x="4" y="124" className="axis-label">sample index</text>
        <text x="596" y="124" className="axis-label" textAnchor="end">ns</text>
      </svg>
      <div className="legend">
        <span><i className="swatch series-swatch" /> latency</span>
        <span><i className="swatch guide-swatch" /> sample p50 {p50.toFixed(0)} ns</span>
        <span><i className="swatch warn-swatch" /> sample p99 {p99.toFixed(0)} ns</span>
        <span className="hint">Outliers above {max.toFixed(0)} ns are clipped for readability.</span>
        <span className="hint">Chart percentiles are computed from latency.json samples and can differ slightly from the tiles above, which use metrics.json.</span>
      </div>
    </div>
  );
}

function StageBreakdown({ metrics }: { metrics: Metrics | null }) {
  const stages = metrics?.stage_timing_ns;
  const spikes = metrics?.spike_attribution ?? [];
  if (!stages) {
    return <div className="empty">No stage timing in metrics.json yet</div>;
  }
  const names = ['market_update', 'risk_checks', 'signal_path'];
  const largest = names.reduce((best, name) =>
    (stages[name]?.max_ns ?? 0) > (stages[best]?.max_ns ?? 0) ? name : best, names[0]);
  const top = spikes[0];
  return (
    <div>
      <div className="legend">
        <span><i className="swatch series-swatch" /> largest max: {largest}</span>
        {top && <span className="hint">top spike {top.total_ns.toFixed(0)} ns at event sample {top.sample_index}</span>}
      </div>
      <table>
        <thead>
          <tr><th>Stage</th><th>Mean ns</th><th>Max ns</th><th>Total ns</th></tr>
        </thead>
        <tbody>
          {names.map((name) => (
            <tr key={name}>
              <td>{name}</td>
              <td>{formatNumber(stages[name]?.mean_ns ?? 0, 0)}</td>
              <td>{formatNumber(stages[name]?.max_ns ?? 0, 0)}</td>
              <td>{formatNumber(stages[name]?.total_ns ?? 0, 0)}</td>
            </tr>
          ))}
        </tbody>
      </table>
      {spikes.length > 0 && (
        <table>
          <thead>
            <tr><th>Sample</th><th>Total</th><th>Market</th><th>Risk</th><th>Signal</th></tr>
          </thead>
          <tbody>
            {spikes.slice(0, 5).map((row) => (
              <tr key={row.sample_index}>
                <td>{row.sample_index}</td>
                <td>{formatNumber(row.total_ns, 0)}</td>
                <td>{formatNumber(row.market_update_ns, 0)}</td>
                <td>{formatNumber(row.risk_checks_ns, 0)}</td>
                <td>{formatNumber(row.signal_path_ns, 0)}</td>
              </tr>
            ))}
          </tbody>
        </table>
      )}
    </div>
  );
}

function Tile({ label, value }: { label: string; value: string }) {
  return (
    <div>
      <span>{label}</span>
      <strong>{value}</strong>
    </div>
  );
}

function App() {
  const [data, setData] = useState<DashboardData>(emptyData);
  const [errors, setErrors] = useState<string[]>([]);
  const [loading, setLoading] = useState(true);
  const [updatedAt, setUpdatedAt] = useState(0);
  const [auditLimit, setAuditLimit] = useState(12);
  const [auditFilter, setAuditFilter] = useState('');
  const [tableLimit, setTableLimit] = useState(50);
  const dataRef = useRef<DashboardData>(emptyData);

  const refresh = useCallback(async () => {
    const names = ['metrics.json', 'orders.json', 'fills.json', 'audit.json', 'latency.json'];
    const results = await Promise.allSettled(names.map((name) => fetchJson<unknown>(name)));
    const next = { ...dataRef.current };
    const nextErrors: string[] = [];
    results.forEach((result, index) => {
      if (result.status === 'rejected') {
        nextErrors.push((result.reason as Error).message ?? names[index]);
        return;
      }
      const value = result.value;
      if (index === 0) {
        if (isMetrics(value)) {
          next.metrics = value;
        } else {
          nextErrors.push('metrics.json has an invalid schema');
        }
      } else if (Array.isArray(value)) {
        if (index === 1) next.orders = value as OrderRow[];
        if (index === 2) next.fills = value as FillRow[];
        if (index === 3) next.audit = value as AuditRow[];
        if (index === 4) next.latency = value as number[];
      } else {
        nextErrors.push(`${names[index]} must contain an array`);
      }
    });
    dataRef.current = next;
    setData(next);
    setErrors(nextErrors);
    setLoading(false);
    setUpdatedAt(Date.now());
  }, []);

  useEffect(() => {
    void refresh();
    const timer = window.setInterval(() => void refresh(), 2000);
    return () => window.clearInterval(timer);
  }, [refresh]);

  const m = data.metrics;
  const status = errors.length > 0 ? 'degraded' : m?.trading_halted ? 'halted' : 'running';
  const ordersShown = tableLimit > 0 ? data.orders.slice(0, tableLimit) : data.orders;
  const fillsShown = tableLimit > 0 ? data.fills.slice(0, tableLimit) : data.fills;
  const auditFiltered = useMemo(() => {
    const needle = auditFilter.trim().toLowerCase();
    let rows = [...data.audit].reverse();
    if (needle) {
      rows = rows.filter((row) =>
        row.event.toLowerCase().includes(needle) ||
        JSON.stringify(row.payload).toLowerCase().includes(needle));
    }
    return auditLimit > 0 ? rows.slice(0, auditLimit) : rows;
  }, [data.audit, auditFilter, auditLimit]);

  return (
    <div className="page">
      <header>
        <div>
          <h1>Meridian</h1>
          <p>Paper trading control panel</p>
        </div>
        <div className="header-actions">
          <div className="badges">
            <span className={`badge ${status === 'halted' ? 'danger' : status === 'degraded' ? 'warn' : ''}`}>
              {status}
            </span>
            <span className="badge">{m?.mode ?? 'unknown'}</span>
            <span className={`badge ${m?.audit_valid ? '' : 'warn'}`}>
              {m?.audit_valid ? 'audit ok' : 'audit check'}
            </span>
            {m && m.orders_submitted === 0 &&
              ((m.bps_gate_blocked ?? 0) > 0 || (m.regime_filtered ?? 0) > 0) ? (
              <span className="badge warn">gated</span>
            ) : null}
          </div>
          <button type="button" onClick={() => void refresh()}>Refresh</button>
          <span className="updated">{loading ? 'loading' : `updated ${formatTime(updatedAt)}`}</span>
        </div>
      </header>

      {errors.length > 0 ? (
        <div className="error">
          <strong>Partial data.</strong> {errors.join('; ')}
        </div>
      ) : null}
      {m?.runtime_error ? <div className="error">{m.runtime_error}</div> : null}

      <section className="metrics">
        <Tile label="Events" value={m ? m.events_processed.toLocaleString() : '-'} />
        <Tile label="Orders" value={m ? String(m.orders_submitted) : '-'} />
        <Tile label="Risk rejected" value={m ? String(m.risk_rejected) : '-'} />
        <Tile label="Fills" value={m ? String(m.fills_this_run) : '-'} />
        <Tile label="Median" value={m ? `${m.latency_ns.median} ns` : '-'} />
        <Tile label="p99" value={m ? `${m.latency_ns.p99} ns` : '-'} />
        <Tile label="Position BTC" value={formatNumber(m?.position_btc, 6)} />
        <Tile label="Realized PnL" value={formatNumber(m?.realized_pnl_usdt)} />
        <Tile label="Unrealized PnL" value={formatNumber(m?.unrealized_pnl_usdt)} />
        <Tile label="Total PnL (net)" value={formatNumber(m?.total_pnl_usdt)} />
        <Tile label="Gross PnL" value={formatNumber(m?.gross_pnl_usdt)} />
        <Tile
          label={m?.fee_bps !== undefined ? `Fees (${m.fee_bps} bps)` : 'Fees'}
          value={formatNumber(m?.fees_usdt)}
        />
        <Tile
          label="Gate blocked"
          value={m?.bps_gate_blocked !== undefined ? String(m.bps_gate_blocked) : '-'}
        />
        <Tile
          label="Cost bps"
          value={m?.bps_current !== undefined ? formatNumber(m.bps_current, 2) : '-'}
        />
        <Tile
          label="Fee stacked"
          value={m?.fee_stacked !== undefined ? (m.fee_stacked ? 'yes' : 'no') : '-'}
        />
        <Tile
          label="Regime filtered"
          value={m?.regime_filtered !== undefined ? String(m.regime_filtered) : '-'}
        />
        <Tile
          label="Inventory capped"
          value={m?.inventory_capped !== undefined ? String(m.inventory_capped) : '-'}
        />
        <Tile
          label="Forced flatten"
          value={m?.forced_flatten !== undefined ? String(m.forced_flatten) : '-'}
        />
        <Tile label="Symbol" value={m?.symbol ?? '-'} />
        <Tile label="Malformed" value={m ? String(m.malformed_rows) : '-'} />
        <Tile label="Cash USDT" value={formatNumber(m?.ending_cash_usdt)} />
        <Tile label="Last price" value={formatNumber(m?.last_price)} />
        <Tile label="Last event" value={formatTime(m?.last_event_ms)} />
        <Tile label="Audit error" value={m?.audit_error || '-'} />
      </section>

      {m?.fee_stack ? (
        <div className="hint" style={{ fontSize: 12, marginBottom: 16 }}>
          fee stack: {m.fee_stack}
          {m.fee_unverified_layer ? ' (warning: at least one layer is unverified)' : ''}
        </div>
      ) : null}

      {m?.regime_filter_enabled ? (
        <div className="hint" style={{ fontSize: 12, marginBottom: 16 }}>
          regime filter: min {m.regime_min_move_bps ?? '-'} bps move, max{' '}
          {m.regime_max_trend_bps ?? '-'} bps trend, inventory cap{' '}
          {m.max_inventory_notional_usdt ?? '-'} USDT
        </div>
      ) : null}

      {m?.fee_venue_counterfactual ? (
        <div
          className="badge warn"
          style={{ display: 'inline-block', marginBottom: 16 }}
          title={m.fee_venue_note ?? 'Fee venue does not match the replay tape'}
        >
          counterfactual fee venue
        </div>
      ) : null}
      {m?.fee_venue_note ? (
        <div className="hint" style={{ fontSize: 12, marginBottom: 16 }}>
          {m.fee_venue_note} (data source: {m.data_source ?? 'unknown'})
        </div>
      ) : null}

      <section className="panel">
        <h2>Latency samples</h2>
        <LatencyChart samples={data.latency} />
        <h3>Stage attribution</h3>
        <StageBreakdown metrics={m} />
      </section>

      <div className="columns">
        <section className="panel">
          <div className="panel-head">
            <h2>Orders</h2>
            <div className="controls">
              <select
                value={tableLimit}
                onChange={(event) => setTableLimit(Number(event.target.value))}
                aria-label="Order rows to show"
              >
                <option value={12}>Last 12</option>
                <option value={50}>Last 50</option>
                <option value={0}>All</option>
              </select>
            </div>
          </div>
          <div className="table-wrap">
            <table>
              <thead><tr><th>Id</th><th>Side</th><th>Status</th><th>Price</th><th>Qty</th></tr></thead>
              <tbody>
                {ordersShown.map((order) => (
                  <tr key={order.client_id}>
                    <td>{order.client_id}</td>
                    <td>{order.side}</td>
                    <td>{order.status}</td>
                    <td>{formatNumber(order.price)}</td>
                    <td>{formatNumber(order.qty, 6)}</td>
                  </tr>
                ))}
              </tbody>
            </table>
          </div>
          {data.orders.length === 0 ? (
            <div className="empty">{gatedEmptyText(m) ?? 'No orders yet'}</div>
          ) : null}
        </section>

        <section className="panel">
          <div className="panel-head">
            <h2>Fills</h2>
            <div className="controls">
              <select
                value={tableLimit}
                onChange={(event) => setTableLimit(Number(event.target.value))}
                aria-label="Fill rows to show"
              >
                <option value={12}>Last 12</option>
                <option value={50}>Last 50</option>
                <option value={0}>All</option>
              </select>
            </div>
          </div>
          <div className="table-wrap">
            <table>
              <thead><tr><th>Time</th><th>Order</th><th>Side</th><th>Price</th><th>Qty</th></tr></thead>
              <tbody>
                {fillsShown.map((fill, index) => (
                  <tr key={`${fill.client_id}-${index}`}>
                    <td>{formatTime(fill.ts_ms)}</td>
                    <td>{fill.client_id}</td>
                    <td>{data.orders.find((order) => order.client_id === fill.client_id)?.side ?? '-'}</td>
                    <td>{formatNumber(fill.price)}</td>
                    <td>{formatNumber(fill.qty, 6)}</td>
                  </tr>
                ))}
              </tbody>
            </table>
          </div>
          {data.fills.length === 0 ? (
            <div className="empty">{gatedEmptyText(m) ?? 'No fills yet'}</div>
          ) : null}
        </section>
      </div>

      <section className="panel">
        <div className="panel-head">
          <h2>Audit trail</h2>
          <div className="controls">
            <input
              type="search"
              value={auditFilter}
              onChange={(event) => setAuditFilter(event.target.value)}
              placeholder="Filter events"
              aria-label="Filter audit events"
            />
            <select
              value={auditLimit}
              onChange={(event) => setAuditLimit(Number(event.target.value))}
              aria-label="Audit rows to show"
            >
              <option value={12}>Last 12</option>
              <option value={50}>Last 50</option>
              <option value={0}>All</option>
            </select>
          </div>
        </div>
        <div className="table-wrap">
          <table>
            <thead><tr><th>Seq</th><th>Time</th><th>Event</th><th>Payload</th></tr></thead>
            <tbody>
              {auditFiltered.map((entry) => (
                <tr key={entry.seq}>
                  <td>{entry.seq}</td>
                  <td>{formatTime(entry.ts_ms)}</td>
                  <td>{entry.event}</td>
                  <td className="payload" title={JSON.stringify(entry.payload)}>{JSON.stringify(entry.payload)}</td>
                </tr>
              ))}
            </tbody>
          </table>
        </div>
        {data.audit.length === 0 ? <div className="empty">No audit events</div> : null}
      </section>
    </div>
  );
}

export default App;
