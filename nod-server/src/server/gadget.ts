// Gadget device backend.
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
//   - Tasks: the list of Nod's own Tasks page (dependencies.taskLedger), with
//     the upcoming schedules in it.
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

import { createHash, randomBytes, randomInt, randomUUID } from 'node:crypto';
import { createReadStream, existsSync } from 'node:fs';
import { readFile, stat } from 'node:fs/promises';
import { join } from 'node:path';
import type { FastifyInstance } from 'fastify';
import { z } from 'zod';
import { pool } from './db.ts';
import { ownerId, webRoot } from './config.ts';
import { decodeGadgetAudio, encodeGadgetAudio, gadgetAudioType } from './gadget-audio.ts';
import { gadgetUrl } from './gadget-url.ts';
import { submitUserMessage } from './thread.ts';
import type { AppDependencies } from './app.ts';
import type { Task } from '../shared/contracts.ts';

// Agent avatar PNGs live in public/gadget-avatars/ in the source tree;
// the production build copies public/ into the web root (dist/web), so
// check both. The gadget fetches these at pairing time and also carries
// compiled-in copies as an offline fallback.
async function avatarBytes(file: string): Promise<Buffer | null> {
  if (!/^avatar_[a-z_]+\.png$/.test(file)) return null;
  for (const base of [
    join(webRoot, 'gadget-avatars'),
    join(process.cwd(), 'public', 'gadget-avatars'),
  ]) {
    const path = join(base, file);
    if (existsSync(path)) return readFile(path);
  }
  return null;
}

// The phone apps are baked into the image when they are in public/gadget-app/
// at build time, next to a version.json such as {"version":"1.2.0"}.
const appTypes: Record<string, string> = {
  'nod-gadget.apk': 'application/vnd.android.package-archive',
  'nod-gadget.ipa': 'application/octet-stream',
};
const appFile = (file: string) =>
  [webRoot, join(process.cwd(), 'public')]
    .map((base) => join(base, 'gadget-app', file))
    .find((path) => existsSync(path));
async function phoneApp() {
  const path = appFile('version.json');
  let version: unknown;
  try {
    if (path) version = JSON.parse(await readFile(path, 'utf8')).version;
  } catch {
    // Unreadable is the same as absent.
  }
  return {
    version: typeof version === 'string' ? version : null,
    android: Boolean(appFile('nod-gadget.apk')),
    ios: Boolean(appFile('nod-gadget.ipa')),
  };
}

const hasAvatar = (file: string) =>
  [webRoot, join(process.cwd(), 'public')].some((base) =>
    existsSync(join(base, 'gadget-avatars', file)),
  )
    ? file
    : undefined;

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

// Synthesized reply audio. Kept for a while rather than deleted on first
// download, so a gadget whose connection drops can simply ask again.
const TTS_TTL_MS = 10 * 60 * 1000;
const TTS_MAX_ENTRIES = 24;
const SPOKEN_CHARS = 900;
const ttsCache = new Map<string, { audio: Promise<Buffer>; at: number }>();

function cacheSpeech(key: string, make: () => Promise<Buffer>): Promise<Buffer> {
  for (const [old, entry] of ttsCache) if (Date.now() - entry.at > TTS_TTL_MS) ttsCache.delete(old);
  const hit = ttsCache.get(key);
  if (hit) return hit.audio;
  while (ttsCache.size >= TTS_MAX_ENTRIES) ttsCache.delete(ttsCache.keys().next().value!);
  const audio = make();
  ttsCache.set(key, { audio, at: Date.now() });
  // A failed synthesis must not be remembered: the next request retries it.
  audio.catch(() => ttsCache.delete(key));
  return audio;
}

// The gadget's font only has ASCII, and it shows and speaks plain text.
export function gadgetText(value: string, limit = 4000): string {
  const text = value
    .replace(/```[^\n]*\n?/g, '')
    .replace(/!\[([^\]]*)\]\([^)]*\)/g, '$1')
    .replace(/\[([^\]]+)\]\([^)]*\)/g, '$1')
    .replace(/^\s{0,3}#{1,6}\s+/gm, '')
    .replace(/^\s{0,3}>\s?/gm, '')
    .replace(/^(\s*)[*+•]\s+/gm, '$1- ')
    .replace(/\*\*|__|`/g, '')
    .replace(/(^|\s)\*(\S[^*\n]*)\*/g, '$1$2')
    .replace(/[\u2018\u2019\u201B]/g, "'")
    .replace(/[\u201C\u201D]/g, '"')
    .replace(/\u2014/g, ' - ')
    .replace(/[\u2010-\u2013\u2212]/g, '-')
    .replace(/\u2026/g, '...')
    .replace(/\u00B0/g, ' degrees ')
    .replace(/\u2192/g, '->')
    .normalize('NFKD')
    .replace(/[^\n\x20-\x7E]/g, '')
    .replace(/[ \t]{2,}/g, ' ')
    .replace(/ +$/gm, '')
    .replace(/\n{3,}/g, '\n\n')
    .trim();
  return text.length <= limit ? text : `${text.slice(0, limit - 3).trimEnd()}...`;
}

// Speak whole sentences only; the full text is on the screen.
export function spokenText(value: string): string {
  const text = gadgetText(value).replace(/https?:\/\/\S+/g, 'a link');
  if (text.length <= SPOKEN_CHARS) return text;
  const head = text.slice(0, SPOKEN_CHARS);
  const end = Math.max(
    head.lastIndexOf('. '),
    head.lastIndexOf('? '),
    head.lastIndexOf('! '),
    head.lastIndexOf('\n'),
  );
  return head.slice(0, end > 200 ? end + 1 : SPOKEN_CHARS).trim();
}

/**
 * What an approval would do, letter for letter, because the owner decides by it.
 * The gadget only has ASCII letters: others are shown as their code, never left
 * out or replaced by similar ones.
 */
export function gadgetLiteral(value: string, limit: number): { text: string; complete: boolean } {
  const text = value
    .replace(/\r\n/g, '\n')
    .replace(/[^\n\x20-\x7E]/gu, (c) => `\\u{${c.codePointAt(0)!.toString(16)}}`);
  return text.length <= limit
    ? { text, complete: true }
    : { text: `${text.slice(0, limit - 3)}...`, complete: false };
}

// "Today 5:00 PM", "Tomorrow 8:00 AM", "Fri 8:00 AM" or "Jan 3 8:00 AM".
export function gadgetTime(at: Date, timeZone: string, now = new Date()): string {
  const local = (date: Date) => date.getTime() + utcOffsetMinutes(timeZone, date) * 60_000;
  const days = Math.floor(local(at) / 86_400_000) - Math.floor(local(now) / 86_400_000);
  const show = (options: Intl.DateTimeFormatOptions) =>
    new Intl.DateTimeFormat('en-US', { timeZone: 'UTC', ...options }).format(new Date(local(at)));
  const day =
    days === 0
      ? 'Today'
      : days === 1
        ? 'Tomorrow'
        : days > 1 && days < 7
          ? show({ weekday: 'short' })
          : show({ month: 'short', day: 'numeric' });
  // Newer ICU puts a narrow space before AM and PM, which the gadget's font lacks.
  return `${day} ${show({ hour: 'numeric', minute: '2-digit' }).replace(/\s/g, ' ')}`;
}

type GadgetTask = {
  title: string;
  agentName: string;
  status: string; // 'open' is shown as working, anything else as it is
  when?: string; // the next run of a schedule
  question?: string; // what Nod needs to know, when the status is 'needs you'
};

const TASK_ROWS = 16;

// Waiting for the owner first, then other open work, schedules and what is over.
export function gadgetTasks(
  tasks: Pick<Task, 'title' | 'status' | 'question' | 'now' | 'delegation' | 'botId'>[],
  schedules: { title: string; nextRun: Date; botId: string | null; running: boolean }[],
  agents: { id: string; name: string }[],
  timeZone: string,
  now = new Date(),
): GadgetTask[] {
  const name = (id?: string | null) =>
    gadgetText(agents.find((agent) => agent.id === id)?.name ?? 'Nod', 30);
  const rows = tasks.map((task) => ({
    rank: task.status === 'needs_you' ? 0 : ['done', 'cancelled'].includes(task.status) ? 3 : 1,
    title: gadgetText(task.title, 90),
    agentName: task.delegation ? gadgetText(task.delegation.name, 30) : name(task.botId),
    status: task.status === 'working' ? 'open' : task.status.replace('_', ' '),
    ...(task.status === 'needs_you'
      ? { question: gadgetText(task.question || task.now || 'Open this task in Nod.', 600) }
      : {}),
  }));
  const planned = schedules.map((schedule) => ({
    rank: schedule.running ? 1 : 2,
    title: gadgetText(schedule.title, 90),
    agentName: name(schedule.botId),
    status: schedule.running ? 'open' : 'scheduled',
    ...(schedule.running ? {} : { when: gadgetTime(schedule.nextRun, timeZone, now) }),
  }));
  return [...rows, ...planned]
    .sort((a, b) => a.rank - b.rank)
    .slice(0, TASK_ROWS)
    .map(({ rank: _rank, ...row }) => row);
}

export function utcOffsetMinutes(timeZone: string, at = new Date()): number {
  try {
    const parts = Object.fromEntries(
      new Intl.DateTimeFormat('en-US', {
        timeZone,
        hourCycle: 'h23',
        year: 'numeric',
        month: 'numeric',
        day: 'numeric',
        hour: 'numeric',
        minute: 'numeric',
        second: 'numeric',
      })
        .formatToParts(at)
        .map((part) => [part.type, Number(part.value)]),
    );
    const local = Date.UTC(
      parts.year!,
      parts.month! - 1,
      parts.day!,
      parts.hour!,
      parts.minute!,
      parts.second!,
    );
    return Math.round((local - at.getTime()) / 60_000);
  } catch {
    return 0;
  }
}

interface GadgetDevice {
  id: string;
  name: string;
  selected_agent: string;
}

async function deviceFromToken(request: {
  headers: Record<string, unknown>;
}): Promise<GadgetDevice | null> {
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
      avatarFile: hasAvatar(`avatar_${b.name.toLowerCase().replace(/[^a-z]+/g, '_')}.png`),
    })),
  ];
}

// With auto-approve on (Settings > Approvals) Nod answers approvals itself,
// also those from gadget chats, and keeps trying while an earlier step of the
// same task runs. So the gadget only asks about one that is stuck for long.
// to_jsonb keeps this working on a Nod without that setting.
const NEEDS_OWNER = `(a.created_at < now() - interval '10 minutes' OR NOT COALESCE(
  (SELECT (to_jsonb(p)->>'auto_approve')::boolean FROM preferences p WHERE p.owner_id = a.owner_id), false))`;

type TurnState = 'running' | 'needs_approval' | 'done' | 'failed' | 'cancelled';

// Where a gadget turn stands now. Approving something ends the turn that
// asked and continues in the approval's execution turn, so follow that
// chain and answer with the newest reply anywhere along it. A message sent
// while Nod is busy with the same task moves to that turn, and its own turn
// ends at once without a reply: follow the message as well.
// After the final answer Nod may condense the chat for over a minute before the
// turn ends. So a turn counts as done once 'final' is its newest event, came
// after the question, and is 5 seconds old (the text can be saved just after it).
async function turnProgress(turnId: string) {
  const { rows } = await pool.query<{
    id: string;
    status: string;
    reason: string | null;
    needsOwner: boolean;
    handingOver: boolean | null;
    answered: boolean | null;
  }>(
    `WITH RECURSIVE chain(id, depth) AS (
       SELECT $1::uuid, 0
       UNION
       SELECT n.id, c.depth + 1 FROM chain c CROSS JOIN LATERAL (
         SELECT a.execution_turn_id AS id FROM approvals a
         WHERE a.turn_id = c.id AND a.owner_id = $2
         UNION ALL
         SELECT m.turn_id FROM turns t
         JOIN messages m ON m.id = t.message_id AND m.owner_id = $2
         WHERE t.id = c.id AND m.turn_id <> t.id) n
       WHERE n.id IS NOT NULL AND c.depth < 20)
     SELECT u.id, u.status, u.waiting_reason AS reason,
       EXISTS (SELECT 1 FROM approvals a WHERE a.turn_id = u.id AND a.owner_id = $2
         AND a.status = 'pending' AND ${NEEDS_OWNER}) AS "needsOwner",
       u.finished_at > now() - interval '15 seconds' AND EXISTS (SELECT 1 FROM approvals a
         WHERE a.turn_id = u.id AND a.owner_id = $2 AND a.execution_turn_id IS NULL
         AND a.status NOT IN ('declined', 'expired')) AS "handingOver",
       (SELECT e.type = 'final' AND e.created_at < now() - interval '5 seconds'
          AND e.created_at > (SELECT m.created_at FROM turns q
            JOIN messages m ON m.id = q.message_id AND m.owner_id = $2 WHERE q.id = $1)
        FROM turn_events e WHERE e.turn_id = u.id AND (e.type <> 'final' OR e.run_id::text = u.id::text)
        ORDER BY e.created_at DESC, e.type = 'final' DESC LIMIT 1) AS answered
     FROM chain c
     JOIN turns u ON u.id = c.id AND u.owner_id = $2
     ORDER BY c.depth, u.created_at`,
    [turnId, ownerId],
  );
  const last = rows.at(-1);
  if (!last) return null;
  let state: TurnState = 'running';
  if (last.status === 'succeeded' || (last.status === 'running' && last.answered)) state = 'done';
  else if (last.status === 'failed') state = 'failed';
  // Approving cancels the turn that asked and starts another in its place.
  else if (last.status === 'cancelled') state = last.handingOver ? 'running' : 'cancelled';
  // A question back to the owner is an answer: it gets shown and spoken.
  else if (last.status === 'waiting')
    state = last.reason !== 'approval' ? 'done' : last.needsOwner ? 'needs_approval' : 'running';
  const { rows: messages } = await pool.query<{
    id: string;
    text: string;
    botId: string | null;
    botName: string | null;
  }>(
    `SELECT m.id, m.text, b.id AS "botId", b.name AS "botName" FROM messages m
     LEFT JOIN bots b ON b.id = COALESCE(m.speaker_bot_id, m.bot_id) AND b.owner_id = m.owner_id
     WHERE m.owner_id = $1 AND m.role = 'assistant' AND m.turn_id = ANY($2::uuid[])
       AND m.text <> '' AND m.hidden_at IS NULL
     ORDER BY m.created_at DESC, m.id DESC LIMIT 1`,
    [ownerId, rows.map((row) => row.id)],
  );
  return { state, message: messages[0] };
}

export async function registerGadget(app: FastifyInstance, dependencies: AppDependencies) {
  const speech = dependencies.speech;
  const speak = async (text: string): Promise<Buffer> => {
    const made = await speech!.synthesize(spokenText(text));
    // Nod's voices return Opus or MP3; the gadget plays PCM WAV only.
    if (!dependencies.normalizeAudio) throw new Error('Audio conversion is not available.');
    return Buffer.from(await dependencies.normalizeAudio(made.bytes, made.mimeType));
  };
  const submit = dependencies.submitMessage ?? submitUserMessage;

  // Raw audio turns arrive as audio/wav (or octet-stream), not JSON.
  // Screen captures arrive as image/bmp.
  for (const type of [
    'audio/wav',
    'audio/x-wav',
    'application/octet-stream',
    'image/bmp',
    gadgetAudioType,
  ]) {
    app.addContentTypeParser(
      type,
      { parseAs: 'buffer', bodyLimit: 26 * 1024 * 1024 },
      (_req, body, done) => done(null, body),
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
    -- NULL: its firmware cannot be locked from here.
    ALTER TABLE gadget_devices ADD COLUMN IF NOT EXISTS locked boolean;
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
    CREATE TABLE IF NOT EXISTS gadget_screenshots (
      device_id uuid PRIMARY KEY REFERENCES gadget_devices(id),
      data bytea NOT NULL,
      content_type text NOT NULL DEFAULT 'image/bmp',
      created_at timestamptz NOT NULL DEFAULT now()
    );
    -- Which turns a gadget may ask about: only the ones it started.
    CREATE TABLE IF NOT EXISTS gadget_turns (
      turn_id uuid NOT NULL,
      device_id uuid NOT NULL REFERENCES gadget_devices(id) ON DELETE CASCADE,
      created_at timestamptz NOT NULL DEFAULT now(),
      PRIMARY KEY (turn_id, device_id)
    );
  `);

  // ---------- pairing ----------
  app.post('/api/gadget/pairing-codes', async (request) => {
    // Owner-only: relies on the web session guard like other /api routes.
    const body = z.object({ deviceName: z.string().max(60).optional() }).parse(request.body ?? {});
    const code = String(randomInt(100000, 1000000));
    await pool.query(
      `INSERT INTO gadget_pairing_codes (code, owner_id, device_name, expires_at)
       VALUES ($1, $2, $3, now() + ($4 || ' milliseconds')::interval)`,
      [code, ownerId, body.deviceName ?? 'Nod Gadget', PAIRING_TTL_MS],
    );
    return {
      code,
      expiresAt: new Date(Date.now() + PAIRING_TTL_MS).toISOString(),
      // What to type on the gadget; the page falls back to its own address.
      address: gadgetUrl()?.origin ?? null,
    };
  });

  app.post('/api/gadget/pair', async (request, reply) => {
    if (pairRateLimited(request.ip))
      return reply
        .code(429)
        .send({ error: 'Too many pairing attempts. Wait a few minutes and try again.' });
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
      [
        id,
        ownerId,
        body.name ?? rows[0].device_name,
        body.model ?? '',
        tokenHash(token),
        body.firmware ?? null,
      ],
    );
    return reply.code(201).send({
      deviceId: id,
      deviceToken: token,
      agents: await agentList(),
      selectedAgentId: 'auto',
    });
  });

  // ---------- owner: device list / find-me / agents ----------
  // The phone app looks here for a newer version of itself. It has no Nod
  // session, and the files are the same ones that are public on GitHub.
  app.get('/api/gadget/app', async () => phoneApp());
  app.get('/api/gadget/app/:file', async (request, reply) => {
    const { file } = request.params as { file: string };
    const path = Object.hasOwn(appTypes, file) ? appFile(file) : undefined;
    if (!path) return reply.code(404).send({ error: 'Not found' });
    return reply
      .header('Content-Type', appTypes[file])
      .header('Content-Length', (await stat(path)).size)
      .header('Content-Disposition', `attachment; filename="${file}"`)
      .send(createReadStream(path));
  });

  app.get('/api/gadget/devices', async () => {
    const { rows } = await pool.query(
      `SELECT id, name, model, battery, rssi, firmware, selected_agent,
              paired_at, last_seen_at, locked,
              (SELECT c.type FROM gadget_commands c WHERE c.device_id = gadget_devices.id
                 AND c.status = 'pending' AND c.type IN ('lock', 'unlock')
               ORDER BY c.created_at DESC LIMIT 1) AS lock_pending,
              (last_seen_at > now() - interval '90 seconds') AS online
       FROM gadget_devices WHERE owner_id = $1 ORDER BY paired_at`,
      [ownerId],
    );
    return { devices: rows, phoneApp: await phoneApp() };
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

  // Lock or unlock a gadget from anywhere (owner-only). Only the newest wish
  // counts, and only firmware that reports its lock gets one.
  app.post('/api/gadget/devices/:id/lock', async (request, reply) => {
    const { id } = request.params as { id: string };
    const { on } = z.object({ on: z.boolean() }).parse(request.body);
    const command = { id: randomUUID(), deviceId: id, type: on ? 'lock' : 'unlock' };
    const { rowCount } = await pool.query(
      `WITH device AS (
         SELECT id FROM gadget_devices WHERE id = $3 AND owner_id = $2 AND locked IS NOT NULL
       ), older AS (
         UPDATE gadget_commands SET status = 'replaced' WHERE device_id IN (SELECT id FROM device)
         AND status = 'pending' AND type IN ('lock', 'unlock')
       )
       INSERT INTO gadget_commands (id, owner_id, device_id, type) SELECT $1, $2, id, $4 FROM device`,
      [command.id, ownerId, id, command.type],
    );
    if (!rowCount)
      return reply.code(404).send({ error: 'No such device, or its firmware is too old' });
    return reply.code(201).send({ command });
  });

  // Ask a gadget to capture its screen (owner-only). The device picks the
  // command up on its next poll, snapshots the LVGL screen, uploads the
  // BMP to POST /api/gadget/screenshot and acks the command.
  app.post('/api/gadget/devices/:id/screenshot', async (request, reply) => {
    const { id } = request.params as { id: string };
    const command = { id: randomUUID(), deviceId: id, type: 'screenshot' };
    const { rowCount } = await pool.query(
      `INSERT INTO gadget_commands (id, owner_id, device_id, type) SELECT $1, $2, id, 'screenshot'
       FROM gadget_devices WHERE id = $3 AND owner_id = $2`,
      [command.id, ownerId, id],
    );
    if (!rowCount) return reply.code(404).send({ error: 'No such device' });
    return reply.code(201).send({ command });
  });

  // The latest screen capture a gadget uploaded (owner-only).
  app.get('/api/gadget/devices/:id/screenshot', async (request, reply) => {
    const { id } = request.params as { id: string };
    const { rows } = await pool.query(
      `SELECT s.data, s.content_type FROM gadget_screenshots s
       JOIN gadget_devices d ON d.id = s.device_id
       WHERE s.device_id = $1 AND d.owner_id = $2`,
      [id, ownerId],
    );
    if (!rows[0]) return reply.code(404).send({ error: 'No screenshot yet' });
    return reply.type(rows[0].content_type).send(rows[0].data);
  });

  // Revoke a gadget (owner-only): deleting the device row takes its
  // token hash with it, so the device's token stops working at once.
  // Queued commands for it are deleted first (FK has no cascade).
  app.delete('/api/gadget/devices/:id', async (request, reply) => {
    const { id } = request.params as { id: string };
    await pool.query(`DELETE FROM gadget_commands WHERE device_id = $1 AND owner_id = $2`, [
      id,
      ownerId,
    ]);
    await pool.query(`DELETE FROM gadget_screenshots WHERE device_id = $1`, [id]);
    const { rowCount } = await pool.query(
      `DELETE FROM gadget_devices WHERE id = $1 AND owner_id = $2`,
      [id, ownerId],
    );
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
    const body = z
      .object({
        battery: z.number().optional(),
        rssi: z.number().optional(),
        firmware: z.string().optional(),
        locked: z.boolean().optional(),
      })
      .parse(request.body ?? {});
    await pool.query(
      `UPDATE gadget_devices SET battery = $1, rssi = $2, firmware = COALESCE($3, firmware), locked = $5
       WHERE id = $4`,
      [
        body.battery ?? null,
        body.rssi ?? null,
        body.firmware ?? null,
        device.id,
        body.locked ?? null,
      ],
    );
    return { ok: true };
  });

  app.get('/api/gadget/poll', async (request, reply) => {
    const device = await deviceFromToken(request);
    if (!device) return reply.code(401).send({ error: 'Device token required' });
    const commands = (
      await pool.query(
        `SELECT id, type FROM gadget_commands WHERE device_id = $1 AND status = 'pending' ORDER BY created_at`,
        [device.id],
      )
    ).rows;
    // Pending approvals from Nod's real approvals table.
    const approvals = (
      await pool.query(
        `SELECT a.id, a.title, a.action, a.args, a.card_question FROM approvals a
       WHERE a.owner_id = $1 AND a.status = 'pending' AND ${NEEDS_OWNER}
       ORDER BY a.created_at DESC LIMIT 4`,
        [ownerId],
      )
    ).rows.map(
      (a: {
        id: string;
        title: string | null;
        action: string;
        args: unknown;
        card_question: string | null;
      }) => {
        const args = typeof a.args === 'string' ? a.args : JSON.stringify(a.args ?? {}, null, 1);
        const detail = gadgetLiteral(
          [a.card_question, `${a.action}\n${args}`].filter(Boolean).join('\n\n'),
          1500,
        );
        return {
          id: a.id,
          title: gadgetLiteral(a.title || a.action, 90).text,
          action: a.action,
          detail: detail.text,
          complete: detail.complete, // otherwise the gadget does not offer to approve it
        };
      },
    );
    const zone = (
      await pool.query('SELECT time_zone FROM preferences WHERE owner_id = $1', [ownerId])
    ).rows[0]?.time_zone as string | undefined;
    const agents = (await agentList()).map((agent) => ({
      ...agent,
      name: gadgetText(agent.name, 30),
      job: gadgetText(agent.job, 60),
    }));
    const { rows: schedules } = await pool.query<{
      title: string;
      nextRun: Date;
      botId: string | null;
      running: boolean;
    }>(
      `SELECT s.title, s.next_run_at AS "nextRun", s.bot_id AS "botId", EXISTS (
         SELECT 1 FROM schedule_runs r JOIN turns t ON t.session_id = r.turn_id AND t.owner_id = r.owner_id
         WHERE r.schedule_id = s.id AND r.owner_id = s.owner_id AND t.status IN ('queued', 'running')) AS running
       FROM schedules s WHERE s.owner_id = $1 AND s.enabled AND s.next_run_at IS NOT NULL
       ORDER BY s.next_run_at LIMIT 6`,
      [ownerId],
    );
    const tasks = gadgetTasks(
      (await dependencies.taskLedger?.()) ?? [],
      schedules,
      agents,
      zone || 'UTC',
    );
    return {
      commands,
      approvals,
      tasks,
      selectedAgentId: device.selected_agent,
      agents,
      clock: {
        epoch: Math.floor(Date.now() / 1000),
        utcOffsetMinutes: utcOffsetMinutes(zone || 'UTC'),
      },
    };
  });

  app.post('/api/gadget/agent', async (request, reply) => {
    const device = await deviceFromToken(request);
    if (!device) return reply.code(401).send({ error: 'Device token required' });
    const body = z.object({ agentId: z.string() }).parse(request.body ?? {});
    if (body.agentId !== 'auto' && body.agentId !== 'nod') {
      const { rows } = await pool.query(
        `SELECT 1 FROM bots WHERE id = $1 AND owner_id = $2 AND archived_at IS NULL`,
        [body.agentId, ownerId],
      );
      if (!rows[0]) return reply.code(400).send({ error: 'Unknown agentId' });
    }
    await pool.query(`UPDATE gadget_devices SET selected_agent = $1 WHERE id = $2`, [
      body.agentId,
      device.id,
    ]);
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
      const compressed = request.headers['content-type'] === gadgetAudioType;
      try {
        text = await speech.transcribe({
          bytes: new Uint8Array(compressed ? decodeGadgetAudio(audio) : audio),
          mimeType: compressed ? 'audio/wav' : String(request.headers['content-type']),
          name: 'gadget.wav',
        });
      } catch (error) {
        // These messages are written for the owner ("No speech was detected...").
        request.log.warn({ err: error }, 'gadget transcription failed');
        return reply.code(422).send({
          error: gadgetText(
            error instanceof Error ? error.message : 'Could not understand the recording.',
            160,
          ),
        });
      }
    }

    // sourceId must be unique per turn: turns are deduped on (owner_id,
    // source_id), so a constant per-device sourceId silently swallowed
    // every voice turn after the device's first (found in live testing
    // 2026-12-23 — the second request never created a turn or a message).
    const botId =
      device.selected_agent !== 'auto' && device.selected_agent !== 'nod'
        ? device.selected_agent
        : undefined;
    const submittedAt = new Date();
    // The gadget names each recording, so re-sending one after a dropped
    // connection finds the first turn instead of asking Nod twice.
    const sent = z.uuid().safeParse(request.headers['x-gadget-request-id']);
    const requestId = sent.success ? sent.data : randomUUID();
    const submitted = await submit(text, [], {
      botId,
      channel: 'web',
      sourceId: `gadget:${device.id}:${requestId}`,
    });
    await pool.query(
      `INSERT INTO gadget_turns (turn_id, device_id) VALUES ($1, $2) ON CONFLICT DO NOTHING`,
      [submitted.turnId, device.id],
    );
    // ?async=1: hand back the turn at once; the gadget follows it with
    // GET /api/gadget/turns/:id. Nod turns often run for minutes.
    if ((request.query as { async?: string }).async === '1')
      return reply.code(202).send({ turnId: submitted.turnId, transcript: gadgetText(text, 300) });

    // The turn runs async in Nod; poll for the assistant reply IN THE SAME
    // THREAD the submission landed in (submit returns threadId/turnId).
    // Scoping to the thread matters: a real Nod is busy with other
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
    if (!replyText)
      return reply
        .code(202)
        .send({ status: 'running', note: 'Nod is still working; the reply will appear in tasks' });

    let audioUrl: string | null = null;
    if (speech?.configured) {
      try {
        const key = randomUUID();
        await cacheSpeech(key, () => speak(replyText));
        audioUrl = `/api/gadget/tts/${key}.wav`;
      } catch {
        audioUrl = null; // captions still reach the device
      }
    }
    const agentsNow = await agentList();
    const agent = agentsNow.find((a) => a.id === agentId) ?? {
      id: agentId,
      name: agentName,
      avatarFile: 'avatar_nod.png',
    };
    return { taskId: randomUUID(), agent, replyText, caption: replyText, audioUrl };
  });

  app.get('/api/gadget/tts/:key', async (request, reply) => {
    const device = await deviceFromToken(request);
    if (!device) return reply.code(401).send({ error: 'Device token required' });
    const { key } = request.params as { key: string };
    const hit = ttsCache.get(key.replace(/\.wav$/, ''));
    if (!hit) return reply.code(404).send({ error: 'Audio expired' });
    return reply.type('audio/wav').send(await hit.audio);
  });

  const ownTurn = async (device: GadgetDevice, id: string) =>
    z.uuid().safeParse(id).success &&
    Boolean(
      (
        await pool.query('SELECT 1 FROM gadget_turns WHERE turn_id = $1 AND device_id = $2', [
          id,
          device.id,
        ])
      ).rowCount,
    );

  // Follow a turn this gadget started.
  app.get('/api/gadget/turns/:id', async (request, reply) => {
    const device = await deviceFromToken(request);
    if (!device) return reply.code(401).send({ error: 'Device token required' });
    const { id } = request.params as { id: string };
    const progress = (await ownTurn(device, id)) ? await turnProgress(id) : null;
    if (!progress) return reply.code(404).send({ error: 'No such turn' });
    const { state, message } = progress;
    const replyText = message ? gadgetText(message.text) : '';
    const finished = state === 'done' && Boolean(replyText);
    const audio = finished && Boolean(speech?.configured) && Boolean(dependencies.normalizeAudio);
    // Start speaking work now so it is ready when the gadget asks for it.
    if (audio) void cacheSpeech(message!.id, () => speak(message!.text)).catch(() => {});
    return {
      state,
      replyText,
      agent: { id: message?.botId ?? 'nod', name: gadgetText(message?.botName ?? 'Nod', 30) },
      audioUrl: audio ? `/api/gadget/turns/${id}/audio` : null,
    };
  });

  app.get('/api/gadget/turns/:id/audio', async (request, reply) => {
    const device = await deviceFromToken(request);
    if (!device) return reply.code(401).send({ error: 'Device token required' });
    const { id } = request.params as { id: string };
    const progress = (await ownTurn(device, id)) ? await turnProgress(id) : null;
    const message = progress?.message;
    if (!message || progress.state !== 'done' || !speech?.configured)
      return reply.code(404).send({ error: 'No audio for this turn' });
    try {
      const work = cacheSpeech(message.id, () => speak(message.text));
      let timer: NodeJS.Timeout | undefined;
      const ready = await Promise.race([
        work,
        new Promise<null>((resolve) => {
          timer = setTimeout(() => resolve(null), 15_000);
        }),
      ]).finally(() => clearTimeout(timer));
      if (!ready) return reply.code(202).send({ status: 'pending' });
      if ((request.query as { format?: string }).format === 'adpcm')
        return reply.type(gadgetAudioType).send(encodeGadgetAudio(ready));
      return reply.type('audio/wav').send(ready);
    } catch (error) {
      request.log.warn({ err: error }, 'gadget speech failed');
      return reply.code(502).send({ error: 'Audio could not be generated' });
    }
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

  // Screen capture upload (device-token): the device renders its current
  // LVGL screen to a BMP and posts the raw bytes; only the latest capture
  // per device is kept.
  app.post('/api/gadget/screenshot', async (request, reply) => {
    const device = await deviceFromToken(request);
    if (!device) return reply.code(401).send({ error: 'Device token required' });
    const body = request.body as Buffer;
    if (!body || body.length < 54) return reply.code(400).send({ error: 'Empty screenshot' });
    await pool.query(
      `INSERT INTO gadget_screenshots (device_id, data, content_type, created_at)
       VALUES ($1, $2, 'image/bmp', now())
       ON CONFLICT (device_id) DO UPDATE SET data = EXCLUDED.data, created_at = now()`,
      [device.id, body],
    );
    return { ok: true, bytes: body.length };
  });

  app.post('/api/gadget/commands/:id/ack', async (request, reply) => {
    const device = await deviceFromToken(request);
    if (!device) return reply.code(401).send({ error: 'Device token required' });
    const { id } = request.params as { id: string };
    await pool.query(
      `UPDATE gadget_commands SET status = 'acked', acked_at = now() WHERE id = $1 AND device_id = $2`,
      [id, device.id],
    );
    return { ok: true };
  });
}
