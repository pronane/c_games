# CMU motion capture, extended pick (Arena FC)

55 more takes from the **CMU Graphics Lab Motion Capture Database** (7 Dec 2026). They add the database's football-useful locomotion to the first 19 takes in `../cmu/`:

- 21 run and jog cycles (subjects 9, 16 and 35);
- 7 walk cycles (subjects 7, 8 and 16);
- 11 running veers and 90-degree turns;
- 10 walking veers and 90-degree turns;
- 2 turns on the spot;
- 2 backward walks with turns;
- 2 walk-to-stops.

They were imported with `Tools/import_cmu_extended.py` (Sprite Forge's BVH importer: retarget onto the shared skeleton, then canonical keys; loops cut to their best cycle). The retarget error is at most 3.2 degrees. They were put in the game with `Tools/add_capture_clips.py cmu_ext` as `soccer_cx_*`. Each clip's speed is its measured stride (`import_cmu_extended.py --manifest --speeds`).

Studio marker capture measured the feet, so `Tools/clamp_ankles.py` leaves these ankles alone; its limits are for video-pose clips.

> The data used in this project was obtained from mocap.cs.cmu.edu.
> The database was created with funding from NSF EIA-0196217.

Licence: free for all uses, including inside commercially sold products. The data may not be resold directly, even in converted form. Training a model on it is allowed (`ml_training: yes`). The BVH conversion is by B. Hahne (cgspeed), mirrored at github.com/meshula/cmu-mocap. The raw BVH files were used on a RunPod CPU machine and deleted with it; only the converted joint angles are kept here.
