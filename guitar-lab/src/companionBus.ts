/** In-page bus: the TV studio registers the active lesson / highway so the companion host can drive it. */
import type { CompanionCommand, CompanionState, IncomingTake } from "./companion";
import { EMPTY_STATE } from "./companion";

export type SurfaceId = "song" | "tab" | "playalong";

export type HostAdapter = {
  id: SurfaceId;
  priority: number;
  getState: () => CompanionState;
  command: (cmd: CompanionCommand) => void | Promise<void>;
  receiveTake?: (take: IncomingTake) => Promise<void>;
};

const adapters = new Map<SurfaceId, HostAdapter>();
const listeners = new Set<() => void>();
let lastLesson: "song" | "tab" = "song";

export function markLesson(id: "song" | "tab") {
  lastLesson = id;
  emit();
}

export function registerAdapter(adapter: HostAdapter) {
  adapters.set(adapter.id, adapter);
  emit();
  return () => {
    if (adapters.get(adapter.id) === adapter) adapters.delete(adapter.id);
    emit();
  };
}

export function onBus(listener: () => void) {
  listeners.add(listener);
  return () => {
    listeners.delete(listener);
  };
}

function emit() {
  listeners.forEach((fn) => fn());
}

export function notifyHost() {
  emit();
}

function lessonAdapter() {
  const preferred = adapters.get(lastLesson);
  if (preferred?.getState().canPlay) return preferred;
  const song = adapters.get("song");
  if (song?.getState().canPlay) return song;
  const tab = adapters.get("tab");
  if (tab?.getState().canPlay) return tab;
  return preferred ?? song ?? tab ?? null;
}

export function activeAdapter(): HostAdapter | null {
  const highway = adapters.get("playalong");
  if (highway) return highway;
  return lessonAdapter();
}

export function currentState(): CompanionState {
  return activeAdapter()?.getState() ?? EMPTY_STATE;
}

export async function dispatchCommand(cmd: CompanionCommand) {
  const target = activeAdapter();
  if (!target) return;
  await target.command(cmd);
  emit();
}

export async function deliverTake(take: IncomingTake) {
  const preferred = adapters.get(lastLesson);
  const lesson =
    (preferred?.receiveTake ? preferred : null) ??
    (adapters.get("song")?.receiveTake ? adapters.get("song")! : null) ??
    (adapters.get("tab")?.receiveTake ? adapters.get("tab")! : null);
  if (!lesson?.receiveTake) throw Error("Load a song or tab on the TV before sending a take.");
  await lesson.receiveTake(take);
  emit();
}
