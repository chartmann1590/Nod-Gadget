// Agent registry for the reference bridge. Ids are placeholders; the real
// server module reads the bots table live.

export const AUTO_AGENT_ID = 'auto';

export const agents = [
  {
    id: 'nod',
    name: 'Nod',
    job: 'Main assistant — routes work to the right specialist',
    emoji: null, // uses the real nod-character.png image
    avatarFile: 'avatar_nod.png',
    keywords: [],
  },
  {
    id: 'pc-operator',
    name: 'PC Operator',
    job: "Drives a Chrome and Windows desktop",
    emoji: '💻',
    avatarFile: 'avatar_pc_operator.png',
    keywords: ['pc', 'computer', 'desktop', 'chrome', 'windows', 'browser', 'click', 'screen'],
  },
  {
    id: 'homelab',
    name: 'Homelab',
    job: "Home Assistant and server management",
    emoji: '🏠',
    avatarFile: 'avatar_homelab.png',
    keywords: ['homelab', 'server', 'proxmox', 'network', 'home assistant', 'rmm', 'docker', 'tailscale', 'router'],
  },
  {
    id: 'church',
    name: 'Church',
    job: 'Slides, thermostats, and streaming',
    emoji: '⛪',
    avatarFile: 'avatar_church.png',
    keywords: ['church', 'slides', 'sermon', 'stream', 'pageant', 'thermostat', 'worship'],
  },
  {
    id: 'calls',
    name: 'Calls',
    job: "Front desk: drafts calls for approval",
    emoji: '📞',
    avatarFile: 'avatar_calls.png',
    keywords: ['call', 'phone', 'dial', 'front desk', 'voicemail'],
  },
  {
    id: 'content',
    name: 'Content',
    job: 'Articles and podcast drafts',
    emoji: '📰',
    avatarFile: 'avatar_content.png',
    keywords: ['podcast', 'post', 'content', 'article', 'episode', 'publish', 'social'],
  },
];

export function agentById(id) {
  return agents.find((a) => a.id === id) ?? null;
}

// Keyword auto-router used when a device is in "Auto" mode and the real Nod
// turn endpoint is not configured. Mirrors each bot's job description. The
// staged in-Nod module does the real routing inside Nod (the transcript is
// submitted to Nod's main thread and Nod itself delegates); this is the
// bridge-only fallback so the gadget works before that deployment.
export function autoRoute(text) {
  const hay = ` ${String(text).toLowerCase()} `;
  let best = agents[0];
  let bestScore = 0;
  for (const agent of agents.slice(1)) {
    let score = 0;
    for (const kw of agent.keywords) if (hay.includes(kw)) score += kw.length;
    if (score > bestScore) {
      bestScore = score;
      best = agent;
    }
  }
  return best;
}

export function publicAgent(agent) {
  return {
    id: agent.id,
    name: agent.name,
    job: agent.job,
    emoji: agent.emoji,
    avatarFile: agent.avatarFile,
    avatarUrl: `/api/gadget/avatars/${agent.avatarFile}`,
  };
}
