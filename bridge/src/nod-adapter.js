// Adapter between the gadget bridge and the real Nod instance.
//
// Preferred path (once the staged Nod module is deployed): the bridge POSTs
// to Nod's own /api/gadget/turn endpoint (see nod-server/src/server/gadget.ts
// in this repo). That endpoint reuses Nod's existing machinery:
//   - SpeechService.transcribe() for STT and SpeechService.synthesize() for TTS
//     (src/server/speech.ts, routed by src/server/speech-router.ts)
//   - submitUserMessage() (src/server/thread.ts) with an explicit botId when
//     the gadget user picked an agent in the selector, or no botId so main
//     Nod receives it and delegates to a specialist itself
//   - Nod's approvals table for anything that needs the owner's approval
//
// Fallback path (no NOD_GADGET_NOD_URL configured): the bridge answers
// locally so the gadget, pairing, approvals and find-me can be tested
// end-to-end without touching the live Nod. Fallback replies are honest
// about it: the reply text is prefixed so nobody mistakes it for a real
// Nod answer, and the task is recorded with adapter: 'local-fallback'.

const nodUrl = (process.env.NOD_GADGET_NOD_URL ?? '').replace(/\/$/, '');
const nodToken = process.env.NOD_GADGET_NOD_TOKEN ?? '';

export function nodConfigured() {
  return Boolean(nodUrl);
}

async function callNod(path, body) {
  const res = await fetch(`${nodUrl}${path}`, {
    method: 'POST',
    headers: {
      'content-type': 'application/json',
      ...(nodToken ? { authorization: `Bearer ${nodToken}` } : {}),
    },
    body: JSON.stringify(body),
    signal: AbortSignal.timeout(120_000),
  });
  if (!res.ok) throw new Error(`Nod ${path} answered ${res.status}`);
  return res.json();
}

// Route one voice/text turn. `agent` is the resolved agent object (already
// honouring the device's selector choice or auto-routing). Returns
// { replyText, audioUrl|null, adapter }.
export async function runTurn({ text, agent, device }) {
  if (nodConfigured()) {
    try {
      const out = await callNod('/api/gadget/turn', {
        text,
        // 'nod' means main Nod's thread (botId null in Nod); any other id is
        // the real bots-table UUID and is passed straight through.
        botId: agent.id === 'nod' ? null : agent.id,
        deviceId: device.id,
      });
      return {
        replyText: String(out.replyText ?? ''),
        audioUrl: out.audioUrl ?? null,
        adapter: 'nod',
      };
    } catch {
      // Fall through to the local fallback so a Nod outage does not leave
      // the gadget silent; the reply says what happened.
      return {
        replyText: `${agent.name} could not be reached through Nod just now. The bridge saved your request as a task. You said: "${text}"`,
        audioUrl: null,
        adapter: 'local-fallback-nod-error',
      };
    }
  }
  return {
    replyText: `[Bridge test mode — Nod not connected yet] ${agent.name} here. I got: "${text}". Once the Nod gadget module is deployed, this reply will come from the real ${agent.name}.`,
    audioUrl: null,
    adapter: 'local-fallback',
  };
}

// STT for raw-audio turns. Only available when Nod is configured (it reuses
// Nod's SpeechService). Text-mode turns skip this entirely.
export async function transcribe(audioBuffer, mimeType) {
  if (!nodConfigured()) {
    const err = new Error(
      'Audio transcription needs the Nod gadget module (Nod SpeechService). Send a text-mode turn ({"text": "..."}) or deploy the module first.',
    );
    err.statusCode = 501;
    throw err;
  }
  const out = await callNod('/api/gadget/transcribe', {
    audioBase64: audioBuffer.toString('base64'),
    mimeType,
  });
  return String(out.text ?? '');
}
