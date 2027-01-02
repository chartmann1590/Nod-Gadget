// Devices page — paired Nod Gadgets: pairing codes, device status,
// Find Me, and the agents a gadget can talk to. Talks to the
// /api/gadget/* owner endpoints in src/server/gadget.ts using the web
// session, like every other page. Shell and typography come from the
// shared secondary-page styles (content-page + secondary-page, with the
// title rendered by PageHeader); devices.css only styles what's unique
// to this page, with the same tokens as Channels/Apps.
import { useCallback, useEffect, useRef, useState } from 'react';
import { Button, Loading, Notice } from '../ui/ui';
import { AutoIcon, GadgetIcon, PlaceIcon } from '../ui/gadget-icons';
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
  locked: boolean | null; // null: its firmware cannot be locked from here
  lock_pending: 'lock' | 'unlock' | null;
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

const releases = 'https://github.com/chartmann1590/Nod-Gadget/releases/latest';
// iPads call themselves Macs, but Macs have no touch screen.
const isApple =
  /iPhone|iPad|iPod/.test(navigator.userAgent) ||
  (/Macintosh/.test(navigator.userAgent) && navigator.maxTouchPoints > 1);

interface PhoneApp {
  version: string | null;
  android: boolean;
  ios: boolean;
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
  const [address, setAddress] = useState(window.location.origin);
  const [copied, setCopied] = useState(false);
  const [issuing, setIssuing] = useState(false);
  const [phoneApp, setPhoneApp] = useState<PhoneApp | null>(null);
  const [error, setError] = useState<string | null>(null);
  const [pinged, setPinged] = useState<string | null>(null);
  const knownDevices = useRef<number | null>(null);

  const load = useCallback(async () => {
    try {
      const [d, a] = await Promise.all([
        api<{ devices: GadgetDevice[]; phoneApp: PhoneApp }>('/api/gadget/devices'),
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
      setPhoneApp(d.phoneApp);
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
      const out = await api<{ code: string; expiresAt: string; address: string | null }>(
        '/api/gadget/pairing-codes',
        {
          method: 'POST',
          body: JSON.stringify({ deviceName: 'Nod Gadget' }),
        },
      );
      setCode(out.code);
      setAddress(out.address ?? window.location.origin);
      setCopied(false);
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

  const setLock = async (device: GadgetDevice, on: boolean) => {
    try {
      await api(`/api/gadget/devices/${device.id}/lock`, {
        method: 'POST',
        body: JSON.stringify({ on }),
      });
      void load();
    } catch {
      setError('That did not go through. Try again in a moment.');
    }
  };

  const copyAddress = async () => {
    try {
      await navigator.clipboard.writeText(address);
      setCopied(true);
    } catch {
      setError('Could not copy. Press and hold the address to select it.');
    }
  };

  const removeDevice = async (device: GadgetDevice) => {
    if (!window.confirm(`Remove ${device.name}? It stops working until it is paired again.`))
      return;
    try {
      await api(`/api/gadget/devices/${device.id}`, { method: 'DELETE' });
      void load();
    } catch {
      setError('Could not remove that gadget. Try again in a moment.');
    }
  };

  const android = {
    label: 'Download for Android',
    file: 'nod-gadget.apk',
    here: phoneApp?.android,
  };
  const ios = { label: 'Download for iPhone', file: 'nod-gadget.ipa', here: phoneApp?.ios };

  const agentName = (id: string) =>
    id === 'auto' ? 'Auto — Nod decides' : (agents.find((a) => a.id === id)?.name ?? 'Nod');

  return (
    <div className="content-page secondary-page devices-page">
      {error && <Notice>{error}</Notice>}

      <section className="devices-pair" aria-labelledby="devices-pair-title">
        <div className="devices-pair-icon" aria-hidden="true">
          <GadgetIcon size={22} />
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
              <li>
                <div>
                  Turn the gadget on and scan the code on its screen with your phone. Set up before?
                  Choose Settings, then Wi-Fi and server.
                </div>
              </li>
              <li>
                <div>
                  On the page that opens, pick your Wi-Fi and enter this address:
                  <span className="devices-address">
                    <code>{address}</code>
                    <Button variant="outline" size="sm" onClick={() => void copyAddress()}>
                      {copied ? 'Copied' : 'Copy'}
                    </Button>
                  </span>
                </div>
              </li>
              <li>
                <div>Enter the six digits above. The gadget then joins the list below.</div>
              </li>
            </ol>
            <p className="devices-code-note">
              Using this phone for the setup? Copy the address and remember the code first.
            </p>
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
              <GadgetIcon size={26} />
            </span>
            <h2>No gadgets paired yet</h2>
            <p>Pair your Nod Gadget with the button above and it will show up here.</p>
          </div>
        ) : (
          <ul className="devices-list">
            {devices.map((device) => (
              <li key={device.id} className="devices-card">
                <span className="devices-card-icon" aria-hidden="true">
                  <GadgetIcon size={20} />
                </span>
                <div className="devices-card-main">
                  <p className="devices-card-name">
                    {device.name}
                    <span className={`devices-status${device.online ? ' is-online' : ''}`}>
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
                    {device.locked ? ' · Locked' : ''}
                  </p>
                </div>
                <Button
                  variant="outline"
                  size="sm"
                  onClick={() => void findMe(device)}
                  disabled={pinged === device.id}
                >
                  <PlaceIcon size={14} />
                  {pinged === device.id ? 'Ping sent' : 'Find Me'}
                </Button>
                {device.locked !== null && (
                  <Button
                    variant="outline"
                    size="sm"
                    onClick={() => void setLock(device, !device.locked)}
                    disabled={device.lock_pending !== null}
                  >
                    {device.lock_pending === 'lock'
                      ? 'Locking…'
                      : device.lock_pending === 'unlock'
                        ? 'Unlocking…'
                        : device.locked
                          ? 'Unlock'
                          : 'Lock'}
                  </Button>
                )}
                <Button variant="ghost" size="sm" onClick={() => void removeDevice(device)}>
                  Remove
                </Button>
              </li>
            ))}
          </ul>
        )}
      </section>

      <section className="devices-group" aria-labelledby="devices-app">
        <h2 id="devices-app">Phone app</h2>
        <div className="devices-app">
          <p>
            Optional. Over Bluetooth it shows and changes the gadget&rsquo;s settings, updates its
            firmware, and shares your phone&rsquo;s internet when there is no Wi-Fi.
          </p>
          <div className="devices-app-links">
            {(isApple ? [ios, android] : [android, ios]).map(({ label, file, here }) => (
              <a
                key={file}
                className="devices-app-link"
                href={here ? `/api/gadget/app/${file}` : `${releases}/download/${file}`}
              >
                {label}
              </a>
            ))}
          </div>
        </div>
        {phoneApp?.version && <p className="devices-note">Version {phoneApp.version}</p>}
        <details className="devices-app-help" open={isApple}>
          <summary>How to install it on an iPhone</summary>
          <ol>
            <li>
              Apple only lets you add apps from outside its store with your own Apple ID. On a
              computer, install <a href="https://sideloadly.io">Sideloadly</a> and open this page
              there to download the iPhone app.
            </li>
            <li>Connect the iPhone with a cable and choose Trust on it.</li>
            <li>Drop the file into Sideloadly, enter your Apple ID and choose Start.</li>
            <li>
              On the iPhone, open Settings, General, VPN &amp; Device Management, choose your Apple
              ID, then Trust.
            </li>
            <li>
              Open Settings, Privacy &amp; Security, and turn on Developer Mode. The iPhone
              restarts.
            </li>
          </ol>
          <p>
            With a free Apple ID the app stops after 7 days. Sideloadly can renew it by itself while
            the computer is on. To update, do step 3 again with the new file.
          </p>
        </details>
        <details className="devices-app-help" open={!isApple}>
          <summary>How to install it on Android</summary>
          <p>
            Download it on your phone and open the file. Android asks once if your browser may
            install apps. Later versions install from inside the app.
          </p>
        </details>
        <p className="devices-note">
          Then choose Settings, Phone app on the gadget, and Find my gadget in the app.
        </p>
      </section>

      <section className="devices-group" aria-labelledby="devices-agents">
        <h2 id="devices-agents">Agents the gadget can talk to</h2>
        <ul className="devices-agents-grid">
          <li className="devices-agent">
            <span className="devices-agent-avatar devices-agent-auto" aria-hidden="true">
              <AutoIcon size={22} />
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
