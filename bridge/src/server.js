// Nod Gadget bridge — device backend for the Waveshare ESP32-S3 gadget.
//
// Zero-dependency Node (>=20) HTTP service. In production this logic lives
// inside Nod itself (see nod-server/src/server/gadget.ts in this repo); this
// standalone bridge exists so the whole device protocol can be developed and
// tested end-to-end without touching the live Nod instance, and so the owner
// can run it on the home PC if he ever wants the gadget on a separate box.
//
// Protocol summary (all JSON unless noted):
//   Owner (header x-owner-key: $NOD_GADGET_OWNER_KEY, default "dev-owner-key"):
//     POST /api/gadget/pairing-codes            -> { code, expiresAt }
//     GET  /api/gadget/devices                  -> { devices: [...] }
//     POST /api/gadget/devices/:id/find-me      -> queues a find-me command
//     POST /api/gadget/devices/:id/agent        -> { agentId } set selector remotely
//     GET  /api/gadget/agents                   -> { agents: [...], auto: {...} }
//     GET  /api/gadget/avatars/:file            -> agent avatar PNG
//     POST /api/gadget/approvals                -> create approval (Nod side)
//     GET  /api/gadget/tasks                    -> all tasks
//   Device (header authorization: Bearer <deviceToken from pairing>):
//     POST /api/gadget/pair                     -> { deviceId, deviceToken, agents }
//     POST /api/gadget/heartbeat                -> { battery, rssi, firmware }
//     GET  /api/gadget/poll                     -> { commands, approvals, tasks, selectedAgentId }
//     POST /api/gadget/agent                    -> { agentId: "<uuid>" | "nod" | "auto" }
//     POST /api/gadget/voice                    -> JSON { text } OR raw audio body
//     POST /api/gadget/approvals/:id/decision   -> { approved: true|false }
//     POST /api/gadget/commands/:id/ack         -> acknowledge a command
//     GET  /api/gadget/tts/:taskId.wav          -> spoken reply audio (placeholder
//                                                  chime until Nod TTS is wired)

import { createServer } from 'node:http';
import { createHash, randomBytes, randomUUID } from 'node:crypto';
import { existsSync, readFileSync, writeFileSync, mkdirSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { agents, agentById, autoRoute, publicAgent, AUTO_AGENT_ID } from './agents.js';
import { runTurn, transcribe, nodConfigured } from './nod-adapter.js';

const here = dirname(fileURLToPath(import.meta.url));
const root = join(here, '..', '..');
const storePath = process.env.NOD_GADGET_STORE ?? join(here, '..', 'data.json');
const avatarDir = join(root, 'avatars');
const ownerKey = process.env.NOD_GADGET_OWNER_KEY ?? 'dev-owner-key';
const PAIRING_TTL_MS = 10 * 60 * 1000;

// ---------- tiny JSON store ----------
function loadStore() {
  if (existsSync(storePath)) {
    try {
      return JSON.parse(readFileSync(storePath, 'utf8'));
    } catch {
      /* fall through to a fresh store */
    }
  }
  return { devices: [], pairingCodes: [], tasks: [], approvals: [], commands: [] };
}
const store = loadStore();
function save() {
  mkdirSync(dirname(storePath), { recursive: true });
  writeFileSync(storePath, JSON.stringify(store, null, 2));
}
const tokenHash = (token) => createHash('sha256').update(token).digest('hex');
const now = () => new Date().toISOString();

// ---------- helpers ----------
function send(res, status, body, type = 'application/json') {
  const data = type === 'application/json' ? JSON.stringify(body) : body;
  res.writeHead(status, { 'content-type': type });
  res.end(data);
}
function readBody(req) {
  return new Promise((resolve, reject) => {
    const chunks = [];
    let size = 0;
    req.on('data', (c) => {
      size += c.length;
      if (size > 26 * 1024 * 1024) reject(Object.assign(new Error('Body too large'), { statusCode: 413 }));
      else chunks.push(c);
    });
    req.on('end', () => resolve(Buffer.concat(chunks)));
    req.on('error', reject);
  });
}
async function readJson(req) {
  const raw = await readBody(req);
  if (!raw.length) return {};
  try {
    return JSON.parse(raw.toString('utf8'));
  } catch {
    throw Object.assign(new Error('Invalid JSON body'), { statusCode: 400 });
  }
}
function requireOwner(req) {
  if (req.headers['x-owner-key'] !== ownerKey) {
    throw Object.assign(new Error('Owner key required'), { statusCode: 401 });
  }
}
function requireDevice(req) {
  const match = /^Bearer (.+)$/.exec(req.headers.authorization ?? '');
  if (!match) throw Object.assign(new Error('Device token required'), { statusCode: 401 });
  const device = store.devices.find((d) => d.tokenHash === tokenHash(match[1]));
  if (!device) throw Object.assign(new Error('Unknown device token'), { statusCode: 401 });
  return device;
}
function publicDevice(d) {
  return {
    id: d.id,
    name: d.name,
    model: d.model,
    pairedAt: d.pairedAt,
    lastSeenAt: d.lastSeenAt,
    online: d.lastSeenAt ? Date.now() - Date.parse(d.lastSeenAt) < 90_000 : false,
    battery: d.battery ?? null,
    rssi: d.rssi ?? null,
    firmware: d.firmware ?? null,
    selectedAgentId: d.selectedAgentId ?? AUTO_AGENT_ID,
  };
}
function deviceTasks(deviceId) {
  return store.tasks.filter((t) => t.deviceId === deviceId).slice(-25).reverse();
}
function pendingApprovals(deviceId) {
  return store.approvals.filter((a) => a.status === 'pending' && (!a.deviceId || a.deviceId === deviceId));
}
function pendingCommands(deviceId) {
  return store.commands.filter((c) => c.deviceId === deviceId && c.status === 'pending');
}

// Placeholder spoken reply: a short two-tone chime WAV, so the gadget's
// playback path is testable before real Nod TTS is wired. When Nod is
// configured, runTurn returns Nod's real audio URL instead.
function chimeWav() {
  const sampleRate = 16_000;
  const seconds = 0.7;
  const samples = Math.floor(sampleRate * seconds);
  const data = Buffer.alloc(samples * 2);
  for (let i = 0; i < samples; i++) {
    const freq = i < samples / 2 ? 660 : 880;
    const env = Math.min(1, (samples - i) / (sampleRate * 0.1), i / (sampleRate * 0.02));
    data.writeInt16LE(Math.round(Math.sin((2 * Math.PI * freq * i) / sampleRate) * 12_000 * env), i * 2);
  }
  const header = Buffer.alloc(44);
  header.write('RIFF', 0);
  header.writeUInt32LE(36 + data.length, 4);
  header.write('WAVEfmt ', 8);
  header.writeUInt32LE(16, 16);
  header.writeUInt16LE(1, 20);
  header.writeUInt16LE(1, 22);
  header.writeUInt32LE(sampleRate, 24);
  header.writeUInt32LE(sampleRate * 2, 28);
  header.writeUInt16LE(2, 32);
  header.writeUInt16LE(16, 34);
  header.write('data', 36);
  header.writeUInt32LE(data.length, 40);
  return Buffer.concat([header, data]);
}

// ---------- routes ----------
async function route(req, res) {
  const url = new URL(req.url, 'http://localhost');
  const path = url.pathname;
  const seg = path.split('/').filter(Boolean); // ['api','gadget',...]

  if (req.method === 'GET' && path === '/api/gadget/health') {
    return send(res, 200, { ok: true, nodConfigured: nodConfigured(), devices: store.devices.length });
  }

  if (req.method === 'GET' && path === '/api/gadget/agents') {
    return send(res, 200, {
      auto: { id: AUTO_AGENT_ID, name: 'Auto', job: 'Let Nod decide which agent answers', avatarFile: 'avatar_nod.png' },
      agents: agents.map(publicAgent),
    });
  }

  const avatarMatch = /^\/api\/gadget\/avatars\/([\w.-]+)$/.exec(path);
  if (req.method === 'GET' && avatarMatch) {
    const file = join(avatarDir, avatarMatch[1]);
    if (!existsSync(file)) return send(res, 404, { error: 'No such avatar' });
    return send(res, 200, readFileSync(file), 'image/png');
  }

  // ----- pairing: owner issues a code, device redeems it -----
  if (req.method === 'POST' && path === '/api/gadget/pairing-codes') {
    requireOwner(req);
    const body = await readJson(req);
    store.pairingCodes = store.pairingCodes.filter((c) => Date.parse(c.expiresAt) > Date.now() && !c.usedAt);
    const code = String(Math.floor(100000 + Math.random() * 900000));
    const entry = {
      code,
      deviceName: typeof body.deviceName === 'string' ? body.deviceName.slice(0, 60) : 'Nod Gadget',
      createdAt: now(),
      expiresAt: new Date(Date.now() + PAIRING_TTL_MS).toISOString(),
      usedAt: null,
    };
    store.pairingCodes.push(entry);
    save();
    return send(res, 201, { code: entry.code, expiresAt: entry.expiresAt });
  }

  if (req.method === 'POST' && path === '/api/gadget/pair') {
    const body = await readJson(req);
    const entry = store.pairingCodes.find((c) => c.code === String(body.code ?? '') && !c.usedAt);
    if (!entry) throw Object.assign(new Error('Pairing code not recognized'), { statusCode: 400 });
    if (Date.parse(entry.expiresAt) < Date.now())
      throw Object.assign(new Error('Pairing code expired — generate a new one in Nod'), { statusCode: 400 });
    entry.usedAt = now();
    const token = randomBytes(32).toString('hex');
    const device = {
      id: randomUUID(),
      name: typeof body.name === 'string' && body.name ? body.name.slice(0, 60) : entry.deviceName,
      model: typeof body.model === 'string' ? body.model.slice(0, 80) : 'waveshare-esp32s3-amoled-1.75c',
      tokenHash: tokenHash(token),
      pairedAt: now(),
      lastSeenAt: now(),
      battery: null,
      rssi: null,
      firmware: typeof body.firmware === 'string' ? body.firmware.slice(0, 40) : null,
      selectedAgentId: AUTO_AGENT_ID,
    };
    store.devices.push(device);
    save();
    return send(res, 201, {
      deviceId: device.id,
      deviceToken: token,
      agents: agents.map(publicAgent),
      selectedAgentId: device.selectedAgentId,
    });
  }

  // ----- owner device management -----
  if (req.method === 'GET' && path === '/api/gadget/devices') {
    requireOwner(req);
    return send(res, 200, { devices: store.devices.map(publicDevice) });
  }
  const findMe = /^\/api\/gadget\/devices\/([\w-]+)\/find-me$/.exec(path);
  if (req.method === 'POST' && findMe) {
    requireOwner(req);
    const device = store.devices.find((d) => d.id === findMe[1]);
    if (!device) return send(res, 404, { error: 'No such device' });
    const command = { id: randomUUID(), deviceId: device.id, type: 'find_me', status: 'pending', createdAt: now(), ackedAt: null };
    store.commands.push(command);
    save();
    return send(res, 201, { command });
  }
  const ownerAgent = /^\/api\/gadget\/devices\/([\w-]+)\/agent$/.exec(path);
  if (req.method === 'POST' && ownerAgent) {
    requireOwner(req);
    const device = store.devices.find((d) => d.id === ownerAgent[1]);
    if (!device) return send(res, 404, { error: 'No such device' });
    const body = await readJson(req);
    return setDeviceAgent(res, device, body.agentId);
  }
  if (req.method === 'POST' && path === '/api/gadget/approvals') {
    requireOwner(req);
    const body = await readJson(req);
    const approval = {
      id: randomUUID(),
      deviceId: typeof body.deviceId === 'string' ? body.deviceId : null,
      agentId: typeof body.agentId === 'string' ? body.agentId : null,
      title: String(body.title ?? 'Approval needed').slice(0, 200),
      action: String(body.action ?? '').slice(0, 200),
      detail: String(body.detail ?? '').slice(0, 2000),
      status: 'pending',
      createdAt: now(),
      decidedAt: null,
      approved: null,
    };
    store.approvals.push(approval);
    save();
    return send(res, 201, { approval });
  }
  if (req.method === 'GET' && path === '/api/gadget/tasks') {
    requireOwner(req);
    return send(res, 200, { tasks: store.tasks.slice(-100).reverse() });
  }

  // ----- device endpoints (Bearer token) -----
  if (seg[0] === 'api' && seg[1] === 'gadget' && path !== '/api/gadget/pair') {
    let device = null;
    try {
      device = requireDevice(req);
    } catch (err) {
      return send(res, err.statusCode ?? 401, { error: err.message });
    }
    if (device) {
      device.lastSeenAt = now();

      if (req.method === 'POST' && path === '/api/gadget/heartbeat') {
        const body = await readJson(req);
        if (typeof body.battery === 'number') device.battery = Math.max(0, Math.min(100, Math.round(body.battery)));
        if (typeof body.rssi === 'number') device.rssi = Math.round(body.rssi);
        if (typeof body.firmware === 'string') device.firmware = body.firmware.slice(0, 40);
        save();
        return send(res, 200, { ok: true, pendingCommands: pendingCommands(device.id).length });
      }

      if (req.method === 'GET' && path === '/api/gadget/poll') {
        save();
        return send(res, 200, {
          commands: pendingCommands(device.id),
          approvals: pendingApprovals(device.id),
          tasks: deviceTasks(device.id),
          selectedAgentId: device.selectedAgentId ?? AUTO_AGENT_ID,
          agents: agents.map(publicAgent),
        });
      }

      if (req.method === 'POST' && path === '/api/gadget/agent') {
        const body = await readJson(req);
        return setDeviceAgent(res, device, body.agentId);
      }

      if (req.method === 'POST' && path === '/api/gadget/voice') {
        const contentType = req.headers['content-type'] ?? '';
        let text;
        if (contentType.includes('application/json')) {
          const body = await readJson(req);
          text = String(body.text ?? '').trim();
          // A per-turn agent override wins over the stored selector choice.
          if (typeof body.agentId === 'string') {
            const chosen = resolveAgent(body.agentId);
            if (chosen) device.selectedAgentId = body.agentId;
          }
        } else {
          const audio = await readBody(req);
          text = (await transcribe(audio, contentType || 'audio/wav')).trim();
        }
        if (!text) throw Object.assign(new Error('Empty voice turn'), { statusCode: 400 });
        const agent = resolveAgent(device.selectedAgentId) ?? autoRoute(text);
        const task = {
          id: randomUUID(),
          deviceId: device.id,
          agentId: agent.id,
          agentName: agent.name,
          title: text.slice(0, 120),
          status: 'running',
          createdAt: now(),
          finishedAt: null,
          replyText: null,
          adapter: null,
        };
        store.tasks.push(task);
        save();
        const out = await runTurn({ text, agent, device });
        task.status = 'completed';
        task.finishedAt = now();
        task.replyText = out.replyText;
        task.adapter = out.adapter;
        save();
        return send(res, 200, {
          taskId: task.id,
          agent: publicAgent(agent),
          replyText: out.replyText,
          caption: out.replyText,
          // Real Nod TTS URL when configured; otherwise the bridge chime so
          // the gadget's playback path still exercises end-to-end.
          audioUrl: out.audioUrl ?? `/api/gadget/tts/${task.id}.wav`,
        });
      }

      const tts = /^\/api\/gadget\/tts\/([\w-]+)\.wav$/.exec(path);
      if (req.method === 'GET' && tts) {
        return send(res, 200, chimeWav(), 'audio/wav');
      }

      const decision = /^\/api\/gadget\/approvals\/([\w-]+)\/decision$/.exec(path);
      if (req.method === 'POST' && decision) {
        const body = await readJson(req);
        const approval = store.approvals.find((a) => a.id === decision[1]);
        if (!approval) return send(res, 404, { error: 'No such approval' });
        if (approval.status !== 'pending') return send(res, 409, { error: 'Approval already decided' });
        approval.status = body.approved === true ? 'approved' : 'denied';
        approval.approved = body.approved === true;
        approval.decidedAt = now();
        approval.decidedByDeviceId = device.id;
        save();
        return send(res, 200, { approval });
      }

      const ack = /^\/api\/gadget\/commands\/([\w-]+)\/ack$/.exec(path);
      if (req.method === 'POST' && ack) {
        const command = store.commands.find((c) => c.id === ack[1] && c.deviceId === device.id);
        if (!command) return send(res, 404, { error: 'No such command' });
        command.status = 'acked';
        command.ackedAt = now();
        save();
        return send(res, 200, { command });
      }
    }
  }

  return send(res, 404, { error: 'Not found' });
}

function resolveAgent(agentId) {
  if (!agentId || agentId === AUTO_AGENT_ID) return null;
  return agentById(agentId);
}
function setDeviceAgent(res, device, agentId) {
  if (agentId !== AUTO_AGENT_ID && !agentById(agentId)) {
    return send(res, 400, { error: 'Unknown agentId' });
  }
  device.selectedAgentId = agentId;
  save();
  return send(res, 200, { selectedAgentId: device.selectedAgentId });
}

const port = Number(process.env.PORT ?? 4321);
import { pathToFileURL } from 'node:url';
if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  createServer((req, res) => {
    route(req, res).catch((err) => {
      send(res, err.statusCode ?? 500, { error: err.message ?? 'Server error' });
    });
  }).listen(port, () => {
    console.log(`nod-gadget bridge listening on :${port} (nodConfigured=${nodConfigured()})`);
  });
}

export { route };
