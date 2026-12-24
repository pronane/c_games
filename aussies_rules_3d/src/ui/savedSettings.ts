/** Match settings kept between visits. Only the choices themselves: a value the menu no longer has is ignored. */
export const SETTINGS_KEY = 'aussie_rules_settings_v1';
export const SAVED_CONTROLS = ['sel-home', 'sel-away', 'sel-difficulty', 'sel-speed', 'sel-quarters', 'sel-graphics', 'sel-tod', 'chk-sound'] as const;

/** The parts of a select or checkbox this needs, so it can be tested without a page. */
export interface SettingControl { type: string; value: string; checked?: boolean; options?: ArrayLike<{ value: string }> }

export function readSettings(find: (id: string) => SettingControl | null): Record<string, string | boolean> {
  const out: Record<string, string | boolean> = {};
  for (const id of SAVED_CONTROLS) {
    const el = find(id);
    if (el) out[id] = el.type === 'checkbox' ? !!el.checked : el.value;
  }
  return out;
}

export function applySettings(raw: string | null, find: (id: string) => SettingControl | null): string[] {
  if (!raw) return [];
  let saved: Record<string, unknown>;
  try {
    saved = JSON.parse(raw) as Record<string, unknown>;
  } catch {
    return [];
  }
  if (typeof saved !== 'object' || saved === null) return [];
  const set: string[] = [];
  for (const id of SAVED_CONTROLS) {
    const el = find(id);
    const v = saved[id];
    if (!el) continue;
    if (el.type === 'checkbox' && typeof v === 'boolean') el.checked = v;
    else if (typeof v === 'string' && Array.from(el.options ?? []).some((o) => o.value === v)) el.value = v;
    else continue;
    set.push(id);
  }
  return set;
}
