# RFC-0019 — Where a photo comes from, and reducing reflected light

Status: Accepted (U067) · PRD F03, F05

## Source of a file
The user can say where a file comes from: a **scan**, a **copy shot** (a print photographed square on, on a stand) or a
**phone photo** (hand-held). Not chosen is the default. It is stored on the scan (`captureSource`,
docs/project-format.md) and never guessed.

| Source | Detection | Perspective | Reflected light |
|---|---|---|---|
| not chosen | as before | follows the setting "Correct perspective automatically" | — |
| scan | as before | never automatic | — |
| copy shot | as before | never automatic | switch |
| phone photo | with `DetectParams::perspective` | tried at once; switch | switch |

Choosing scan or copy shot does not detect again, so their results stay exactly as they are. Choosing phone photo detects
again at once, and so does changing a phone photo back; boundaries set by hand are kept, prints that are not found again
are asked about, as with "Detect again". The perspective switch of a phone photo only turns the correction of its prints
on and off (one undo step); its prints are looked for at any angle either way.

## Reflected light
A glossy print photographed under a lamp or a window reflects light into the camera. The reflection adds to the picture
in linear light: `seen = picture + light`. `GlareMap` (`fk/glare.hpp`) estimates `light` for one picture area, assuming
that it changes slowly from place to place and is neutral in colour.

1. The picture is sampled at 64 × 64 cells of 6 × 6 points, laid out in the picture's own perspective, so the estimate
   does not depend on the resolution of a preview. The darkest colour channel in linear light is kept.
2. Each cell has a dark (8 %) and a bright (92 %) value; around each cell the darkest and brightest places count. An
   even area (a sky) has no dark detail that could show a reflection, so its weight is near zero and it takes the light
   of its surroundings.
3. The picture's own black level is that of the darker 70 % of the weighted places (a third at first; #157: skies and
   white objects were darkened). What lies above it is reflected light,
   smoothed over 7 % of the picture and never more than the darkest detail there.
4. `picture = seen − light` in linear light, for every colour channel, inside the picture area only. The print's frame
   keeps its pixels, and so does the alpha channel.

The scan file is never written. `ExportRequest::reduceGlareIn` switches it on for one export; the plan then says
"reflected light reduced", and the export counts as not bit-exact. When no reflected light is found (< 1 % of white) the
pixels are copied unchanged and the report says "no reflected light found".

Limits: what is burnt out in the photo stays white; a picture that really is hazier in one part looks the same as one
with a weak reflection, so the switch is off by default and per file.

Tests: `Export.ReducesReflectedLightInsideThePictureOnly`, `Project.CaptureSourceRoundTripsAndIsAbsentByDefault`,
self-test "source".
