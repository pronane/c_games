# Motion from Pexels stock football clips

Five moves come from 26 football videos on [Pexels](https://www.pexels.com/), downloaded on 6 Dec 2026. These are 2 kicks and 3 running stride loops (2.2–2.7 m/s).

**Licence.** The [Pexels License](https://www.pexels.com/license/) allows free commercial use, and attribution isn't required. It says nothing about AI training, so by the project's agreed rule for stock footage these moves are recorded `ml_training: no`. Only adults were used: clips of children's and youth matches were left out.

**Privacy.** Only joint angles are kept, under anonymous names. No video, images, faces, names or shirt numbers are stored. The videos were deleted on the GPU pod after processing (`matchcapture --purge`).

## How they were made

1. Sprite Forge's match capture ran on a RunPod A40 (about 13 min). The pipeline is `sforge.matchcapture`: YOLOX people detection, tracking, RTMPose Halpe-26, Sprite Forge's lifter, then the mocap IK.
2. It gave 766 raw takes: 468 hand passes, 164 solos, 76 strikes and 58 runs.
3. `Tools/import_matchcapture.py --source pexels` kept 5. The rest were rejected as follows:
   - 559 were neither a kick nor a run (much of the stock footage is juggling, posing, slow drills or crowds);
   - 95 weren't running;
   - 40 were shaky;
   - 32 had a high fit error;
   - 17 had hidden legs;
   - 6 failed other checks.
4. `Tools/add_capture_clips.py pexels` added them to the player GLB, the manifests, the browser rig and the motion-matching table, without a full rebuild.

## Source clips (Pexels video ids)

- https://www.pexels.com/video/11474931/
- https://www.pexels.com/video/3560017/
- https://www.pexels.com/video/11271602/
- https://www.pexels.com/video/15448985/
- https://www.pexels.com/video/11918917/
- https://www.pexels.com/video/11474932/
- https://www.pexels.com/video/20120710/
- https://www.pexels.com/video/15462750/
- https://www.pexels.com/video/15449351/
- https://www.pexels.com/video/34466868/
- https://www.pexels.com/video/36835896/
- https://www.pexels.com/video/9960141/
- https://www.pexels.com/video/39710146/
- https://www.pexels.com/video/35607635/
- https://www.pexels.com/video/39056957/
- https://www.pexels.com/video/9440064/
- https://www.pexels.com/video/9441224/
- https://www.pexels.com/video/30147551/
- https://www.pexels.com/video/30112411/
- https://www.pexels.com/video/7187057/
- https://www.pexels.com/video/6078265/
- https://www.pexels.com/video/6077710/
- https://www.pexels.com/video/6077718/
- https://www.pexels.com/video/9502506/
- https://www.pexels.com/video/6084028/
- https://www.pexels.com/video/8024855/
