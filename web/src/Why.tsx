// "Why this decision": score breakdown bar, plain-language reason, the rule that decided, and what would change it.
export type Factor = { name: string; label: string; value: number; max: number | null; available: boolean; kind: string; detail: string };
export type Explanation = {
  factors: Factor[]; score: number | null; on: number; off: number; rule: string; rule_text: string;
  sentence: string; changes: string[];
};

const COLOR: Record<string, string> = { camera: 'var(--human)', radar: 'var(--radar)', sound: 'var(--voice)', devices: 'var(--device)' };

export function WhyCard({ e }: { e: Explanation | null | undefined }) {
  if (!e) return <p className="muted">Waiting for the first fusion update…</p>;
  const pct = (v: number) => `${Math.max(0, Math.min(1, v)) * 100}%`;
  const parts = e.factors.filter(f => f.value > 0);
  return <div className="why">
    <div className="score-bar" role="img"
      aria-label={`Score ${e.score?.toFixed(2) ?? 'none'}; no person at or below ${e.off}, person at or above ${e.on}`}>
      <div className="score-fill">
        {parts.map(f => <span key={f.name} style={{ width: pct(f.value), background: COLOR[f.name] ?? 'var(--subtle)' }}
          title={`${f.label} +${f.value.toFixed(2)}`} />)}
      </div>
      <i className="threshold off" style={{ left: pct(e.off) }}><b>{e.off.toFixed(2)} no person</b></i>
      <i className="threshold on" style={{ left: pct(e.on) }}><b>{e.on.toFixed(2)} person</b></i>
      {e.score != null && <i className="score-mark" style={{ left: pct(e.score) }}><b>{e.score.toFixed(2)}</b></i>}
    </div>
    <div className="why-legend">
      {e.factors.map(f => <span key={f.name} className={f.value > 0 ? '' : 'zero'}>
        <i style={{ background: COLOR[f.name] ?? 'var(--subtle)' }} />{f.label} {f.value > 0 ? `+${f.value.toFixed(2)}` : '0'}
        {f.kind === 'weighted' && f.max != null ? <small> of {f.max.toFixed(2)}</small> : <small> boost</small>}</span>)}
    </div>
    <p className="why-sentence">{e.sentence}</p>
    <div className="why-rows">
      <div><span>Rule</span><p>{e.rule_text}</p></div>
      {e.changes.length > 0 && <div><span>What would change it</span><ul>{e.changes.map(c => <li key={c}>{c}</li>)}</ul></div>}
      <div><span>Time window</span><p>Recomputed every 0.5 s from each sensor's latest reading: camera = 2 of its last 3 frames
        (≈ 0.6 s), radar = latest report (dropped if older than 2.5–3 s), sound = last voice/knock fading over 13 s,
        devices = seen in the last 15 s. A change must hold for 2 updates (≈ 1 s). The 2-minute timeline is display only.</p></div>
    </div>
  </div>;
}
