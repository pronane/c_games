"""AFL clip metadata — the authored contract shared by the feature baker, the
runtime manifest writer and the motion engine. Values are estimates derived from
the clip names and typical technique; they steer selection, they do not schedule
the simulation. ball_contact fractions are fractions OF THE CLIP where the boot
meets the Sherrin (or, for bounces/pickups, the ball is touched)."""

# id: (category, ballState, contactFraction, preferredSpeed m/s, preferredTurnRate rad/s, loop)
CLIP_META = {
    "idle":             ("Idle",       "None",        -1,    0.0, 0.0, True),
    "jog":              ("Locomotion", "None",         -1,    1.92, 0.0, True),  # #1045 measured authored speed (locomotion_audit.py FK)
    "run":              ("Locomotion", "None",         -1,    2.94, 0.0, True),  # #1045 measured (was 4.9 estimate; engine under-cycled)
    "solo":             ("Locomotion", "Possessed",    0.42,  3.4, 0.0, True),
    "solo_left":        ("Locomotion", "Possessed",    0.42,  3.4, 0.0, True),
    "toe_lift":         ("Locomotion", "Possessed",    0.45,  4.0, 0.0, True),
    "run_ball":         ("Locomotion", "Possessed",    -1,    2.08, 0.0, True),  # #1045 measured (was 4.4 estimate)
    "kick_run":         ("Locomotion", "Possessed",    0.55,  4.6, 0.0, True),
    "sidestep":         ("Cut",        "None",         -1,    2.5, 2.2, False),
    "drop_kick":        ("Kick",       "Possessed",    0.52,  0.0, 0.0, False),
    "kick_place":       ("Kick",       "Possessed",    0.56,  0.0, 0.0, False),
    "kick_out":         ("Kick",       "Possessed",    0.50,  0.0, 0.0, False),
    "hand_pass":        ("Pass",       "Possessed",    0.44,  0.0, 0.0, False),
    "pickup":           ("Approach",   "Approaching",  0.55,  0.0, 0.0, False),
    "catch":            ("Approach",   "Aerial",       0.50,  0.0, 0.0, False),
    "hook":             ("Tackle",     "Contested",    0.40,  0.0, 0.0, False),
    "tackle_reach":     ("Tackle",     "None",         -1,    0.0, 0.0, False),
    "head_hit":         ("Recovery",   "None",         -1,    0.0, 0.0, False),
    "hit_react":        ("Recovery",   "None",         -1,    0.0, 0.0, False),
    "knocked_down":     ("Recovery",   "None",         -1,    0.0, 0.0, False),
    "trip":             ("Recovery",   "None",         -1,    0.0, 0.0, False),
    "stumble":          ("Recovery",   "None",         -1,    0.0, 0.0, False),
    "pushed":           ("Recovery",   "None",         -1,    0.0, 0.0, False),
    "dive_roll":        ("Recovery",   "None",         -1,    0.0, 0.0, False),
    "get_up":           ("Recovery",   "None",         -1,    0.0, 0.0, False),
    "celebrate_jump":   ("Celebrate",  "None",         -1,    0.0, 0.0, False),
    "keeper_idle":      ("Keeper",     "None",         -1,    0.0, 0.0, True),
    "keeper_ready":     ("Keeper",     "None",         -1,    0.0, 0.0, True),
    "keeper_high_catch":("KeeperDive", "Aerial",       0.45,  0.0, 0.0, False),
    "keeper_scoop":     ("KeeperDive", "Approaching",  0.50,  0.0, 0.0, False),
    "dive_high":        ("KeeperDive", "Aerial",       0.40,  0.0, 0.0, False),
    "dive_save":        ("KeeperDive", "Contested",    0.45,  0.0, 0.0, False),
}

# Owned Meshy clips. No verified ball-contact/foot-plant annotations exist yet;
# -1 explicitly leaves gameplay timing authoritative. Dedicated prevents e.g.
# a speccy or shepherd being selected as an arbitrary recovery/approach clip.
OWNED_META = {
    'mz_aussie_' + name: (cat, ball, -1, speed, turn, loop)
    for name, cat, ball, speed, turn, loop in [
        ('bounce', 'Skill', 'Possessed', 3.4, 0, False),
        ('celebrate', 'Celebrate', 'None', 0, 0, False),
        ('drop_punt', 'Kick', 'Possessed', 0, 0, False),
        ('fall', 'Recovery', 'None', 0, 0, False),
        ('get_up', 'Recovery', 'None', 0, 0, False),
        ('handball', 'Pass', 'Possessed', 0, 0, False),
        ('mark', 'Approach', 'Aerial', 0, 0, False),
        ('pick_up', 'Approach', 'Approaching', 0, 0, False),
        ('ruck_tap', 'Skill', 'Aerial', 0, 0, False),
        ('set_shot', 'Kick', 'Possessed', 0, 0, False),
        ('shepherd', 'Shield', 'Contested', 0, 0, False),
        ('sidestep', 'Cut', 'None', 2.5, 2.2, False),
        ('smother', 'Skill', 'Contested', 0, 0, False),
        ('snap', 'Kick', 'Possessed', 0, 0, False),
        ('speccy', 'Approach', 'Aerial', 0, 0, False),
        ('sprint', 'Locomotion', 'None', 2.82, 0, True),  # #1045 measured authored speed (was 6.5 estimate)
        ('tackle', 'Tackle', 'Contested', 0, 0, False),
    ]
}
CLIP_META.update(OWNED_META)
