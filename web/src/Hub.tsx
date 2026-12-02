// Visual panels for the ESP32-C6 sensor hub (data relayed over LoRa): link health, sound, nearby devices,
// node/GPS status and a combined 2-minute event timeline. History is kept in the browser only (resets on reload).
import { useEffect, useRef, useState } from 'react';

export type LoraMessage = {
  node_id: number; seq: number; event_triggered: boolean;
  gps: { fix: boolean; lat: number | null; lon: number | null; satellites: number; quality: number; time_unix: number | null };
  radar: { state: string; presence: boolean; moving_cm: number; still_cm: number } | null;
  mic: { dbfs: number; voice: boolean; knock: boolean } | null;
  devices: { count: number; range?: string; learning_background?: boolean; new: number; rssi_max_dbm: number; types: string[] } | null;
  battery_mv: number | null; errors: number; last_restart?: string; ble_failed?: boolean;
};
export type LoraState = {
  status: string; receive_age_ms: number | null; message: LoraMessage | null; rssi_dbm: number | null; snr_db: number | null;
  counts: { received: number; rejected: number; lost: number; radio_crc_errors: number };
};

// One entry per received LoRa message, or one per second while the link is down.
export type Sample = {
  t: number; link: boolean; seq: number | null; rssi: number | null; snr: number | null;
  dbfs: number | null; voice: boolean; knock: boolean; devices: number | null; devNew: number; rssiMax: number | null;
  lost: number; bad: number; camera: boolean | null; radar: boolean | null;
};

const KEEP_MS = 120_000;

export function useHubHistory(lora: LoraState | undefined, camera: boolean | null, radar: boolean | null, tick: unknown) {
  const [samples, setSamples] = useState<Sample[]>([]);
  const last = useRef<{ seq: number | null; t: number; lost: number; bad: number; restarts: number }>(
    { seq: null, t: 0, lost: -1, bad: -1, restarts: 0 });
  useEffect(() => {
    if (!lora) return;
    const now = Date.now(), ref = last.current, m = lora.message;
    const bad = lora.counts.rejected + lora.counts.radio_crc_errors;
    const fresh = lora.status === 'RECEIVING' && m != null && m.seq !== ref.seq;
    const stalled = !fresh && lora.status !== 'RECEIVING' && now - ref.t > 1000;
    if (!fresh && !stalled) return;
    if (fresh && ref.seq != null && m!.seq < ref.seq) ref.restarts++;
    const lost = ref.lost < 0 ? 0 : Math.max(0, lora.counts.lost - ref.lost);
    const badNew = ref.bad < 0 ? 0 : Math.max(0, bad - ref.bad);
    ref.lost = lora.counts.lost; ref.bad = bad; ref.t = now;
    if (fresh) ref.seq = m!.seq;
    const sample: Sample = fresh ? {
      t: now, link: true, seq: m!.seq, rssi: lora.rssi_dbm, snr: lora.snr_db,
      dbfs: m!.mic?.dbfs ?? null, voice: !!m!.mic?.voice, knock: !!m!.mic?.knock,
      devices: m!.devices?.count ?? null, devNew: m!.devices?.new ?? 0, rssiMax: m!.devices?.rssi_max_dbm || null,
      lost, bad: badNew, camera, radar,
    } : {
      t: now, link: false, seq: null, rssi: null, snr: null, dbfs: null, voice: false, knock: false,
      devices: null, devNew: 0, rssiMax: null, lost, bad: badNew, camera, radar,
    };
    setSamples(old => [...old.filter(s => now - s.t < KEEP_MS), sample]);
  }, [lora, camera, radar, tick]);
  return { samples, restarts: last.current.restarts };
}

const ago = (ms: number) => ms < 1500 ? 'just now' : `${Math.round(ms / 1000)} s ago`;

// ---------- 3. Link health ----------
export function LinkStrip({ samples, lora }: { samples: Sample[]; lora: LoraState | undefined }) {
  const now = Date.now();
  const window = samples.filter(s => now - s.t < 60_000);
  const blocks: ('ok' | 'lost' | 'bad' | 'down')[] = [];
  for (const s of window) {
    for (let i = 0; i < Math.min(s.lost, 5); i++) blocks.push('lost');
    for (let i = 0; i < Math.min(s.bad, 5); i++) blocks.push('bad');
    blocks.push(s.link ? 'ok' : 'down');
  }
  const shown = blocks.slice(-60);
  const ok = window.filter(s => s.link).length;
  const lost = window.reduce((a, s) => a + s.lost, 0), bad = window.reduce((a, s) => a + s.bad, 0);
  const delivery = ok + lost + bad ? ok / (ok + lost + bad) : null;
  const rssi = lora?.rssi_dbm ?? null;
  const bars = rssi == null ? 0 : rssi > -60 ? 4 : rssi > -80 ? 3 : rssi > -100 ? 2 : 1;
  return <div className="link">
    <div className="link-top">
      <span className="bars" aria-label={`Signal ${bars} of 4`}>{[1, 2, 3, 4].map(b =>
        <i key={b} className={b <= bars ? 'on' : ''} style={{ height: 4 + b * 3 }} />)}</span>
      <b>{rssi != null ? `${rssi} dBm` : '—'}</b>
      <span className="muted">SNR {lora?.snr_db ?? '—'} dB</span>
      <span className="muted right">{delivery != null ? `${(delivery * 100).toFixed(1)}% last min` : ''}</span>
    </div>
    <div className="strip" role="img" aria-label="Messages in the last minute: green arrived, red lost, amber corrupted, grey link down">
      {shown.map((b, i) => <i key={i} className={b} />)}
    </div>
    <div className="legend tight"><span><i className="ok" />arrived</span><span><i className="lost" />lost</span>
      <span><i className="bad" />corrupted</span><span><i className="down" />no link</span>
      <span className="muted right">last message {lora?.receive_age_ms != null ? ago(lora.receive_age_ms) : '—'}</span></div>
  </div>;
}

// ---------- 1. Sound ----------
export function SoundPanel({ samples }: { samples: Sample[] }) {
  const now = Date.now();
  const window = samples.filter(s => now - s.t < 60_000 && s.dbfs != null);
  const W = 300, H = 90, MIN = -80, MAX = 0;
  const x = (t: number) => W - (now - t) / 60_000 * W;
  const y = (db: number) => H - (Math.max(MIN, Math.min(MAX, db)) - MIN) / (MAX - MIN) * H;
  const line = window.map(s => `${x(s.t).toFixed(1)},${y(s.dbfs!).toFixed(1)}`).join(' ');
  const sorted = window.map(s => s.dbfs!).sort((a, b) => a - b);
  const quiet = sorted.length ? sorted[Math.floor(sorted.length * 0.2)] : null;  // 20th percentile ≈ background
  const latest = window[window.length - 1];
  const lastVoice = [...samples].reverse().find(s => s.voice), lastKnock = [...samples].reverse().find(s => s.knock);
  return <div className="sound">
    <div className="big-row"><b className="big">{latest?.dbfs ?? '—'}<small> dBFS</small></b>
      <span className={`chip ${lastVoice && now - lastVoice.t < 4000 ? 'ok pulse' : ''}`}>Voice {lastVoice ? ago(now - lastVoice.t) : '—'}</span>
      <span className={`chip ${lastKnock && now - lastKnock.t < 4000 ? 'warn pulse' : ''}`}>Knock {lastKnock ? ago(now - lastKnock.t) : '—'}</span></div>
    <svg viewBox={`0 0 ${W} ${H + 14}`} className="sound-chart" role="img" aria-label="Loudness over the last minute with voice and knock markers">
      {[-20, -40, -60].map(db => <g key={db}><line x1="0" x2={W} y1={y(db)} y2={y(db)} className="grid-line" />
        <text x="2" y={y(db) - 2} className="axis">{db}</text></g>)}
      {quiet != null && <line x1="0" x2={W} y1={y(quiet)} y2={y(quiet)} className="quiet-line" />}
      {line && <polyline points={line} className="level" />}
      {window.filter(s => s.voice).map(s => <circle key={`v${s.t}`} cx={x(s.t)} cy={y(s.dbfs!)} r="4" className="voice-mark" />)}
      {window.filter(s => s.knock).map(s => <path key={`k${s.t}`} d={`M ${x(s.t)} ${y(s.dbfs!) - 6} l 5 9 h -10 z`} className="knock-mark" />)}
      <text x={W - 2} y={H + 12} className="axis end">now</text><text x="2" y={H + 12} className="axis">−60 s</text>
    </svg>
    <p className="note">Dashed line: quiet level over the last minute. Green dots = voice, amber triangles = knock, detected on the C6. Detector is provisional (tested with one person, one room).</p>
  </div>;
}

// ---------- 2. Nearby devices ----------
const TYPE_LABEL: Record<string, string> = { phone: 'Phones', watch: 'Watches', find_my_beacon: 'Find My', other: 'Other' };

export function DevicesPanel({ samples, message }: { samples: Sample[]; message: LoraMessage | null }) {
  const now = Date.now();
  const d = message?.devices;
  const CX = 110, CY = 110, R = 100;
  // Signal-strength bands, not measured distance: stronger signal usually means closer.
  const radius = (rssi: number) => R * Math.min(1, Math.max(0.12, (-rssi - 30) / 60));
  const recentNew = samples.some(s => now - s.t < 4000 && s.devNew > 0);
  const history = samples.filter(s => s.devices != null);
  const maxCount = Math.max(5, ...history.map(s => s.devices!));
  const spark = history.map(s => `${(300 - (now - s.t) / KEEP_MS * 300).toFixed(1)},${(36 - s.devices! / maxCount * 32).toFixed(1)}`).join(' ');
  return <div className="devices">
    <svg viewBox="0 0 220 220" className="dev-rings" role="img"
      aria-label={d ? `${d.range ?? d.count} devices near the node; strongest signal ${d.rssi_max_dbm} dBm` : 'No device data'}>
      {[0.33, 0.66, 1].map(f => <circle key={f} cx={CX} cy={CY} r={R * f} className="ring" />)}
      <text x={CX} y={CY - R * 0.33 + 12} className="axis mid">strong</text>
      <text x={CX} y={CY - R + 12} className="axis mid">weak</text>
      <circle cx={CX} cy={CY} r="6" className="node" />
      {d && d.count > 0 && <g style={{ transform: `translate(${CX}px, ${CY - radius(d.rssi_max_dbm)}px)` }} className="dev-mark">
        <circle r="10" className={`dev-ping ${recentNew ? 'on' : ''}`} /><circle r="6" className="dev-dot" /></g>}
    </svg>
    <div className="dev-side">
      <b className="big">{d ? d.range ?? d.count : '—'}<small> devices near the node · not people</small></b>
      {d?.learning_background && <span className="chip warn pulse">Learning background devices (30 s) · keep the scene empty</span>}
      {recentNew && <span className="chip ok pulse">New device</span>}
      <div className="type-chips">{d && d.types.length ? d.types.map(t => <span key={t} className="chip">{TYPE_LABEL[t] ?? t}</span>)
        : <span className="muted">no types yet</span>}</div>
      <div className="kv"><span>Strongest signal</span><b>{d && d.count ? `${d.rssi_max_dbm} dBm` : '—'}</b></div>
      <svg viewBox="0 0 300 40" className="dev-spark" role="img" aria-label="Device count over 2 minutes">
        {spark && <polyline points={spark} className="level" />}</svg>
      <span className="muted small">approximate count over the last 2 minutes</span>
    </div>
    <p className="note wide">Counts only devices with a signal of about −70 dBm or stronger (roughly 2–5 m indoors; a rough guess), and
      ignores devices learned as background in the 30 s after the C6 starts or after its BOOT button is pressed (scene empty).
      Phones change addresses, so the count is shown as a range and background phones can come back after about 15 min.
      Only counts, types and the strongest signal are sent; addresses are hashed on the C6 and never leave it.</p>
  </div>;
}

// ---------- 5. Node and GPS ----------
export function NodeStatus({ message, samples, restarts }: { message: LoraMessage | null; samples: Sample[]; restarts: number }) {
  const g = message?.gps;
  const down = samples.filter(s => !s.link).length;
  return <div className="node-status">
    <div className="kv"><span>Node</span><b>{message ? `#${message.node_id} · message ${message.seq}` : '—'}</b></div>
    <div className="kv"><span>Running for</span><b>{message ? `≈ ${Math.floor(message.seq / 60)} min ${message.seq % 60} s` : '—'}</b></div>
    <div className="kv"><span>Restarts seen</span><b className={restarts ? 'warn-text' : ''}>{restarts}{down ? ` · ${down} s without link (2 min)` : ''}</b></div>
    <div className="kv"><span>Last start</span><b className={/crash|watchdog|brownout|glitch|lockup/.test(message?.last_restart ?? '') ? 'warn-text' : ''}>
      {message?.last_restart && message.last_restart !== 'unknown' ? message.last_restart : '—'}{message?.ble_failed ? ' · Bluetooth scan failed' : ''}</b></div>
    <div className="kv"><span>GPS</span><b>{!g ? '—' : g.fix ? `${g.lat?.toFixed(5)}, ${g.lon?.toFixed(5)}` : 'No fix (normal indoors)'}</b></div>
    <div className="kv"><span>Satellites</span><b>{g ? g.satellites : '—'}</b></div>
    <div className="kv"><span>Battery</span><b>{message?.battery_mv ? `${(message.battery_mv / 1000).toFixed(2)} V` : 'not measured'}</b></div>
  </div>;
}

// ---------- 4. Event timeline ----------
export function EventTimeline({ samples }: { samples: Sample[] }) {
  const now = Date.now();
  const W = 720, LABEL = 110, ROW = 22, rows = ['Camera: person', 'Radar: presence', 'Voice', 'Knock', 'New device', 'LoRa link'];
  const x = (t: number) => LABEL + (W - LABEL) * (1 - (now - t) / KEEP_MS);
  const spans = (pick: (s: Sample) => boolean | null) => {
    const out: [number, number][] = [];
    samples.forEach((s, i) => {
      if (!pick(s)) return;
      const end = samples[i + 1]?.t ?? now;
      const last = out[out.length - 1];
      if (last && Math.abs(last[1] - s.t) < 1600) last[1] = end; else out.push([s.t, end]);
    });
    return out;
  };
  const rowY = (i: number) => 10 + i * ROW;
  const H = 10 + rows.length * ROW + 18;
  return <svg viewBox={`0 0 ${W} ${H}`} className="timeline" role="img"
    aria-label="Last two minutes: camera person, radar presence, voice, knock, new devices and LoRa link problems">
    {rows.map((r, i) => <g key={r}><text x="0" y={rowY(i) + 12} className="row-label">{r}</text>
      <line x1={LABEL} x2={W} y1={rowY(i) + 8} y2={rowY(i) + 8} className="grid-line" /></g>)}
    {spans(s => s.camera).map(([a, b]) => <rect key={`c${a}`} x={x(a)} y={rowY(0) + 2} width={Math.max(2, x(b) - x(a))} height="12" rx="3" className="tl-camera" />)}
    {spans(s => s.radar).map(([a, b]) => <rect key={`r${a}`} x={x(a)} y={rowY(1) + 2} width={Math.max(2, x(b) - x(a))} height="12" rx="3" className="tl-radar" />)}
    {samples.filter(s => s.voice).map(s => <circle key={`v${s.t}`} cx={x(s.t)} cy={rowY(2) + 8} r="5" className="voice-mark" />)}
    {samples.filter(s => s.knock).map(s => <path key={`k${s.t}`} d={`M ${x(s.t)} ${rowY(3) + 2} l 6 11 h -12 z`} className="knock-mark" />)}
    {samples.filter(s => s.devNew > 0).map(s => <path key={`d${s.t}`} d={`M ${x(s.t)} ${rowY(4) + 2} l 6 6 l -6 6 l -6 -6 z`} className="dev-mark-tl" />)}
    {samples.filter(s => !s.link || s.lost || s.bad).map(s => <g key={`l${s.t}`} className={s.link ? 'tl-bad' : 'tl-down'}>
      <line x1={x(s.t) - 4} x2={x(s.t) + 4} y1={rowY(5) + 4} y2={rowY(5) + 12} /><line x1={x(s.t) + 4} x2={x(s.t) - 4} y1={rowY(5) + 4} y2={rowY(5) + 12} /></g>)}
    {[[KEEP_MS, '−2 min'], [KEEP_MS / 2, '−1 min'], [0, 'now']].map(([ms, label]) =>
      <text key={label as string} x={x(now - (ms as number))} y={H - 2} className={`axis ${ms === 0 ? 'end' : ms === KEEP_MS ? '' : 'mid'}`}>{label}</text>)}
  </svg>;
}
