# #672 foreground stadium cutaway — candidate, NOT accepted

## Observed before evidence

The four user files ending in.jpg are MP4 containers (ftyp/isom),not JPEGs.
Decoded review.jpg around3seconds visibly shows a large grey foreground stadium
surface covering most of the pitch;HUD remains visible. This independently
confirms obstruction,not the exact source mesh identity. Aerial/kick samples also
show tiny players and distant groups;this change does not solve those defects.
No claim that the random blocks (#673) are the same mesh/problem.

## Candidate

Immediately before each render,restore previous cutaway mesh visibility,then
raycast from camera to the ball and controlled-player region. Temporarily hide
intersected stadium mesh sections only. Cache static world-space bounds for broad
phase,then test actual triangles;never hide a section merely because its bounds
intersect. Sections behind the action or unrelated to the sightlines remain.
No camera,physics,roster or action timing changes. Capture states include hidden
mesh names so real source sections can be identified from the after artifacts.

## Evidence and limitations

Pressure workflow retrieves rejected run46928965840's same fixture artifact and
archives before/after0s/3s shots plus both continuous videos and paired states.
BEFORE revision480df592;AFTER SHA/run recorded in VISUAL_REVIEW.txt. Check state
alignment before attributing any before/after difference solely to this change.
No after screenshots have been reviewed yet. Missing baseline artifacts fail the
comparison step explicitly. After shots/video require user acceptance;CI green
cannot close #672. Do not merge based on unit tests alone.

Whole sections can pop as sightlines change;fading may be needed after review.
The finite sample rays do not prove complete player silhouette clearance and
static bounds assume stadium architecture does not animate. Visibility cutaway
is not improved camera composition,material quality or full-match acceptance.
Frame-time overhead needs measurement;no GPU/FPS claim. Tests cover foreground
intersection,unrelated/background preservation,restoration and pre-hidden meshes.
Media stays in capture artifacts per repository convention,not committed to Git.

## Current-main refresh

The earlier historical-baseline download is replaced by an explicit same-head
A/B control: `?ab=1&cutaway=off` disables only cutaway. Normal gameplay cannot
disable it through that flag without AB mode. The workflow records both legs
with identical current assets, seed, fixture/menu history and authoritative
ticks, validates both recordings and retains their state files. This avoids
expired historical artifacts and changed stadium assets confounding comparison.
No camera integration, preparation or landing-transition fix is included here.
The separate failing camera work remains deferred and uncommitted.
