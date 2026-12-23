import { useEffect, useRef } from "react";
import type { CompanionCommand, CompanionState, IncomingTake } from "./companion";
import { notifyHost, registerAdapter, type SurfaceId } from "./companionBus";

type Api = {
  getState: () => CompanionState;
  command: (cmd: CompanionCommand) => void | Promise<void>;
  receiveTake?: (take: IncomingTake) => Promise<void>;
};

/** Keep a lesson or the highway registered with the phone companion host. */
export function useHostAdapter(id: SurfaceId, api: Api, priority = 1) {
  const ref = useRef(api);
  ref.current = api;
  useEffect(() => {
    const stop = registerAdapter({
      id,
      priority,
      getState: () => ref.current.getState(),
      command: (cmd) => ref.current.command(cmd),
      receiveTake: api.receiveTake ? (take) => ref.current.receiveTake!(take) : undefined,
    });
    return stop;
  }, [id, priority]);
  useEffect(() => {
    notifyHost();
  });
}
