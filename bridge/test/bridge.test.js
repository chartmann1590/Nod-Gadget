// End-to-end tests for the gadget bridge device protocol.
// Run: node --test  (from bridge/) — spins the real HTTP server on an
// ephemeral port with a throwaway store file.
import { test, before, after } from 'node:test';
import assert from 'node:assert/strict';
import { createServer } from 'node:http';
import { mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';

const dir = mkdtempSync(join(tmpdir(), 'nod-gadget-test-'));
process.env.NOD_GADGET_STORE = join(dir, 'data.json');
process.env.NOD_GADGET_OWNER_KEY = 'test-owner-key';

const { route } = await import('../src/server.js');

let server;
let base;
const owner = { 'x-owner-key': 'test-owner-key', 'content-type': 'application/json' };
let deviceAuth;
let deviceId;

async function call(method, path, { headers = {}, body } = {}) {
  const res = await fetch(`${base}${path}`, {
    method,
    headers,
    body: body === undefined ? undefined : typeof body === 'string' ? body : JSON.stringify(body),
  });
  const text = await res.text();
  let json;
  try {
    json = JSON.parse(text);
  } catch {
    json = null;
  }
  return { status: res.status, json, text, headers: res.headers };
}

before(async () => {
  server = createServer((req, res) => {
    route(req, res).catch((err) => {
      res.writeHead(err.statusCode ?? 500, { 'content-type': 'application/json' });
      res.end(JSON.stringify({ error: err.message }));
    });
  });
  await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));
  base = `http://127.0.0.1:${server.address().port}`;
});

after(async () => {
  server.close();
  rmSync(dir, { recursive: true, force: true });
});

test('health is up and agents list includes Auto + the six real agents', async () => {
  const health = await call('GET', '/api/gadget/health');
  assert.equal(health.status, 200);
  assert.equal(health.json.ok, true);

  const list = await call('GET', '/api/gadget/agents');
  assert.equal(list.status, 200);
  assert.equal(list.json.auto.id, 'auto');
  const names = list.json.agents.map((a) => a.name);
  assert.deepEqual(names, ['Nod', 'PC Operator', 'Homelab', 'Church', 'Calls', 'Content']);
  for (const a of list.json.agents) assert.ok(a.avatarUrl.endsWith(a.avatarFile));
});

test('avatar PNGs are served', async () => {
  const res = await fetch(`${base}/api/gadget/avatars/avatar_church.png`);
  assert.equal(res.status, 200);
  assert.match(res.headers.get('content-type'), /image\/png/);
  const bytes = Buffer.from(await res.arrayBuffer());
  assert.equal(bytes.subarray(0, 4).toString('hex'), '89504e47');
});

test('owner endpoints reject a missing owner key', async () => {
  const res = await call('POST', '/api/gadget/pairing-codes', { body: {} });
  assert.equal(res.status, 401);
});

test('pairing flow: code -> pair -> device token works, code is single-use', async () => {
  const issued = await call('POST', '/api/gadget/pairing-codes', { headers: owner, body: { deviceName: 'Test Gadget' } });
  assert.equal(issued.status, 201);
  assert.match(issued.json.code, /^\d{6}$/);

  const paired = await call('POST', '/api/gadget/pair', {
    headers: { 'content-type': 'application/json' },
    body: { code: issued.json.code, name: 'Test Gadget', model: 'waveshare-esp32s3-amoled-1.75c', firmware: '0.1.0' },
  });
  assert.equal(paired.status, 201);
  assert.ok(paired.json.deviceToken.length >= 32);
  assert.equal(paired.json.agents.length, 6);
  deviceId = paired.json.deviceId;
  deviceAuth = { authorization: `Bearer ${paired.json.deviceToken}`, 'content-type': 'application/json' };

  const again = await call('POST', '/api/gadget/pair', {
    headers: { 'content-type': 'application/json' },
    body: { code: issued.json.code },
  });
  assert.equal(again.status, 400);

  const badToken = await call('GET', '/api/gadget/poll', { headers: { authorization: 'Bearer nope' } });
  assert.equal(badToken.status, 401);
});

test('heartbeat updates battery and the owner device list shows the device online', async () => {
  const hb = await call('POST', '/api/gadget/heartbeat', { headers: deviceAuth, body: { battery: 87, rssi: -52 } });
  assert.equal(hb.status, 200);
  const devices = await call('GET', '/api/gadget/devices', { headers: owner });
  const mine = devices.json.devices.find((d) => d.id === deviceId);
  assert.equal(mine.battery, 87);
  assert.equal(mine.online, true);
  assert.equal(mine.selectedAgentId, 'auto');
});

test('agent selector: picking Church sticks, and voice turns go to Church', async () => {
  const churchId = 'church';
  const set = await call('POST', '/api/gadget/agent', { headers: deviceAuth, body: { agentId: churchId } });
  assert.equal(set.status, 200);
  assert.equal(set.json.selectedAgentId, churchId);

  const poll = await call('GET', '/api/gadget/poll', { headers: deviceAuth });
  assert.equal(poll.json.selectedAgentId, churchId);

  // Even a homelab-flavoured request must go to the selected agent.
  const turn = await call('POST', '/api/gadget/voice', {
    headers: deviceAuth,
    body: { text: 'restart the docker containers please' },
  });
  assert.equal(turn.status, 200);
  assert.equal(turn.json.agent.id, churchId);
  assert.equal(turn.json.agent.name, 'Church');
  assert.equal(turn.json.agent.avatarFile, 'avatar_church.png');
  assert.ok(turn.json.replyText.length > 0);
  assert.ok(turn.json.audioUrl.includes(turn.json.taskId));
});

test('back in Auto mode, routing follows the words (church -> Church, default -> Nod)', async () => {
  await call('POST', '/api/gadget/agent', { headers: deviceAuth, body: { agentId: 'auto' } });
  const church = await call('POST', '/api/gadget/voice', {
    headers: deviceAuth,
    body: { text: 'put the worship slides up for Sunday' },
  });
  assert.equal(church.json.agent.name, 'Church');
  const plain = await call('POST', '/api/gadget/voice', {
    headers: deviceAuth,
    body: { text: 'what is on my plate today' },
  });
  assert.equal(plain.json.agent.name, 'Nod');
  assert.equal(plain.json.agent.avatarFile, 'avatar_nod.png');
});

test('tasks are tracked for the device with the answering agent recorded', async () => {
  const poll = await call('GET', '/api/gadget/poll', { headers: deviceAuth });
  assert.ok(poll.json.tasks.length >= 3);
  const latest = poll.json.tasks[0];
  assert.equal(latest.status, 'completed');
  assert.ok(latest.agentName);
  assert.ok(latest.replyText);
});

test('approval round-trip: owner creates, device sees it in poll, approves it', async () => {
  const created = await call('POST', '/api/gadget/approvals', {
    headers: owner,
    body: { title: 'Send the email?', action: 'gmail.send', detail: 'To Pastor Amy about Sunday streaming', agentId: 'nod' },
  });
  assert.equal(created.status, 201);
  const id = created.json.approval.id;

  const poll = await call('GET', '/api/gadget/poll', { headers: deviceAuth });
  assert.ok(poll.json.approvals.some((a) => a.id === id));

  const decided = await call('POST', `/api/gadget/approvals/${id}/decision`, {
    headers: deviceAuth,
    body: { approved: true },
  });
  assert.equal(decided.status, 200);
  assert.equal(decided.json.approval.status, 'approved');

  const twice = await call('POST', `/api/gadget/approvals/${id}/decision`, {
    headers: deviceAuth,
    body: { approved: false },
  });
  assert.equal(twice.status, 409);
});

test('find-me: owner queues it, device polls it, acks it', async () => {
  const queued = await call('POST', `/api/gadget/devices/${deviceId}/find-me`, { headers: owner, body: {} });
  assert.equal(queued.status, 201);
  const commandId = queued.json.command.id;

  const poll = await call('GET', '/api/gadget/poll', { headers: deviceAuth });
  assert.ok(poll.json.commands.some((c) => c.id === commandId && c.type === 'find_me'));

  const ack = await call('POST', `/api/gadget/commands/${commandId}/ack`, { headers: deviceAuth, body: {} });
  assert.equal(ack.status, 200);
  assert.equal(ack.json.command.status, 'acked');

  const afterPoll = await call('GET', '/api/gadget/poll', { headers: deviceAuth });
  assert.ok(!afterPoll.json.commands.some((c) => c.id === commandId));
});

test('TTS placeholder WAV is served for a completed task', async () => {
  const poll = await call('GET', '/api/gadget/poll', { headers: deviceAuth });
  const taskId = poll.json.tasks[0].id;
  const res = await fetch(`${base}/api/gadget/tts/${taskId}.wav`, { headers: deviceAuth });
  assert.equal(res.status, 200);
  assert.match(res.headers.get('content-type'), /audio\/wav/);
  const bytes = Buffer.from(await res.arrayBuffer());
  assert.equal(bytes.subarray(0, 4).toString(), 'RIFF');
});
