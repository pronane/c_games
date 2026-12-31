# Motion candidates

Clips in this folder are **not** searched by the motion library and are **not**
played by any game pack. A live webcam take (`forge.py mocap live`) lands here
first.

Promote is explicit:

```
python3 forge.py mocap promote CLIP --pack soccer --move idle
```

or the Studio **Live capture** tab → **Promote to pack**.

Live captures store skeleton keys only. Webcam video and images are not saved.
Do not commit a recording of a real person.
