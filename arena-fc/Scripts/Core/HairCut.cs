namespace ArenaFC.Core;

/// <summary>Which of a face's two haircuts a player wears (#758; owner, 14 Dec: players need not share a cut with
/// everyone wearing the same face).  Sprite Forge gives each short-haired face a main cut ("hair") and an
/// alternative ("hairalt", sforge.haircuts.IDENTITY_ALT_CUTS); the game shows one per player.  Deterministic from
/// the player's name and number - the same on every run and machine (a stable FNV-1a hash, not string.GetHashCode,
/// which .NET randomises per process).</summary>
public static class HairCut
{
    public static bool UseAlternate(string name, int number)
    {
        uint h = 2166136261u;
        foreach (char ch in name) { h ^= ch; h *= 16777619u; }
        h ^= (uint)number; h *= 16777619u;
        h ^= h >> 15;
        return (h & 1u) == 1u;
    }

    /// <summary>Whether a part (the node name after the identity prefix: "hair", "hair_lod1", "hairalt_lod2" ...)
    /// is shown for a player wearing the alternative cut or not.  Any other part is unaffected.</summary>
    public static bool PartShown(string rest, bool alternate)
    {
        bool main = rest == "hair" || rest.StartsWith("hair_lod");
        bool alt = rest == "hairalt" || rest.StartsWith("hairalt_lod");
        return main ? !alternate : alt ? alternate : true;
    }
}
