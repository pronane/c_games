/** Phone ↔ TV companion protocol. Shared by the studio host and the phone page. */

export const COMPANION_HEADER = { "X-Fretwork-Client": "studio" };

export type CompanionSection = {
  id: string;
  label: string;
  fromBar: number;
  toBar: number;
};

export type CompanionSurface = "idle" | "song" | "tab" | "playalong";

export type CompanionState = {
  surface: CompanionSurface;
  title: string;
  playing: boolean;
  recording: boolean;
  speed: number;
  loopOn: boolean;
  fromBar: number;
  toBar: number;
  barCount: number;
  sections: CompanionSection[];
  canPlay: boolean;
  canRecord: boolean;
  smartLoopOn: boolean;
  phoneHint: string;
};

export type CompanionOp =
  | "play"
  | "pause"
  | "stop"
  | "setSpeed"
  | "setLoop"
  | "setSmartLoop"
  | "selectSection"
  | "phoneRecordStart"
  | "phoneRecordStop";

export type CompanionCommand = {
  type: "command";
  op: CompanionOp;
  speed?: number;
  on?: boolean;
  fromBar?: number;
  toBar?: number;
  id?: string;
};

export type TakeMeta = {
  mime: string;
  size: number;
  start?: number | null;
  end?: number | null;
  speed?: number | null;
  fromBar?: number | null;
  toBar?: number | null;
  surface?: string | null;
};

export type IncomingTake = TakeMeta & { bytes: ArrayBuffer };

export const EMPTY_STATE: CompanionState = {
  surface: "idle",
  title: "",
  playing: false,
  recording: false,
  speed: 1,
  loopOn: false,
  fromBar: 1,
  toBar: 1,
  barCount: 0,
  sections: [],
  canPlay: false,
  canRecord: false,
  smartLoopOn: false,
  phoneHint: "Load a song or tab on the TV, then use this phone as a remote or microphone.",
};

export const SPEEDS = [1, 0.9, 0.8, 0.75, 0.7, 0.6, 0.5];

export function pairingUrl(origin: string, code: string) {
  const url = new URL(origin);
  url.searchParams.set("phone", "1");
  url.searchParams.set("code", code.trim().toUpperCase());
  return url.toString();
}

export function normalizeCode(raw: string) {
  return raw.replace(/[^a-zA-Z0-9]/g, "").toUpperCase().slice(0, 6);
}

export function validCode(code: string) {
  return /^[A-HJ-NP-Z2-9]{6}$/.test(normalizeCode(code));
}

export function wsUrl(origin: string, code: string, role: "host" | "phone") {
  const url = new URL(origin);
  url.protocol = url.protocol === "https:" ? "wss:" : "ws:";
  url.pathname = "/api/companion/ws";
  url.search = "";
  url.searchParams.set("code", normalizeCode(code));
  url.searchParams.set("role", role);
  return url.toString();
}

export function parseCompanionMessage(raw: string): Record<string, unknown> | null {
  try {
    const data = JSON.parse(raw);
    if (!data || typeof data !== "object" || typeof data.type !== "string") return null;
    return data as Record<string, unknown>;
  } catch {
    return null;
  }
}

export function asState(data: Record<string, unknown>): CompanionState {
  const sections = Array.isArray(data.sections)
    ? data.sections
        .filter((s): s is CompanionSection => !!s && typeof s === "object" && typeof (s as CompanionSection).id === "string")
        .map((s) => ({
          id: String(s.id),
          label: String(s.label ?? s.id),
          fromBar: Number(s.fromBar) || 1,
          toBar: Number(s.toBar) || 1,
        }))
    : [];
  const surface = data.surface;
  return {
    surface: surface === "song" || surface === "tab" || surface === "playalong" ? surface : "idle",
    title: typeof data.title === "string" ? data.title : "",
    playing: !!data.playing,
    recording: !!data.recording,
    speed: Number(data.speed) > 0 ? Number(data.speed) : 1,
    loopOn: !!data.loopOn,
    fromBar: Math.max(1, Number(data.fromBar) || 1),
    toBar: Math.max(1, Number(data.toBar) || 1),
    barCount: Math.max(0, Number(data.barCount) || 0),
    sections,
    canPlay: !!data.canPlay,
    canRecord: !!data.canRecord,
    smartLoopOn: !!data.smartLoopOn,
    phoneHint: typeof data.phoneHint === "string" ? data.phoneHint : EMPTY_STATE.phoneHint,
  };
}

export function command(op: CompanionOp, extra: Partial<CompanionCommand> = {}): CompanionCommand {
  return { type: "command", op, ...extra };
}

export function micBlockedReason(secure: boolean, hasMedia: boolean) {
  if (!hasMedia) return "This browser cannot open the microphone.";
  if (!secure)
    return "Phone browsers only allow the microphone on HTTPS (or localhost). Start Guitar Lab with LAN HTTPS, then open the https:// address and accept the certificate warning.";
  return "";
}

export async function createSession() {
  const response = await fetch("/api/companion/sessions", { method: "POST", headers: COMPANION_HEADER });
  if (!response.ok) throw Error((await response.json().catch(() => ({}))).detail || "Could not start a pairing session.");
  return response.json() as Promise<{
    code: string;
    lan: string[];
    lan_mode: boolean;
    https: boolean;
    expires_at: number;
  }>;
}

export async function lanInfo() {
  const response = await fetch("/api/companion/lan");
  if (!response.ok) return { addresses: [] as string[], lan_mode: false, https: false };
  return response.json() as Promise<{ addresses: string[]; lan_mode: boolean; https: boolean }>;
}

export function concatChunks(chunks: ArrayBuffer[]) {
  const size = chunks.reduce((n, c) => n + c.byteLength, 0);
  const out = new Uint8Array(size);
  let at = 0;
  for (const chunk of chunks) {
    out.set(new Uint8Array(chunk), at);
    at += chunk.byteLength;
  }
  return out.buffer;
}
