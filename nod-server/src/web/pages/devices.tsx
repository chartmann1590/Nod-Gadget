// Devices page — paired Nod Gadgets: pairing codes, device status,
// Find Me, and the agents a gadget can talk to. Talks to the
// /api/gadget/* owner endpoints in src/server/gadget.ts using the web
// session, like every other page. Shell and typography come from the
// shared secondary-page styles (content-page + secondary-page, with the
// title rendered by PageHeader); devices.css only styles what's unique
// to this page, with the same tokens as Channels/Apps.
import { useCallback, useEffect, useRef, useState } from 'react';
import { Button, Loading, Notice } from '../components/ui';
import { MapPin, Shuffle, Smartphone } from '../components/icons';
import './devices.css';

interface GadgetDevice {
  id: string;
  name: string;
  model: string;
  firmware: string | null;
  online: boolean;
  battery: number | null;
  selected_agent: string;
  last_seen_at: string;
}

interface AgentInfo {
  id: string;
  name: string;
  job: string;
  avatar: string;
  avatarFile?: string;
}

async function api<T>(path: string, init?: RequestInit): Promise<T> {
  const res = await fetch(path, {
    ...init,
    headers: { 'content-type': 'application/json', ...(init?.headers ?? {}) },
  });
  if (!res.ok) throw new Error(`${path} answered ${res.status}`);
  return (await res.json()) as T;
}

function lastSeen(iso: string) {
  const then = new Date(iso).getTime();
  const minutes = Math.max(0, Math.round((Date.now() - then) / 60_000));
  if (minutes < 1) return 'just now';
  if (minutes < 60) return `${minutes}m ago`;
  const hours = Math.round(minutes / 60);
  if (hours < 24) return `${hours}h ago`;
  return new Date(iso).toLocaleDateString();
}

export function Devices() {
  const [devices, setDevices] = useState<GadgetDevice[] | null>(null);
  const [agents, setAgents] = useState<AgentInfo[]>([]);
  const [code, setCode] = useState<string | null>(null);
  const [codeExpires, setCodeExpires] = useState<string | null>(null);
  const [issuing, setIssuing] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const [pinged, setPinged] = useState<string | null>(null);
  const knownDevices = useRef<number | null>(null);

  const load = useCallback(async () => {
    try {
      const [d, a] = await Promise.all([
        api<{ devices: GadgetDevice[] }>('/api/gadget/devices'),
        api<{ agents: AgentInfo[] }>('/api/gadget/agents'),
      ]);
      // A new device appearing while a code is on screen means pairing
      // finished — retire the code and let the list speak for itself.
      if (knownDevices.current !== null && d.devices.length > knownDevices.current) {
        setCode(null);
        setCodeExpires(null);
      }
      knownDevices.current = d.devices.length;
      setDevices(d.devices);
      setAgents(a.agents);
      setError(null);
    } catch {
      setError('Could not load your gadgets. Check your connection and try again.');
    }
  }, []);

  useEffect(() => {
    void load();
    const timer = setInterval(() => void load(), 10_000);
    return () => clearInterval(timer);
  }, [load]);

  const addDevice = async () => {
    setIssuing(true);
    try {
      const out = await api<{ code: string; expiresAt: string }>('/api/gadget/pairing-codes', {
        method: 'POST',
        body: JSON.stringify({ deviceName: 'Nod Gadget' }),
      });
      setCode(out.code);
      setCodeExpires(out.expiresAt);
      setError(null);
    } catch {
      setError('Could not create a pairing code. Try again in a moment.');
    } finally {
      setIssuing(false);
    }
  };

  const findMe = async (device: GadgetDevice) => {
    try {
      await api(`/api/gadget/devices/${device.id}/find-me`, { method: 'POST', body: '{}' });
      setPinged(device.id);
      setTimeout(() => setPinged(null), 4000);
    } catch {
      setError('Find Me did not go through. Try again in a moment.');
    }
  };

  const removeDevice = async (device: GadgetDevice) => {
    if (!window.confirm(`Remove ${device.name}? It stops working until it is paired again.`)) return;
    try {
      await api(`/api/gadget/devices/${device.id}`, { method: 'DELETE' });
      void load();
    } catch {
      setError('Could not remove that gadget. Try again in a moment.');
    }
  };

  const agentName = (id: string) =>
    id === 'auto' ? 'Auto — Nod decides' : (agents.find((a) => a.id === id)?.name ?? 'Nod');

  return (
    <div className="content-page secondary-page devices-page">
      {error && <Notice>{error}</Notice>}

      <section className="devices-pair" aria-labelledby="devices-pair-title">
        <div className="devices-pair-icon" aria-hidden="true">
          <Smartphone size={22} />
        </div>
        <div className="devices-pair-copy">
          <h2 id="devices-pair-title">Pair a Nod Gadget</h2>
          <p>
            Hold the gadget&rsquo;s button to talk to Nod, approve things on its screen, and keep
            track of what Nod is doing for you.
          </p>
        </div>
        {!code && (
          <Button onClick={() => void addDevice()} disabled={issuing}>
            {issuing ? 'Creating code…' : 'Add device'}
          </Button>
        )}
        {code && (
          <div className="devices-code-block">
            <p className="devices-code-label">Enter this code on the gadget</p>
            <p className="devices-code" aria-live="polite">
              {code}
            </p>
            <ol className="devices-steps">
              <li>Turn the gadget on — the pairing screen opens on its own.</li>
              <li>Type the six digits, then tap Pair.</li>
              <li>It joins the list below as soon as it connects.</li>
            </ol>
            <p className="devices-code-note">
              The code works once and expires{' '}
              {codeExpires
                ? `at ${new Date(codeExpires).toLocaleTimeString([], { hour: 'numeric', minute: '2-digit' })}`
                : 'in a few minutes'}
              .
            </p>
            <Button variant="ghost" size="sm" onClick={() => setCode(null)}>
              Cancel
            </Button>
          </div>
        )}
      </section>

      <section className="devices-group" aria-labelledby="devices-yours">
        <h2 id="devices-yours">Your gadgets</h2>
        {devices === null ? (
          <Loading label="Loading your gadgets…" />
        ) : devices.length === 0 ? (
          <div className="empty-state devices-empty">
            <span className="devices-empty-icon" aria-hidden="true">
              <Smartphone size={26} />
            </span>
            <h2>No gadgets paired yet</h2>
            <p>Pair your Nod Gadget with the button above and it will show up here.</p>
          </div>
        ) : (
          <ul className="devices-list">
            {devices.map((device) => (
              <li key={device.id} className="devices-card">
                <span className="devices-card-icon" aria-hidden="true">
                  <Smartphone size={20} />
                </span>
                <div className="devices-card-main">
                  <p className="devices-card-name">
                    {device.name}
                    <span
                      className={`devices-status${device.online ? ' is-online' : ''}`}
                    >
                      <span className="devices-dot" aria-hidden="true" />
                      {device.online ? 'Online' : 'Offline'}
                    </span>
                  </p>
                  <p className="devices-card-meta">
                    {device.online ? 'Connected now' : `Last seen ${lastSeen(device.last_seen_at)}`}
                    {device.battery != null ? ` · Battery ${device.battery}%` : ''}
                    {device.model ? ` · ${device.model}` : ''}
                  </p>
                  <p className="devices-card-meta">
                    Talking to <strong>{agentName(device.selected_agent)}</strong>
                    {device.firmware ? ` · Firmware ${device.firmware}` : ''}
                  </p>
                </div>
                <Button
                  variant="outline"
                  size="sm"
                  onClick={() => void findMe(device)}
                  disabled={pinged === device.id}
                >
                  <MapPin size={14} aria-hidden="true" />
                  {pinged === device.id ? 'Ping sent' : 'Find Me'}
                </Button>
                <Button variant="ghost" size="sm" onClick={() => void removeDevice(device)}>
                  Remove
                </Button>
              </li>
            ))}
          </ul>
        )}
      </section>

      <section className="devices-group" aria-labelledby="devices-agents">
        <h2 id="devices-agents">Agents the gadget can talk to</h2>
        <ul className="devices-agents-grid">
          <li className="devices-agent">
            <span className="devices-agent-avatar devices-agent-auto" aria-hidden="true">
              <Shuffle size={22} />
            </span>
            <p className="devices-agent-name">Auto</p>
            <p className="devices-agent-job">Nod routes each request to the right agent.</p>
          </li>
          {agents.map((agent) => (
            <li key={agent.id} className="devices-agent">
              {agent.avatarFile ? (
                <img
                  className="devices-agent-avatar"
                  src={`/gadget-avatars/${agent.avatarFile}`}
                  alt=""
                  width={52}
                  height={52}
                  loading="lazy"
                />
              ) : (
                <span className="devices-agent-avatar devices-agent-emoji" aria-hidden="true">
                  {agent.avatar || '🤖'}
                </span>
              )}
              <p className="devices-agent-name">{agent.name}</p>
              <p className="devices-agent-job">{agent.job}</p>
            </li>
          ))}
        </ul>
        <p className="devices-note">
          You can also pick an agent right on the gadget — whoever answers shows their picture on
          its screen while they talk.
        </p>
      </section>
    </div>
  );
}
