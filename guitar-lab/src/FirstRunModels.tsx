import { useCallback, useEffect, useState } from "react";
import { api, type Health } from "./engineApi";
import ModelInstaller from "./ModelInstaller";

/** Home-screen first-run panel: fetch health and offer the Demucs download. */
export default function FirstRunModels() {
  const [health, setHealth] = useState<Health | null>(null);
  const refresh = useCallback(async () => {
    try {
      setHealth(await api<Health>("/api/health"));
    } catch {
      setHealth(null);
    }
  }, []);
  useEffect(() => {
    refresh();
  }, [refresh]);
  if (!health) return null;
  return (
    <ModelInstaller
      separation={health.models.separation}
      onInstalled={refresh}
    />
  );
}
