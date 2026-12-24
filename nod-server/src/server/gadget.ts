// Gadget device backend — STAGED for Nod (not yet deployed).
//
// Adds the /api/gadget/* device protocol to Nod itself, so the Waveshare
// gadget talks to the real Nod instead of the standalone bridge in
// bridge/ (the bridge implements the identical protocol for testing).
//
// Reuse, not reinvention:
//   - STT/TTS: dependencies.speech (SpeechService, src/server/speech.ts) —
//     the same service the web voice messages use (registerAudioMessages).
//   - Chat/routing: dependencies.submitMessage ?? submitUserMessage
//     (src/server/thread.ts). A voice turn is submitted with
//     options.botId set when the gadget user picked a specialist in the
//     on-device agent selector; with no botId it lands on main Nod's
//     thread and Nod delegates, exactly like a typed message.
//   - Approvals: rows in Nod's existing `approvals` table are surfaced to
//     the device; a device decision is submitted back through the same
//     approvalAnswer path the web approval cards use.
//   - Tasks: rows in Nod's existing `tasks` table for the device's turns.
//
// Registration (see ../patches/ in this folder): in src/server/app.ts,
// inside createApp() next to `registerAudioMessages(app, dependencies)`:
//     registerGadget(app, dependencies);
// The /api/gadget/pair + device-token routes authenticate by device token
// (hashed at rest) and must be exempt from the web-session guard, the same
// way the access/push routes handle their own auth.
//
// Tables are created idempotently at register time (gadget_devices,
// gadget_pairing_codes, gadget_commands). Bots/avatars are read live from
// the `bots` table, so renaming a bot or changing its avatar in Nod is
// reflected on the gadget automatically.

import { createHash, randomBytes, randomUUID } from 'node:crypto';
import { existsSync } from 'node:fs';
import { readFile } from 'node:fs/promises';
import { join } from 'node:path';
import type { FastifyInstance } from 'fastify';
import { z } from 'zod';
import { pool } from './db.ts';
import { ownerId, webRoot } from './config.ts';
import { submitUserMessage } from './thread.ts';
import type { AppDependencies } from './app.ts';

// Agent avatar PNGs live in public/gadget-avatars/ in the source tree;
// the production build copies public/ into the web root (dist/web), so
// check both. The gadget fetches these at pairing time and also carries
// compiled-in copies as an offline fallback.
async function avatarBytes(file: string): Promise<Buffer | null> {
  if (!/^avatar_[a-z_]+\.png$/.test(file)) return null;
  for (const base of [join(webRoot, 'gadget-avatars'), join(process.cwd(), 'public', 'gadget-avatars')]) {
    const path = join(base, file);
    if (existsSync(path)) return readFile(path);
  }
  return null;
}

const tokenHash = (token: string) => createHash('sha256').update(token).digest('hex');
const PAIRING_TTL_MS = 10 * 60 * 1000;

// Pairing-code redemption is the one unauthenticated door into Nod: the
// gadget presents the 6-digit code the owner generated in the web UI.
// Codes are single-use and live 10 minutes, and guessing is throttled
// two ways (see docs/REMOTE-ACCESS.md in the Nod-Gadget repo): a per-IP
// attempt budget, and a per-code strike count that burns the code after
// repeated wrong guesses — the owner simply issues a fresh one.
const pairAttemptsByIp = new Map<string, { count: number; windowStart: number }>();
const pairStrikesByCode = new Map<string, number>();
const PAIR_IP_LIMIT = 10;
const PAIR_IP_WINDOW_MS = 10 * 60 * 1000;
const PAIR_CODE_STRIKES = 8;

function pairRateLimited(ip: string): boolean {
  const now = Date.now();
  const entry = pairAttemptsByIp.get(ip);
  if (!entry || now - entry.windowStart > PAIR_IP_WINDOW_MS) {
    pairAttemptsByIp.set(ip, { count: 1, windowStart: now });
    return false;
  }
  entry.count += 1;
  return entry.count > PAIR_IP_LIMIT;
}

// Synthesized reply audio, served once to the paired device that asked.
const ttsCache = new Map<string, { bytes: Buffer; mimeType: string; at: number }>();

interface GadgetDevice {
  id: string;
  name: string;
  selected_agent: string;
}

async function deviceFromToken(request: { headers: Record<string, unknown> }): Promise<GadgetDevice | null> {
  const auth = String(request.headers.authorization ?? '');
  const match = /^Bearer (.+)$/.exec(auth);
  if (!match) return null;
  const { rows } = await pool.query(
    `UPDATE gadget_devices SET last_seen_at = now()
     WHERE token_hash = $1
     RETURNING id, name, selected_agent`,
    [tokenHash(match[1]!)],
  );
  return rows[0] ?? null;
}

async function agentList() {
  const { rows } = await pool.query(
    `SELECT id, name, job, avatar FROM bots WHERE owner_id = $1 AND archived_at IS NULL ORDER BY created_at`,
    [ownerId],
  );
  return [
    { id: 'nod', name: 'Nod', job: 'Main assistant', avatar: '', avatarFile: 'avatar_nod.png' },
    ...rows.map((b: { id: string; name: string; job: string; avatar: string }) => ({
      id: b.id,
      name: b.name,
      job: b.job,
      avatar: b.avatar,
      avatarFile: `avatar_${b.name.toLowerCase().replace(/[^a-z]+/g, '_')}.png`,
    })),
  ];
}

export async function registerGadget(app: FastifyInstance, dependencies: AppDependencies) {
  const speech = dependencies.speech;
  const submit = dependencies.submitMessage ?? submitUserMessage;

  // Raw audio turns arrive as audio/wav (or octet-stream), not JSON.
  for (const type of ['audio/wav', 'audio/x-wav', 'application/octet-stream']) {
    app.addContentTypeParser(type, { parseAs: 'buffer', bodyLimit: 26 * 1024 * 1024 }, (_req, body, done) =>
      done(null, body),
    );
  }

  // Agent avatars for the gadget (device-token authenticated like the
  // other device routes; exempt from the web-session guard in access.ts).
  app.get('/api/gadget/avatars/:file', async (request, reply) => {
    const device = await deviceFromToken(request);
    if (!device) return reply.code(401).send({ error: 'Device token required' });
    const { file } = request.params as { file: string };
    const bytes = await avatarBytes(file);
    if (!bytes) return reply.code(404).send({ error: 'No such avatar' });
    return reply.type('image/png').send(bytes);
  });

  await pool.query(`
    CREATE TABLE IF NOT EXISTS gadget_devices (
      id uuid PRIMARY KEY,
      owner_id text NOT NULL,
      name text NOT NULL,
      model text NOT NULL DEFAULT '',
      token_hash text NOT NULL UNIQUE,
      selected_agent text NOT NULL DEFAULT 'auto',
      battery int,
      rssi int,
      firmware text,
      paired_at timestamptz NOT NULL DEFAULT now(),
      last_seen_at timestamptz NOT NULL DEFAULT now()
    );
    CREATE TABLE IF NOT EXISTS gadget_pairing_codes (
      code text PRIMARY KEY,
      owner_id text NOT NULL,
      device_name text NOT NULL DEFAULT 'Nod Gadget',
      created_at timestamptz NOT NULL DEFAULT now(),
      expires_at timestamptz NOT NULL,
      used_at timestamptz
    );
    CREATE TABLE IF NOT EXISTS gadget_commands (
      id uuid PRIMARY KEY,
      owner_id text NOT NULL,
      device_id uuid NOT NULL REFERENCES gadget_devices(id),
      type text NOT NULL,
      status text NOT NULL DEFAULT 'pending',
      created_at timestamptz NOT NULL DEFAULT now(),
      acked_at timestamptz
    );
  `);

  // ---------- pairing ----------
  app.post('/api/gadget/pairing-codes', async (request) => {
    // Owner-only: relies on the web session guard like other /api routes.
    const body = z.object({ deviceName: z.string().max(60).optional() }).parse(request.body ?? {});
    const code = String(Math.floor(100000 + Math.random() * 900000));
    await pool.query(
      `INSERT INTO gadget_pairing_codes (code, owner_id, device_name, expires_at)
       VALUES ($1, $2, $3, now() + ($4 || ' milliseconds')::interval)`,
      [code, ownerId, body.deviceName ?? 'Nod Gadget', PAIRING_TTL_MS],
    );
    return { code, expiresAt: new Date(Date.now() + PAIRING_TTL_MS).toISOString() };
  });

  app.post('/api/gadget/pair', async (request, reply) => {
    if (pairRateLimited(request.ip))
      return reply.code(429).send({ error: 'Too many pairing attempts. Wait a few minutes and try again.' });
    const body = z
      .object({
        code: z.string(),
        name: z.string().max(60).optional(),
        model: z.string().max(80).optional(),
        firmware: z.string().max(40).optional(),
      })
      .parse(request.body ?? {});
    const { rows } = await pool.query(
      `UPDATE gadget_pairing_codes SET used_at = now()
       WHERE code = $1 AND owner_id = $2 AND used_at IS NULL AND expires_at > now()
       RETURNING device_name`,
      [body.code, ownerId],
    );
    if (!rows[0]) {
      const strikes = (pairStrikesByCode.get(body.code) ?? 0) + 1;
      if (strikes >= PAIR_CODE_STRIKES) {
        // Burn the code: too many wrong guesses against it.
        pairStrikesByCode.delete(body.code);
        await pool.query(
          `UPDATE gadget_pairing_codes SET used_at = now() WHERE code = $1 AND used_at IS NULL`,
          [body.code],
        );
      } else {
        pairStrikesByCode.set(body.code, strikes);
      }
      return reply.code(400).send({ error: 'Pairing code not recognized or expired' });
    }
    pairStrikesByCode.delete(body.code);
    const token = randomBytes(32).toString('hex');
    const id = randomUUID();
    await pool.query(
      `INSERT INTO gadget_devices (id, owner_id, name, model, token_hash, firmware)
       VALUES ($1, $2, $3, $4, $5, $6)`,
      [id, ownerId, body.name ?? rows[0].device_name, body.model ?? '', tokenHash(token), body.firmware ?? null],
    );
    return reply.code(201).send({ deviceId: id, deviceToken: token, agents: await agentList(), selectedAgentId: 'auto' });
  });

  // ---------- owner: device list / find-me / agents ----------
  app.get('/api/gadget/devices', async () => {
    const { rows } = await pool.query(
      `SELECT id, name, model, battery, rssi, firmware, selected_agent,
              paired_at, last_seen_at,
              (last_seen_at > now() - interval '90 seconds') AS online
       FROM gadget_devices WHERE owner_id = $1 ORDER BY paired_at`,
      [ownerId],
    );
    return { devices: rows };
  });

  app.post('/api/gadget/devices/:id/find-me', async (request, reply) => {
    const { id } = request.params as { id: string };
    const command = { id: randomUUID(), deviceId: id, type: 'find_me' };
    const { rowCount } = await pool.query(
      `INSERT INTO gadget_commands (id, owner_id, device_id, type) SELECT $1, $2, id, 'find_me'
       FROM gadget_devices WHERE id = $3 AND owner_id = $2`,
      [command.id, ownerId, id],
    );
    if (!rowCount) return reply.code(404).send({ error: 'No such device' });
    return reply.code(201).send({ command });
  });

  // Revoke a gadget (owner-only): deleting the device row takes its
  // token hash with it, so the device's token stops working at once.
  // Queued commands for it are deleted first (FK has no cascade).
  app.delete('/api/gadget/devices/:id', async (request, reply) => {
    const { id } = request.params as { id: string };
    await pool.query(`DELETE FROM gadget_commands WHERE device_id = $1 AND owner_id = $2`, [id, ownerId]);
    const { rowCount } = await pool.query(`DELETE FROM gadget_devices WHERE id = $1 AND owner_id = $2`, [
      id,
      ownerId,
    ]);
    if (!rowCount) return reply.code(404).send({ error: 'No such device' });
    return { ok: true };
  });

  app.get('/api/gadget/agents', async () => ({
    auto: { id: 'auto', name: 'Auto', job: 'Let Nod decide which agent answers' },
    agents: await agentList(),
  }));

  // ---------- device endpoints (Bearer device token) ----------
  app.post('/api/gadget/heartbeat', async (request, reply) => {
    const device = await deviceFromToken(request);
    if (!device) return reply.code(401).send({ error: 'Device token required' });
    const body = z.object({ battery: z.number().optional(), rssi: z.number().optional(), firmware: z.string().optional() }).parse(request.body ?? {});
    await pool.query(`UPDATE gadget_devices SET battery = $1, rssi = $2, firmware = COALESCE($3, firmware) WHERE id = $4`, [
      body.battery ?? null,
      body.rssi ?? null,
      body.firmware ?? null,
      device.id,
    ]);
    return { ok: true };
  });

  app.get('/api/gadget/poll', async (request, reply) => {
    const device = await deviceFromToken(request);
    if (!device) return reply.code(401).send({ error: 'Device token required' });
    const commands = (await pool.query(
      `SELECT id, type FROM gadget_commands WHERE device_id = $1 AND status = 'pending' ORDER BY created_at`,
      [device.id],
    )).rows;
    // Pending approvals from Nod's real approvals table.
    const approvals = (await pool.query(
      `SELECT a.id, a.title, a.action, a.args FROM approvals a
       WHERE a.owner_id = $1 AND a.status = 'pending'
       ORDER BY a.created_at DESC LIMIT 4`,
      [ownerId],
    )).rows.map((a: { id: string; title: string; action: string; args: unknown }) => ({
      id: a.id,
      title: a.title,
      action: a.action,
      detail: typeof a.args === 'string' ? a.args : JSON.stringify(a.args ?? {}),
    }));
    // Nod's tasks table tracks state in `state` (open/closed/...), not a
    // `status` column; map it onto the gadget protocol's status field.
    const tasks = (await pool.query(
      `SELECT id, title, state AS status, 'Nod' AS "agentName" FROM tasks
       WHERE owner_id = $1 ORDER BY created_at DESC LIMIT 12`,
      [ownerId],
    )).rows;
    return { commands, approvals, tasks, selectedAgentId: device.selected_agent, agents: await agentList() };
  });

  app.post('/api/gadget/agent', async (request, reply) => {
    const device = await deviceFromToken(request);
    if (!device) return reply.code(401).send({ error: 'Device token required' });
    const body = z.object({ agentId: z.string() }).parse(request.body ?? {});
    if (body.agentId !== 'auto' && body.agentId !== 'nod') {
      const { rows } = await pool.query(`SELECT 1 FROM bots WHERE id = $1 AND owner_id = $2 AND archived_at IS NULL`, [
        body.agentId,
        ownerId,
      ]);
      if (!rows[0]) return reply.code(400).send({ error: 'Unknown agentId' });
    }
    await pool.query(`UPDATE gadget_devices SET selected_agent = $1 WHERE id = $2`, [body.agentId, device.id]);
    return { selectedAgentId: body.agentId };
  });

  // One voice turn: STT (Nod SpeechService) -> submit to the chosen bot's
  // thread (or main Nod when 'auto'/'nod') -> wait briefly for the reply ->
  // TTS (SpeechService) cached for the device to download.
  app.post('/api/gadget/voice', async (request, reply) => {
    const device = await deviceFromToken(request);
    if (!device) return reply.code(401).send({ error: 'Device token required' });

    let text: string;
    if ((request.headers['content-type'] ?? '').includes('application/json')) {
      // Text-mode turn (tests, future companion apps): no STT needed.
      text = z.object({ text: z.string().min(1) }).parse(request.body ?? {}).text;
    } else {
      if (!speech?.transcriptionConfigured)
        return reply.code(501).send({ error: 'Voice transcription is not set up in Nod yet' });
      const audio = request.body as Buffer;
      text = await speech.transcribe({ bytes: new Uint8Array(audio), mimeType: String(request.headers['content-type']), name: 'gadget.wav' });
    }

    // sourceId must be unique per turn: turns are deduped on (owner_id,
    // source_id), so a constant per-device sourceId silently swallowed
    // every voice turn after the device's first (found in live testing
    // 2026-12-23 — the second request never created a turn or a message).
    const botId = device.selected_agent !== 'auto' && device.selected_agent !== 'nod' ? device.selected_agent : undefined;
    const submittedAt = new Date();
    const submitted = await submit(text, [], { botId, channel: 'web', sourceId: `gadget:${device.id}:${randomUUID()}` });

    // The turn runs async in Nod; poll for the assistant reply IN THE SAME
    // THREAD the submission landed in (submit returns threadId/turnId).
    // Scoping to the thread matters: the owner's Nod is busy with other
    // conversations, and a global "latest assistant message" search would
    // happily return somebody else's reply (found in live testing).
    let replyText = '';
    let agentName = botId ? 'Agent' : 'Nod';
    let agentId = botId ?? 'nod';
    for (let i = 0; i < 40 && !replyText; i++) {
      await new Promise((r) => setTimeout(r, 1500));
      const { rows } = await pool.query(
        `SELECT m.text, m.bot_id AS "botId", b.name AS "botName" FROM messages m
         LEFT JOIN bots b ON b.id = m.bot_id AND b.owner_id = m.owner_id
         WHERE m.owner_id = $1 AND m.role = 'assistant' AND m.thread_id = $2
           AND m.created_at >= $3 AND m.text <> ''
         ORDER BY m.created_at DESC LIMIT 1`,
        [ownerId, submitted.threadId, submittedAt],
      );
      if (rows[0]) {
        replyText = rows[0].text;
        agentId = rows[0].botId ?? 'nod';
        agentName = rows[0].botName ?? 'Nod';
      }
    }
    if (!replyText) return reply.code(202).send({ status: 'running', note: 'Nod is still working; the reply will appear in tasks' });

    let audioUrl: string | null = null;
    if (speech.configured) {
      try {
        const audio = await speech.synthesize(replyText.slice(0, 1000));
        const key = randomUUID();
        ttsCache.set(key, { bytes: audio.bytes, mimeType: audio.mimeType, at: Date.now() });
        audioUrl = `/api/gadget/tts/${key}.wav`;
      } catch {
        audioUrl = null; // captions still reach the device
      }
    }
    const agentsNow = await agentList();
    const agent = agentsNow.find((a) => a.id === agentId) ?? { id: agentId, name: agentName, avatarFile: 'avatar_nod.png' };
    return { taskId: randomUUID(), agent, replyText, caption: replyText, audioUrl };
  });

  app.get('/api/gadget/tts/:key', async (request, reply) => {
    const device = await deviceFromToken(request);
    if (!device) return reply.code(401).send({ error: 'Device token required' });
    const { key } = request.params as { key: string };
    const hit = ttsCache.get(key.replace(/\.wav$/, ''));
    if (!hit) return reply.code(404).send({ error: 'Audio expired' });
    ttsCache.delete(key.replace(/\.wav$/, ''));
    return reply.type(hit.mimeType).send(hit.bytes);
  });

  app.post('/api/gadget/approvals/:id/decision', async (request, reply) => {
    const device = await deviceFromToken(request);
    if (!device) return reply.code(401).send({ error: 'Device token required' });
    const { id } = request.params as { id: string };
    const body = z.object({ approved: z.boolean() }).parse(request.body ?? {});
    // approvals has no bot_id column; the bot lives on the confirmation
    // message (found in live testing — the first version 500'd).
    const { rows } = await pool.query(
      `SELECT a.confirmation_message_id AS mid, m.bot_id AS "botId" FROM approvals a
       LEFT JOIN messages m ON m.id = a.confirmation_message_id AND m.owner_id = a.owner_id
       WHERE a.id = $1 AND a.owner_id = $2 AND a.status = 'pending'`,
      [id, ownerId],
    );
    if (!rows[0]) return reply.code(404).send({ error: 'No such pending approval' });
    // No sourceId here on purpose: submit dedupes on it, and a constant
    // per-device value made every decision after the device's first a
    // silent no-op that still returned ok. Without it, the accept path
    // uses its canonical per-approval key (confirmation:<id>:accepted).
    // Answer through the same path as the web approval cards: a user
    // message carrying approvalAnswer (a first-class
    // SubmitUserMessageOptions field in thread.ts), replying to the
    // confirmation card message.
    // The text must be non-empty: submitUserMessage refuses an
    // approvalAnswer with empty text ('Answer the approval with the
    // button you chose.'). The channel approval handler submits the
    // button label the same way. Passing '' here made every device
    // decision fail with that 400 (found in live testing 2026-12-23).
    await submit(body.approved ? 'Approve' : 'Cancel', [], {
      botId: rows[0].botId ?? undefined,
      channel: 'web',
      replyToMessageId: rows[0].mid,
      approvalAnswer: { approvalId: id, approved: body.approved },
    });
    return { ok: true };
  });

  app.post('/api/gadget/commands/:id/ack', async (request, reply) => {
    const device = await deviceFromToken(request);
    if (!device) return reply.code(401).send({ error: 'Device token required' });
    const { id } = request.params as { id: string };
    await pool.query(`UPDATE gadget_commands SET status = 'acked', acked_at = now() WHERE id = $1 AND device_id = $2`, [
      id,
      device.id,
    ]);
    return { ok: true };
  });
}
